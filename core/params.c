/* params.c - see params.h. Pure C11. */
#include "params.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const ff_names[] = { "none", "zoh", "ca", "kalman", "mlp" };

int ff_kind_from_name(const char *name)
{
    int i;

    for (i = 0; i < (int)(sizeof(ff_names) / sizeof(ff_names[0])); i++)
        if (strcmp(name, ff_names[i]) == 0) return i;
    return -1;
}

const char *ff_kind_name(int kind)
{
    return kind >= 0 && kind < (int)(sizeof(ff_names) / sizeof(ff_names[0])) ? ff_names[kind] : "?";
}

const char *mode_name(int mode)
{
    static const char *const names[] = { "INIT", "CACC", "ACC", "FALLBACK", "EMERGENCY", "LEAD" };

    return mode >= 0 && mode <= MODE_LEAD ? names[mode] : "?";
}

/* Item i of a per-truck list; a list with one item applies to every truck. */
static int list_double(conf_t *c, const char *key, int i, double *out)
{
    char item[32];
    char *end;

    if (conf_list_item(c, key, i, item, sizeof(item)) != 0) {
        if (conf_list_item(c, key, 1, item, sizeof(item)) == 0) return -1; /* list too short */
        if (conf_list_item(c, key, 0, item, sizeof(item)) != 0) return -1; /* key missing */
    }
    *out = strtod(item, &end);
    return (end == item || *end != '\0') ? -1 : 0;
}

static void copy_str(char *dst, const char *src, size_t n)
{
    strncpy(dst, src, n - 1);
    dst[n - 1] = '\0';
}

int params_load(conf_t *c, pl_params_t *p, char *err, size_t errlen)
{
    const char *s;
    int i;

    memset(p, 0, sizeof(*p));
    c->missing = 0;

    p->run_id = (uint32_t)conf_long(c, "run.id", 0);
    p->seed = (uint64_t)conf_long(c, "run.seed", 1);
    p->warmup_s = conf_need_double(c, "run.warmup_s");
    p->duration_s = conf_need_double(c, "run.duration_s");
    p->tail_s = conf_double(c, "run.tail_s", 2.0);
    p->start_wait_s = conf_double(c, "run.start_wait_s", 20.0);
    copy_str(p->dir, conf_str(c, "run.dir", "/data/platoon/runs/latest"), sizeof(p->dir));
    copy_str(p->scenario, conf_str(c, "run.scenario", "/data/platoon/scenario.csv"),
             sizeof(p->scenario));

    p->n = (int)conf_need_long(c, "platoon.n");
    if (c->missing == 0 && (p->n < 2 || p->n > PL_MAX_TRUCKS)) {
        snprintf(err, errlen, "platoon.n must be 2..%d", PL_MAX_TRUCKS);
        return -1;
    }
    for (i = 0; i < p->n; i++) {
        veh_param_t *v = &p->veh[i];

        if (list_double(c, "truck.length_m", i, &v->length_m) != 0 ||
            list_double(c, "truck.tau_s", i, &v->tau_s) != 0 ||
            list_double(c, "truck.a_min", i, &v->a_min) != 0 ||
            list_double(c, "truck.a_max", i, &v->a_max) != 0) {
            snprintf(err, errlen, "truck.* lists: no value for truck %d", i);
            return -1;
        }
        if (v->a_min >= 0.0 || v->a_max <= 0.0 || v->tau_s < 0.0 || v->length_m <= 0.0) {
            snprintf(err, errlen, "truck %d: need a_min < 0 < a_max, tau >= 0, length > 0", i);
            return -1;
        }
    }
    p->init_v_mps = conf_need_double(c, "init.v_mps");
    p->init_h_s = conf_need_double(c, "init.h_s");

    p->sens.period_s = conf_need_double(c, "sensor.radar_period_s");
    p->sens.range_m = conf_need_double(c, "sensor.radar_range_m");
    p->sens.sd_gap_m = conf_need_double(c, "sensor.sd_gap_m");
    p->sens.sd_rr_mps = conf_need_double(c, "sensor.sd_rr_mps");
    p->sens.sd_v_mps = conf_need_double(c, "sensor.sd_v_mps");
    p->sens.sd_a_mps2 = conf_need_double(c, "sensor.sd_a_mps2");

    p->dt_s = conf_need_double(c, "world.dt_s");
    p->log_period_s = conf_need_double(c, "world.log_period_s");
    p->watchdog_s = conf_need_double(c, "world.watchdog_s");
    p->deadman_decel = conf_need_double(c, "world.deadman_decel");

    p->ctrl_period_s = conf_need_double(c, "ctrl.period_s");
    s = conf_str(c, "ctrl.mode", "cacc");
    if (strcmp(s, "cacc") == 0) p->ctrl_mode = MODE_CACC;
    else if (strcmp(s, "acc") == 0) p->ctrl_mode = MODE_ACC;
    else {
        snprintf(err, errlen, "ctrl.mode must be cacc or acc, not %s", s);
        return -1;
    }
    p->cacc.h_cacc_s = conf_need_double(c, "ctrl.h_cacc_s");
    p->cacc.h_acc_s = conf_need_double(c, "ctrl.h_acc_s");
    p->cacc.d0_m = conf_need_double(c, "ctrl.d0_m");
    p->cacc.kp = conf_need_double(c, "ctrl.kp");
    p->cacc.kd = conf_need_double(c, "ctrl.kd");
    p->cacc.kp_acc = conf_need_double(c, "ctrl.kp_acc");
    p->cacc.kd_acc = conf_need_double(c, "ctrl.kd_acc");
    p->cacc.h_rate = conf_need_double(c, "ctrl.h_rate");
    p->cacc.v_set_mps = conf_need_double(c, "ctrl.v_set_mps");
    p->cacc.kv = conf_need_double(c, "ctrl.kv");

    p->ff_kind = ff_kind_from_name(conf_str(c, "ff.kind", "zoh"));
    p->ff_fallback = ff_kind_from_name(conf_str(c, "ff.fallback", "zoh"));
    if (p->ff_kind < 0 || p->ff_fallback < 0 || p->ff_fallback == FF_MLP) {
        snprintf(err, errlen, "ff.kind or ff.fallback unknown (fallback cannot be mlp)");
        return -1;
    }
    p->ff.max_age_s = conf_need_double(c, "ff.max_age_s");
    p->ff.max_extrap_s = conf_need_double(c, "ff.max_extrap_s");
    p->ff.u_lo = conf_need_double(c, "ff.u_lo");
    p->ff.u_hi = conf_need_double(c, "ff.u_hi");
    p->ff.kf_q = conf_need_double(c, "ff.kf_q");
    p->ff.kf_r = conf_need_double(c, "ff.kf_r");
    p->pred_timeout_s = conf_need_double(c, "ff.pred_timeout_s");

    p->sup_period_s = conf_need_double(c, "sup.period_s");
    p->sup_phase_s = conf_need_double(c, "sup.phase_s");
    p->sup.enabled = (int)conf_need_long(c, "sup.enabled");
    p->sup.cacc_allowed = p->ctrl_mode == MODE_CACC;
    p->sup.t_r_s = conf_need_double(c, "sup.t_r_s");
    p->sup.d_min_m = conf_need_double(c, "sup.d_min_m");
    p->sup.trigger_m = conf_need_double(c, "sup.trigger_m");
    p->sup.warn_m = conf_need_double(c, "sup.warn_m");
    p->sup.release_m = conf_need_double(c, "sup.release_m");
    p->sup.v2v_stale_s = conf_need_double(c, "sup.v2v_stale_s");
    p->sup.v2v_recover_s = conf_need_double(c, "sup.v2v_recover_s");
    p->sup.radar_stale_s = conf_need_double(c, "sup.radar_stale_s");
    p->sup.ctrl_stale_s = conf_need_double(c, "sup.ctrl_stale_s");
    p->sup.emerg_decel = conf_need_double(c, "sup.emerg_decel");
    p->sup.fb_kp = conf_need_double(c, "sup.fb_kp");
    p->sup.fb_kd = conf_need_double(c, "sup.fb_kd");
    p->sup.fb_h_s = conf_need_double(c, "sup.fb_h_s");
    p->sup.fb_d0_m = conf_need_double(c, "sup.fb_d0_m");
    p->sup.fb_a_max = conf_need_double(c, "sup.fb_a_max");
    p->sup.fb_e_brake = conf_need_double(c, "sup.fb_e_brake");

    p->beacon_period_s = conf_need_double(c, "v2v.period_s");
    p->link.delay_s = conf_need_double(c, "v2v.delay_s");
    p->link.jitter_s = conf_need_double(c, "v2v.jitter_s");
    p->link.loss = conf_need_double(c, "v2v.loss");
    p->link.ge_p_gb = conf_need_double(c, "v2v.ge_p_gb");
    p->link.ge_p_bg = conf_need_double(c, "v2v.ge_p_bg");
    p->link.ge_loss_bad = conf_need_double(c, "v2v.ge_loss_bad");
    p->blackout_start_s = conf_double(c, "v2v.blackout_start_s", -1.0);
    p->blackout_dur_s = conf_double(c, "v2v.blackout_dur_s", 0.0);
    p->port_link = (int)conf_long(c, "v2v.port_link", 47000);
    p->port_base = (int)conf_long(c, "v2v.port_base", 47100);

    if (c->missing) {
        snprintf(err, errlen, "%d keys missing or malformed, first: %s", c->missing,
                 c->first_missing);
        return -1;
    }
    if (p->dt_s <= 0.0 || p->ctrl_period_s <= 0.0 || p->sup_period_s <= 0.0 ||
        p->beacon_period_s <= 0.0 || p->sens.period_s <= 0.0 || p->log_period_s <= 0.0) {
        snprintf(err, errlen, "periods must be positive");
        return -1;
    }
    if (p->cacc.h_cacc_s <= 0.0 || p->cacc.h_acc_s <= 0.0) {
        snprintf(err, errlen, "time gaps must be positive");
        return -1;
    }
    return 0;
}

void params_cacc_for(const pl_params_t *p, int truck, cacc_param_t *out)
{
    *out = p->cacc;
    out->a_min = p->veh[truck].a_min;
    out->a_max = p->veh[truck].a_max;
}

void params_sup_for(const pl_params_t *p, int truck, sup_param_t *out)
{
    *out = p->sup;
    out->a_min = p->veh[truck].a_min;
    out->a_max = p->veh[truck].a_max;
    out->b_self = -p->veh[truck].a_min;
    out->b_pred = truck > 0 ? -p->veh[truck - 1].a_min : out->b_self;
}
