/*
 * cacc.h - the follower's distance controller (CACC and ACC). Pure C11.
 *
 * Structure of the constant time-gap CACC of Ploeg et al. (2011), checked against
 * the authors' final version of the paper (eqs. (1), (2), (8)):
 *
 *   desired distance   d_r = d0 + h v
 *   spacing error      e   = gap - d_r,     de/dt = rr - h a
 *   controller         h du/dt = -u + kp e + kd de/dt + u_pred
 *
 * u_pred is the desired acceleration of the predecessor, received over V2V (CACC).
 * ACC is the same law without that feedforward, as in the paper, with its own time
 * gap and gains. Our gains and time gaps are tuned in our own simulation of trucks;
 * they are not the paper's values (the paper used passenger cars).
 *
 * Two additions of ours:
 *   - the time gap reference moves between the CACC and ACC values at a limited
 *     rate, so a mode change does not step the spacing error;
 *   - the controller continues from the command the supervisor actually applied
 *     when that differs from its own (no wind-up while it is overridden).
 */
#ifndef PL_CACC_H
#define PL_CACC_H

typedef struct {
    double h_cacc_s;   /* time gap in CACC */
    double h_acc_s;    /* time gap in ACC */
    double d0_m;       /* distance at standstill */
    double kp, kd;     /* gains in CACC */
    double kp_acc, kd_acc; /* gains in ACC */
    double h_rate;     /* how fast the time gap reference moves, s per s */
    double v_set_mps;  /* speed limit of the follower (no target, or far behind) */
    double kv;         /* gain of the speed limiter */
    double a_min, a_max; /* this truck's command limits */
} cacc_param_t;

typedef struct {
    double u;      /* controller state = last output, m/s^2 */
    double h_ref;  /* current time gap reference, s */
    int    started;
} cacc_state_t;

typedef struct {
    int    mode;      /* MODE_CACC or MODE_ACC (from the supervisor) */
    int    target;    /* the radar sees the predecessor */
    double gap_m, rr_mps; /* radar */
    double v_mps, a_mps2; /* own speed and acceleration */
    int    ff_valid;  /* an estimate of the predecessor's desired acceleration exists */
    double ff_u;      /* that estimate, m/s^2 */
    int    have_applied; /* u_applied is known */
    double u_applied; /* command the actuator got last tick (after the supervisor) */
} cacc_in_t;

void   cacc_init(cacc_state_t *st, const cacc_param_t *p, int mode);
/* One controller tick of dt seconds. Returns the proposed command. */
double cacc_step(cacc_state_t *st, const cacc_param_t *p, const cacc_in_t *in, double dt);

#endif /* PL_CACC_H */
