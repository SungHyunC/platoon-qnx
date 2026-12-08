/*
 * supervisor.h - the deterministic safety layer of a follower. Pure C11.
 *
 * Only the supervisor writes the truck's actuator. Every tick it
 *
 *   1. checks its own inputs: no recent radar sample -> EMERGENCY (fixed braking);
 *   2. decides the mode: CACC while beacons from the predecessor are fresh (and have
 *      been for v2v_recover_s), ACC otherwise; FALLBACK, with a simple law of its own,
 *      when the controller's proposal is missing, late or not a finite number;
 *   3. applies the gap invariant, which uses only the truck's own radar, never V2V
 *      and never the predictor:
 *
 *        d_safe = d_min + v_f t_r + a_f t_r^2 / 2 + (v_f + a_f t_r)^2 / (2 b_f)
 *                       - v_p^2 / (2 b_p)        (and at least d_min)
 *
 *      v_f, a_f, b_f: own speed, present acceleration and braking capability; v_p,
 *      b_p: the predecessor's speed (own speed plus radar range rate) and braking
 *      capability; t_r: response time (radar cycle + supervisor period + actuator
 *      lag + margin). This is the longitudinal safe distance of RSS (Shalev-Shwartz
 *      et al., 2017), except that the truck's own present acceleration is carried
 *      through the response time instead of RSS's worst-case acceleration (see
 *      sup_safe_distance for why that holds here). If the predecessor brakes as hard
 *      as it can from now on and this truck brakes as hard as it can after t_r, a gap
 *      of d_safe still leaves d_min.
 *
 *        gap < d_safe + trigger_m  brake with b_f until gap > d_safe + release_m
 *        gap < d_safe + warn_m     no acceleration
 *
 *   4. clips the command to the truck's limits.
 *
 * Every change it makes is reported as CAUSE_* bits.
 */
#ifndef PL_SUPERVISOR_H
#define PL_SUPERVISOR_H

#include <stdint.h>

typedef struct {
    int    enabled;        /* gap invariant on (off only in contrast runs) */
    int    cacc_allowed;   /* the run is configured for CACC */
    double t_r_s;          /* response time in d_safe */
    double d_min_m;        /* distance kept at standstill */
    double trigger_m;      /* braking starts when the margin falls below this */
    double warn_m;         /* hold zone above d_safe */
    double release_m;      /* the brake override ends above d_safe + release_m */
    double b_self;         /* own braking capability, m/s^2, positive */
    double b_pred;         /* predecessor's braking capability, positive */
    double a_min, a_max;   /* own command limits */
    double v2v_stale_s;    /* a beacon older than this does not allow CACC */
    double v2v_recover_s;  /* beacons fresh this long before CACC again */
    double radar_stale_s;  /* radar sample older than this: EMERGENCY */
    double ctrl_stale_s;   /* proposal older than this: FALLBACK */
    double emerg_decel;    /* braking in EMERGENCY, positive */
    double fb_kp, fb_kd, fb_h_s, fb_d0_m; /* FALLBACK law: PD on a long time gap */
    double fb_a_max;       /* ... with at most this acceleration */
    double fb_e_brake;     /* ... and at most this braking from the spacing error */
} sup_param_t;

typedef struct {
    double now;          /* s */
    int    radar_ok;     /* a sensor sample exists */
    double radar_age;    /* s since that radar sample was taken */
    int    target;       /* the predecessor is within radar range */
    double gap_m, rr_mps, v_mps, a_mps2;
    double beacon_age;   /* s since the newest predecessor beacon was sent; < 0: none */
    int    ctrl_ok;      /* a proposal exists */
    double ctrl_age;     /* s since it was computed */
    double u_ctrl;       /* the proposal */
} sup_in_t;

typedef struct {
    double   u;          /* command for the actuator */
    int      mode;       /* mode in effect (MODE_*) */
    int      ctrl_mode;  /* law the controller must compute next: CACC or ACC */
    uint32_t cause;      /* CAUSE_* bits */
    double   d_safe;     /* m (0 when unknown) */
    double   margin;     /* gap - d_safe, m */
} sup_out_t;

typedef struct {
    int      mode;
    double   fresh_since;   /* when beacons became fresh; < 0: not fresh */
    int      brake_latched;
    uint32_t n_brake;       /* brake overrides started */
    uint32_t n_mode_changes;
} sup_state_t;

void sup_init(sup_state_t *st);
void sup_step(sup_state_t *st, const sup_param_t *p, const sup_in_t *in, sup_out_t *out);

/* The safe distance alone. pl_safe_distance has plain arguments so that the host
 * evaluation can call the same code through ctypes. */
double sup_safe_distance(const sup_param_t *p, double v_f, double a_f, double v_p);
double pl_safe_distance(double t_r, double b_self, double b_pred, double d_min, double v_f,
                        double a_f, double v_p);

#endif /* PL_SUPERVISOR_H */
