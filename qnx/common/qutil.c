/* qutil.c - see qutil.h. QNX only. */
#include "qutil.h"

#include <errno.h>
#include <grp.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <sys/siginfo.h>

int64_t mono_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

double mono_s(void)
{
    return (double)mono_ns() * 1e-9;
}

void ns_to_timespec(int64_t ns, struct timespec *ts)
{
    ts->tv_sec = (time_t)(ns / 1000000000LL);
    ts->tv_nsec = (long)(ns % 1000000000LL);
}

void logmsg(const char *prog, const char *fmt, ...)
{
    char line[512];
    va_list ap;
    int n, m;

    /* One write() per line: the programs share one log file under slm, and lines
     * written piecewise by several processes at once would be interleaved. */
    n = snprintf(line, sizeof(line), "%s: ", prog);
    if (n < 0) return;
    va_start(ap, fmt);
    m = vsnprintf(line + n, sizeof(line) - (size_t)n - 1, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;
    n += m;
    if (n > (int)sizeof(line) - 2) n = (int)sizeof(line) - 2;
    line[n++] = '\n';
    (void)!write(STDERR_FILENO, line, (size_t)n);
}

int parse_ids(const char *text, uid_t *uid, gid_t *gid)
{
    char *end;
    long u, g;

    u = strtol(text, &end, 10);
    if (end == text || *end != ':') return -1;
    text = end + 1;
    g = strtol(text, &end, 10);
    if (end == text || *end != '\0' || u < 0 || g < 0) return -1;
    *uid = (uid_t)u;
    *gid = (gid_t)g;
    return 0;
}

int drop_privileges(uid_t uid, gid_t gid, const int *abilities)
{
    int i;

    if (geteuid() != 0) return 0;

    /* Abilities are allowed for the non-root identity first; setuid() itself needs
     * PROCMGR_AID_SETUID, so nothing is denied for root before the switch. */
    for (i = 0; abilities != NULL && abilities[i] >= 0; i++) {
        int rc = procmgr_ability(0,
                                 PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW | (unsigned)abilities[i],
                                 PROCMGR_AID_EOL);
        if (rc != EOK) {
            errno = rc;
            return -1;
        }
    }
    if (setgroups(1, &gid) != 0) return -1;
    if (setgid(gid) != 0) return -1;
    if (setuid(uid) != 0) return -1;
    return 0;
}

int fifo_attr(pthread_attr_t *attr, int prio)
{
    struct sched_param sp = { 0 };
    int rc;

    if ((rc = pthread_attr_init(attr)) != 0) return rc;
    if ((rc = pthread_attr_setinheritsched(attr, PTHREAD_EXPLICIT_SCHED)) != 0) return rc;
    if ((rc = pthread_attr_setschedpolicy(attr, SCHED_FIFO)) != 0) return rc;
    sp.sched_priority = prio;
    return pthread_attr_setschedparam(attr, &sp);
}

int self_fifo(int prio)
{
    struct sched_param sp = { 0 };

    sp.sched_priority = prio;
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
}

int start_fifo(pthread_t *th, int prio, void *(*fn)(void *), void *arg)
{
    pthread_attr_t attr;
    int rc = fifo_attr(&attr, prio);

    if (rc != 0) return rc;
    rc = pthread_create(th, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return rc;
}

static void ms_to_timespec(double ms, struct timespec *ts)
{
    ns_to_timespec((int64_t)(ms * 1e6 + 0.5), ts);
}

int self_sporadic(int prio, int low_prio, double budget_ms, double period_ms, int max_repl)
{
    struct sched_param sp;

    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = prio;
    sp.sched_ss_low_priority = low_prio;
    sp.sched_ss_max_repl = max_repl;
    ms_to_timespec(period_ms, &sp.sched_ss_repl_period);
    ms_to_timespec(budget_ms, &sp.sched_ss_init_budget);
    return pthread_setschedparam(pthread_self(), SCHED_SPORADIC, &sp);
}

int ptimer_start(ptimer_t *pt, int prio, int64_t first_abs_ns, int64_t period_ns)
{
    struct sigevent ev;
    struct itimerspec its;

    memset(pt, 0, sizeof(*pt));
    pt->chid = ChannelCreate(_NTO_CHF_PRIVATE);
    if (pt->chid == -1) return -1;
    pt->coid = ConnectAttach(0, 0, pt->chid, _NTO_SIDE_CHANNEL, 0);
    if (pt->coid == -1) return -1;
    SIGEV_PULSE_INIT(&ev, pt->coid, prio, _PULSE_CODE_MINAVAIL, 0);
    if (timer_create(CLOCK_MONOTONIC, &ev, &pt->timer) == -1) return -1;
    ns_to_timespec(first_abs_ns, &its.it_value);
    ns_to_timespec(period_ns, &its.it_interval);
    pt->period_ns = period_ns;
    return timer_settime(pt->timer, TIMER_ABSTIME, &its, NULL);
}

int64_t ptimer_wait(ptimer_t *pt)
{
    struct _pulse pulse;

    while (MsgReceivePulse(pt->chid, &pulse, sizeof(pulse), NULL) == -1) {
        if (errno != EINTR) return -1;
    }
    return mono_ns();
}

void sleep_until_ns(int64_t abs_ns)
{
    struct timespec ts;

    ns_to_timespec(abs_ns, &ts);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) continue;
}
