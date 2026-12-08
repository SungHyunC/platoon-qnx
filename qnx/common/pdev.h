/*
 * pdev.h - the interfaces between the QNX programs of Platoon (QNX only).
 *
 *   /dev/platoon/world        world status as text (`cat /dev/platoon/world`)
 *   /dev/platoon/<i>/sensor   read(): one sensor_view_t (core/world_core.h), the latest
 *                             sample of truck i's sensors. Mode 0444.
 *   /dev/platoon/<i>/accel    write(): one accel_cmd_t, the command for truck i's
 *                             actuator. Mode 0200, owned by truck i's user: no other
 *                             process may drive it. One writer at a time. When that
 *                             writer's connection closes (exit, kill) the actuator
 *                             brakes at once (dead-man); when it stays open but writes
 *                             nothing for world.watchdog_s, too.
 *   name "platoon/pred"       the learned predictor (name_attach): pred_req_t is
 *                             answered with pred_rep_t.
 *
 * World and trucks keep all times in seconds of CLOCK_MONOTONIC (mono_s()).
 */
#ifndef PL_PDEV_H
#define PL_PDEV_H

#include <stdint.h>
#include <sys/iomsg.h>

#include "../../core/ff.h"

/* QNX 8.0: receive ids are 64-bit (rcvid_t). Older SDKs used int. */
#ifndef __RCVID_T_SIZE
typedef int rcvid_t;
#endif

#define PDEV_DIR      "/dev/platoon"
#define PDEV_WORLD    "/dev/platoon/world"
#define PRED_NAME     "platoon/pred"

/* user ids of the processes; truck i runs as PL_UID_TRUCK0 + i */
#define PL_GID        810
#define PL_UID_WORLD  810
#define PL_UID_TRUCK0 820
#define PL_UID_V2V    830
#define PL_UID_PRED   840
#define PL_GID_PRED   840 /* the predictor is not in the platoon group */

typedef struct {
    double   u;      /* m/s^2 */
    uint32_t seq;    /* counts the writer's commands */
    uint32_t flags;  /* ACCEL_F_* */
} accel_cmd_t;

#define ACCEL_F_BRAKE_OVERRIDE 0x1u /* the supervisor is braking for the gap */

enum { PRED_REQ = _IO_MAX + 1 };

typedef struct {
    uint16_t  type;   /* PRED_REQ; first, so it overlays the system message type */
    uint16_t  truck;
    uint32_t  seq;
    double    now;    /* s: the time the estimate is for */
    ff_hist_t hist;   /* the predecessor's beacons, newest first */
} pred_req_t;

typedef struct {
    int32_t  ok;      /* 1: u is an estimate; 0: not enough data */
    uint32_t model_id;
    double   u;       /* estimated desired acceleration of the predecessor now */
    double   busy_us; /* CPU time the estimate took in the predictor */
} pred_rep_t;

#endif /* PL_PDEV_H */
