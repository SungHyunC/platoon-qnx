/*
 * v2vlink.c - the radio between the trucks, emulated on QNX 8.0.
 *
 * Every truck sends its beacons (UDP, through the guest's network stack) to this
 * process, which forwards each one to every other truck over a link of its own: a
 * delay with jitter, independent or bursty (Gilbert-Elliott) loss, and an optional
 * total outage at a given scenario time (v2v.blackout_*). The link model is
 * core/linkmodel.c, the same code and the same random streams as the host reference
 * simulation.
 *
 *   rx   SCHED_FIFO prio.v2v: receives a beacon, decides its fate on each link and
 *        queues the deliveries
 *   tx   SCHED_FIFO prio.v2v: sends each queued beacon when its delay is over
 *   log  SCHED_FIFO prio.log: v2v.csv, one row per beacon and link
 *
 * Usage: v2vlink [-c platoon.conf] [-U uid:gid]
 */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/neutrino.h>
#include <sys/socket.h>
#include <sys/stat.h>

#include "../../core/beacon.h"
#include "../../core/conf.h"
#include "../../core/linkmodel.h"
#include "../../core/logrow.h"
#include "../../core/params.h"
#include "../../core/ptypes.h"
#include "../../core/world_core.h"
#include "../common/lockfree.h"
#include "../common/pdev.h"
#include "../common/qutil.h"

#define PROG         "v2vlink"
#define CONF_DEFAULT "/data/platoon/platoon.conf"
#define MAX_PENDING  4096
#define ROW_RING     16384

typedef struct {
    int64_t  t_due_ns;
    int      recipient;
    beacon_t b;
} pending_t;

static conf_t       conf;
static pl_params_t  P;
static link_state_t links[PL_MAX_TRUCKS][PL_MAX_TRUCKS];
static int          sock = -1, fd_lead = -1;
static int          prio_v2v, prio_log;

/* delivery queue: a binary heap ordered by due time */
static pending_t        heap[MAX_PENDING];
static int              n_heap;
static pthread_mutex_t  heap_mx;
static pthread_cond_t   heap_cv;

static v2v_row_t  row_buf[ROW_RING];
static spsc_t     row_ring;              /* producer: rx */
static atomic_uint log_dropped, rx_bad, tx_fail, delivered;
static atomic_int  stop_req;

static void heap_push(const pending_t *p)
{
    int i = n_heap++;

    heap[i] = *p;
    while (i > 0) {
        int up = (i - 1) / 2;
        pending_t t;

        if (heap[up].t_due_ns <= heap[i].t_due_ns) break;
        t = heap[up];
        heap[up] = heap[i];
        heap[i] = t;
        i = up;
    }
}

static void heap_pop(pending_t *out)
{
    int i = 0;

    *out = heap[0];
    heap[0] = heap[--n_heap];
    for (;;) {
        int l = 2 * i + 1, r = l + 1, m = i;
        pending_t t;

        if (l < n_heap && heap[l].t_due_ns < heap[m].t_due_ns) m = l;
        if (r < n_heap && heap[r].t_due_ns < heap[m].t_due_ns) m = r;
        if (m == i) break;
        t = heap[m];
        heap[m] = heap[i];
        heap[i] = t;
        i = m;
    }
}

/* scenario time now, from the lead's sensor sample (-1000 before the run is set up) */
static double t_scn_now(void)
{
    sensor_view_t sv;

    if (fd_lead < 0) {
        char path[64];

        snprintf(path, sizeof(path), "%s/0/sensor", PDEV_DIR);
        if ((fd_lead = open(path, O_RDONLY)) < 0) return -1000.0;
    }
    if (read(fd_lead, &sv, sizeof(sv)) != (ssize_t)sizeof(sv)) {
        close(fd_lead);
        fd_lead = -1;
        return -1000.0;
    }
    return sv.t_scn < -999.0 ? sv.t_scn : sv.t_scn + (mono_s() - sv.t);
}

static void *rx_thread(void *arg)
{
    (void)arg;
    for (;;) {
        beacon_t b;
        ssize_t n = recv(sock, &b, sizeof(b), 0);
        int64_t now;
        double t_scn;
        int s, r, black;

        if (n < 0) {
            if (errno != EINTR) sleep_until_ns(mono_ns() + 10000000LL);
            continue;
        }
        now = mono_ns();
        if (beacon_check(&b, (size_t)n, P.n) != BEACON_OK) {
            atomic_fetch_add(&rx_bad, 1);
            continue;
        }
        s = b.sender;
        t_scn = t_scn_now();
        black = P.blackout_start_s >= 0.0 && t_scn >= P.blackout_start_s &&
                t_scn < P.blackout_start_s + P.blackout_dur_s;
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
            } else {
                pending_t p;

                p.t_due_ns = now + (int64_t)llround(delay * 1e9);
                p.recipient = r;
                p.b = b;
                pthread_mutex_lock(&heap_mx);
                if (n_heap < MAX_PENDING) {
                    heap_push(&p);
                    row.fate = FATE_DELIVERED;
                    row.delay_ms = (float)(delay * 1e3);
                    pthread_cond_signal(&heap_cv);
                } else {
                    row.fate = FATE_QUEUE_FULL;
                }
                pthread_mutex_unlock(&heap_mx);
            }
            if (row.t > -P.warmup_s - 1.0 && !spsc_push(&row_ring, &row))
                atomic_fetch_add(&log_dropped, 1);
        }
    }
    return NULL;
}

static void *tx_thread(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&heap_mx);
    for (;;) {
        pending_t p;
        struct sockaddr_in to;

        if (n_heap == 0) {
            pthread_cond_wait(&heap_cv, &heap_mx);
            continue;
        }
        if (heap[0].t_due_ns > mono_ns()) {
            struct timespec ts;

            ns_to_timespec(heap[0].t_due_ns, &ts);
            pthread_cond_timedwait(&heap_cv, &heap_mx, &ts); /* CLOCK_MONOTONIC (main) */
            continue;
        }
        heap_pop(&p);
        pthread_mutex_unlock(&heap_mx);
        memset(&to, 0, sizeof(to));
        to.sin_family = AF_INET;
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        to.sin_port = htons((uint16_t)(P.port_base + p.recipient));
        if (sendto(sock, &p.b, sizeof(p.b), 0, (struct sockaddr *)&to, sizeof(to)) !=
            (ssize_t)sizeof(p.b))
            atomic_fetch_add(&tx_fail, 1);
        else
            atomic_fetch_add(&delivered, 1);
        pthread_mutex_lock(&heap_mx);
    }
    return NULL;
}

static FILE *f_v2v;

static void *log_thread(void *arg)
{
    (void)arg;
    for (;;) {
        v2v_row_t r;

        sleep_until_ns(mono_ns() + 50000000LL);
        while (spsc_pop(&row_ring, &r)) v2v_csv_row(f_v2v, &r);
        fflush(f_v2v);
        if (atomic_load(&stop_req)) {
            fclose(f_v2v);
            logmsg(PROG, "stopped: delivered %u, bad %u, send failures %u, log dropped %u",
                   atomic_load(&delivered), atomic_load(&rx_bad), atomic_load(&tx_fail),
                   atomic_load(&log_dropped));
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

int main(int argc, char *argv[])
{
    static sigset_t sigs;
    const char *conf_path = CONF_DEFAULT;
    uid_t uid = getuid();
    gid_t gid = getgid();
    int drop = 0, opt, s, r;
    char err[160], path[CONF_MAX_VALUE + 16];
    struct sockaddr_in a;
    pthread_condattr_t ca;
    pthread_mutexattr_t ma;
    pthread_t th;
    struct stat st;
    const int no_abilities[] = { -1 };

    while ((opt = getopt(argc, argv, "c:U:")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'U':
            if (parse_ids(optarg, &uid, &gid) != 0) {
                logmsg(PROG, "-U needs uid:gid");
                return EXIT_FAILURE;
            }
            drop = 1;
            break;
        default:
            fprintf(stderr, "usage: v2vlink [-c platoon.conf] [-U uid:gid]\n");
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
    prio_v2v = (int)conf_long(&conf, "prio.v2v", 50);
    prio_log = (int)conf_long(&conf, "prio.log", 8);
    for (s = 0; s < P.n; s++)
        for (r = 0; r < P.n; r++) link_init(&links[s][r], P.seed, (unsigned)(s * PL_MAX_TRUCKS + r));

    sigemptyset(&sigs);
    sigaddset(&sigs, SIGTERM);
    sigaddset(&sigs, SIGINT);
    pthread_sigmask(SIG_BLOCK, &sigs, NULL);

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons((uint16_t)P.port_link);
    if ((sock = socket(AF_INET, SOCK_DGRAM, 0)) == -1 ||
        bind(sock, (struct sockaddr *)&a, sizeof(a)) == -1) {
        logmsg(PROG, "socket: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    if (drop && drop_privileges(uid, gid, no_abilities) != 0) {
        logmsg(PROG, "cannot drop privileges: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    snprintf(path, sizeof(path), "%s/v2v.csv", P.dir);
    if ((f_v2v = fopen(path, "a")) == NULL) {
        logmsg(PROG, "%s: %s", path, strerror(errno));
        return EXIT_FAILURE;
    }
    /* a restarted link emulator appends to what its predecessor wrote */
    if (fstat(fileno(f_v2v), &st) == 0 && st.st_size == 0) v2v_csv_header(f_v2v);
    spsc_init(&row_ring, row_buf, ROW_RING, sizeof(v2v_row_t));

    pthread_mutexattr_init(&ma);
    pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
    pthread_mutex_init(&heap_mx, &ma);
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&heap_cv, &ca);

    if (pthread_create(&th, NULL, signal_thread, &sigs) != 0 ||
        start_fifo(&th, prio_log, log_thread, NULL) != 0 ||
        start_fifo(&th, prio_v2v, tx_thread, NULL) != 0 ||
        start_fifo(&th, prio_v2v, rx_thread, NULL) != 0) {
        logmsg(PROG, "cannot start threads: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    logmsg(PROG, "ready: port %d, delay %.0f ms, jitter %.0f ms, loss %.2f, GE %.3f/%.3f, "
                 "blackout %.1f s for %.1f s, uid %d",
           P.port_link, P.link.delay_s * 1e3, P.link.jitter_s * 1e3, P.link.loss, P.link.ge_p_gb,
           P.link.ge_p_bg, P.blackout_start_s, P.blackout_dur_s, (int)getuid());
    for (;;) sleep_until_ns(mono_ns() + 1000000000LL);
}
