/*
 * deadman.c - an actuator that one process drives, and that goes to its safe state the
 * moment that process dies. A QNX 8.0 resource manager in one file: the code of
 * docs/CODELAB.md.
 *
 * It is a small version of what the platoon's world does for each truck
 * (qnx/world/world.c):
 *
 *   /dev/codelab/actuator  write a number, as text ("0.5"): the command. Mode 0200,
 *                          owned by the uid given with -u: only that user (and root)
 *                          may open it, and only for writing.
 *                          The first connection that writes becomes the writer. A write
 *                          on any other connection fails with EBUSY, even root's.
 *   /dev/codelab/state     read it: the command, who set it, the writer's pid, the
 *                          counters and the last events.
 *
 * Dead-man: when the writer's connection closes (the writer exited, crashed or was
 * killed), io_close_ocb() puts the actuator in its safe state at once. When the writer
 * is alive but silent for longer than the watchdog (-w ms), a pulse timer does the same.
 *
 * Build (QNX SDP 8.0):  qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -o deadman deadman.c -lm
 * Run (as root: it attaches paths under /dev):  deadman [-u owner_uid] [-w watchdog_ms] &
 */
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define SAFE_CMD 0.0 /* what the actuator gets when nobody drives it (think: brake) */
#define NEVENTS 6

static iofunc_attr_t attr_act, attr_state;
static iofunc_ocb_t *writer; /* the connection that drives the actuator, or NULL */
static pid_t writer_pid;
static double cmd = SAFE_CMD;
static const char *source = "nobody yet (safe state)";
static uint64_t last_write_ns, watchdog_ns = 500000000ull;
static unsigned writes, refused, nevents;
static int silent;
static char events[NEVENTS][96];

static uint64_t now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* a line for the state file's event list, with the time since boot */
static void event(const char *fmt, ...)
{
    char *e = events[nevents++ % NEVENTS];
    int n = snprintf(e, sizeof(events[0]), "%12.3f s  ", (double)now_ns() / 1e9);
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(e + n, sizeof(events[0]) - (size_t)n, fmt, ap);
    va_end(ap);
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, iofunc_ocb_t *ocb)
{
    char text[32];
    char *end;
    size_t nbytes;
    double v;
    int status;

    /* the default checks: opened for writing? */
    if ((status = iofunc_write_verify(ctp, msg, ocb, NULL)) != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (ocb->attr != &attr_act) return EBADF;
    if (writer != NULL && writer != ocb) {
        /* another connection drives the actuator: one writer only, whoever asks */
        refused++;
        event("write from pid %d refused: EBUSY", ctp->info.pid);
        return EBUSY;
    }
    nbytes = (size_t)_IO_WRITE_GET_NBYTES(msg);
    if (nbytes == 0 || nbytes >= sizeof(text)) return EINVAL;
    if (resmgr_msgread(ctp, text, nbytes, sizeof(msg->i)) != (ssize_t)nbytes) return EIO;
    text[nbytes] = '\0';
    v = strtod(text, &end);
    if (end == text || !isfinite(v)) return EINVAL;
    if (writer == NULL) {
        writer = ocb;
        writer_pid = ctp->info.pid;
        event("pid %d is the writer", writer_pid);
    }
    cmd = v;
    source = "the writer";
    last_write_ns = now_ns();
    silent = 0;
    writes++;
    _IO_SET_WRITE_NBYTES(ctp, nbytes);
    return _RESMGR_NPARTS(0);
}

static int io_close_ocb(resmgr_context_t *ctp, void *reserved, iofunc_ocb_t *ocb)
{
    if (ocb == writer) {
        /* The writer's connection is gone: it closed the file, exited, crashed or was
         * killed (the kernel closes the connections of a process that dies, and the
         * resource manager gets this call). Nobody drives the actuator: safe state, now,
         * without waiting for the watchdog. */
        writer = NULL;
        cmd = SAFE_CMD;
        source = "dead-man: the writer's connection closed";
        event("writer pid %d gone: safe state", writer_pid);
        writer_pid = 0;
    }
    return iofunc_close_ocb_default(ctp, reserved, ocb);
}

/* every 50 ms, in the same thread as the I/O handlers: no locks needed */
static int watchdog(message_context_t *ctp, int code, unsigned flags, void *handle)
{
    (void)ctp, (void)code, (void)flags, (void)handle;
    if (writer != NULL && !silent && now_ns() - last_write_ns > watchdog_ns) {
        /* the writer is alive (its connection is open) but has stopped commanding */
        silent = 1;
        cmd = SAFE_CMD;
        source = "dead-man: the writer is silent (watchdog)";
        event("writer pid %d silent for %.0f ms: safe state", writer_pid,
              (double)watchdog_ns / 1e6);
    }
    return 0;
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb)
{
    static char text[1024];
    size_t len, off, n;
    unsigned i, first;
    int status;

    if ((status = iofunc_read_verify(ctp, msg, ocb, NULL)) != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (ocb->attr != &attr_state) return EBADF;
    if (ocb->offset == 0) {
        /* a new read from the start: a fresh snapshot */
        len = (size_t)snprintf(text, sizeof(text),
                               "command %.2f, set by %s\n"
                               "writer pid %d, writes %u, refused %u\n"
                               "last events:\n",
                               cmd, source, (int)writer_pid, writes, refused);
        first = nevents > NEVENTS ? nevents - NEVENTS : 0;
        for (i = first; i < nevents && len < sizeof(text); i++)
            len += (size_t)snprintf(text + len, sizeof(text) - len, "  %s\n",
                                    events[i % NEVENTS]);
    }
    len = strlen(text);
    off = (size_t)ocb->offset;
    n = off >= len ? 0 : len - off;
    if (n > (size_t)_IO_READ_GET_NBYTES(msg)) n = (size_t)_IO_READ_GET_NBYTES(msg);
    ocb->offset += (off_t)n;
    _IO_SET_READ_NBYTES(ctp, n);
    if (n == 0) return _RESMGR_NPARTS(0); /* end of file */
    return _RESMGR_PTR(ctp, text + off, n);
}

int main(int argc, char *argv[])
{
    static resmgr_connect_funcs_t cf;
    static resmgr_io_funcs_t iof;
    resmgr_attr_t rattr;
    dispatch_t *dpp;
    dispatch_context_t *ctp;
    struct sigevent ev;
    struct itimerspec its;
    timer_t timer;
    uid_t owner = 0;
    int opt, code, coid;

    while ((opt = getopt(argc, argv, "u:w:")) != -1) {
        switch (opt) {
        case 'u': owner = (uid_t)strtoul(optarg, NULL, 10); break;
        case 'w': watchdog_ns = strtoull(optarg, NULL, 10) * 1000000ull; break;
        default:
            fprintf(stderr, "usage: deadman [-u owner_uid] [-w watchdog_ms]\n");
            return EXIT_FAILURE;
        }
    }

    /* 1. the dispatch loop and the default handlers, with our read, write, close_ocb */
    if ((dpp = dispatch_create()) == NULL) {
        perror("dispatch_create");
        return EXIT_FAILURE;
    }
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 1024;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &iof);
    iof.read = io_read;
    iof.write = io_write;
    iof.close_ocb = io_close_ocb;

    /* 2. the paths: the actuator for its owner only and write-only, the state for all */
    iofunc_attr_init(&attr_act, S_IFNAM | 0200, NULL, NULL);
    attr_act.uid = owner;
    iofunc_attr_init(&attr_state, S_IFNAM | 0444, NULL, NULL);
    if (resmgr_attach(dpp, &rattr, "/dev/codelab/actuator", _FTYPE_ANY, 0, &cf, &iof,
                      &attr_act) == -1 ||
        resmgr_attach(dpp, &rattr, "/dev/codelab/state", _FTYPE_ANY, 0, &cf, &iof,
                      &attr_state) == -1) {
        perror("resmgr_attach");
        return EXIT_FAILURE;
    }

    /* 3. the watchdog: a timer that sends a pulse to our own channel every 50 ms */
    if ((code = pulse_attach(dpp, MSG_FLAG_ALLOC_PULSE, 0, watchdog, NULL)) == -1 ||
        (coid = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL)) == -1) {
        perror("pulse_attach / message_connect");
        return EXIT_FAILURE;
    }
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, code, 0);
    if (timer_create(CLOCK_MONOTONIC, &ev, &timer) == -1) {
        perror("timer_create");
        return EXIT_FAILURE;
    }
    its.it_value.tv_sec = 0;
    its.it_value.tv_nsec = 50000000;
    its.it_interval = its.it_value;
    if (timer_settime(timer, 0, &its, NULL) == -1) {
        perror("timer_settime");
        return EXIT_FAILURE;
    }

    printf("deadman: /dev/codelab/actuator (owner uid %u, mode 0200), /dev/codelab/state; "
           "watchdog %.0f ms\n", (unsigned)owner, (double)watchdog_ns / 1e6);
    fflush(stdout);

    /* 4. serve: every message (open, write, read, close, pulse) in this one thread */
    ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) {
            perror("dispatch_block");
            return EXIT_FAILURE;
        }
        dispatch_handler(ctp);
    }
}
