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
 * It prints every call that took longer than twice the timeout, and a summary.
 *
 * Build: qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -o replytimeout replytimeout.c
 * Run as root (SCHED_FIFO priorities): replytimeout [-u] [-s] [-n 4] [-d 3000] [-t 2000]
 */
#include <errno.h>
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

static int chid, unblock_flag, sleep_mode, nload = 4;
static int64_t load_ms = 3000, timeout_us = 2000, work_us = 20;
static int64_t t_start;
static atomic_int stop;

static int64_t now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void sleep_until(int64_t t)
{
    struct timespec ts = { (time_t)(t / 1000000000LL), (long)(t % 1000000000LL) };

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
    struct _pulse_or_msg { uint16_t type; char pad[62]; } msg;
    int replied_late = 0;

    (void)arg;
    fifo(12);
    while (!atomic_load(&stop)) {
        rcvid_t rcvid = MsgReceive(chid, &msg, sizeof(msg), NULL);
        int64_t t0 = now_ns();

        if (rcvid <= 0) continue; /* error or pulse (an unblock pulse with -u) */
        if (sleep_mode && !replied_late && t0 - t_start > 1000000000LL) {
            replied_late = 1;
            sleep_until(t0 + load_ms * 1000000LL);
        }
        while (now_ns() - t0 < work_us * 1000) continue;
        MsgReply(rcvid, EOK, &msg, 8);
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

int main(int argc, char *argv[])
{
    pthread_t ts, tl[16];
    int opt, coid, i, n = 0, ok = 0, timedout = 0, other = 0;
    int64_t t, worst = 0, worst_at = 0;
    char buf[64];

    while ((opt = getopt(argc, argv, "usn:d:t:w:")) != -1) {
        switch (opt) {
        case 'u': unblock_flag = 1; break;
        case 's': sleep_mode = 1; break;
        case 'n': nload = atoi(optarg); break;
        case 'd': load_ms = atoll(optarg); break;
        case 't': timeout_us = atoll(optarg); break;
        case 'w': work_us = atoll(optarg); break;
        default:
            fprintf(stderr, "usage: replytimeout [-u] [-s] [-n threads] [-d ms] [-t us] [-w us]\n");
            return 2;
        }
    }
    if (nload > 16) nload = 16;
    if (sleep_mode) nload = 0;
    chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY | (unblock_flag ? _NTO_CHF_UNBLOCK : 0));
    coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (chid == -1 || coid == -1) {
        perror("channel");
        return 1;
    }
    printf("server: channel with _NTO_CHF_FIXED_PRIORITY%s, SCHED_FIFO 12, %s\n",
           unblock_flag ? " | _NTO_CHF_UNBLOCK" : "",
           sleep_mode ? "sleeps after the request at 1 s" : "answers at once");
    printf("client: SCHED_FIFO 55, a MsgSend every 10 ms, TimerTimeout %lld us\n",
           (long long)timeout_us);
    if (nload)
        printf("load:   %d threads at SCHED_FIFO 15 from 1.000 s to %.3f s\n", nload,
               1.0 + (double)load_ms / 1000.0);
    fflush(stdout);
    t_start = now_ns();
    pthread_create(&ts, NULL, server, NULL);
    for (i = 0; i < nload; i++) pthread_create(&tl[i], NULL, load, NULL);
    fifo(55);
    for (t = t_start + 10000000LL; t < t_start + 2000000000LL + load_ms * 1000000LL;
         t += 10000000LL) {
        uint64_t to = (uint64_t)timeout_us * 1000ull;
        int64_t t0, dt;
        int rc, err;

        sleep_until(t);
        t0 = now_ns();
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
        rc = MsgSend(coid, buf, 8, buf, 8);
        err = errno;
        dt = now_ns() - t0;
        n++;
        if (rc != -1) ok++;
        else if (err == ETIMEDOUT) timedout++;
        else other++;
        if (dt > worst) {
            worst = dt;
            worst_at = t0 - t_start;
        }
        if (dt > 2 * timeout_us * 1000)
            printf("call at %.3f s took %.3f ms: %s\n", (double)(t0 - t_start) / 1e9,
                   (double)dt / 1e6, rc != -1 ? "answered" : strerror(err));
        /* calls missed while this one was blocked are skipped */
        while (t + 10000000LL < now_ns()) t += 10000000LL;
    }
    atomic_store(&stop, 1);
    printf("%d calls: %d answered, %d timed out, %d other errors; longest %.3f ms (call at "
           "%.3f s)\n", n, ok, timedout, other, (double)worst / 1e6, (double)worst_at / 1e9);
    return 0;
}
