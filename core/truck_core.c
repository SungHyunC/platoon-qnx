/* truck_core.c - see truck_core.h. Pure C11. */
#include "truck_core.h"

#include <math.h>
#include <string.h>

#include "ptypes.h"

void truck_core_init(truck_core_t *tc, const pl_params_t *P, int id)
{
    memset(tc, 0, sizeof(*tc));
    tc->id = id;
    tc->P = P;
    params_cacc_for(P, id, &tc->cp);
    params_sup_for(P, id, &tc->sp);
    cacc_init(&tc->cs, &tc->cp, MODE_ACC);
    sup_init(&tc->ss);
}

proposal_t truck_ctrl_tick(truck_core_t *tc, double now, const sensor_view_t *sv, int ctrl_mode,
                           const ff_hist_t *hist, int pred_ok, double pred_u, int have_applied,
                           double u_applied)
{
    const pl_params_t *P = tc->P;
    proposal_t p;
    cacc_in_t in;
    double u;

    memset(&p, 0, sizeof(p));
    memset(&in, 0, sizeof(in));
    in.mode = ctrl_mode == MODE_CACC ? MODE_CACC : MODE_ACC;
    in.target = sv->target;
    in.gap_m = sv->gap;
    in.rr_mps = sv->rr;
    in.v_mps = sv->v;
    in.a_mps2 = sv->a;
    in.have_applied = have_applied;
    in.u_applied = u_applied;
    p.ff_src = FF_NONE;

    /* An answer of the learned predictor is used only if it is a plausible value. */
    if (pred_ok && (!isfinite(pred_u) || pred_u < P->ff.u_lo - 1e-3 || pred_u > P->ff.u_hi + 1e-3)) {
        pred_ok = 0;
        p.pred_rejected = 1;
    }
    if (in.mode == MODE_CACC) {
        if (P->ff_kind == FF_MLP) {
            if (pred_ok) {
                in.ff_valid = 1;
                in.ff_u = pred_u;
                p.ff_src = FF_MLP;
            } else if (ff_estimate(P->ff_fallback, &P->ff, hist, now, &u)) {
                in.ff_valid = 1;
                in.ff_u = u;
                p.ff_src = P->ff_fallback;
            }
        } else if (ff_estimate(P->ff_kind, &P->ff, hist, now, &u)) {
            in.ff_valid = 1;
            in.ff_u = u;
            p.ff_src = P->ff_kind;
        }
    }
    p.u = cacc_step(&tc->cs, &tc->cp, &in, P->ctrl_period_s);
    p.ok = 1;
    p.t = now;
    p.mode = in.mode;
    p.ff_u = in.ff_valid ? in.ff_u : 0.0;
    p.seq = ++tc->n_prop;
    return p;
}

void truck_sup_tick(truck_core_t *tc, double now, int have_sample, const sensor_view_t *sv,
                    double beacon_age, const proposal_t *prop, sup_out_t *out)
{
    sup_in_t in;

    memset(&in, 0, sizeof(in));
    in.now = now;
    in.radar_ok = have_sample && sv->radar_seq > 0;
    in.radar_age = now - sv->radar_t;
    in.target = sv->target;
    in.gap_m = sv->gap;
    in.rr_mps = sv->rr;
    in.v_mps = sv->v;
    in.a_mps2 = sv->a;
    in.beacon_age = beacon_age;
    in.ctrl_ok = prop->ok;
    in.ctrl_age = now - prop->t;
    in.u_ctrl = prop->u;
    sup_step(&tc->ss, &tc->sp, &in, out);
}

void truck_make_beacon(beacon_t *b, int id, uint32_t seq, uint32_t run_id, uint32_t boot,
                       int64_t t_ns, const sensor_view_t *sv, int mode, uint32_t flags,
                       double a_min)
{
    memset(b, 0, sizeof(*b));
    b->sender = (uint8_t)id;
    b->mode = (uint8_t)mode;
    b->seq = seq;
    b->run_id = run_id;
    b->boot = boot;
    b->t_tx_ns = t_ns;
    b->s_m = (float)sv->s;
    b->v_mps = (float)sv->v;
    b->a_mps2 = (float)sv->a;
    b->u_mps2 = (float)sv->u_applied;
    b->a_min_mps2 = (float)a_min;
    b->flags = flags;
    beacon_seal(b);
}

void beacon_to_sample(const beacon_t *b, ff_sample_t *s)
{
    s->t = (double)b->t_tx_ns * 1e-9;
    s->u = b->u_mps2;
    s->a = b->a_mps2;
    s->v = b->v_mps;
}
