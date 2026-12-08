/* vehicle.c - see vehicle.h. Pure C11. */
#include "vehicle.h"

#include <math.h>

void veh_init(veh_state_t *x, double s, double v)
{
    x->s = s;
    x->v = v > 0.0 ? v : 0.0;
    x->a = 0.0;
    x->a_act = 0.0;
}

void veh_step(veh_state_t *x, const veh_param_t *p, double u, double dt)
{
    double k, a, v_new;

    if (!isfinite(u)) u = p->a_min; /* never reached through the supervisor; brake if it is */
    if (u < p->a_min) u = p->a_min;
    if (u > p->a_max) u = p->a_max;

    /* Exact discretisation of tau*da/dt = -a + u over one step. */
    k = p->tau_s > 0.0 ? 1.0 - exp(-dt / p->tau_s) : 1.0;
    x->a_act += (u - x->a_act) * k;
    a = x->a_act;

    v_new = x->v + a * dt;
    if (v_new <= 0.0 && a < 0.0) {
        /* Stops within this step, then stands: the brakes hold it. */
        double t_stop = x->v / -a;

        x->s += 0.5 * x->v * t_stop;
        x->v = 0.0;
        x->a = 0.0;
        return;
    }
    x->s += 0.5 * (x->v + v_new) * dt;
    x->v = v_new;
    x->a = a;
}

radar_meas_t radar_measure(const sensor_param_t *sp, rng_t *rng, double gap_true,
                           double rr_true)
{
    radar_meas_t m;

    m.valid = gap_true <= sp->range_m;
    m.gap_m = gap_true + sp->sd_gap_m * rng_gauss(rng);
    m.rr_mps = rr_true + sp->sd_rr_mps * rng_gauss(rng);
    if (!m.valid) {
        m.gap_m = sp->range_m;
        m.rr_mps = 0.0;
    }
    return m;
}
