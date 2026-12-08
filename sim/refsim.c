/*
 * refsim.c - host reference simulation of a whole platoon in simulated time.
 *
 * A development tool: it runs the same core code as the QNX programs (world_core,
 * truck_core, linkmodel, ff, mlp), reads the same configuration and writes the same
 * log files, but in one process, step by step, without an operating system. It is
 * used to tune the controller, to test the logic before it runs on QNX, and to
 * produce training data for the learned predictor. Its results are not the
 * project's results: those come from the QNX guest.
 *
 * Timing follows the QNX design: physics every world.dt_s, controller every
 * ctrl.period_s, supervisor sup.phase_s later, beacons every v2v.period_s with a
 * per-truck offset, radar every sensor.radar_period_s.
 *
 * Usage: refsim -c platoon.conf [-s scenario.csv] -o outdir [-F fault]... [-D dump] [-q]
 *   -F kill:<truck>:<t>:<dur>       the truck's process is dead (dead-man), restarts after dur
 *   -F ctrlstall:<truck>:<t>:<dur>  its controller thread is silent (supervisor falls back)
 *   -F radarfail:<truck>:<t>:<dur>  its sensor reads fail
 *   -F predstall:<truck>:<t>:<dur>  the learned predictor does not answer it
 *   -F v2vdown:<sender>:<t>:<dur>   beacons of one sender are lost (-1: all senders)
 *   times are scenario times in seconds
 *   -D file   append training records for the learned predictor (float32)
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include "../core/beacon.h"
#include "../core/conf.h"
#include "../core/ff.h"
#include "../core/linkmodel.h"
#include "../core/logrow.h"
#include "../core/params.h"
#include "../core/ptypes.h"
#include "../core/scenario.h"
#include "../core/truck_core.h"
#include "../core/world_core.h"

#define MAX_FAULTS   16
#define MAX_PENDING  8192
#define EV_MAX       32

enum { F_KILL, F_CTRLSTALL, F_RADARFAIL, F_PREDSTALL, F_V2VDOWN };

typedef struct {
    int    kind, truck;
    double t, dur;
} fault_t;

typedef struct {
    double   t_due;
    int      recipient;
    beacon_t b;
} pending_t;

typedef struct {
    truck_core_t  tc;
    ff_hist_t     hist;
    proposal_t    prop;
    sup_out_t     sout;
    int           have_sout;
    sensor_view_t sv;          /* last sample the truck read */
    int           have_sample;
    int           alive;
    int           last_mode;
    uint32_t      pred_timeouts, sensor_fail, boot, tx_seq;
} sim_truck_t;

static pl_params_t P;
static scn_t scn;
static world_t W;
static sim_truck_t T[PL_MAX_TRUCKS];
static actuator_in_t act[PL_MAX_TRUCKS];
static link_state_t links[PL_MAX_TRUCKS][PL_MAX_TRUCKS];
static pending_t pend[MAX_PENDING];
static int n_pend;
static fault_t faults[MAX_FAULTS];
static int n_faults;
static FILE *f_world, *f_ev, *f_v2v, *f_truck[PL_MAX_TRUCKS], *f_dump;

static int parse_fault(const char *s, fault_t *f)
{
    char kind[16];

    if (sscanf(s, "%15[^:]:%d:%lf:%lf", kind, &f->truck, &f->t, &f->dur) != 4) return -1;
    if (strcmp(kind, "kill") == 0) f->kind = F_KILL;
    else if (strcmp(kind, "ctrlstall") == 0) f->kind = F_CTRLSTALL;
    else if (strcmp(kind, "radarfail") == 0) f->kind = F_RADARFAIL;
    else if (strcmp(kind, "predstall") == 0) f->kind = F_PREDSTALL;
    else if (strcmp(kind, "v2vdown") == 0) f->kind = F_V2VDOWN;
    else return -1;
    return 0;
}

static int fault_on(int kind, int truck, double t_scn)
{
    int i;

    for (i = 0; i < n_faults; i++)
        if (faults[i].kind == kind && (faults[i].truck == truck || faults[i].truck == -1) &&
            t_scn >= faults[i].t && t_scn < faults[i].t + faults[i].dur)
            return 1;
    return 0;
}

static FILE *open_out(const char *dir, const char *name)
{
    char path[512];
    FILE *f;

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    f = fopen(path, "w");
    if (f == NULL) {
        fprintf(stderr, "refsim: %s: %s\n", path, strerror(errno));
        exit(EXIT_FAILURE);
    }
    return f;
}

static void log_event(const event_row_t *e)
{
    event_csv_row(f_ev, e);
}

static void truck_event(double t_scn, int truck, const char *what, double value)
{
    event_row_t e;

    event_set(&e, t_scn, truck, what, value);
    log_event(&e);
}

static void restart_truck(int i)
{
    sim_truck_t *tr = &T[i];
    uint32_t boot = tr->boot + 1, pt = tr->pred_timeouts, sf = tr->sensor_fail;

    memset(tr, 0, sizeof(*tr));
    truck_core_init(&tr->tc, &P, i);
    ff_hist_clear(&tr->hist);
    tr->alive = 1;
    tr->boot = boot;
    tr->pred_timeouts = pt;
    tr->sensor_fail = sf;
    tr->last_mode = MODE_INIT;
}

static void send_beacon(int s, double now, double t_scn)
{
    beacon_t b;
    int r;
    int black = (P.blackout_start_s >= 0.0 && t_scn >= P.blackout_start_s &&
                 t_scn < P.blackout_start_s + P.blackout_dur_s) ||
                fault_on(F_V2VDOWN, s, t_scn);
    int mode = s == 0 ? MODE_LEAD : (T[s].have_sout ? T[s].sout.mode : MODE_INIT);
    uint32_t flags = 0;

    if (s > 0 && T[s].have_sout && (T[s].sout.cause & CAUSE_GAP_BRAKE)) flags |= BEACON_F_BRAKE_OVERRIDE;
    if (W.src[s] == SRC_GONE || W.src[s] == SRC_WATCHDOG) flags |= BEACON_F_DEADMAN;
    /* the beacon carries what the truck's own sensors and actuator report */
    truck_make_beacon(&b, s, ++T[s].tx_seq, P.run_id, T[s].boot, (int64_t)llround(now * 1e9),
                      &W.view[s], mode, flags, P.veh[s].a_min);
    for (r = 0; r < P.n; r++) {
        v2v_row_t row;
        double delay = 0.0;

        if (r == s) continue;
        memset(&row, 0, sizeof(row));
        row.t = t_scn;
        row.sender = (uint8_t)s;
        row.recipient = (uint8_t)r;
        row.seq = b.seq;
        if (black) {
            row.fate = FATE_BLACKOUT;
        } else if (!link_decide(&links[s][r], &P.link, &delay)) {
            row.fate = FATE_LOST;
        } else if (n_pend >= MAX_PENDING) {
            row.fate = FATE_QUEUE_FULL;
        } else {
            row.fate = FATE_DELIVERED;
            row.delay_ms = (float)(delay * 1e3);
            pend[n_pend].t_due = now + delay;
            pend[n_pend].recipient = r;
            pend[n_pend].b = b;
            n_pend++;
        }
        if (row.t > -P.warmup_s - 1.0) v2v_csv_row(f_v2v, &row);
    }
}

static void deliver(double now)
{
    int k = 0;

    while (k < n_pend) {
        if (pend[k].t_due <= now + 1e-9) {
            int r = pend[k].recipient;
            const beacon_t *b = &pend[k].b;

            if (T[r].alive && beacon_check(b, sizeof(*b), P.n) == BEACON_OK &&
                (int)b->sender == r - 1) {
                ff_sample_t s;

                beacon_to_sample(b, &s);
                ff_hist_push(&T[r].hist, &s);
            }
            pend[k] = pend[--n_pend];
        } else {
            k++;
        }
    }
}

static void dump_record(int i, double now)
{
    float rec[FF_MLP_NF + 6];
    double u;
    const ff_hist_t *h = &T[i].hist;
    int k;

    if (h->n <= 0 || now - h->s[0].t > P.ff.max_age_s) return;
    ff_mlp_features(h, now, rec);
    rec[FF_MLP_NF + 0] = (float)W.u[i - 1];          /* target: predecessor's command now */
    rec[FF_MLP_NF + 1] = (float)h->s[0].u;           /* newest received value */
    rec[FF_MLP_NF + 2] = (float)(now - h->s[0].t);   /* its age */
    for (k = 0; k < 3; k++) {
        static const int kinds[3] = { FF_ZOH, FF_CA, FF_KALMAN };

        rec[FF_MLP_NF + 3 + k] = ff_estimate(kinds[k], &P.ff, h, now, &u) ? (float)u : NAN;
    }
    fwrite(rec, sizeof(rec), 1, f_dump);
}

int main(int argc, char *argv[])
{
    static conf_t conf;
    const char *conf_path = NULL, *scn_path = NULL, *out = NULL, *dump = NULL;
    char err[160];
    int opt, quiet = 0, i;
    long k, ctrl_steps, sup_steps, sup_phase, tx_steps;
    double dt;

    while ((opt = getopt(argc, argv, "c:s:o:F:D:q")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 's': scn_path = optarg; break;
        case 'o': out = optarg; break;
        case 'D': dump = optarg; break;
        case 'q': quiet = 1; break;
        case 'F':
            if (n_faults >= MAX_FAULTS || parse_fault(optarg, &faults[n_faults]) != 0) {
                fprintf(stderr, "refsim: bad fault %s\n", optarg);
                return EXIT_FAILURE;
            }
            n_faults++;
            break;
        default:
            fprintf(stderr, "usage: refsim -c conf [-s scenario] -o outdir [-F fault]... [-D dump] [-q]\n");
            return EXIT_FAILURE;
        }
    }
    if (conf_path == NULL || out == NULL) {
        fprintf(stderr, "usage: refsim -c conf [-s scenario] -o outdir [-F fault]... [-D dump] [-q]\n");
        return EXIT_FAILURE;
    }
    if (conf_load_file(&conf, conf_path) != 0) {
        fprintf(stderr, "refsim: cannot read %s\n", conf_path);
        return EXIT_FAILURE;
    }
    if (params_load(&conf, &P, err, sizeof(err)) != 0) {
        fprintf(stderr, "refsim: %s: %s\n", conf_path, err);
        return EXIT_FAILURE;
    }
    if (scn_load_csv(&scn, scn_path ? scn_path : P.scenario) != 0) {
        fprintf(stderr, "refsim: cannot read scenario %s\n", scn_path ? scn_path : P.scenario);
        return EXIT_FAILURE;
    }
    mkdir(out, 0755);
    f_world = open_out(out, "world.csv");
    f_ev = open_out(out, "events.csv");
    f_v2v = open_out(out, "v2v.csv");
    world_csv_header(f_world);
    event_csv_header(f_ev);
    v2v_csv_header(f_v2v);
    for (i = 1; i < P.n; i++) {
        char name[32];

        snprintf(name, sizeof(name), "truck%d.csv", i);
        f_truck[i] = open_out(out, name);
        truck_csv_header(f_truck[i]);
    }
    if (dump != NULL && (f_dump = fopen(dump, "ab")) == NULL) {
        fprintf(stderr, "refsim: %s: %s\n", dump, strerror(errno));
        return EXIT_FAILURE;
    }

    dt = P.dt_s;
    ctrl_steps = lround(P.ctrl_period_s / dt);
    sup_steps = lround(P.sup_period_s / dt);
    sup_phase = lround(P.sup_phase_s / dt);
    tx_steps = lround(P.beacon_period_s / dt);
    world_init(&W, &P, &scn, 0.0);
    for (i = 0; i < P.n; i++) {
        int r;

        restart_truck(i);
        T[i].boot = 1;
        for (r = 0; r < P.n; r++) link_init(&links[i][r], P.seed, (unsigned)(i * PL_MAX_TRUCKS + r));
    }

    for (k = 0;; k++) {
        double now = (double)k * dt, t_scn;
        event_row_t ev[EV_MAX];
        world_row_t rows[PL_MAX_TRUCKS];
        int nev, log_due, e;

        /* 1. the road */
        nev = world_step(&W, now, act, ev, EV_MAX, &log_due);
        for (e = 0; e < nev && e < EV_MAX; e++) log_event(&ev[e]);
        t_scn = world_t_scn(&W, now);
        if (log_due) {
            int n = world_rows(&W, now, rows);

            for (i = 0; i < n; i++) world_csv_row(f_world, &rows[i]);
        }
        if (W.done_logged || (W.run == RUN_DONE && t_scn > P.duration_s + P.tail_s + 1.0)) break;
        if (now > P.start_wait_s + P.warmup_s + P.duration_s + P.tail_s + 60.0) break;

        /* 2. faults that kill or revive a process */
        for (i = 1; i < P.n; i++) {
            int dead = fault_on(F_KILL, i, t_scn);

            if (dead && T[i].alive) {
                T[i].alive = 0;
                act[i].gone = 1;
                act[i].connected = 0;
                truck_event(t_scn, i, "kill", 0.0);
            } else if (!dead && !T[i].alive) {
                restart_truck(i);
                truck_event(t_scn, i, "restart", T[i].boot);
            }
        }

        /* 3. beacons that arrive now */
        deliver(now);

        /* 4. followers: controller, then supervisor */
        for (i = 1; i < P.n; i++) {
            sim_truck_t *tr = &T[i];

            if (!tr->alive) continue;
            if (k % ctrl_steps == 0 || (k - sup_phase) % sup_steps == 0) {
                if (fault_on(F_RADARFAIL, i, t_scn)) {
                    tr->sensor_fail++;
                } else {
                    tr->sv = W.view[i];
                    tr->have_sample = 1;
                }
            }
            if (k % ctrl_steps == 0 && tr->have_sample && !fault_on(F_CTRLSTALL, i, t_scn)) {
                int ctrl_mode = tr->have_sout ? tr->sout.ctrl_mode : MODE_ACC;
                int pred_ok = 0;
                double pred_u = 0.0;

                if (P.ff_kind == FF_MLP && ctrl_mode == MODE_CACC) {
                    if (fault_on(F_PREDSTALL, i, t_scn)) tr->pred_timeouts++;
                    else pred_ok = ff_estimate(FF_MLP, &P.ff, &tr->hist, now, &pred_u);
                }
                tr->prop = truck_ctrl_tick(&tr->tc, now, &tr->sv, ctrl_mode, &tr->hist, pred_ok,
                                           pred_u, tr->have_sout, tr->sout.u);
                if (f_dump != NULL && W.run == RUN_ACTIVE) dump_record(i, now);
            }
            if ((k - sup_phase) % sup_steps == 0 && k >= sup_phase) {
                double b_age = tr->hist.n > 0 ? now - tr->hist.s[0].t : -1.0;
                truck_row_t r;

                truck_sup_tick(&tr->tc, now, tr->have_sample, &tr->sv, b_age, &tr->prop, &tr->sout);
                tr->have_sout = 1;
                act[i].u = tr->sout.u;
                act[i].t_u = now;
                act[i].connected = 1;
                act[i].gone = 0;
                if (tr->sout.mode != tr->last_mode) {
                    char what[EVENT_NAME_MAX];

                    snprintf(what, sizeof(what), "mode_%s", mode_name(tr->sout.mode));
                    truck_event(t_scn, i, what, b_age);
                    tr->last_mode = tr->sout.mode;
                }
                if (t_scn >= -P.warmup_s) {
                    memset(&r, 0, sizeof(r));
                    r.t = t_scn;
                    r.truck = (uint8_t)i;
                    r.mode = (uint8_t)tr->sout.mode;
                    r.ctrl_mode = (uint8_t)tr->sout.ctrl_mode;
                    r.ff_src = (uint8_t)tr->prop.ff_src;
                    r.cause = tr->sout.cause;
                    r.u_ctrl = (float)tr->prop.u;
                    r.u_final = (float)tr->sout.u;
                    r.gap = (float)tr->sv.gap;
                    r.rr = (float)tr->sv.rr;
                    r.v = (float)tr->sv.v;
                    r.a = (float)tr->sv.a;
                    r.d_safe = (float)tr->sout.d_safe;
                    r.margin = (float)tr->sout.margin;
                    r.beacon_age = (float)b_age;
                    r.ctrl_age = tr->prop.ok ? (float)(now - tr->prop.t) : -1.0f;
                    r.ff_u = (float)tr->prop.ff_u;
                    r.pred_timeouts = tr->pred_timeouts;
                    r.sensor_fail = tr->sensor_fail;
                    truck_csv_row(f_truck[i], &r);
                }
            }
        }

        /* 5. beacons sent now (every truck, its own phase) */
        for (i = 0; i < P.n; i++) {
            long phase = (i * 11) % tx_steps;

            if (i > 0 && !T[i].alive) continue;
            if (k >= phase && (k - phase) % tx_steps == 0) send_beacon(i, now, t_scn);
        }
    }

    if (!quiet) {
        int c = 0;

        for (i = 1; i < P.n; i++) c += W.collided[i];
        printf("refsim: %s: %d collisions, run state %d, %.1f s simulated\n", out, c, W.run,
               world_t_scn(&W, (double)k * dt));
    }
    fclose(f_world);
    fclose(f_ev);
    fclose(f_v2v);
    for (i = 1; i < P.n; i++) fclose(f_truck[i]);
    if (f_dump) fclose(f_dump);
    return EXIT_SUCCESS;
}
