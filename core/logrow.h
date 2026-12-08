/*
 * logrow.h - the records of a run and their CSV form. The QNX programs and the host
 * reference simulation write the same files with these functions, and
 * host/platoon/runlog.py reads them. Pure C11.
 *
 *   world.csv    ground truth of every truck, every world.log_period_s
 *   truck<i>.csv every supervisor tick of follower i
 *   events.csv   things that happen once (collision, dead-man, mode change, ...)
 *   v2v.csv      fate of every beacon on every link (link emulator)
 *
 * Times are seconds since the scenario start (negative during the warm-up).
 */
#ifndef PL_LOGROW_H
#define PL_LOGROW_H

#include <stdint.h>
#include <stdio.h>

typedef struct {
    double  t;
    uint8_t truck, src, run, collided;
    float   s, v, a, u;   /* position, speed, acceleration, command followed */
    float   gap;          /* true gap to the predecessor (0 for the lead) */
} world_row_t;

typedef struct {
    double   t;
    uint8_t  truck, mode, ctrl_mode, ff_src;
    uint32_t cause;
    float    u_ctrl, u_final;
    float    gap, rr, v, a;      /* sensor sample the supervisor used */
    float    d_safe, margin;
    float    beacon_age;         /* s, -1 if none */
    float    ctrl_age;           /* s, -1 if none */
    float    ff_u;               /* feedforward in the proposal */
    uint32_t pred_timeouts;      /* cumulative: predictor did not answer in time */
    uint32_t sensor_fail;        /* cumulative: sensor read failed or timed out */
} truck_row_t;

#define EVENT_NAME_MAX 24
typedef struct {
    double  t;
    int32_t truck;               /* -1: not about one truck */
    char    what[EVENT_NAME_MAX];
    double  value;
} event_row_t;

typedef struct {
    double   t;                  /* when the beacon reached the emulator */
    uint8_t  sender, recipient, fate;
    uint32_t seq;
    float    delay_ms;
} v2v_row_t;

enum { FATE_DELIVERED = 1, FATE_LOST = 0, FATE_BLACKOUT = 2, FATE_QUEUE_FULL = 3 };

void world_csv_header(FILE *f);
void world_csv_row(FILE *f, const world_row_t *r);
void truck_csv_header(FILE *f);
void truck_csv_row(FILE *f, const truck_row_t *r);
void event_csv_header(FILE *f);
void event_csv_row(FILE *f, const event_row_t *r);
void v2v_csv_header(FILE *f);
void v2v_csv_row(FILE *f, const v2v_row_t *r);

void event_set(event_row_t *e, double t, int truck, const char *what, double value);

#endif /* PL_LOGROW_H */
