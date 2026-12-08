/*
 * platoonctl - small guest-side helper for runs and fault injection (QNX only).
 *
 *   platoonctl status            the world's status (same as cat /dev/platoon/world)
 *   platoonctl wait T [limit_s]  block until the scenario time is T seconds (reads the
 *                                lead's sensor device every millisecond); exit 1 if the
 *                                limit passes first (default 300 s)
 *   platoonctl pid I             pid of the process that drives truck I's actuator
 *
 * A fault at a scenario time is then a shell line on the guest, for example
 *     platoonctl wait 30 && kill -9 $(platoonctl pid 2)
 */
#include <errno.h>
#include <fcntl.h>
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

static int cmd_wait(double t, double limit_s)
{
    char path[64];
    int64_t end = mono_ns() + (int64_t)(limit_s * 1e9);
    int fd;

    snprintf(path, sizeof(path), "%s/0/sensor", PDEV_DIR);
    while ((fd = open(path, O_RDONLY)) < 0) {
        if (mono_ns() > end) return 1;
        sleep_until_ns(mono_ns() + 100000000LL);
    }
    for (;;) {
        sensor_view_t sv;

        if (read(fd, &sv, sizeof(sv)) == (ssize_t)sizeof(sv) && sv.t_scn > -999.0 &&
            sv.t_scn + (mono_s() - sv.t) >= t)
            break;
        if (mono_ns() > end) {
            close(fd);
            return 1;
        }
        sleep_until_ns(mono_ns() + 1000000LL);
    }
    close(fd);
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
    fprintf(stderr, "usage: platoonctl status | wait T [limit_s] | pid I\n");
    return 2;
}
