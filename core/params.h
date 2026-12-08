/*
 * params.h - every parameter of a run, read from platoon.conf (generated from
 * config/platoon.yaml). The QNX programs and the host reference simulation load the
 * same file through this one function, so they cannot disagree. Pure C11.
 */
#ifndef PL_PARAMS_H
#define PL_PARAMS_H

#include <stddef.h>
#include <stdint.h>

#include "cacc.h"
#include "conf.h"
#include "ff.h"
#include "linkmodel.h"
#include "ptypes.h"
#include "supervisor.h"
#include "vehicle.h"

typedef struct {
    /* run */
    uint32_t run_id;
    uint64_t seed;
    double   warmup_s;      /* before the scenario starts: steady following */
    double   duration_s;    /* scenario length */
    double   tail_s;        /* logging continues this long after the scenario */
    double   start_wait_s;  /* the world waits at most this long for the trucks */
    char     dir[CONF_MAX_VALUE];      /* output directory of the run */
    char     scenario[CONF_MAX_VALUE]; /* scenario CSV */

    /* platoon */
    int         n;
    veh_param_t veh[PL_MAX_TRUCKS];
    double      init_v_mps; /* everybody starts at this speed */
    double      init_h_s;   /* ... with gaps d0 + init_h * v */

    /* sensors, world */
    sensor_param_t sens;
    double dt_s;            /* physics step */
    double log_period_s;    /* world log row period */
    double watchdog_s;      /* truck silent this long: dead-man */
    double deadman_decel;   /* dead-man braking, positive */

    /* controller */
    double       ctrl_period_s;
    int          ctrl_mode;     /* MODE_CACC or MODE_ACC: what the run is set up for */
    cacc_param_t cacc;          /* a_min/a_max are filled per truck */
    int          ff_kind;       /* FF_* used in CACC */
    int          ff_fallback;   /* FF_* when the predictor does not answer in time */
    ff_param_t   ff;
    double       pred_timeout_s;

    /* supervisor */
    double      sup_period_s;
    double      sup_phase_s;    /* supervisor ticks this long after the controller */
    sup_param_t sup;            /* per-truck fields are filled per truck */

    /* V2V */
    double       beacon_period_s;
    link_param_t link;
    double       blackout_start_s; /* relative to the scenario start; < 0: none */
    double       blackout_dur_s;
    int          port_link;        /* UDP port of the link emulator */
    int          port_base;        /* truck i listens on port_base + i */
} pl_params_t;

/* Returns 0, or -1 with a message in err. */
int params_load(conf_t *c, pl_params_t *p, char *err, size_t errlen);

/* Controller and supervisor parameters of one truck (limits from its own row, the
 * predecessor's braking from the row before). */
void params_cacc_for(const pl_params_t *p, int truck, cacc_param_t *out);
void params_sup_for(const pl_params_t *p, int truck, sup_param_t *out);

int         ff_kind_from_name(const char *name); /* -1 if unknown */
const char *ff_kind_name(int kind);
const char *mode_name(int mode);

#endif /* PL_PARAMS_H */
