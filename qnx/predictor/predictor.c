/*
 * predictor.c - the learned predictor on QNX 8.0. It estimates the predecessor's
 * desired acceleration now from the beacons a follower has received
 * (ff_estimate(FF_MLP) in core/ff.c; the weights are core/mlp_weights.h, trained on
 * the host by host/platoon/train.py).
 *
 * It is kept away from the control path in three ways:
 *
 *   - Its channel is created with _NTO_CHF_FIXED_PRIORITY: a request from a truck at
 *     priority 55 does not lift the predictor to 55 (no priority inheritance).
 *   - Its thread is SCHED_SPORADIC: prio.pred while it has budget left (pred.budget_ms
 *     of CPU time per pred.period_ms), prio.pred_low after that.
 *   - The controller does not send to it: a thread of the truck does (MsgSend, no
 *     timeout), and the controller waits for that thread's answer on a condition
 *     variable, at most ff.pred_timeout_s (qnx/truck/truck.c: pred_call, pred_thread).
 *     It checks that the answer is in [ff.u_lo, ff.u_hi]; otherwise it uses its
 *     fallback estimator. The supervisor never sees the prediction.
 *     (A TimerTimeout on the controller's own MsgSend was not enough: when the
 *     predictor had received a request and then got no CPU, because a load above it
 *     ran on every CPU, the controller was released only when the predictor ran again.
 *     Experiment P4 found it; qnx/tools/replytimeout.c reproduces it.)
 *
 * Usage: predictor [-c platoon.conf] [-U uid:gid] [-S stall_ms]
 *   -S  fault injection: busy-wait this long before every answer
 */
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "../../core/conf.h"
#include "../../core/ff.h"
#include "../../core/mlp.h"
#include "../../core/params.h"
#include "../../core/ptypes.h"
#include "../common/pdev.h"
#include "../common/qutil.h"

#define PROG         "predictor"
#define CONF_DEFAULT "/data/platoon/platoon.conf"

typedef union {
    uint16_t      type;
    struct _pulse pulse;
    pred_req_t    req;
} pred_msg_t;

int main(int argc, char *argv[])
{
    static conf_t conf;
    static pl_params_t P;
    static pred_msg_t msg;
    const char *conf_path = CONF_DEFAULT;
    uid_t uid = getuid();
    gid_t gid = getgid();
    int drop = 0, opt, chid, prio, low, max_repl, rc;
    double budget_ms, period_ms, stall_ms = 0.0;
    char err[160];
    dispatch_t *dpp;
    name_attach_t *att;
    uint32_t served = 0;
    const int no_abilities[] = { -1 };

    while ((opt = getopt(argc, argv, "c:U:S:")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'U':
            if (parse_ids(optarg, &uid, &gid) != 0) {
                logmsg(PROG, "-U needs uid:gid");
                return EXIT_FAILURE;
            }
            drop = 1;
            break;
        case 'S': stall_ms = strtod(optarg, NULL); break;
        default:
            fprintf(stderr, "usage: predictor [-c platoon.conf] [-U uid:gid] [-S stall_ms]\n");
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
    prio = (int)conf_long(&conf, "prio.pred", 12);
    low = (int)conf_long(&conf, "prio.pred_low", 6);
    budget_ms = conf_double(&conf, "pred.budget_ms", 2.0);
    period_ms = conf_double(&conf, "pred.period_ms", 10.0);
    max_repl = (int)conf_long(&conf, "pred.max_repl", 8);
    signal(SIGTERM, SIG_DFL);

    /* Our own channel (see above), then the name on it. */
    if ((chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY | _NTO_CHF_DISCONNECT)) == -1 ||
        (dpp = dispatch_create_channel(chid, DISPATCH_FLAG_NOLOCK)) == NULL ||
        (att = name_attach(dpp, PRED_NAME, 0)) == NULL) {
        logmsg(PROG, "channel %s: %s", PRED_NAME, strerror(errno));
        return EXIT_FAILURE;
    }
    if (drop && drop_privileges(uid, gid, no_abilities) != 0) {
        logmsg(PROG, "cannot drop privileges: %s", strerror(errno));
        return EXIT_FAILURE;
    }
    if ((rc = self_sporadic(prio, low, budget_ms, period_ms, max_repl)) != 0) {
        logmsg(PROG, "SCHED_SPORADIC: %s", strerror(rc));
        return EXIT_FAILURE;
    }
    logmsg(PROG, "ready: %s, SCHED_SPORADIC %d/%d with %.1f ms per %.1f ms, model %08x%s, "
                 "uid %d",
           PRED_NAME, prio, low, budget_ms, period_ms, (unsigned)mlp_model_id(),
           mlp_trained() ? "" : " (untrained placeholder: answers like zoh)", (int)getuid());

    for (;;) {
        struct _msg_info info;
        rcvid_t rcvid = MsgReceive(att->chid, &msg, sizeof(msg), &info);
        pred_rep_t rep;
        int64_t t0;

        if (rcvid == -1) continue;
        if (rcvid == 0) { /* pulse */
            if (msg.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(msg.pulse.scoid);
            continue;
        }
        if (msg.type == _IO_CONNECT) { /* name_open() of a controller */
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (msg.type != PRED_REQ || (size_t)info.msglen < sizeof(pred_req_t)) {
            MsgError(rcvid, ENOSYS);
            continue;
        }
        t0 = mono_ns();
        if (stall_ms > 0.0) {
            int64_t end = t0 + (int64_t)(stall_ms * 1e6);

            while (mono_ns() < end) continue;
        }
        memset(&rep, 0, sizeof(rep));
        rep.model_id = mlp_model_id();
        rep.ok = ff_estimate(FF_MLP, &P.ff, &msg.req.hist, msg.req.now, &rep.u);
        rep.busy_us = (double)(mono_ns() - t0) * 1e-3;
        /* fails harmlessly if the truck has gone meanwhile */
        MsgReply(rcvid, EOK, &rep, sizeof(rep));
        served++;
    }
}
