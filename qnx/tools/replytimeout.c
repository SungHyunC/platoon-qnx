/*
 * replytimeout.c - does a TimerTimeout bound a MsgSend when the server is starved?
 *
 * Found in experiment P4: while a CPU load ran above the learned predictor, one
 * controller's MsgSend to it, bounded by a 2 ms TimerTimeout, did not return for the
 * whole load. This program reproduces that situation with nothing else running:
 *
 *   server  SCHED_FIFO 12, MsgReceive on a channel with _NTO_CHF_FIXED_PRIORITY
 *           (and _NTO_CHF_UNBLOCK with -u), answers each request after -w us of work
 *   client  SCHED_FIFO 55, one MsgSend every 10 ms, each bounded by TimerTimeout
 *           (_NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, -t us)
 *   load    -n threads at SCHED_FIFO 15, spinning from 1 s to 1 s + -d ms
 *
 * With -s the server does not spin but sleeps (it is blocked, not starved) for -d ms
 * after receiving the request that comes 1 s after the start, and there is no load.
 *
 * With -c the client does not send itself: a helper thread at the client's priority
 * makes the MsgSend, without a timeout, and the client waits for the helper's answer
 * on a condition variable with a CLOCK_MONOTONIC deadline of -t us. While the helper
 * still waits for an earlier answer, the client does not wait at all. This is how the
 * platoon's trucks ask the predictor (qnx/truck/truck.c: pred_call, pred_thread).
 *
 * With -p a probe thread at SCHED_FIFO 30, above the load, asks procfs for the state of
 * every thread of the process in the middle of the load (devctl DCMD_PROC_TIDSTATUS on
 * /proc/self/ctl). No process is started and none ends for it, so it does not wait for
 * anything that runs below the load.
 *
 * It prints every call that took longer than twice the timeout, a summary, and with -p
 * what the probe saw.
 *
 * Build: qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -o replytimeout replytimeout.c
 * Run as root (SCHED_FIFO priorities):
 *     replytimeout [-u] [-s] [-c] [-p] [-n 4] [-d 3000] [-t 2000] [-w 20]
 */
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/neutrino.h>
#include <sys/procfs.h>
#include <sys/states.h>

static int chid, coid, unblock_flag, sleep_mode, cv_mode, probe_mode, nload = 4;
static int64_t load_ms = 3000, timeout_us = 2000, work_us = 20;
static int64_t t_start;
static atomic_int stop;

/* who is who, for the probe */
static pthread_t th_main, th_server, th_helper, th_probe, th_load[16];
static char probe_out[1024];

/* -c: the client and its helper */
static pthread_mutex_t mx;
static pthread_cond_t cv; /* CLOCK_MONOTONIC */
static uint32_t req_seq, rep_seq;
static int busy;

static int64_t now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void to_timespec(int64_t t, struct timespec *ts)
{
    ts->tv_sec = (time_t)(t / 1000000000LL);
    ts->tv_nsec = (long)(t % 1000000000LL);
}

static void sleep_until(int64_t t)
{
    struct timespec ts;

    to_timespec(t, &ts);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) continue;
}

static void fifo(int prio)
{
    struct sched_param sp = { .sched_priority = prio };

    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) {
        perror("pthread_setschedparam");
        exit(1);
    }
}

static void *server(void *arg)
{
    char msg[64];
    int replied_late = 0;

    (void)arg;
    fifo(12);
    while (!atomic_load(&stop)) {
        rcvid_t rcvid = MsgReceive(chid, msg, sizeof(msg), NULL);
        int64_t t0 = now_ns();

        if (rcvid <= 0) continue; /* an error, or a pulse (an unblock pulse with -u) */
        if (sleep_mode && !replied_late && t0 - t_start > 1000000000LL) {
            replied_late = 1;
            sleep_until(t0 + load_ms * 1000000LL);
        }
        while (now_ns() - t0 < work_us * 1000) continue;
        MsgReply(rcvid, EOK, msg, 8);
    }
    return NULL;
}

static void *load(void *arg)
{
    int64_t end;

    (void)arg;
    fifo(15);
    sleep_until(t_start + 1000000000LL);
    end = now_ns() + load_ms * 1000000LL;
    while (now_ns() < end) continue;
    return NULL;
}

/* -c: makes the client's calls, as long as each takes */
static void *helper(void *arg)
{
    char buf[64];
    uint32_t done = 0, s;

    (void)arg;
    fifo(55);
    for (;;) {
        pthread_mutex_lock(&mx);
        while (!busy || req_seq == done) pthread_cond_wait(&cv, &mx);
        s = req_seq;
        pthread_mutex_unlock(&mx);
        MsgSend(coid, buf, 8, buf, 8);
        pthread_mutex_lock(&mx);
        done = rep_seq = s;
        busy = 0;
        pthread_cond_broadcast(&cv);
        pthread_mutex_unlock(&mx);
    }
    return NULL;
}

static const char *role(pthread_t t)
{
    int i;

    if (t == th_main) return "client";
    if (t == th_server) return "server";
    if (cv_mode && t == th_helper) return "helper";
    if (probe_mode && t == th_probe) return "probe";
    for (i = 0; i < nload; i++)
        if (t == th_load[i]) return "load";
    return "?";
}

static const char *state_name(unsigned s)
{
    switch (s) {
    case STATE_DEAD: return "DEAD";
    case STATE_RUNNING: return "RUNNING";
    case STATE_READY: return "READY";
    case STATE_SEND: return "SEND-blocked";
    case STATE_RECEIVE: return "RECEIVE-blocked";
    case STATE_REPLY: return "REPLY-blocked";
    case STATE_NANOSLEEP: return "NANOSLEEP";
    case STATE_MUTEX: return "MUTEX";
    case STATE_CONDVAR: return "CONDVAR";
    default: return "another state";
    }
}

/* -p: in the middle of the load (or of the server's sleep with -s), the state of every
 * thread of this process, from procfs, kept in probe_out for main to print */
static void *probe(void *arg)
{
    debug_thread_t st;
    pthread_t tid;
    size_t len;
    int fd;

    (void)arg;
    fifo(30);
    sleep_until(t_start + 1000000000LL + load_ms * 500000LL);
    len = (size_t)snprintf(probe_out, sizeof(probe_out), "probe at %.3f s:\n",
                           (double)(now_ns() - t_start) / 1e9);
    if ((fd = open("/proc/self/ctl", O_RDONLY)) == -1) {
        snprintf(probe_out + len, sizeof(probe_out) - len, "  open: %s\n", strerror(errno));
        return NULL;
    }
    for (tid = 1; len < sizeof(probe_out) - 80; tid = st.tid + 1) {
        memset(&st, 0, sizeof(st));
        st.tid = tid; /* this thread, or the next one that exists */
        if (devctl(fd, DCMD_PROC_TIDSTATUS, &st, sizeof(st), NULL) != EOK) break;
        len += (size_t)snprintf(probe_out + len, sizeof(probe_out) - len,
                                "  thread %d  %-6s  priority %2u  %s\n", (int)st.tid,
                                role(st.tid), st.priority, state_name(st.state));
    }
    close(fd);
    return NULL;
}

/* one call of the client: 0 answered, ETIMEDOUT, EBUSY (-c: the helper is still busy,
 * not waited for) or another errno */
static int call(void)
{
    static uint32_t seq;
    char buf[64];
    struct timespec deadline;
    int rc = 0, answered;

    if (!cv_mode) {
        uint64_t to = (uint64_t)timeout_us * 1000ull;

        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
        return MsgSend(coid, buf, 8, buf, 8) == -1 ? errno : 0;
    }
    pthread_mutex_lock(&mx);
    if (busy) {
        pthread_mutex_unlock(&mx);
        return EBUSY;
    }
    req_seq = ++seq;
    busy = 1;
    pthread_cond_broadcast(&cv);
    to_timespec(now_ns() + timeout_us * 1000, &deadline);
    while (rep_seq != seq && rc == 0) rc = pthread_cond_timedwait(&cv, &mx, &deadline);
    answered = rep_seq == seq;
    pthread_mutex_unlock(&mx);
    return answered ? 0 : ETIMEDOUT;
}

int main(int argc, char *argv[])
{
    pthread_mutexattr_t ma;
    pthread_condattr_t ca;
    int opt, i, n = 0, ok = 0, timedout = 0, skipped = 0, other = 0;
    int64_t t, worst = 0, worst_at = 0;

    while ((opt = getopt(argc, argv, "uscpn:d:t:w:")) != -1) {
        switch (opt) {
        case 'u': unblock_flag = 1; break;
        case 's': sleep_mode = 1; break;
        case 'c': cv_mode = 1; break;
        case 'p': probe_mode = 1; break;
        case 'n': nload = atoi(optarg); break;
        case 'd': load_ms = atoll(optarg); break;
        case 't': timeout_us = atoll(optarg); break;
        case 'w': work_us = atoll(optarg); break;
        default:
            fprintf(stderr, "usage: replytimeout [-u] [-s] [-c] [-p] [-n threads] [-d ms] "
                            "[-t us] [-w us]\n");
            return 2;
        }
    }
    if (nload < 0) nload = 0;
    if (nload > 16) nload = 16;
    if (sleep_mode) nload = 0;
    chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY | (unblock_flag ? _NTO_CHF_UNBLOCK : 0));
    coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (chid == -1 || coid == -1) {
        perror("channel");
        return 1;
    }
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
    pthread_mutex_init(&mx, &ma);
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&cv, &ca);

    printf("server: channel with _NTO_CHF_FIXED_PRIORITY%s, SCHED_FIFO 12, %s\n",
           unblock_flag ? " | _NTO_CHF_UNBLOCK" : "",
           sleep_mode ? "sleeps after the request at 1 s" : "answers at once");
    if (cv_mode)
        printf("client: SCHED_FIFO 55, a call every 10 ms through a helper thread, waiting "
               "at most %lld us on a condition variable\n", (long long)timeout_us);
    else
        printf("client: SCHED_FIFO 55, a MsgSend every 10 ms, TimerTimeout %lld us\n",
               (long long)timeout_us);
    if (nload)
        printf("load:   %d threads at SCHED_FIFO 15 from 1.000 s to %.3f s\n", nload,
               1.0 + (double)load_ms / 1000.0);
    fflush(stdout);
    t_start = now_ns();
    th_main = pthread_self();
    pthread_create(&th_server, NULL, server, NULL);
    if (cv_mode) pthread_create(&th_helper, NULL, helper, NULL);
    for (i = 0; i < nload; i++) pthread_create(&th_load[i], NULL, load, NULL);
    if (probe_mode) pthread_create(&th_probe, NULL, probe, NULL);
    fifo(55);
    for (t = t_start + 10000000LL; t < t_start + 2000000000LL + load_ms * 1000000LL;
         t += 10000000LL) {
        int64_t t0, dt;
        int err;

        sleep_until(t);
        t0 = now_ns();
        err = call();
        dt = now_ns() - t0;
        n++;
        if (err == 0) ok++;
        else if (err == ETIMEDOUT) timedout++;
        else if (err == EBUSY && cv_mode) skipped++;
        else other++;
        if (dt > worst) {
            worst = dt;
            worst_at = t0 - t_start;
        }
        if (dt > 2 * timeout_us * 1000)
            printf("call at %.3f s took %.3f ms: %s\n", (double)(t0 - t_start) / 1e9,
                   (double)dt / 1e6, err == 0 ? "answered" : strerror(err));
        /* calls missed while this one was blocked are skipped */
        while (t + 10000000LL < now_ns()) t += 10000000LL;
    }
    atomic_store(&stop, 1);
    printf("%d calls: %d answered, %d timed out, ", n, ok, timedout);
    if (cv_mode) printf("%d not waited for (the helper was still busy), ", skipped);
    printf("%d other errors; longest %.3f ms (call at %.3f s)\n", other, (double)worst / 1e6,
           (double)worst_at / 1e9);
    if (probe_mode) {
        pthread_join(th_probe, NULL);
        printf("%s", probe_out);
    }
    return 0;
}
