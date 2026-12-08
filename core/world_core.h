/*
 * world_core.h - the simulated road: every truck's dynamics, sensors, actuator
 * dead-man, collisions and the run's clock. Pure C11.
 *
 * The QNX program `world` calls world_step() from its 1 kHz physics thread and adds
 * the device files, timers and logging around it; the host reference simulation
 * calls the same function. All random draws happen here, in step order, so the
 * physics and the sensor noise of a run are repeatable for the same commands.
 */
#ifndef PL_WORLD_CORE_H
#define PL_WORLD_CORE_H

#include <stdint.h>

#include "logrow.h"
#include "params.h"
#include "rng.h"
#include "scenario.h"
#include "vehicle.h"

/* What the actuator interface knows about the truck that drives it. */
typedef struct {
    int    connected; /* a controller has written since the last disconnect */
    int    gone;      /* it disconnected (exit or kill) and nobody took over yet */
    double u;         /* last command written, m/s^2 */
    double t_u;       /* when it was written, s */
} actuator_in_t;

/* What a truck's sensors report (the device /dev/platoon/<i>/sensor). */
typedef struct {
    uint32_t seq;        /* physics step counter */
    uint32_t radar_seq;  /* radar sample counter */
    double   t;          /* time of own speed and acceleration, s */
    double   radar_t;    /* time of the radar sample, s */
    int      target;     /* the predecessor is within radar range (followers) */
    double   gap, rr;    /* radar, m and m/s */
    double   v, a;       /* wheel speed, accelerometer */
    double   s;          /* position (for logs and displays only) */
    double   u_applied;  /* command the actuator follows */
    int      src;        /* SRC_*: who that command comes from */
    int      run;        /* RUN_* */
    double   t_scn;      /* scenario time (t - t0), s */
} sensor_view_t;

typedef struct {
    const pl_params_t *P;
    const scn_t       *scn;
    int        n;
    veh_state_t x[PL_MAX_TRUCKS];
    double     u[PL_MAX_TRUCKS];        /* command followed this step */
    int        src[PL_MAX_TRUCKS];
    int        collided[PL_MAX_TRUCKS]; /* truck i touched truck i-1 */
    uint32_t   collisions;
    rng_t      rng[PL_MAX_TRUCKS];
    sensor_view_t view[PL_MAX_TRUCKS];
    double     next_radar, next_log;
    uint32_t   seq;
    /* run clock */
    int        run;            /* RUN_* */
    double     t_start;        /* world started */
    double     t_all_conn;     /* every follower connected; < 0: not yet */
    double     t0;             /* scenario start; valid when run != RUN_WAIT */
    int        done_logged;    /* logging finished (tail over) */
} world_t;

/* Place the trucks: lead at s = 0, the others behind at d0 + init_h * v. */
void world_init(world_t *w, const pl_params_t *P, const scn_t *scn, double now);

/*
 * One physics step at time `now` (seconds, the caller's monotonic clock). act[i]
 * describes the actuator of truck i (ignored for the lead). Events (collision,
 * dead-man start, run start and end) are appended to ev (at most ev_max). Returns
 * the number of events. When a world log row is due, *log_due is set to 1.
 */
int world_step(world_t *w, double now, const actuator_in_t act[PL_MAX_TRUCKS], event_row_t *ev,
               int ev_max, int *log_due);

/* World log rows of all trucks for the current step (call when log_due). */
int world_rows(const world_t *w, double now, world_row_t rows[PL_MAX_TRUCKS]);

/* Scenario time of `now` (negative before the start). */
double world_t_scn(const world_t *w, double now);

#endif /* PL_WORLD_CORE_H */
