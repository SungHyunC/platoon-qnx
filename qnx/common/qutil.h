/*
 * qutil.h - small helpers shared by the QNX programs (QNX only).
 *
 * mono_ns, logmsg, parse_ids, drop_privileges, fifo_attr and self_fifo are reused
 * from SpotOn (qnx/common/qutil.[ch], same author); the periodic pulse timer and the
 * sporadic-scheduling helpers are new.
 */
#ifndef PL_QUTIL_H
#define PL_QUTIL_H

#include <pthread.h>
#include <stdint.h>
#include <time.h>
#include <sys/types.h>

/* CLOCK_MONOTONIC in nanoseconds. Every time in the QNX programs comes from here. */
int64_t mono_ns(void);

/* The same clock in seconds: the time base of the core code on QNX. */
double mono_s(void);

/* Message to stderr with the program name, like "world: text". */
void logmsg(const char *prog, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* Parse "uid:gid" (numbers). Returns 0, or -1 if the text is malformed. */
int parse_ids(const char *text, uid_t *uid, gid_t *gid);

/*
 * Give up root: keep only the listed procmgr abilities for the new non-root
 * identity (list ends with -1; may be just -1), then set group and user.
 * Returns 0 on success, -1 with errno set otherwise. A no-op when not root.
 */
int drop_privileges(uid_t uid, gid_t gid, const int *abilities);

/* Thread attributes for an explicitly scheduled SCHED_FIFO thread. Returns 0 or an
 * errno value. */
int fifo_attr(pthread_attr_t *attr, int prio);

/* Make the calling thread SCHED_FIFO at prio. Returns 0 or an errno value. */
int self_fifo(int prio);

/* Start a SCHED_FIFO thread. Returns 0 or an errno value. */
int start_fifo(pthread_t *th, int prio, void *(*fn)(void *), void *arg);

/*
 * Make the calling thread SCHED_SPORADIC: priority prio while it has budget left
 * (budget_ms of CPU time per period_ms), low_prio after that. Returns 0 or an errno
 * value.
 */
int self_sporadic(int prio, int low_prio, double budget_ms, double period_ms, int max_repl);

/*
 * Periodic pulse timer on a channel of its own: a pulse of priority `prio` every
 * period_ns, the first one at first_abs_ns (CLOCK_MONOTONIC, absolute). One thread
 * waits on it with ptimer_wait().
 */
typedef struct {
    int     chid, coid;
    timer_t timer;
    int64_t period_ns;
} ptimer_t;

int ptimer_start(ptimer_t *pt, int prio, int64_t first_abs_ns, int64_t period_ns);

/* Block until the next pulse. Returns mono_ns() at wake-up, or -1 on error. A thread
 * that was held up may find several pulses waiting; callers decide from the time
 * whether a tick is due. */
int64_t ptimer_wait(ptimer_t *pt);

/* Sleep until an absolute CLOCK_MONOTONIC time. */
void sleep_until_ns(int64_t abs_ns);

/* ns -> timespec */
void ns_to_timespec(int64_t ns, struct timespec *ts);

#endif /* PL_QUTIL_H */
