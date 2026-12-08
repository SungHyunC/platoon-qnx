/*
 * vehicle.h - longitudinal model of one truck and of its sensors. Pure C11.
 *
 * The truck follows a commanded acceleration u through a first-order lag, as in the
 * vehicle model of Ploeg et al. (2011), eq. (3):  tau * da/dt = -a + u.
 * The command is clipped to the truck's limits [a_min, a_max]. A truck does not
 * roll backwards: at zero speed a braking actuator leaves it standing.
 *
 * All parameter values are assumptions (config/platoon.yaml), not data of a real
 * truck.
 */
#ifndef PL_VEHICLE_H
#define PL_VEHICLE_H

#include "rng.h"

typedef struct {
    double length_m; /* overall length */
    double tau_s;    /* time constant of the actuator (drive line and brakes) */
    double a_min;    /* strongest braking the truck achieves, negative, m/s^2 */
    double a_max;    /* strongest acceleration, m/s^2 */
} veh_param_t;

typedef struct {
    double s;     /* position of the front bumper, m */
    double v;     /* speed, m/s, never negative */
    double a;     /* acceleration actually achieved, m/s^2 */
    double a_act; /* actuator output: follows the command with the lag tau */
} veh_state_t;

void veh_init(veh_state_t *x, double s, double v);

/* One step of dt seconds with the command u (m/s^2). */
void veh_step(veh_state_t *x, const veh_param_t *p, double u, double dt);

/* Distance from the front bumper of `follower` to the rear bumper of `lead`. */
static inline double veh_gap(const veh_state_t *lead, const veh_param_t *lead_p,
                             const veh_state_t *follower)
{
    return lead->s - lead_p->length_m - follower->s;
}

/* ---- sensors ---------------------------------------------------------------- */

typedef struct {
    double period_s; /* radar cycle */
    double range_m;  /* no target beyond this distance */
    double sd_gap_m; /* noise of the measured distance (1 sigma) */
    double sd_rr_mps;/* noise of the measured range rate */
    double sd_v_mps; /* noise of the wheel speed */
    double sd_a_mps2;/* noise of the accelerometer */
} sensor_param_t;

typedef struct {
    int    valid;  /* a target (the predecessor) is within range */
    double gap_m;  /* measured distance to the predecessor's rear bumper */
    double rr_mps; /* measured range rate: predecessor speed minus own speed */
} radar_meas_t;

/* One radar measurement of the gap and range rate between `follower` and `lead`. */
radar_meas_t radar_measure(const sensor_param_t *sp, rng_t *rng, double gap_true,
                           double rr_true);

#endif /* PL_VEHICLE_H */
