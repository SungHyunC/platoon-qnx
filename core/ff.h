/*
 * ff.h - estimates of the predecessor's desired acceleration "now" from the beacons
 * received so far (the feedforward of CACC). Pure C11.
 *
 * Beacons arrive late (link delay) and some never arrive (loss). The controller
 * needs the predecessor's command at the present time, so every estimator answers
 * "what is u_pred at time now, given the beacons sent at t_0 > t_1 > ...".
 *
 *   FF_ZOH     the newest value, held
 *   FF_CA      the newest value extrapolated with the slope of the newest two
 *   FF_KALMAN  Kalman filter over the history, constant-rate model, then
 *              extrapolated
 *   FF_MLP     FF_CA plus a correction from a small learned network (mlp.h); on QNX
 *              it runs in its own process
 *
 * Extrapolation is limited to max_extrap_s and the result to [u_lo, u_hi]. Nothing
 * is estimated from a newest beacon older than max_age_s.
 */
#ifndef PL_FF_H
#define PL_FF_H

#include <stdint.h>

#define FF_HIST 16

typedef struct {
    double t; /* send time of the beacon, s, on the guest's CLOCK_MONOTONIC */
    double u; /* sender's desired (commanded) acceleration */
    double a; /* sender's measured acceleration */
    double v; /* sender's speed */
} ff_sample_t;

typedef struct {
    int         n;          /* valid samples */
    ff_sample_t s[FF_HIST]; /* newest first */
} ff_hist_t;

typedef struct {
    double max_age_s;    /* newest sample older than this: no estimate */
    double max_extrap_s; /* extrapolation horizon cap */
    double u_lo, u_hi;   /* plausible desired accelerations */
    double kf_q;         /* Kalman: spectral density of the rate noise */
    double kf_r;         /* Kalman: measurement noise variance */
} ff_param_t;

void ff_hist_clear(ff_hist_t *h);
/* Insert a sample, keeping the history ordered by send time (newest first).
 * Returns 0 if it was older than everything kept or a duplicate (ignored). */
int ff_hist_push(ff_hist_t *h, const ff_sample_t *x);

/* Estimate for time `now`. Returns 1 and sets *u, or 0 if there is no usable
 * sample. */
int ff_estimate(int kind, const ff_param_t *p, const ff_hist_t *h, double now, double *u);

/* ---- input of the learned predictor ------------------------------------------ */

#define FF_MLP_K  8                    /* samples used */
#define FF_MLP_NF (2 * FF_MLP_K + 2)   /* features */
#define FF_U_SCALE   3.0
#define FF_AGE_SCALE 0.5
#define FF_V_SCALE   25.0

/* Features: u_j / 3, age_j / 0.5 for the newest K samples (the oldest repeated if
 * fewer), then a_0 / 3 and v_0 / 25. The network predicts (u(now) - u_ca) / 3, where
 * u_ca is the FF_CA estimate (limited to [u_lo, u_hi]): it learns a correction to the
 * constant-rate extrapolation, which is already good for fresh beacons. */
void ff_mlp_features(const ff_hist_t *h, double now, float x[FF_MLP_NF]);

#endif /* PL_FF_H */
