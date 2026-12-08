/*
 * world.c - the simulated road on QNX 8.0: the dynamics of every truck, their sensors
 * and their actuators, served as device files by a resource manager.
 *
 *   physics  SCHED_FIFO prio.world, a 1 kHz pulse timer. Each step calls world_step()
 *            of core/world_core.c (the same code as the host reference simulation)
 *            with the commands the actuators hold, and publishes every sensor sample.
 *   resmgr   the dispatch loop (main thread): /dev/platoon/world, /dev/platoon/<i>/sensor
 *            and /dev/platoon/<i>/accel (qnx/common/pdev.h). While it serves a truck it
 *            runs at that truck's priority (priority inheritance of QNX messages).
 *   log      SCHED_FIFO prio.log: writes world.csv and events.csv from lock-free rings,
 *            and the file "done" in the run directory once the run is over.
 *   signals  SIGTERM/SIGINT: finish the logs and exit.
 *
 * The physics thread and the dispatch loop share nothing but seqlocks: the physics
 * thread never waits for a client.
 *
 * Dead-man braking of an actuator (world.deadman_decel):
 *   - its writer's connection closed (the truck exited or was killed): io_close_ocb()
 *     marks it gone at once;
 *   - its writer is there but silent for world.watchdog_s (hung, starved): the watchdog
 *     inside world_step().
 *
 * Usage: world [-c platoon.conf] [-U uid:gid] [-T truck0_uid]
 *   -U  drop root after the paths are attached
 *   -T  owner of /dev/platoon/<i>/accel is truck0_uid + i (default: PL_UID_TRUCK0)
 */
struct w_ocb;
#define IOFUNC_OCB_T struct w_ocb
/* <sys/iofunc.h> must come before <sys/dispatch.h> and <sys/resmgr.h> (see SpotOn's
 * boom.c): it turns IOFUNC_OCB_T into the OCB type of the I/O handlers. */
#include <sys/iofunc.h>

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/resmgr.h>
#include <sys/stat.h>

#include "../../core/conf.h"
#include "../../core/logrow.h"
#include "../../core/params.h"
#include "../../core/ptypes.h"
#include "../../core/scenario.h"
#include "../../core/world_core.h"
#include "../common/lockfree.h"
#include "../common/pdev.h"
#include "../common/qutil.h"

#define PROG          "world"
#define CONF_DEFAULT  "/data/platoon/platoon.conf"
#define EV_MAX        32
#define ROW_RING      16384   /* world rows: 400 per second with 4 trucks */
#define EV_RING       1024
#define MAX_CATCHUP   50      /* steps per wake-up when the physics thread is behind */
#define LATE_EVENT_MS 2.0     /* a wake-up this late is also logged as an event */

typedef struct w_ocb {
    iofunc_ocb_t hdr;
} w_ocb_t;

enum { KIND_WORLD, KIND_SENSOR, KIND_ACCEL };

/* ---- configuration ------------------------------------------------------------ */

static conf_t      conf;
static pl_params_t P;
static scn_t       scn;
static int         prio_world, prio_log;

/* ---- shared between the physics thread and the dispatch loop ------------------ */

typedef struct {
    int      run;
    double   t_scn;
    uint32_t collisions;
    uint32_t steps, late_wakeups, max_catchup;
    double   max_late_ms;
    int      src[PL_MAX_TRUCKS];
    float    s[PL_MAX_TRUCKS], v[PL_MAX_TRUCKS], a[PL_MAX_TRUCKS], u[PL_MAX_TRUCKS],
             gap[PL_MAX_TRUCKS];
} status_t;

static seqlock_t     view_lock[PL_MAX_TRUCKS], act_lock[PL_MAX_TRUCKS], status_lock;
static sensor_view_t view_shared[PL_MAX_TRUCKS];
static actuator_in_t act_shared[PL_MAX_TRUCKS];
static status_t      status_shared;

/* rings to the log thread: rows and events of the physics thread, events of the
 * dispatch loop (one producer each) */
static world_row_t row_buf[ROW_RING];
static event_row_t ev_buf[EV_RING], rm_ev_buf[EV_RING];
static spsc_t      row_ring, ev_ring, rm_ev_ring;
static atomic_uint log_dropped;
static atomic_int  stop_req, run_over;

/* ---- dispatch-loop state ------------------------------------------------------- */

static iofunc_attr_t  attr_world, attr_sensor[PL_MAX_TRUCKS], attr_accel[PL_MAX_TRUCKS];
static w_ocb_t       *writer[PL_MAX_TRUCKS];     /* the accel writer of each truck */
static pid_t          writer_pid[PL_MAX_TRUCKS];
static actuator_in_t  act_rm[PL_MAX_TRUCKS];     /* the dispatch loop's own copy */
static sensor_view_t  view_last[PL_MAX_TRUCKS];  /* last consistent sample read */
static uint32_t       accel_writes[PL_MAX_TRUCKS], accel_rejects[PL_MAX_TRUCKS];

static int attr_kind(const iofunc_attr_t *a, int *truck)
{
    if (a == &attr_world) return KIND_WORLD;
    if (a >= attr_sensor && a < attr_sensor + PL_MAX_TRUCKS) {
        *truck = (int)(a - attr_sensor);
        return KIND_SENSOR;
    }
    *truck = (int)(a - attr_accel);
    return KIND_ACCEL;
}

/* Scenario time for events of the dispatch loop: from the status, which the physics
 * thread renews every millisecond. */
static double rm_t_scn(void)
{
    status_t st, tmp;

    memset(&st, 0, sizeof(st));
    st.t_scn = -1000.0;
    seqlock_read(&status_lock, &status_shared, &st, &tmp, sizeof(st), 8);
    return st.t_scn;
}

static void rm_event(const char *what, int truck, double value)
{
    event_row_t e;

    event_set(&e, rm_t_scn(), truck, what, value);
    if (!spsc_push(&rm_ev_ring, &e)) atomic_fetch_add(&log_dropped, 1);
}

/* ---- physics thread -------------------------------------------------------------- */

static world_t W;

static void *physics_thread(void *arg)
{
    const int64_t dt_ns = (int64_t)llround(P.dt_s * 1e9);
    int64_t t_base, now;
    uint64_t k = 0;
    ptimer_t pt;
    actuator_in_t act[PL_MAX_TRUCKS], tmp_act;
    status_t st;
    int i;

    (void)arg;
    memset(act, 0, sizeof(act));
    memset(&st, 0, sizeof(st));
    /* start on a whole millisecond, a little ahead */
    t_base = (mono_ns() / 1000000LL + 5) * 1000000LL;
    world_init(&W, &P, &scn, (double)t_base * 1e-9);
    if (ptimer_start(&pt, prio_world, t_base, dt_ns) != 0) {
        logmsg(PROG, "physics timer: %s", strerror(errno));
        exit(EXIT_FAILURE);
    }
    for (;;) {
        uint32_t steps = 0;

        if ((now = ptimer_wait(&pt)) < 0) continue;
        while ((int64_t)(t_base + (int64_t)k * dt_ns) <= now && steps < MAX_CATCHUP) {
            double t = (double)(t_base + (int64_t)k * dt_ns) * 1e-9;
            event_row_t ev[EV_MAX];
            int nev, log_due, e;

            for (i = 1; i < P.n; i++)
                seqlock_read(&act_lock[i], &act_shared[i], &act[i], &tmp_act, sizeof(tmp_act), 4);
            nev = world_step(&W, t, act, ev, EV_MAX, &log_due);
            for (e = 0; e < nev && e < EV_MAX; e++)
                if (!spsc_push(&ev_ring, &ev[e])) atomic_fetch_add(&log_dropped, 1);
            if (log_due) {
                world_row_t rows[PL_MAX_TRUCKS];
                int n = world_rows(&W, t, rows);

                for (i = 0; i < n; i++)
                    if (!spsc_push(&row_ring, &rows[i])) atomic_fetch_add(&log_dropped, 1);
            }
            for (i = 0; i < P.n; i++)
                seqlock_write(&view_lock[i], &view_shared[i], &W.view[i], sizeof(W.view[i]));
            if (W.done_logged) atomic_store(&run_over, 1);
            k++;
            steps++;
        }
        /* status, once per wake-up */
        if (steps > 1) {
            double late_ms = (double)(now - (t_base + (int64_t)(k - steps) * dt_ns)) * 1e-6;

            st.late_wakeups++;
            if (steps > st.max_catchup) st.max_catchup = steps;
            if (late_ms > st.max_late_ms) st.max_late_ms = late_ms;
            if (late_ms >= LATE_EVENT_MS) { /* when, to compare with the trucks' logs */
                event_row_t e;

                event_set(&e, world_t_scn(&W, (double)now * 1e-9), 0, "world_late", late_ms);
                if (!spsc_push(&ev_ring, &e)) atomic_fetch_add(&log_dropped, 1);
            }
        }
        st.run = W.run;
        st.t_scn = world_t_scn(&W, (double)(t_base + (int64_t)k * dt_ns) * 1e-9);
        st.collisions = W.collisions;
        st.steps = (uint32_t)k;
        for (i = 0; i < P.n; i++) {
            st.src[i] = W.src[i];
            st.s[i] = (float)W.x[i].s;
            st.v[i] = (float)W.x[i].v;
            st.a[i] = (float)W.x[i].a;
            st.u[i] = (float)W.u[i];
            st.gap[i] = i > 0 ? (float)veh_gap(&W.x[i - 1], &P.veh[i - 1], &W.x[i]) : 0.0f;
        }
        seqlock_write(&status_lock, &status_shared, &st, sizeof(st));
    }
    return NULL;
}

/* ---- log thread ------------------------------------------------------------------- */

static FILE *f_world, *f_ev;

/* Write what the rings hold; once the files are closed (run over), drop it. */
static void drain_logs(void)
{
    world_row_t r;
    event_row_t e;

    while (spsc_pop(&row_ring, &r))
        if (f_world != NULL) world_csv_row(f_world, &r);
    while (spsc_pop(&ev_ring, &e))
        if (f_ev != NULL) event_csv_row(f_ev, &e);
    while (spsc_pop(&rm_ev_ring, &e))
        if (f_ev != NULL) event_csv_row(f_ev, &e);
    if (f_world != NULL) fflush(f_world);
    if (f_ev != NULL) fflush(f_ev);
}

static void write_done(void)
{
    char path[CONF_MAX_VALUE + 16];
    status_t st, tmp;
    FILE *f;

    memset(&st, 0, sizeof(st));
    seqlock_read(&status_lock, &status_shared, &st, &tmp, sizeof(st), 16);
    snprintf(path, sizeof(path), "%s/done", P.dir);
    if ((f = fopen(path, "w")) == NULL) return;
    fprintf(f, "collisions %u\nsteps %u\nlate_wakeups %u\nmax_catchup %u\nmax_late_ms %.3f\n"
               "log_dropped %u\n",
            st.collisions, st.steps, st.late_wakeups, st.max_catchup, st.max_late_ms,
            atomic_load(&log_dropped));
    fclose(f);
}

static void *log_thread(void *arg)
{
    int done = 0;

    (void)arg;
    for (;;) {
        sleep_until_ns(mono_ns() + 50000000LL);
        drain_logs();
        if (!done && atomic_load(&run_over)) {
            /* the run's rows are all in the rings now: write them and close the files.
             * Events after this (late wake-ups, trucks leaving) are dropped. */
            sleep_until_ns(mono_ns() + 100000000LL);
            drain_logs();
            fclose(f_world);
            fclose(f_ev);
            f_world = f_ev = NULL;
            write_done();
            logmsg(PROG, "run over, logs written to %s", P.dir);
            done = 1;
        }
        if (atomic_load(&stop_req)) {
            if (!done) {
                drain_logs();
                fclose(f_world);
                fclose(f_ev);
            }
            exit(EXIT_SUCCESS);
        }
    }
    return NULL;
}

static void *signal_thread(void *arg)
{
    sigset_t *set = arg;
    int sig;

    while (sigwait(set, &sig) != 0) continue;
    logmsg(PROG, "signal %d: stopping", sig);
    atomic_store(&stop_req, 1);
    return NULL;
}

/* ---- I/O handlers ----------------------------------------------------------------- */

static int reply_text(resmgr_context_t *ctp, size_t want, w_ocb_t *ocb, const char *text)
{
    size_t len = strlen(text);
    size_t off = (size_t)ocb->hdr.offset;
    size_t n = off >= len ? 0 : len - off;

    if (n > want) n = want;
    ocb->hdr.offset += (off_t)n;
    _IO_SET_READ_NBYTES(ctp, n);
    if (n == 0) return _RESMGR_NPARTS(0);
    return _RESMGR_PTR(ctp, (void *)(text + off), n);
}

static const char *src_name(int src)
{
    static const char *names[] = { "none", "truck", "GONE", "WATCHDOG", "scenario" };

    return src >= 0 && src <= SRC_SCENARIO ? names[src] : "?";
}

static void format_status(char *buf, size_t size)
{
    static const char *runs[] = { "WAIT", "ACTIVE", "DONE" };
    status_t st, tmp;
    size_t n;
    int i;

    memset(&st, 0, sizeof(st));
    seqlock_read(&status_lock, &status_shared, &st, &tmp, sizeof(st), 16);
    n = (size_t)snprintf(buf, size,
                         "run %s t %.2f s collisions %u | physics steps %u late_wakeups %u "
                         "max_catchup %u max_late %.2f ms | log_dropped %u\n",
                         runs[st.run >= 0 && st.run <= RUN_DONE ? st.run : 0], st.t_scn,
                         st.collisions, st.steps, st.late_wakeups, st.max_catchup, st.max_late_ms,
                         atomic_load(&log_dropped));
    for (i = 0; i < P.n && n < size; i++) {
        n += (size_t)snprintf(buf + n, size - n,
                              "truck %d  src %-8s v %6.2f m/s  a %6.2f  u %6.2f  gap %7.2f m"
                              "  writes %u rejected %u pid %d\n",
                              i, src_name(st.src[i]), st.v[i], st.a[i], st.u[i], st.gap[i],
                              accel_writes[i], accel_rejects[i], (int)writer_pid[i]);
    }
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    static char text[1024];
    sensor_view_t tmp;
    int status, truck = 0, nonblock = 0;
    size_t want;

    if ((status = iofunc_read_verify(ctp, msg, &ocb->hdr, &nonblock)) != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    want = (size_t)_IO_READ_GET_NBYTES(msg);

    switch (attr_kind(ocb->hdr.attr, &truck)) {
    case KIND_WORLD:
        format_status(text, sizeof(text));
        return reply_text(ctp, want, ocb, text);
    case KIND_SENSOR:
        /* every read returns the latest sample; the offset is not used */
        if (want < sizeof(sensor_view_t)) return EINVAL;
        seqlock_read(&view_lock[truck], &view_shared[truck], &view_last[truck], &tmp, sizeof(tmp),
                     16);
        _IO_SET_READ_NBYTES(ctp, sizeof(sensor_view_t));
        return _RESMGR_PTR(ctp, &view_last[truck], sizeof(sensor_view_t));
    default:
        return EBADF;
    }
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    accel_cmd_t cmd;
    int status, truck = 0;
    size_t nbytes;

    if ((status = iofunc_write_verify(ctp, msg, &ocb->hdr, NULL)) != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (attr_kind(ocb->hdr.attr, &truck) != KIND_ACCEL) return EBADF;
    nbytes = (size_t)_IO_WRITE_GET_NBYTES(msg);
    if (nbytes != sizeof(cmd)) return EINVAL;
    if (writer[truck] != NULL && writer[truck] != ocb) {
        accel_rejects[truck]++;
        return EBUSY; /* another process drives this actuator */
    }
    if (resmgr_msgread(ctp, &cmd, sizeof(cmd), sizeof(msg->i)) != (ssize_t)sizeof(cmd)) return EIO;
    if (!isfinite(cmd.u)) {
        accel_rejects[truck]++;
        return EINVAL;
    }
    if (writer[truck] == NULL) {
        writer[truck] = ocb;
        writer_pid[truck] = ctp->info.pid;
        rm_event("accel_writer", truck, (double)ctp->info.pid);
    }
    act_rm[truck].u = cmd.u;
    act_rm[truck].t_u = mono_s();
    act_rm[truck].connected = 1;
    act_rm[truck].gone = 0;
    seqlock_write(&act_lock[truck], &act_shared[truck], &act_rm[truck], sizeof(act_rm[truck]));
    accel_writes[truck]++;
    _IO_SET_WRITE_NBYTES(ctp, nbytes);
    return _RESMGR_NPARTS(0);
}

static int io_close_ocb(resmgr_context_t *ctp, void *reserved, RESMGR_OCB_T *ocb)
{
    int truck = 0;

    if (attr_kind(ocb->hdr.attr, &truck) == KIND_ACCEL && writer[truck] == ocb) {
        /* The process that drove this actuator is gone (exit, kill) or gave it up:
         * nobody commands it any more. Brake now, without waiting for the watchdog. */
        writer[truck] = NULL;
        writer_pid[truck] = 0;
        act_rm[truck].connected = 0;
        act_rm[truck].gone = 1;
        seqlock_write(&act_lock[truck], &act_shared[truck], &act_rm[truck], sizeof(act_rm[truck]));
        rm_event("accel_closed", truck, 0.0);
    }
    return iofunc_close_ocb_default(ctp, reserved, &ocb->hdr);
}

/* ---- start-up ---------------------------------------------------------------------- */

static int attach_path(dispatch_t *dpp, resmgr_attr_t *rattr, const char *path,
                       resmgr_connect_funcs_t *cf, resmgr_io_funcs_t *iof, iofunc_attr_t *attr,
                       mode_t mode, uid_t uid, gid_t gid)
{
    iofunc_attr_init(attr, S_IFNAM | mode, NULL, NULL);
    attr->uid = uid;
    attr->gid = gid;
    return resmgr_attach(dpp, rattr, path, _FTYPE_ANY, 0, cf, iof, attr);
}

static FILE *open_log(const char *name, void (*header)(FILE *))
{
    char path[CONF_MAX_VALUE + 32];
    FILE *f;

    /* Append: a world restarted by slm in the middle of a run must not wipe the logs
     * of the run (the run is then invalid, and its logs show why). */
    snprintf(path, sizeof(path), "%s/%s", P.dir, name);
    if ((f = fopen(path, "a")) == NULL) {
        logmsg(PROG, "%s: %s", path, strerror(errno));
        exit(EXIT_FAILURE);
    }
    {
        struct stat st;

        if (fstat(fileno(f), &st) == 0 && st.st_size == 0) header(f);
    }
    return f;
}

/* mkdir -p for the run directory; group-writable for the other processes' logs */
static void make_run_dir(const char *dir)
{
    char path[CONF_MAX_VALUE];
    char *p;

    snprintf(path, sizeof(path), "%s", dir);
    for (p = path + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        mkdir(path, 0755);
        *p = '/';
    }
    mkdir(path, 02775);
    if (geteuid() == 0) {
        if (chown(path, PL_UID_WORLD, PL_GID) != 0 || chmod(path, 02775) != 0)
            logmsg(PROG, "%s: %s", path, strerror(errno));
    }
}

int main(int argc, char *argv[])
{
    static resmgr_connect_funcs_t connect_funcs;
    static resmgr_io_funcs_t io_funcs;
    static sigset_t sigs;
    const char *conf_path = CONF_DEFAULT;
    resmgr_attr_t rattr;
    dispatch_t *dpp;
    dispatch_context_t *ctp;
    uid_t uid = getuid(), truck0_uid = PL_UID_TRUCK0;
    gid_t gid = getgid();
    int drop = 0, opt, i;
    char err[160], path[64];
    pthread_t th;
    const int no_abilities[] = { -1 };

    while ((opt = getopt(argc, argv, "c:U:T:")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'U':
            if (parse_ids(optarg, &uid, &gid) != 0) {
                logmsg(PROG, "-U needs uid:gid");
                return EXIT_FAILURE;
            }
            drop = 1;
            break;
        case 'T': truck0_uid = (uid_t)strtol(optarg, NULL, 10); break;
        default:
            fprintf(stderr, "usage: world [-c platoon.conf] [-U uid:gid] [-T truck0_uid]\n");
            return EXIT_FAILURE;
        }
    }
    if (conf_load_file(&conf, conf_path) != 0) {
        logmsg(PROG, "cannot read %s", conf_path);
        return EXIT_FAILURE;
    }
    if (params_load(&conf, &P, err, sizeof(err)) != 0) {
        logmsg(PROG, "%s: %s", conf_path, err);
        return EXIT_FAILURE;
    }
    prio_world = (int)conf_long(&conf, "prio.world", 62);
    prio_log = (int)conf_long(&conf, "prio.log", 8);
    if (scn_load_csv(&scn, P.scenario) != 0) {
        logmsg(PROG, "cannot read scenario %s", P.scenario);
        return EXIT_FAILURE;
    }

    /* signals go to the signal thread only */
    sigemptyset(&sigs);
    sigaddset(&sigs, SIGTERM);
    sigaddset(&sigs, SIGINT);
    pthread_sigmask(SIG_BLOCK, &sigs, NULL);

    make_run_dir(P.dir);
    f_world = open_log("world.csv", world_csv_header);
    f_ev = open_log("events.csv", event_csv_header);
    spsc_init(&row_ring, row_buf, ROW_RING, sizeof(world_row_t));
    spsc_init(&ev_ring, ev_buf, EV_RING, sizeof(event_row_t));
    spsc_init(&rm_ev_ring, rm_ev_buf, EV_RING, sizeof(event_row_t));
    for (i = 0; i < PL_MAX_TRUCKS; i++) {
        seqlock_init(&view_lock[i]);
        seqlock_init(&act_lock[i]);
    }
    seqlock_init(&status_lock);

    if ((dpp = dispatch_create()) == NULL) {
        logmsg(PROG, "dispatch_create: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = io_read;
    io_funcs.write = io_write;
    io_funcs.close_ocb = io_close_ocb;

    if (attach_path(dpp, &rattr, PDEV_WORLD, &connect_funcs, &io_funcs, &attr_world, 0444,
                    PL_UID_WORLD, PL_GID) == -1) {
        logmsg(PROG, "resmgr_attach %s: %s", PDEV_WORLD, strerror(errno));
        return EXIT_FAILURE;
    }
    for (i = 0; i < P.n; i++) {
        snprintf(path, sizeof(path), "%s/%d/sensor", PDEV_DIR, i);
        if (attach_path(dpp, &rattr, path, &connect_funcs, &io_funcs, &attr_sensor[i], 0444,
                        PL_UID_WORLD, PL_GID) == -1) {
            logmsg(PROG, "resmgr_attach %s: %s", path, strerror(errno));
            return EXIT_FAILURE;
        }
        if (i == 0) continue; /* the lead follows the scenario: no actuator device */
        snprintf(path, sizeof(path), "%s/%d/accel", PDEV_DIR, i);
        if (attach_path(dpp, &rattr, path, &connect_funcs, &io_funcs, &attr_accel[i], 0200,
                        truck0_uid + (uid_t)i, PL_GID) == -1) {
            logmsg(PROG, "resmgr_attach %s: %s", path, strerror(errno));
            return EXIT_FAILURE;
        }
    }

    /* everything that needs root is done */
    if (drop && drop_privileges(uid, gid, no_abilities) != 0) {
        logmsg(PROG, "cannot drop privileges: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    if (pthread_create(&th, NULL, signal_thread, &sigs) != 0 ||
        start_fifo(&th, prio_log, log_thread, NULL) != 0 ||
        start_fifo(&th, prio_world, physics_thread, NULL) != 0) {
        logmsg(PROG, "cannot start threads: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    logmsg(PROG, "ready: %d trucks, physics %.0f Hz at priority %d, run %u in %s, uid %d",
           P.n, 1.0 / P.dt_s, prio_world, P.run_id, P.dir, (int)getuid());

    ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        logmsg(PROG, "dispatch_context_alloc: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) {
            if (errno == EINTR) continue;
            logmsg(PROG, "dispatch_block: %s", strerror(errno));
            return EXIT_FAILURE;
        }
        dispatch_handler(ctp);
    }
}
