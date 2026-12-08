/* cacc.c - see cacc.h. Pure C11. */
#include "cacc.h"

#include <math.h>

#include "ptypes.h"

static double clampd(double x, double lo, double hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

void cacc_init(cacc_state_t *st, const cacc_param_t *p, int mode)
{
    st->u = 0.0;
    st->h_ref = mode == MODE_CACC ? p->h_cacc_s : p->h_acc_s;
    st->started = 0;
}

double cacc_step(cacc_state_t *st, const cacc_param_t *p, const cacc_in_t *in, double dt)
{
    int cacc = in->mode == MODE_CACC;
    double h_target = cacc ? p->h_cacc_s : p->h_acc_s;
    double step = p->h_rate * dt;
    double kp = cacc ? p->kp : p->kp_acc;
    double kd = cacc ? p->kd : p->kd_acc;
    double u_lim, ff, e, edot, h;

    /* Continue from what the truck is really doing (supervisor override, restart). */
    if (in->have_applied && isfinite(in->u_applied)) st->u = in->u_applied;
    if (!st->started) {
        st->started = 1;
        /* A restarted controller does not know the time gap its predecessor process
         * was using: start from the gap the truck actually keeps, within the limits. */
        if (in->target && in->v_mps > 1.0) {
            double h_now = (in->gap_m - p->d0_m) / in->v_mps;
            double lo = p->h_cacc_s < p->h_acc_s ? p->h_cacc_s : p->h_acc_s;
            double hi = p->h_cacc_s < p->h_acc_s ? p->h_acc_s : p->h_cacc_s;

            st->h_ref = clampd(h_now, lo, hi);
        } else {
            st->h_ref = h_target;
        }
    }

    if (st->h_ref < h_target) st->h_ref = fmin(h_target, st->h_ref + step);
    else st->h_ref = fmax(h_target, st->h_ref - step);
    h = st->h_ref;

    /* Speed limiter: always an upper bound, and the whole law without a target. */
    u_lim = p->kv * (p->v_set_mps - in->v_mps);
    if (!in->target) {
        st->u = clampd(u_lim, p->a_min, p->a_max);
        return st->u;
    }

    e = in->gap_m - (p->d0_m + h * in->v_mps);
    edot = in->rr_mps - h * in->a_mps2;
    ff = (cacc && in->ff_valid && isfinite(in->ff_u)) ? in->ff_u : 0.0;

    st->u += dt / h * (-st->u + kp * e + kd * edot + ff);
    if (st->u > u_lim) st->u = u_lim;
    st->u = clampd(st->u, p->a_min, p->a_max);
    return st->u;
}
