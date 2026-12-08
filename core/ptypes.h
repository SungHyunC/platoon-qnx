/*
 * ptypes.h - constants shared by every part of Platoon (QNX programs, the host
 * reference simulation and the tests). Pure C11.
 */
#ifndef PL_PTYPES_H
#define PL_PTYPES_H

#define PL_MAX_TRUCKS 8

/* Mode of a truck. The supervisor decides the mode of a follower; the controller
 * obeys it. Truck 0 is the lead and is driven by the scenario. */
enum {
    MODE_INIT = 0,      /* process just started, nothing decided yet */
    MODE_CACC = 1,      /* V2V fresh: short time gap, feedforward of the predecessor */
    MODE_ACC = 2,       /* radar only: long time gap, no feedforward */
    MODE_FALLBACK = 3,  /* controller silent or invalid: the supervisor's own law */
    MODE_EMERGENCY = 4, /* radar silent: brake */
    MODE_LEAD = 5       /* the lead truck */
};

/* Why the supervisor changed or limited a command. Bits, so several can hold at once;
 * every command in a truck log carries them. */
#define CAUSE_GAP_BRAKE   0x01u /* gap below the safe distance: braking override */
#define CAUSE_GAP_HOLD    0x02u /* gap close to the safe distance: no acceleration */
#define CAUSE_CTRL_STALE  0x04u /* no recent proposal from the controller: fallback law */
#define CAUSE_CTRL_BAD    0x08u /* proposal not a finite number: fallback law */
#define CAUSE_RADAR_STALE 0x10u /* no recent radar sample: emergency braking */
#define CAUSE_CLAMP       0x20u /* proposal outside the truck's limits: clipped */
#define CAUSE_V2V_STALE   0x40u /* CACC allowed but V2V not fresh: ACC (information) */

/* Where the feedforward (estimate of the predecessor's desired acceleration) of a
 * CACC command came from. */
enum {
    FF_NONE = 0,   /* no feedforward (ACC, or no usable beacon) */
    FF_ZOH = 1,    /* last received value, held */
    FF_CA = 2,     /* last value extrapolated with the slope of the last two */
    FF_KALMAN = 3, /* Kalman filter, constant-rate model */
    FF_MLP = 4     /* learned predictor (separate process on QNX) */
};

/* Source of the command a truck's actuator follows, as recorded by the world. */
enum {
    SRC_NONE = 0,     /* no controller has connected yet: holds 0 m/s^2 */
    SRC_TRUCK = 1,    /* the truck's supervisor */
    SRC_GONE = 2,     /* dead-man: the truck closed its actuator (exit, kill) */
    SRC_WATCHDOG = 3, /* dead-man: the truck is connected but silent */
    SRC_SCENARIO = 4  /* the lead: the scenario's driver */
};

/* Run states published by the world. */
enum { RUN_WAIT = 0, RUN_ACTIVE = 1, RUN_DONE = 2 };

#endif /* PL_PTYPES_H */
