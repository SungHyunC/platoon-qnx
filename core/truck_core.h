/*
 * truck_core.h - what one follower computes at each tick, without any OS. Pure C11.
 *
 * The QNX program `truck` runs truck_ctrl_tick() in its controller thread and
 * truck_sup_tick() in its supervisor thread; the host reference simulation calls
 * them in sequence. The controller proposes, the supervisor decides.
 */
#ifndef PL_TRUCK_CORE_H
#define PL_TRUCK_CORE_H

#include <stdint.h>

#include "beacon.h"
#include "cacc.h"
#include "ff.h"
#include "params.h"
#include "supervisor.h"
#include "world_core.h"

typedef struct {
    int      ok;           /* a proposal exists */
    double   t;            /* when it was computed, s */
    double   u;            /* proposed command */
    int      mode;         /* law it was computed with (MODE_CACC / MODE_ACC) */
    int      ff_src;       /* FF_* actually used */
    double   ff_u;         /* feedforward value used */
    int      pred_rejected;/* the predictor answered with an implausible value */
    uint32_t seq;
} proposal_t;

typedef struct {
    int                id;
    const pl_params_t *P;
    cacc_param_t       cp;
    sup_param_t        sp;
    cacc_state_t       cs;
    sup_state_t        ss;
    uint32_t           n_prop;
} truck_core_t;

void truck_core_init(truck_core_t *tc, const pl_params_t *P, int id);

/*
 * Controller tick. ctrl_mode comes from the supervisor; hist holds the predecessor's
 * beacons received so far. For ff.kind = mlp, pred_ok/pred_u is the predictor's
 * answer (pred_ok = 0: no answer in time, the fallback estimator is used).
 * u_applied is the command the supervisor applied last (have_applied = 0 before the
 * first one).
 */
proposal_t truck_ctrl_tick(truck_core_t *tc, double now, const sensor_view_t *sv, int ctrl_mode,
                           const ff_hist_t *hist, int pred_ok, double pred_u, int have_applied,
                           double u_applied);

/* Supervisor tick. have_sample = 0 if no sensor sample was ever read. beacon_age < 0
 * if no beacon was ever received. */
void truck_sup_tick(truck_core_t *tc, double now, int have_sample, const sensor_view_t *sv,
                    double beacon_age, const proposal_t *prop, sup_out_t *out);

/* The beacon this truck sends now. */
void truck_make_beacon(beacon_t *b, int id, uint32_t seq, uint32_t run_id, uint32_t boot,
                       int64_t t_ns, const sensor_view_t *sv, int mode, uint32_t flags,
                       double a_min);

/* Sample for the receiver's history from a checked beacon. */
void beacon_to_sample(const beacon_t *b, ff_sample_t *s);

#endif /* PL_TRUCK_CORE_H */
