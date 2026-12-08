/*
 * platoonctl - small guest-side helper for runs and fault injection (QNX only).
 *
 *   platoonctl status            the world's status (same as cat /dev/platoon/world)
 *   platoonctl wait T [limit_s]  block until the scenario time is T seconds (reads the
 *                                lead's sensor device every millisecond); exit 1 if the
 *                                limit passes first (default 300 s)
 *   platoonctl pid I             pid of the process that drives truck I's actuator
 *   platoonctl kill T PID [SIG]  wait until the scenario time is T, send SIG (default
 *                                SIGKILL) to PID and print the scenario time it was
 *                                sent at
 *   platoonctl poke I U          try to write one command U (m/s^2) to truck I's
 *                                actuator and print what the device said. While the
 *                                truck runs, the device refuses it: only truck I's user
 *                                may open it for writing, and even root gets EBUSY
 *                                because the truck already drives it. (If no truck drives
 *                                it, the command is taken, and closing the device then
 *                                counts as that writer leaving: dead-man braking.)
 *   platoonctl watch T0 T1       from scenario time T0 to T1, print who drives each
 *                                truck as the world sees it (its source and the pid of
 *                                its writer): every truck once, then a line whenever one
 *                                of them changes. Polls the world every 2 ms; for
 *                                watching a fault from the guest itself.
 *
 * A fault at a scenario time is then a shell line on the guest, for example
 *     platoonctl wait 20 && platoonctl kill 30 $(platoonctl pid 2)
 * (the wait first, so that truck 2 is surely connected when its pid is looked up).
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../core/world_core.h"
#include "../common/pdev.h"
#include "../common/qutil.h"

#define PROG "platoonctl"

static int read_status(char *buf, size_t size)
{
    int fd = open(PDEV_WORLD, O_RDONLY);
    ssize_t n, total = 0;

    if (fd < 0) return -1;
    while ((size_t)total + 1 < size && (n = read(fd, buf + total, size - 1 - (size_t)total)) > 0)
        total += n;
    close(fd);
    buf[total] = '\0';
    return 0;
}

/* The scenario time now: the lead's sensor sample (stamped with the world's clock) plus
 * the time since; -1000 if unknown. */
static double scn_now(int fd)
{
    sensor_view_t sv;

    if (read(fd, &sv, sizeof(sv)) != (ssize_t)sizeof(sv) || sv.t_scn <= -999.0) return -1000.0;
    return sv.t_scn + (mono_s() - sv.t);
}

/* Wait until the scenario time is t. Returns the open sensor descriptor, or -1. */
static int wait_until(double t, double limit_s)
{
    char path[64];
    int64_t end = mono_ns() + (int64_t)(limit_s * 1e9);
    int fd;

    snprintf(path, sizeof(path), "%s/0/sensor", PDEV_DIR);
    while ((fd = open(path, O_RDONLY)) < 0) {
        if (mono_ns() > end) return -1;
        sleep_until_ns(mono_ns() + 100000000LL);
    }
    while (scn_now(fd) < t) {
        if (mono_ns() > end) {
            close(fd);
            return -1;
        }
        sleep_until_ns(mono_ns() + 1000000LL);
    }
    return fd;
}

static int cmd_wait(double t, double limit_s)
{
    int fd = wait_until(t, limit_s);

    if (fd < 0) return 1;
    close(fd);
    return 0;
}

static int cmd_kill(double t, int pid, int sig)
{
    int fd;
    double sent;

    if (pid <= 0) {
        logmsg(PROG, "kill: no pid");
        return 1;
    }
    if ((fd = wait_until(t, 300.0)) < 0) return 1;
    if (kill(pid, sig) != 0) {
        logmsg(PROG, "kill %d: %s", pid, strerror(errno));
        close(fd);
        return 1;
    }
    sent = scn_now(fd);
    close(fd);
    printf("signal %d to pid %d at scenario time %.4f s\n", sig, pid, sent);
    return 0;
}

static int cmd_pid(int truck)
{
    static char buf[4096];
    char key[32];
    const char *line, *p;

    if (read_status(buf, sizeof(buf)) != 0) {
        logmsg(PROG, "%s: %s", PDEV_WORLD, strerror(errno));
        return 1;
    }
    snprintf(key, sizeof(key), "truck %d ", truck);
    if ((line = strstr(buf, key)) == NULL || (p = strstr(line, " pid ")) == NULL) return 1;
    if (atoi(p + 5) <= 0) return 1;
    printf("%d\n", atoi(p + 5));
    return 0;
}

#define WATCH_MAX 8

/* The "truck I  src NAME ... pid P" lines of the world's status into src[] and pid[];
 * returns 1 + the highest truck number seen. */
static int parse_trucks(const char *buf, char src[][16], int *pid)
{
    const char *line = buf, *p;
    char name[16];
    int n = 0, i;

    while ((line = strstr(line, "truck ")) != NULL) {
        if (sscanf(line, "truck %d src %15s", &i, name) == 2 && i >= 0 && i < WATCH_MAX) {
            snprintf(src[i], 16, "%s", name);
            p = strstr(line, " pid ");
            pid[i] = p != NULL ? atoi(p + 5) : 0;
            if (i + 1 > n) n = i + 1;
        }
        line += 6;
    }
    return n;
}

static int cmd_watch(double t0, double t1)
{
    static char buf[4096];
    char src[WATCH_MAX][16], prev[WATCH_MAX][16];
    int pid[WATCH_MAX], prev_pid[WATCH_MAX], n, i, fd;
    double t;

    if ((fd = wait_until(t0, 300.0)) < 0) return 1;
    memset(src, 0, sizeof(src));
    memset(prev, 0, sizeof(prev));
    for (i = 0; i < WATCH_MAX; i++) prev_pid[i] = pid[i] = -1;
    while ((t = scn_now(fd)) <= t1) {
        if (read_status(buf, sizeof(buf)) != 0) break;
        n = parse_trucks(buf, src, pid);
        for (i = 0; i < n; i++) {
            if (prev_pid[i] == -1)
                printf("t %8.3f s  truck %d  src %-8s pid %d\n", t, i, src[i], pid[i]);
            else if (strcmp(src[i], prev[i]) != 0 || pid[i] != prev_pid[i])
                printf("t %8.3f s  truck %d  src %s -> %s  pid %d -> %d\n", t, i, prev[i],
                       src[i], prev_pid[i], pid[i]);
            memcpy(prev[i], src[i], sizeof(prev[i]));
            prev_pid[i] = pid[i];
        }
        fflush(stdout);
        sleep_until_ns(mono_ns() + 2000000LL);
    }
    close(fd);
    return 0;
}

static int cmd_poke(int truck, double u)
{
    char path[64];
    accel_cmd_t c;
    int fd;

    memset(&c, 0, sizeof(c));
    c.u = u;
    c.seq = 1;
    snprintf(path, sizeof(path), "%s/%d/accel", PDEV_DIR, truck);
    if ((fd = open(path, O_WRONLY)) < 0) {
        printf("open %s for writing: %s\n", path, strerror(errno));
        return 1;
    }
    if (write(fd, &c, sizeof(c)) != (ssize_t)sizeof(c)) {
        printf("write to %s: %s\n", path, strerror(errno));
        close(fd);
        return 1;
    }
    printf("write to %s: accepted\n", path);
    close(fd);
    return 0;
}

int main(int argc, char *argv[])
{
    static char buf[4096];

    if (argc >= 2 && strcmp(argv[1], "status") == 0) {
        if (read_status(buf, sizeof(buf)) != 0) {
            logmsg(PROG, "%s: %s", PDEV_WORLD, strerror(errno));
            return 1;
        }
        fputs(buf, stdout);
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "wait") == 0)
        return cmd_wait(strtod(argv[2], NULL), argc >= 4 ? strtod(argv[3], NULL) : 300.0);
    if (argc >= 3 && strcmp(argv[1], "pid") == 0) return cmd_pid(atoi(argv[2]));
    if (argc >= 3 && strcmp(argv[1], "kill") == 0)
        return cmd_kill(strtod(argv[2], NULL), argc >= 4 ? atoi(argv[3]) : 0,
                        argc >= 5 ? atoi(argv[4]) : SIGKILL);
    if (argc >= 4 && strcmp(argv[1], "poke") == 0)
        return cmd_poke(atoi(argv[2]), strtod(argv[3], NULL));
    if (argc >= 4 && strcmp(argv[1], "watch") == 0)
        return cmd_watch(strtod(argv[2], NULL), strtod(argv[3], NULL));
    fprintf(stderr, "usage: platoonctl status | wait T [limit_s] | pid I | kill T PID [SIG] | "
                    "poke I U | watch T0 T1\n");
    return 2;
}
