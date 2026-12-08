/* linkmodel.c - see linkmodel.h. Pure C11. */
#include "linkmodel.h"

void link_init(link_state_t *st, unsigned long long seed, unsigned stream)
{
    st->bad = 0;
    rng_seed(&st->rng, seed, 1000u + stream);
}

int link_decide(link_state_t *st, const link_param_t *p, double *delay_s)
{
    double p_loss = st->bad ? p->ge_loss_bad : p->loss;
    int lost = rng_uniform(&st->rng) < p_loss;

    /* state for the next beacon */
    if (st->bad) {
        if (rng_uniform(&st->rng) < p->ge_p_bg) st->bad = 0;
    } else {
        if (rng_uniform(&st->rng) < p->ge_p_gb) st->bad = 1;
    }
    *delay_s = p->delay_s + (p->jitter_s > 0.0 ? p->jitter_s * rng_uniform(&st->rng) : 0.0);
    return !lost;
}
