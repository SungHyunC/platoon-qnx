/*
 * truck.c - one truck of the platoon on QNX 8.0.
 *
 * A follower (id >= 1) runs six threads around the pure C core (core/truck_core.c,
 * the same code the host reference simulation runs):
 *
 *   sup   SCHED_FIFO prio.sup, every sup.period_s, sup.phase_s after the controller.
 *         Reads its own sensor device, takes the controller's latest proposal, runs
 *         the supervisor and writes the result to /dev/platoon/<id>/accel. It is the
 *         only writer of the actuator, and it never waits for the controller, the
 *         predictor or the radio.
 *   ctrl  SCHED_FIFO prio.ctrl, every ctrl.period_s. Reads the sensor device, asks the
 *         learned predictor when ff.kind = mlp (through the pred thread, waiting for
 *         the answer at most ff.pred_timeout_s on a condition variable; no answer in
 *         time: the fallback estimator), runs the CACC or ACC law and publishes a
 *         proposal.
 *   pred  SCHED_FIFO prio.ctrl. Sends the controller's request to the predictor
 *         (MsgSend) and hands the answer back; it may wait, the controller does not.
 *   rx    SCHED_FIFO prio.net. Beacons (UDP) from the link emulator; keeps the
 *         predecessor's history.
 *   tx    SCHED_FIFO prio.net. One beacon every v2v.period_s to the link emulator.
 *   log   SCHED_FIFO prio.log. Writes truck<id>.csv and events_truck<id>.csv in the
 *         run directory, and (re)connects to the predictor.
 *
 * The lead (id 0) only sends beacons: its motion comes from the scenario in `world`.
 *
 * Threads share data through seqlocks with one writer each, and pass log records
 * through single-producer rings: no thread ever blocks on a lock held by another.
 *
 * Usage: truck -i id [-c platoon.conf] [-U uid:gid]
 */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/socket.h>
#include <sys/stat.h>

#include "../../core/beacon.h"
#include "../../core/conf.h"
#include "../../core/ff.h"
#include "../../core/logrow.h"
#include "../../core/params.h"
#include "../../core/ptypes.h"
#include "../../core/truck_core.h"
#include "../common/lockfree.h"
#include "../common/pdev.h"
#include "../common/qutil.h"

#define PROG          "truck"
#define CONF_DEFAULT  "/data/platoon/platoon.conf"
#define ROW_RING      4096
#define EV_RING       256
#define DEV_TIMEOUT_NS 5000000ULL   /* a device call that takes longer than this fails */

/* ---- configuration ------------------------------------------------------------ */

static conf_t       conf;
static pl_params_t  P;
static int          id = -1;
static int          prio_sup, prio_ctrl, prio_net, prio_log;
static uint32_t     boot;          /* changes with every start of this process */
static truck_core_t tc;            /* ctrl uses tc.cs/cp, sup uses tc.ss/sp */

/* ---- shared between threads (one writer each) ----------------------------------- */

typedef struct {
    int       have;
    sup_out_t out;
} sup_shared_t;

static seqlock_t    hist_lock, prop_lock, sup_lock;
static ff_hist_t    hist_shared;        /* writer: rx */
static proposal_t   prop_shared;        /* writer: ctrl */
static sup_shared_t sup_shared;         /* writer: sup */

static atomic_uint pred_timeouts, pred_errors, sensor_fail, accel_fail, rx_bad, rx_other,
                   tx_fail, ctrl_late, sup_late, log_dropped;
static atomic_int  pred_coid = -1, stop_req;

static truck_row_t row_buf[ROW_RING];
static event_row_t ev_buf[EV_RING];
static spsc_t      row_ring, ev_ring;   /* producer: sup */

static int fd_sensor = -1, fd_accel = -1, sock_rx = -1, sock_tx = -1;
static struct sockaddr_in link_addr;

/* ---- helpers ------------------------------------------------------------------- */

/* Read the latest sample of this truck's sensors. Returns 0, or -1 if the device did
 * not answer in time or failed. */
static int read_sensor(sensor_view_t *sv)
{
    uint64_t timeout = DEV_TIMEOUT_NS;
    sensor_view_t tmp;

    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &timeout, NULL);
    if (read(fd_sensor, &tmp, sizeof(tmp)) != (ssize_t)sizeof(tmp)) {
        atomic_fetch_add(&sensor_fail, 1);
        return -1;
    }
    *sv = tmp;
    return 0;
}

static void get_hist(ff_hist_t *h)
{
    ff_hist_t tmp;

    seqlock_read(&hist_lock, &hist_shared, h, &tmp, sizeof(tmp), 8);
}

static void get_sup(sup_shared_t *s)
{
    sup_shared_t tmp;

    seqlock_read(&sup_lock, &sup_shared, s, &tmp, sizeof(tmp), 8);
}

static double t_scn_of(const sensor_view_t *sv, double now)
{
    return sv->t_scn < -999.0 ? sv->t_scn : sv->t_scn + (now - sv->t);
}

static void sup_event(double t_scn, const char *what, double value)
{
    event_row_t e;

    event_set(&e, t_scn, id, what, value);
    if (!spsc_push(&ev_ring, &e)) atomic_fetch_add(&log_dropped, 1);
}

/* ---- learned predictor ----------------------------------------------------------- */

/* The controller does not send to the predictor itself: the pred thread does, and the
 * controller waits for the answer on a condition variable, at most ff.pred_timeout_s.
 * (The first version called MsgSend from the controller, bounded by TimerTimeout. In
 * experiment P4, while a CPU load above the predictor ran, one controller's call did
 * not return for the whole 20 s of the load; see docs/RESULTS.md. The timeout of a
 * condition variable does not depend on the predictor getting the CPU.) */
static pthread_mutex_t pred_mx;
static pthread_cond_t  pred_cv;          /* CLOCK_MONOTONIC */
static pred_req_t      pred_req_slot;    /* the newest request, written by ctrl */
static uint32_t        pred_req_seq, pred_rep_seq;
static int             pred_busy;        /* pred is working on request pred_req_seq */
static int             pred_rep_ok;
static double          pred_rep_u;

static int pred_call(const ff_hist_t *h, double now, double *u)
{
    static uint32_t seq;   /* ctrl thread only */
    struct timespec deadline;
    int rc = 0, answered, got = 0;

    if (atomic_load(&pred_coid) < 0) {
        atomic_fetch_add(&pred_errors, 1);
        return 0;
    }
    pthread_mutex_lock(&pred_mx);
    if (pred_busy) {
        /* still no answer to an earlier request: do not wait at all */
        pthread_mutex_unlock(&pred_mx);
        atomic_fetch_add(&pred_timeouts, 1);
        return 0;
    }
    pred_req_slot.type = PRED_REQ;
    pred_req_slot.truck = (uint16_t)id;
    pred_req_slot.seq = ++seq;
    pred_req_slot.now = now;
    pred_req_slot.hist = *h;
    pred_req_seq = seq;
    pred_busy = 1;
    pthread_cond_broadcast(&pred_cv);
    ns_to_timespec(mono_ns() + (int64_t)llround(P.pred_timeout_s * 1e9), &deadline);
    while (pred_rep_seq != seq && rc == 0) /* until the answer, ETIMEDOUT or an error */
        rc = pthread_cond_timedwait(&pred_cv, &pred_mx, &deadline);
    answered = pred_rep_seq == seq;
    if (answered && pred_rep_ok) {
        *u = pred_rep_u;
        got = 1;
    }
    pthread_mutex_unlock(&pred_mx);
    if (!answered) atomic_fetch_add(&pred_timeouts, 1);
    return got;
}

/* Sends each request of the controller to the predictor and hands the answer back. It
 * may wait as long as the predictor takes; the controller does not wait for it. */
static void *pred_thread(void *arg)
{
    pred_req_t req;
    pred_rep_t rep;
    uint32_t done = 0;

    (void)arg;
    for (;;) {
        int coid, ok = 0;

        pthread_mutex_lock(&pred_mx);
        while (!pred_busy || pred_req_seq == done) pthread_cond_wait(&pred_cv, &pred_mx);
        req = pred_req_slot;
        pthread_mutex_unlock(&pred_mx);

        memset(&rep, 0, sizeof(rep));
        coid = atomic_load(&pred_coid);
        if (coid >= 0) {
            if (MsgSend(coid, &req, sizeof(req), &rep, sizeof(rep)) == -1) {
                /* the predictor is gone: the log thread connects again */
                atomic_fetch_add(&pred_errors, 1);
                atomic_store(&pred_coid, -1);
                name_close(coid);
            } else {
                ok = rep.ok;
            }
        }
        pthread_mutex_lock(&pred_mx);
        done = req.seq;
        pred_rep_seq = req.seq;
        pred_rep_ok = ok;
        pred_rep_u = rep.u;
        pred_busy = 0;
        pthread_cond_broadcast(&pred_cv);
        pthread_mutex_unlock(&pred_mx);
    }
    return NULL;
}

/* ---- threads ---------------------------------------------------------------------- */

static int64_t t_base_ns;

static void *ctrl_thread(void *arg)
{
    const int64_t period = (int64_t)llround(P.ctrl_period_s * 1e9);
    sensor_view_t sv;
    sup_shared_t s;
    ff_hist_t h;
    int have_sample = 0;
    int64_t last = 0;
    ptimer_t pt;

    (void)arg;
    memset(&sv, 0, sizeof(sv));
    memset(&s, 0, sizeof(s));
    ff_hist_clear(&h);
    if (ptimer_start(&pt, prio_ctrl, t_base_ns, period) != 0) {
        logmsg(PROG, "ctrl timer: %s", strerror(errno));
        exit(EXIT_FAILURE);
    }
    for (;;) {
        int64_t now_ns = ptimer_wait(&pt);
        double now;
        proposal_t p;
        int ctrl_mode, pred_ok = 0;
        double pred_u = 0.0;

        if (now_ns < 0 || now_ns - last < period / 2) continue; /* a queued extra pulse */
        if (last != 0 && now_ns - last > period + period / 2) atomic_fetch_add(&ctrl_late, 1);
        last = now_ns;
        now = (double)now_ns * 1e-9;
        if (read_sensor(&sv) == 0) have_sample = 1;
        if (!have_sample) continue;
        get_sup(&s);
        get_hist(&h);
        ctrl_mode = s.have ? s.out.ctrl_mode : MODE_ACC;
        if (P.ff_kind == FF_MLP && ctrl_mode == MODE_CACC) pred_ok = pred_call(&h, now, &pred_u);
        p = truck_ctrl_tick(&tc, mono_s(), &sv, ctrl_mode, &h, pred_ok, pred_u, s.have, s.out.u);
        seqlock_write(&prop_lock, &prop_shared, &p, sizeof(p));
    }
    return NULL;
}

static void *sup_thread(void *arg)
{
    const int64_t period = (int64_t)llround(P.sup_period_s * 1e9);
    sensor_view_t sv;
    proposal_t prop;
    ff_hist_t h;
    int have_sample = 0, last_mode = MODE_INIT;
    int64_t last = 0;
    uint32_t cmd_seq = 0;
    ptimer_t pt;

    (void)arg;
    memset(&sv, 0, sizeof(sv));
    memset(&prop, 0, sizeof(prop));
    ff_hist_clear(&h);
    if (ptimer_start(&pt, prio_sup, t_base_ns + (int64_t)llround(P.sup_phase_s * 1e9), period) != 0) {
        logmsg(PROG, "sup timer: %s", strerror(errno));
        exit(EXIT_FAILURE);
    }
    for (;;) {
        int64_t now_ns = ptimer_wait(&pt);
        double now, b_age, t_scn;
        proposal_t ptmp;
        sup_shared_t s;
        accel_cmd_t cmd;
        uint64_t timeout = DEV_TIMEOUT_NS;

        if (now_ns < 0 || now_ns - last < period / 2) continue;
        if (last != 0 && now_ns - last > period + period / 2) atomic_fetch_add(&sup_late, 1);
        last = now_ns;
        if (read_sensor(&sv) == 0) have_sample = 1;
        seqlock_read(&prop_lock, &prop_shared, &prop, &ptmp, sizeof(ptmp), 8);
        get_hist(&h);
        now = mono_s();
        b_age = h.n > 0 ? now - h.s[0].t : -1.0;

        memset(&s, 0, sizeof(s));
        truck_sup_tick(&tc, now, have_sample, &sv, b_age, &prop, &s.out);
        s.have = 1;

        /* the command, then everything else */
        memset(&cmd, 0, sizeof(cmd));
        cmd.u = s.out.u;
        cmd.seq = ++cmd_seq;
        cmd.flags = (s.out.cause & CAUSE_GAP_BRAKE) ? ACCEL_F_BRAKE_OVERRIDE : 0;
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &timeout, NULL);
        if (write(fd_accel, &cmd, sizeof(cmd)) != (ssize_t)sizeof(cmd)) atomic_fetch_add(&accel_fail, 1);
        seqlock_write(&sup_lock, &sup_shared, &s, sizeof(s));

        t_scn = t_scn_of(&sv, now);
        if (s.out.mode != last_mode) {
            char what[EVENT_NAME_MAX];

            snprintf(what, sizeof(what), "mode_%s", mode_name(s.out.mode));
            sup_event(t_scn, what, b_age);
            last_mode = s.out.mode;
        }
        if (t_scn >= -P.warmup_s) {
            truck_row_t r;

            memset(&r, 0, sizeof(r));
            r.t = t_scn;
            r.truck = (uint8_t)id;
            r.mode = (uint8_t)s.out.mode;
            r.ctrl_mode = (uint8_t)s.out.ctrl_mode;
            r.ff_src = (uint8_t)prop.ff_src;
            r.cause = s.out.cause;
            r.u_ctrl = (float)prop.u;
            r.u_final = (float)s.out.u;
            r.gap = (float)sv.gap;
            r.rr = (float)sv.rr;
            r.v = (float)sv.v;
            r.a = (float)sv.a;
            r.d_safe = (float)s.out.d_safe;
            r.margin = (float)s.out.margin;
            r.beacon_age = (float)b_age;
            r.ctrl_age = prop.ok ? (float)(now - prop.t) : -1.0f;
            r.ff_u = (float)prop.ff_u;
            r.pred_timeouts = atomic_load(&pred_timeouts);
            r.sensor_fail = atomic_load(&sensor_fail);
            if (!spsc_push(&row_ring, &r)) atomic_fetch_add(&log_dropped, 1);
        }
    }
    return NULL;
}

static void *rx_thread(void *arg)
{
    ff_hist_t h;

    (void)arg;
    ff_hist_clear(&h);
    for (;;) {
        beacon_t b;
        ff_sample_t s;
        ssize_t n = recv(sock_rx, &b, sizeof(b), 0);

        if (n < 0) {
            if (errno == EINTR) continue;
            logmsg(PROG, "recv: %s", strerror(errno));
            sleep_until_ns(mono_ns() + 10000000LL);
            continue;
        }
        if (beacon_check(&b, (size_t)n, P.n) != BEACON_OK) {
            atomic_fetch_add(&rx_bad, 1);
            continue;
        }
        if (b.run_id != P.run_id) {
            atomic_fetch_add(&rx_other, 1);
            continue;
        }
        if ((int)b.sender != id - 1) continue; /* only the predecessor's beacons are used */
        beacon_to_sample(&b, &s);
        ff_hist_push(&h, &s);
        seqlock_write(&hist_lock, &hist_shared, &h, sizeof(h));
    }
    return NULL;
}

static void *tx_thread(void *arg)
{
    const int64_t period = (int64_t)llround(P.beacon_period_s * 1e9);
    const int64_t phase = ((int64_t)id * 11000000LL) % period;
    uint32_t seq = 0;
    int64_t last = 0;
    sup_shared_t s;
    ptimer_t pt;

    (void)arg;
    memset(&s, 0, sizeof(s));
    if (ptimer_start(&pt, prio_net, t_base_ns + phase, period) != 0) {
        logmsg(PROG, "tx timer: %s", strerror(errno));
        exit(EXIT_FAILURE);
    }
    for (;;) {
        int64_t now_ns = ptimer_wait(&pt);
        sensor_view_t sv;
        beacon_t b;
        uint32_t flags = 0;
        int mode;

        if (now_ns < 0 || now_ns - last < period / 2) continue;
        last = now_ns;
        if (read_sensor(&sv) != 0) continue;
        if (id == 0) {
            mode = MODE_LEAD;
        } else {
            get_sup(&s);
            mode = s.have ? s.out.mode : MODE_INIT;
            if (s.have && (s.out.cause & CAUSE_GAP_BRAKE)) flags |= BEACON_F_BRAKE_OVERRIDE;
        }
        if (sv.src == SRC_GONE || sv.src == SRC_WATCHDOG) flags |= BEACON_F_DEADMAN;
        truck_make_beacon(&b, id, ++seq, P.run_id, boot, mono_ns(), &sv, mode, flags,
                          P.veh[id].a_min);
        if (sendto(sock_tx, &b, sizeof(b), 0, (struct sockaddr *)&link_addr, sizeof(link_addr)) !=
            (ssize_t)sizeof(b))
            atomic_fetch_add(&tx_fail, 1);
    }
    return NULL;
}

static FILE *f_rows, *f_ev;

static FILE *open_append(const char *name, void (*header)(FILE *))
{
    char path[CONF_MAX_VALUE + 32];
    struct stat st;
    FILE *f;

    snprintf(path, sizeof(path), "%s/%s", P.dir, name);
    if ((f = fopen(path, "a")) == NULL) {
        logmsg(PROG, "%s: %s", path, strerror(errno));
        exit(EXIT_FAILURE);
    }
    /* a restarted process appends to what its predecessor wrote */
    if (fstat(fileno(f), &st) == 0 && st.st_size == 0) header(f);
    return f;
}

static void drain_logs(void)
{
    truck_row_t r;
    event_row_t e;

    while (spsc_pop(&row_ring, &r)) truck_csv_row(f_rows, &r);
    while (spsc_pop(&ev_ring, &e)) event_csv_row(f_ev, &e);
}

static void *log_thread(void *arg)
{
    int64_t next_pred_try = 0;

    (void)arg;
    for (;;) {
        int64_t now;

        sleep_until_ns(mono_ns() + 50000000LL);
        now = mono_ns();
        if (f_rows != NULL) {
            drain_logs();
            fflush(f_rows);
            fflush(f_ev);
        }
        if (P.ff_kind == FF_MLP && atomic_load(&pred_coid) < 0 && now >= next_pred_try) {
            int coid = name_open(PRED_NAME, 0);

            if (coid >= 0) atomic_store(&pred_coid, coid);
            next_pred_try = now + 1000000000LL;
        }
        if (atomic_load(&stop_req)) {
            if (f_rows != NULL) {
                drain_logs();
                fclose(f_rows);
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
    atomic_store(&stop_req, 1);
    return NULL;
}

/* ---- start-up ---------------------------------------------------------------------- */

static int open_retry(const char *path, int flags, double seconds)
{
    int64_t end = mono_ns() + (int64_t)(seconds * 1e9);
    int fd;

    while ((fd = open(path, flags)) == -1 && mono_ns() < end) {
        if (errno != ENOENT) break;
        sleep_until_ns(mono_ns() + 100000000LL);
    }
    return fd;
}

int main(int argc, char *argv[])
{
    static sigset_t sigs;
    const char *conf_path = CONF_DEFAULT;
    uid_t uid = getuid();
    gid_t gid = getgid();
    int drop = 0, opt;
    char err[160], path[64];
    struct sockaddr_in a;
    pthread_t th;
    const int no_abilities[] = { -1 };

    while ((opt = getopt(argc, argv, "c:i:U:")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'i': id = (int)strtol(optarg, NULL, 10); break;
        case 'U':
            if (parse_ids(optarg, &uid, &gid) != 0) {
                logmsg(PROG, "-U needs uid:gid");
                return EXIT_FAILURE;
            }
            drop = 1;
            break;
        default:
            fprintf(stderr, "usage: truck -i id [-c platoon.conf] [-U uid:gid]\n");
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
    if (id < 0 || id >= P.n) {
        logmsg(PROG, "-i must be 0..%d", P.n - 1);
        return EXIT_FAILURE;
    }
    prio_sup = (int)conf_long(&conf, "prio.sup", 60);
    prio_ctrl = (int)conf_long(&conf, "prio.ctrl", 55);
    prio_net = (int)conf_long(&conf, "prio.net", 50);
    prio_log = (int)conf_long(&conf, "prio.log", 8);
    boot = (uint32_t)(mono_ns() / 1000000LL);
    truck_core_init(&tc, &P, id);
    ff_hist_clear(&hist_shared);
    seqlock_init(&hist_lock);
    seqlock_init(&prop_lock);
    seqlock_init(&sup_lock);
    spsc_init(&row_ring, row_buf, ROW_RING, sizeof(truck_row_t));
    spsc_init(&ev_ring, ev_buf, EV_RING, sizeof(event_row_t));
    {
        pthread_mutexattr_t ma;
        pthread_condattr_t ca;

        pthread_mutexattr_init(&ma);
        pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
        pthread_mutex_init(&pred_mx, &ma);
        pthread_condattr_init(&ca);
        pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
        pthread_cond_init(&pred_cv, &ca);
    }

    sigemptyset(&sigs);
    sigaddset(&sigs, SIGTERM);
    sigaddset(&sigs, SIGINT);
    pthread_sigmask(SIG_BLOCK, &sigs, NULL);

    /* sockets: rx on 127.0.0.1:port_base + id, tx to the link emulator */
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    link_addr = a;
    link_addr.sin_port = htons((uint16_t)P.port_link);
    a.sin_port = htons((uint16_t)(P.port_base + id));
    if ((sock_tx = socket(AF_INET, SOCK_DGRAM, 0)) == -1 ||
        (id > 0 && ((sock_rx = socket(AF_INET, SOCK_DGRAM, 0)) == -1 ||
                    bind(sock_rx, (struct sockaddr *)&a, sizeof(a)) == -1))) {
        logmsg(PROG, "socket: %s", strerror(errno));
        return EXIT_FAILURE;
    }

    /* Root is not needed for anything here: drop it before the devices are opened, so
     * that the device permissions apply (only truck <id>'s user may write its
     * actuator). */
    if (drop && drop_privileges(uid, gid, no_abilities) != 0) {
        logmsg(PROG, "cannot drop privileges: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    snprintf(path, sizeof(path), "%s/%d/sensor", PDEV_DIR, id);
    if ((fd_sensor = open_retry(path, O_RDONLY, 30.0)) == -1) {
        logmsg(PROG, "%s: %s", path, strerror(errno));
        return EXIT_FAILURE;
    }
    if (id > 0) {
        snprintf(path, sizeof(path), "%s/%d/accel", PDEV_DIR, id);
        if ((fd_accel = open_retry(path, O_WRONLY, 30.0)) == -1) {
            logmsg(PROG, "%s: %s", path, strerror(errno));
            return EXIT_FAILURE;
        }
        snprintf(path, sizeof(path), "truck%d.csv", id);
        f_rows = open_append(path, truck_csv_header);
        snprintf(path, sizeof(path), "events_truck%d.csv", id);
        f_ev = open_append(path, event_csv_header);
        {
            event_row_t e;

            event_set(&e, -1000.0, id, "truck_start", (double)boot);
            spsc_push(&ev_ring, &e);
        }
    }

    t_base_ns = (mono_ns() / 10000000LL + 2) * 10000000LL; /* a whole 10 ms, 10-20 ms ahead */
    if (pthread_create(&th, NULL, signal_thread, &sigs) != 0 ||
        start_fifo(&th, prio_log, log_thread, NULL) != 0 ||
        start_fifo(&th, prio_net, tx_thread, NULL) != 0 ||
        (id > 0 && (start_fifo(&th, prio_net, rx_thread, NULL) != 0 ||
                    start_fifo(&th, prio_ctrl, pred_thread, NULL) != 0 ||
                    start_fifo(&th, prio_ctrl, ctrl_thread, NULL) != 0 ||
                    start_fifo(&th, prio_sup, sup_thread, NULL) != 0))) {
        logmsg(PROG, "cannot start threads: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    logmsg(PROG, "%d ready: %s, sup %d ctrl %d net %d, ff %s, uid %d", id,
           id == 0 ? "lead (beacons only)" : "follower", prio_sup, prio_ctrl, prio_net,
           ff_kind_name(P.ff_kind), (int)getuid());

    /* the main thread has nothing more to do */
    for (;;) {
        sleep_until_ns(mono_ns() + 1000000000LL);
        if (atomic_load(&stop_req) && id == 0) exit(EXIT_SUCCESS);
    }
}
