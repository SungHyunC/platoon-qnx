/*
 * linkmodel.h - what the emulated V2V radio does to one beacon on one link
 * (sender -> receiver). Pure C11.
 *
 *   delay:  delay_s + uniform(0, jitter_s)
 *   loss:   two-state Gilbert-Elliott chain per link. In the good state a beacon is
 *           lost with probability `loss`, in the bad state with `ge_loss_bad`.
 *           After each beacon the chain moves good->bad with ge_p_gb and bad->good
 *           with ge_p_bg. With ge_p_gb = 0 the loss is independent (Bernoulli).
 *   outage: the caller drops everything inside a blackout window.
 *
 * The values are test conditions, not measurements of a real radio.
 */
#ifndef PL_LINKMODEL_H
#define PL_LINKMODEL_H

#include "rng.h"

typedef struct {
    double delay_s;
    double jitter_s;
    double loss;
    double ge_p_gb;
    double ge_p_bg;
    double ge_loss_bad;
} link_param_t;

typedef struct {
    int   bad;
    rng_t rng;
} link_state_t;

void link_init(link_state_t *st, unsigned long long seed, unsigned stream);

/* Returns 1 and the delay if the beacon is delivered, 0 if it is lost. */
int link_decide(link_state_t *st, const link_param_t *p, double *delay_s);

#endif /* PL_LINKMODEL_H */
