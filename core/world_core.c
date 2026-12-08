/* world_core.c - see world_core.h. Pure C11. */
#include "world_core.h"

#include <math.h>
#include <string.h>

#include "ptypes.h"

static int add_event(event_row_t *ev, int nev, int ev_max, double t, int truck, const char *what,
                     double value)
{
    if (nev < ev_max) event_set(&ev[nev], t, truck, what, value);
    return nev + 1;
}

void world_init(world_t *w, const pl_params_t *P, const scn_t *scn, double now)
{
    double s = 0.0, gap0 = P->cacc.d0_m + P->init_h_s * P->init_v_mps;
    int i;

    memset(w, 0, sizeof(*w));
    w->P = P;
    w->scn = scn;
    w->n = P->n;
    for (i = 0; i < w->n; i++) {
        if (i > 0) s -= P->veh[i - 1].length_m + gap0;
        veh_init(&w->x[i], s, P->init_v_mps);
        w->src[i] = i == 0 ? SRC_SCENARIO : SRC_NONE;
        rng_seed(&w->rng[i], P->seed, (uint64_t)i);
    }
    w->next_radar = now;
    w->next_log = now;
    w->run = RUN_WAIT;
    w->t_start = now;
    w->t_all_conn = -1.0;
    w->t0 = now + 1e9; /* far in the future until the run starts */
}

double world_t_scn(const world_t *w, double now)
{
    if (w->run != RUN_WAIT) return now - w->t0;
    if (w->t_all_conn >= 0.0) return now - (w->t_all_conn + w->P->warmup_s);
    return -1000.0; /* not every truck is there yet: nothing is logged */
}

static double clampd(double x, double lo, double hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

int world_step(world_t *w, double now, const actuator_in_t act[PL_MAX_TRUCKS], event_row_t *ev,
               int ev_max, int *log_due)
{
    const pl_params_t *P = w->P;
    int nev = 0, i, radar_due;
    double t_scn;

    /* 1. Run clock: warm-up once every follower is connected, then the scenario. */
    if (w->run == RUN_WAIT) {
        int all = 1, conn = 0;

        for (i = 1; i < w->n; i++) {
            if (act[i].connected) conn++;
            else all = 0;
        }
        if (w->t_all_conn < 0.0) {
            if (all) {
                w->t_all_conn = now;
                nev = add_event(ev, nev, ev_max, -P->warmup_s, -1, "all_connected", conn);
            } else if (now - w->t_start >= P->start_wait_s) {
                w->t_all_conn = now;
                nev = add_event(ev, nev, ev_max, -P->warmup_s, -1, "start_timeout", conn);
            }
        }
        if (w->t_all_conn >= 0.0 && now - w->t_all_conn >= P->warmup_s) {
            w->run = RUN_ACTIVE;
            w->t0 = now;
            nev = add_event(ev, nev, ev_max, 0.0, -1, "run_start", w->x[0].v);
        }
    } else if (w->run == RUN_ACTIVE && now - w->t0 >= P->duration_s) {
        w->run = RUN_DONE;
        nev = add_event(ev, nev, ev_max, now - w->t0, -1, "run_end", w->collisions);
    }
    t_scn = world_t_scn(w, now);

    /* 2. The command each actuator follows. */
    for (i = 0; i < w->n; i++) {
        int src;
        double u;

        if (i == 0) {
            src = SRC_SCENARIO;
            u = w->run == RUN_ACTIVE ? scn_u(w->scn, t_scn) : 0.0;
        } else if (act[i].gone) {
            src = SRC_GONE;
            u = -P->deadman_decel;
        } else if (act[i].connected && now - act[i].t_u > P->watchdog_s) {
            src = SRC_WATCHDOG;
            u = -P->deadman_decel;
        } else if (act[i].connected) {
            src = SRC_TRUCK;
            u = act[i].u;
        } else {
            src = SRC_NONE;
            u = 0.0;
        }
        if (!isfinite(u)) u = P->veh[i].a_min;
        if (src != w->src[i]) {
            if (src == SRC_GONE || src == SRC_WATCHDOG)
                nev = add_event(ev, nev, ev_max, t_scn, i,
                                src == SRC_GONE ? "deadman_gone" : "deadman_watchdog", w->x[i].v);
            else if (src == SRC_TRUCK && (w->src[i] == SRC_GONE || w->src[i] == SRC_WATCHDOG))
                nev = add_event(ev, nev, ev_max, t_scn, i, "ctrl_resume", w->x[i].v);
            else if (src == SRC_TRUCK && w->src[i] == SRC_NONE)
                nev = add_event(ev, nev, ev_max, t_scn, i, "ctrl_connect", w->x[i].v);
            w->src[i] = src;
        }
        w->u[i] = clampd(u, P->veh[i].a_min, P->veh[i].a_max);
    }

    /* 3. Dynamics. */
    for (i = 0; i < w->n; i++) veh_step(&w->x[i], &P->veh[i], w->u[i], P->dt_s);

    /* 4. Collisions, front to back: the follower is stopped at contact. */
    for (i = 1; i < w->n; i++) {
        double gap = veh_gap(&w->x[i - 1], &P->veh[i - 1], &w->x[i]);

        if (gap <= 0.0) {
            if (!w->collided[i]) {
                w->collided[i] = 1;
                w->collisions++;
                nev = add_event(ev, nev, ev_max, t_scn, i, "collision", w->x[i].v - w->x[i - 1].v);
            }
            w->x[i].s = w->x[i - 1].s - P->veh[i - 1].length_m;
            if (w->x[i].v > w->x[i - 1].v) w->x[i].v = w->x[i - 1].v;
        }
    }

    /* 5. Sensors: own speed and acceleration every step, radar every radar period. */
    radar_due = now >= w->next_radar - 1e-9;
    if (radar_due)
        while (w->next_radar <= now + 1e-9) w->next_radar += P->sens.period_s;
    w->seq++;
    for (i = 0; i < w->n; i++) {
        sensor_view_t *v = &w->view[i];

        v->seq = w->seq;
        v->t = now;
        v->v = w->x[i].v + P->sens.sd_v_mps * rng_gauss(&w->rng[i]);
        v->a = w->x[i].a + P->sens.sd_a_mps2 * rng_gauss(&w->rng[i]);
        v->s = w->x[i].s;
        v->u_applied = w->u[i];
        v->src = w->src[i];
        v->run = w->run;
        v->t_scn = t_scn;
        if (i > 0 && radar_due) {
            double gap = veh_gap(&w->x[i - 1], &P->veh[i - 1], &w->x[i]);
            radar_meas_t m = radar_measure(&P->sens, &w->rng[i], gap, w->x[i - 1].v - w->x[i].v);

            v->radar_seq++;
            v->radar_t = now;
            v->target = m.valid;
            v->gap = m.gap_m;
            v->rr = m.rr_mps;
        }
    }

    /* 6. Logging: every log period, until the tail after the scenario is over. */
    *log_due = 0;
    if (now >= w->next_log - 1e-9) {
        while (w->next_log <= now + 1e-9) w->next_log += P->log_period_s;
        if (w->t_all_conn < 0.0) *log_due = 0;
        else if (w->run != RUN_DONE || t_scn <= P->duration_s + P->tail_s) *log_due = 1;
        else if (!w->done_logged) {
            w->done_logged = 1;
            nev = add_event(ev, nev, ev_max, t_scn, -1, "log_end", 0.0);
        }
    }
    return nev;
}

int world_rows(const world_t *w, double now, world_row_t rows[PL_MAX_TRUCKS])
{
    double t_scn = world_t_scn(w, now);
    int i;

    for (i = 0; i < w->n; i++) {
        world_row_t *r = &rows[i];

        r->t = t_scn;
        r->truck = (uint8_t)i;
        r->src = (uint8_t)w->src[i];
        r->run = (uint8_t)w->run;
        r->collided = (uint8_t)w->collided[i];
        r->s = (float)w->x[i].s;
        r->v = (float)w->x[i].v;
        r->a = (float)w->x[i].a;
        r->u = (float)w->u[i];
        r->gap = i > 0 ? (float)veh_gap(&w->x[i - 1], &w->P->veh[i - 1], &w->x[i]) : 0.0f;
    }
    return w->n;
}
