/* supervisor.c - see supervisor.h. Pure C11. */
#include "supervisor.h"

#include <math.h>

#include "ptypes.h"

void sup_init(sup_state_t *st)
{
    st->mode = MODE_INIT;
    st->fresh_since = -1.0;
    st->brake_latched = 0;
    st->n_brake = 0;
    st->n_mode_changes = 0;
}

double sup_safe_distance(const sup_param_t *p, double v_f, double a_f, double v_p)
{
    return pl_safe_distance(p->t_r_s, p->b_self, p->b_pred, p->d_min_m, v_f, a_f, v_p);
}

double pl_safe_distance(double tr, double b_self, double b_pred, double d_min, double v_f,
                        double a_f, double v_p)
{
    double d_f, d_p, d, v_r;

    /* During the response time the truck keeps its present acceleration a_f: the
     * supervisor itself commands full braking at its next tick if the margin is
     * gone, and with the first-order actuator (tau < t_r) the real speed then stays
     * below this model's at every instant. A truck that is already braking is
     * credited for it; one that accelerates is charged for it. */
    v_r = v_f + a_f * tr;
    if (v_r <= 0.0) {
        d_f = a_f < 0.0 ? v_f * v_f / (-2.0 * a_f) : 0.0; /* stops within t_r */
    } else {
        d_f = v_f * tr + 0.5 * a_f * tr * tr + v_r * v_r / (2.0 * b_self);
    }
    d_p = v_p * v_p / (2.0 * b_pred);
    d = d_f - d_p;
    return (d > 0.0 ? d : 0.0) + d_min;
}

/* The supervisor's own law for FALLBACK: plain PD on a long time gap, with little
 * acceleration. Used only while the controller is silent. */
static double fallback_law(const sup_param_t *p, const sup_in_t *in)
{
    double u;

    if (!in->target) return 0.0;
    /* The spacing term opens a short gap gently; the range-rate term reacts in full
     * to a braking predecessor. */
    u = p->fb_kp * (in->gap_m - (p->fb_d0_m + p->fb_h_s * in->v_mps));
    if (u < -p->fb_e_brake) u = -p->fb_e_brake;
    u += p->fb_kd * in->rr_mps;
    if (u > p->fb_a_max) u = p->fb_a_max;
    return u;
}

static void set_mode(sup_state_t *st, int mode)
{
    if (mode != st->mode) {
        st->n_mode_changes++;
        st->mode = mode;
    }
}

void sup_step(sup_state_t *st, const sup_param_t *p, const sup_in_t *in, sup_out_t *out)
{
    uint32_t cause = 0;
    double u, v_p;
    int v2v_fresh, cacc, ctrl_fresh;

    out->d_safe = 0.0;
    out->margin = 0.0;

    /* 1. Own sensing. Without a recent radar sample nothing below can be judged. */
    if (!in->radar_ok || in->radar_age > p->radar_stale_s) {
        set_mode(st, MODE_EMERGENCY);
        st->fresh_since = -1.0;
        u = -p->emerg_decel;
        if (u < p->a_min) u = p->a_min;
        out->u = u;
        out->mode = MODE_EMERGENCY;
        out->ctrl_mode = MODE_ACC;
        out->cause = CAUSE_RADAR_STALE;
        return;
    }

    /* 2. Mode. CACC needs beacons that are fresh now and have been fresh for a while;
     * it is left at once when they go stale. */
    v2v_fresh = in->beacon_age >= 0.0 && in->beacon_age <= p->v2v_stale_s;
    if (!v2v_fresh) st->fresh_since = -1.0;
    else if (st->fresh_since < 0.0) st->fresh_since = in->now;
    cacc = p->cacc_allowed && v2v_fresh &&
           (st->mode == MODE_CACC || in->now - st->fresh_since >= p->v2v_recover_s);
    out->ctrl_mode = cacc ? MODE_CACC : MODE_ACC;

    ctrl_fresh = in->ctrl_ok && in->ctrl_age <= p->ctrl_stale_s;
    if (!ctrl_fresh || !isfinite(in->u_ctrl)) {
        set_mode(st, MODE_FALLBACK);
        u = fallback_law(p, in);
        cause |= ctrl_fresh ? CAUSE_CTRL_BAD : CAUSE_CTRL_STALE;
    } else {
        set_mode(st, cacc ? MODE_CACC : MODE_ACC);
        u = in->u_ctrl;
    }
    if (p->cacc_allowed && !cacc) cause |= CAUSE_V2V_STALE;

    /* 3. Gap invariant: own radar only. */
    if (in->target) {
        v_p = in->v_mps + in->rr_mps;
        if (v_p < 0.0) v_p = 0.0;
        out->d_safe = sup_safe_distance(p, in->v_mps, in->a_mps2, v_p);
        out->margin = in->gap_m - out->d_safe;
        if (p->enabled) {
            if (st->brake_latched) {
                if (out->margin > p->release_m) st->brake_latched = 0;
            } else if (out->margin < p->trigger_m) {
                st->brake_latched = 1;
                st->n_brake++;
            }
            if (st->brake_latched) {
                if (u > -p->b_self) u = -p->b_self;
                cause |= CAUSE_GAP_BRAKE;
            } else if (out->margin < p->warn_m && u > 0.0) {
                u = 0.0;
                cause |= CAUSE_GAP_HOLD;
            }
        }
    } else {
        st->brake_latched = 0;
    }

    /* 4. Limits of this truck. */
    if (u < p->a_min) {
        u = p->a_min;
        if (!(cause & CAUSE_GAP_BRAKE)) cause |= CAUSE_CLAMP;
    }
    if (u > p->a_max) {
        u = p->a_max;
        cause |= CAUSE_CLAMP;
    }
    out->u = u;
    out->mode = st->mode;
    out->cause = cause;
}
