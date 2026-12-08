/*
 * test_core.c - host unit tests of the pure C core (vehicle model, controller,
 * supervisor, feedforward estimators, link model, scenario, beacon, configuration,
 * world). Build and run: make -C tests test
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../core/beacon.h"
#include "../core/cacc.h"
#include "../core/conf.h"
#include "../core/ff.h"
#include "../core/linkmodel.h"
#include "../core/params.h"
#include "../core/ptypes.h"
#include "../core/scenario.h"
#include "../core/supervisor.h"
#include "../core/truck_core.h"
#include "../core/vehicle.h"
#include "../core/world_core.h"

static int failures, checks;

#define CHECK(cond, ...)                                                                         \
    do {                                                                                         \
        checks++;                                                                                \
        if (!(cond)) {                                                                           \
            failures++;                                                                          \
            printf("  FAIL %s:%d: ", __FILE__, __LINE__);                                         \
            printf(__VA_ARGS__);                                                                 \
            printf("\n");                                                                        \
        }                                                                                        \
    } while (0)
#define NEAR(a, b, tol) (fabs((a) - (b)) <= (tol))

/* ---- vehicle ----------------------------------------------------------------- */

static void test_vehicle(void)
{
    veh_param_t p = { 16.5, 0.5, -4.0, 1.0 };
    veh_state_t x;
    int k;

    veh_init(&x, 0.0, 20.0);
    for (k = 0; k < 500; k++) veh_step(&x, &p, -2.0, 0.001); /* 0.5 s = tau */
    CHECK(NEAR(x.a, -2.0 * (1.0 - exp(-1.0)), 1e-3), "first-order lag: a(tau) = %f", x.a);

    veh_init(&x, 0.0, 20.0);
    for (k = 0; k < 3000; k++) veh_step(&x, &p, -10.0, 0.001);
    CHECK(x.a >= -4.0 - 1e-9, "braking clipped to a_min: %f", x.a);

    veh_init(&x, 0.0, 1.0);
    for (k = 0; k < 5000; k++) veh_step(&x, &p, -4.0, 0.001);
    CHECK(x.v == 0.0 && x.a == 0.0, "stands still under braking: v %f a %f", x.v, x.a);
    {
        double s = x.s;

        for (k = 0; k < 1000; k++) veh_step(&x, &p, -4.0, 0.001);
        CHECK(x.s == s, "does not roll back");
    }
    veh_init(&x, 0.0, 10.0);
    for (k = 0; k < 10000; k++) veh_step(&x, &p, 0.0, 0.001);
    CHECK(NEAR(x.s, 100.0, 1e-6) && NEAR(x.v, 10.0, 1e-9), "cruise: s %f", x.s);
}

/* ---- controller ---------------------------------------------------------------- */

static cacc_param_t cparam(void)
{
    cacc_param_t p = { 0.8, 1.6, 5.0, 0.2, 0.7, 0.2, 0.7, 0.1, 30.0, 0.5, -4.5, 1.0 };

    return p;
}

static void test_cacc(void)
{
    cacc_param_t p = cparam();
    cacc_state_t st;
    cacc_in_t in;
    double u;
    int k;

    cacc_init(&st, &p, MODE_CACC);
    memset(&in, 0, sizeof(in));
    in.mode = MODE_CACC;
    in.target = 1;
    in.v_mps = 20.0;
    in.gap_m = 5.0 + 0.8 * 20.0;
    for (k = 0; k < 100; k++) u = cacc_step(&st, &p, &in, 0.01);
    CHECK(NEAR(u, 0.0, 1e-9), "equilibrium: u %f", u);

    in.ff_valid = 1;
    in.ff_u = -2.0;
    for (k = 0; k < 500; k++) u = cacc_step(&st, &p, &in, 0.01);
    CHECK(NEAR(u, -2.0, 0.01), "feedforward passes in CACC: u %f", u);

    in.mode = MODE_ACC;
    cacc_init(&st, &p, MODE_ACC);
    in.gap_m = 5.0 + 1.6 * 20.0;
    for (k = 0; k < 500; k++) u = cacc_step(&st, &p, &in, 0.01);
    CHECK(NEAR(u, 0.0, 1e-6), "feedforward ignored in ACC: u %f", u);

    cacc_init(&st, &p, MODE_CACC);
    in.mode = MODE_CACC;
    in.ff_valid = 0;
    in.gap_m = 40.0;
    for (k = 0; k < 50; k++) u = cacc_step(&st, &p, &in, 0.01);
    CHECK(u > 0.0, "gap too long: accelerate (u %f)", u);

    in.have_applied = 1;
    in.u_applied = -4.5;
    u = cacc_step(&st, &p, &in, 0.01);
    CHECK(u < -4.0, "continues from the applied command (u %f)", u);

    /* mode change: the time gap reference moves at h_rate */
    cacc_init(&st, &p, MODE_CACC);
    st.started = 1;
    in.have_applied = 0;
    in.mode = MODE_ACC;
    for (k = 0; k < 100; k++) cacc_step(&st, &p, &in, 0.01);
    CHECK(NEAR(st.h_ref, 0.9, 1e-6), "h_ref after 1 s: %f", st.h_ref);

    /* no target: speed limiter only */
    cacc_init(&st, &p, MODE_CACC);
    in.target = 0;
    in.v_mps = 31.0;
    u = cacc_step(&st, &p, &in, 0.01);
    CHECK(u < 0.0, "above v_set without a target: slow down (u %f)", u);
}

/* ---- supervisor ----------------------------------------------------------------- */

static sup_param_t sparam(void)
{
    sup_param_t p;

    memset(&p, 0, sizeof(p));
    p.enabled = 1;
    p.cacc_allowed = 1;
    p.t_r_s = 0.6;
    p.d_min_m = 2.0;
    p.trigger_m = 0.0;
    p.warn_m = 3.0;
    p.release_m = 1.0;
    p.b_self = 4.5;
    p.b_pred = 4.5;
    p.a_min = -4.5;
    p.a_max = 1.0;
    p.v2v_stale_s = 0.5;
    p.v2v_recover_s = 1.0;
    p.radar_stale_s = 0.2;
    p.ctrl_stale_s = 0.05;
    p.emerg_decel = 3.0;
    p.fb_kp = 0.2;
    p.fb_kd = 0.7;
    p.fb_h_s = 1.6;
    p.fb_d0_m = 5.0;
    p.fb_a_max = 0.3;
    p.fb_e_brake = 1.0;
    return p;
}

static sup_in_t sin_ok(double now, double gap, double u)
{
    sup_in_t in;

    memset(&in, 0, sizeof(in));
    in.now = now;
    in.radar_ok = 1;
    in.radar_age = 0.01;
    in.target = 1;
    in.gap_m = gap;
    in.v_mps = 20.0;
    in.beacon_age = 0.05;
    in.ctrl_ok = 1;
    in.ctrl_age = 0.005;
    in.u_ctrl = u;
    return in;
}

static void test_supervisor(void)
{
    sup_param_t p = sparam();
    sup_state_t st;
    sup_in_t in;
    sup_out_t out;
    double d;

    /* equal speeds and brakes: d_safe = d_min + v t_r */
    d = sup_safe_distance(&p, 20.0, 0.0, 20.0);
    CHECK(NEAR(d, 2.0 + 20.0 * 0.6, 1e-9), "d_safe homogeneous: %f", d);
    p.b_pred = 4.0;
    d = sup_safe_distance(&p, 20.0, 0.0, 20.0);
    CHECK(d < 2.0 + 12.0, "stronger own brakes shorten d_safe: %f", d);
    p.b_pred = 6.0;
    d = sup_safe_distance(&p, 20.0, 0.0, 20.0);
    CHECK(d > 2.0 + 12.0 + 10.0, "weaker own brakes lengthen d_safe: %f", d);
    p.b_pred = 4.5;
    CHECK(NEAR(sup_safe_distance(&p, 0.0, 0.0, 0.0), 2.0, 1e-12), "standstill: d_min");
    CHECK(sup_safe_distance(&p, 20.0, -3.0, 20.0) < sup_safe_distance(&p, 20.0, 0.0, 20.0) &&
              sup_safe_distance(&p, 20.0, 1.0, 20.0) > sup_safe_distance(&p, 20.0, 0.0, 20.0),
          "braking is credited, accelerating is charged");
    CHECK(NEAR(sup_safe_distance(&p, 1.0, -4.0, 0.0), 2.0 + 1.0 / 8.0, 1e-12),
          "stops within the response time");

    /* pass-through, CACC only after v2v_recover_s of fresh beacons */
    sup_init(&st);
    in = sin_ok(0.0, 30.0, 0.5);
    sup_step(&st, &p, &in, &out);
    CHECK(out.u == 0.5 && out.mode == MODE_ACC && out.ctrl_mode == MODE_ACC,
          "first tick: ACC, proposal passes (u %f mode %d)", out.u, out.mode);
    in = sin_ok(1.0, 30.0, 0.5);
    sup_step(&st, &p, &in, &out);
    CHECK(out.mode == MODE_CACC && out.cause == 0, "fresh for 1 s: CACC (mode %d)", out.mode);

    /* stale beacons: ACC at once */
    in = sin_ok(1.01, 30.0, 0.5);
    in.beacon_age = 0.6;
    sup_step(&st, &p, &in, &out);
    CHECK(out.mode == MODE_ACC && (out.cause & CAUSE_V2V_STALE), "stale: ACC (mode %d)", out.mode);
    in = sin_ok(1.02, 30.0, 0.5);
    sup_step(&st, &p, &in, &out);
    CHECK(out.mode == MODE_ACC, "fresh again but not for long: still ACC");

    /* gap below d_safe: brake, latched until d_safe + release */
    sup_init(&st);
    in = sin_ok(0.0, 12.0, 0.5); /* d_safe 14 */
    sup_step(&st, &p, &in, &out);
    CHECK(out.u == -4.5 && (out.cause & CAUSE_GAP_BRAKE) && out.margin < 0,
          "violation: full braking (u %f cause %x)", out.u, out.cause);
    in = sin_ok(0.01, 14.5, 0.5);
    sup_step(&st, &p, &in, &out);
    CHECK(out.u == -4.5, "latched below the release margin (u %f)", out.u);
    in = sin_ok(0.02, 15.5, 0.5);
    sup_step(&st, &p, &in, &out);
    CHECK(out.u == 0.0 && (out.cause & CAUSE_GAP_HOLD), "released into the hold zone (u %f)", out.u);
    in = sin_ok(0.03, 20.0, 0.5);
    sup_step(&st, &p, &in, &out);
    CHECK(out.u == 0.5 && !(out.cause & (CAUSE_GAP_HOLD | CAUSE_GAP_BRAKE)), "free again");
    in = sin_ok(0.04, 20.0, -1.0);
    in.gap_m = 15.0;
    sup_step(&st, &p, &in, &out);
    CHECK(out.u == -1.0, "braking proposals pass in the hold zone (u %f)", out.u);

    /* disabled: no gap rule (contrast runs) */
    p.enabled = 0;
    sup_init(&st);
    in = sin_ok(0.0, 5.0, 0.5);
    sup_step(&st, &p, &in, &out);
    CHECK(out.u == 0.5, "disabled: proposal passes even at 5 m");
    p.enabled = 1;

    /* radar stale: emergency */
    sup_init(&st);
    in = sin_ok(0.0, 30.0, 0.5);
    in.radar_age = 0.3;
    sup_step(&st, &p, &in, &out);
    CHECK(out.mode == MODE_EMERGENCY && out.u == -3.0 && out.cause == CAUSE_RADAR_STALE,
          "radar stale: emergency (mode %d u %f)", out.mode, out.u);

    /* controller silent or not finite: fallback law */
    sup_init(&st);
    in = sin_ok(0.0, 30.0, 0.5);
    in.ctrl_age = 0.2;
    sup_step(&st, &p, &in, &out);
    CHECK(out.mode == MODE_FALLBACK && (out.cause & CAUSE_CTRL_STALE), "stale proposal: fallback");
    CHECK(out.u <= 0.3, "fallback accelerates little (u %f)", out.u);
    in = sin_ok(0.01, 30.0, NAN);
    sup_step(&st, &p, &in, &out);
    CHECK(out.mode == MODE_FALLBACK && (out.cause & CAUSE_CTRL_BAD) && isfinite(out.u),
          "NaN proposal: fallback");
    in = sin_ok(0.02, 30.0, 9.0);
    sup_step(&st, &p, &in, &out);
    CHECK(out.u == 1.0 && (out.cause & CAUSE_CLAMP), "clipped to a_max (u %f)", out.u);
}

/* ---- feedforward estimators ------------------------------------------------------- */

static void test_ff(void)
{
    ff_param_t p = { 1.0, 0.5, -6.0, 2.0, 4.0, 1e-4 };
    ff_hist_t h;
    ff_sample_t s;
    double u;
    int k;

    ff_hist_clear(&h);
    CHECK(!ff_estimate(FF_ZOH, &p, &h, 0.0, &u), "empty history: no estimate");
    /* a ramp u = -2 t, beacons every 50 ms, pushed out of order */
    for (k = 9; k >= 0; k--) {
        s.t = 0.05 * k;
        s.u = -2.0 * s.t;
        s.a = s.u;
        s.v = 20.0;
        ff_hist_push(&h, &s);
    }
    CHECK(h.n == 10 && h.s[0].t == 0.45 && h.s[9].t == 0.0, "history ordered newest first");
    CHECK(ff_hist_push(&h, &h.s[3]) == 0 && h.n == 10, "duplicate ignored");
    CHECK(ff_estimate(FF_ZOH, &p, &h, 0.65, &u) && NEAR(u, -0.9, 1e-9), "ZOH: %f", u);
    CHECK(ff_estimate(FF_CA, &p, &h, 0.65, &u) && NEAR(u, -1.3, 1e-9), "CA on a ramp: %f", u);
    CHECK(ff_estimate(FF_KALMAN, &p, &h, 0.65, &u) && NEAR(u, -1.3, 0.02), "Kalman on a ramp: %f", u);
    CHECK(ff_estimate(FF_CA, &p, &h, 1.4, &u) && NEAR(u, -0.9 - 2.0 * 0.5, 1e-9),
          "extrapolation capped at max_extrap_s: %f", u);
    CHECK(!ff_estimate(FF_ZOH, &p, &h, 1.5, &u), "too old: no estimate");
    /* clamp */
    ff_hist_clear(&h);
    s.t = 0.0;
    s.u = -5.9;
    ff_hist_push(&h, &s);
    s.t = 0.05;
    s.u = -5.95;
    ff_hist_push(&h, &s);
    CHECK(ff_estimate(FF_CA, &p, &h, 0.5, &u) && u == -6.0, "clamped to u_lo: %f", u);
    /* the placeholder network predicts no change */
    CHECK(ff_estimate(FF_MLP, &p, &h, 0.1, &u) && isfinite(u), "MLP gives a finite value");
    /* history keeps the 16 newest */
    ff_hist_clear(&h);
    for (k = 0; k < 40; k++) {
        s.t = k;
        s.u = k;
        ff_hist_push(&h, &s);
    }
    CHECK(h.n == FF_HIST && h.s[0].t == 39 && h.s[FF_HIST - 1].t == 40 - FF_HIST, "ring of 16");
}

/* ---- link model ---------------------------------------------------------------------- */

static void test_link(void)
{
    link_param_t p = { 0.1, 0.02, 0.2, 0.0, 1.0, 1.0 };
    link_state_t st;
    int k, lost = 0, n = 200000, bursts = 0, in_burst = 0, ok = 1;
    double d, dmin = 1e9, dmax = -1e9;

    link_init(&st, 7, 0);
    for (k = 0; k < n; k++) {
        if (!link_decide(&st, &p, &d)) lost++;
        if (d < dmin) dmin = d;
        if (d > dmax) dmax = d;
    }
    CHECK(NEAR((double)lost / n, 0.2, 0.01), "Bernoulli loss rate %f", (double)lost / n);
    CHECK(dmin >= 0.1 && dmax <= 0.12 && dmax > 0.119, "delay in [0.1, 0.12]: %f..%f", dmin, dmax);

    /* Gilbert-Elliott: losses come in bursts of mean length 1/p_bg */
    p.loss = 0.0;
    p.ge_p_gb = 0.02;
    p.ge_p_bg = 0.25;
    p.ge_loss_bad = 1.0;
    link_init(&st, 7, 1);
    lost = 0;
    for (k = 0; k < n; k++) {
        int got = link_decide(&st, &p, &d);

        if (!got) {
            lost++;
            if (!in_burst) bursts++;
            in_burst = 1;
        } else {
            in_burst = 0;
        }
    }
    CHECK(bursts > 0 && NEAR((double)lost / bursts, 4.0, 0.3), "mean burst %f", (double)lost / bursts);
    /* same seed, same draws */
    {
        link_state_t a, b;
        double da, db;

        link_init(&a, 3, 5);
        link_init(&b, 3, 5);
        for (k = 0; k < 1000; k++)
            if (link_decide(&a, &p, &da) != link_decide(&b, &p, &db) || da != db) ok = 0;
        CHECK(ok, "repeatable");
    }
}

/* ---- scenario -------------------------------------------------------------------------- */

static void test_scenario(void)
{
    static scn_t s;

    CHECK(scn_load_text(&s, "t_s,u_mps2\n0,0\n1,-2\n3,-2\n3.5,0\n") == 0 && s.n == 4, "parse");
    CHECK(scn_u(&s, -1.0) == 0.0 && NEAR(scn_u(&s, 0.5), -1.0, 1e-12) && scn_u(&s, 2.0) == -2.0 &&
              scn_u(&s, 10.0) == 0.0,
          "interpolation");
    CHECK(scn_load_text(&s, "0,0\n1,1\n0.5,2\n") != 0, "times must increase");
    CHECK(scn_load_text(&s, "0,0\n1,x\n") != 0, "malformed value");
}

/* ---- beacon -------------------------------------------------------------------------- */

static void test_beacon(void)
{
    beacon_t b;
    uint8_t raw[sizeof(beacon_t)];

    CHECK(crc32_ieee("123456789", 9) == 0xCBF43926u, "CRC-32 check value");
    memset(&b, 0, sizeof(b));
    b.sender = 2;
    b.seq = 7;
    b.u_mps2 = -3.5f;
    beacon_seal(&b);
    CHECK(beacon_check(&b, sizeof(b), 4) == BEACON_OK, "sealed beacon passes");
    CHECK(beacon_check(&b, sizeof(b) - 1, 4) == BEACON_BAD_SIZE, "size");
    memcpy(raw, &b, sizeof(b));
    raw[36] ^= 0x01;
    CHECK(beacon_check(raw, sizeof(raw), 4) == BEACON_BAD_CRC, "corrupted value");
    CHECK(beacon_check(&b, sizeof(b), 2) == BEACON_BAD_SENDER, "sender out of range");
    memcpy(raw, &b, sizeof(b));
    raw[0] = 'X';
    CHECK(beacon_check(raw, sizeof(raw), 4) == BEACON_BAD_MAGIC, "magic");
}

/* ---- configuration and world ----------------------------------------------------------- */

static const char *CONF_TEXT =
    "run.warmup_s=1\nrun.duration_s=5\nrun.seed=3\nplatoon.n=3\n"
    "truck.length_m=16.5\ntruck.tau_s=0.5\ntruck.a_min=-4.0,-4.5,-5.0\ntruck.a_max=1.0\n"
    "init.v_mps=20\ninit.h_s=0.8\n"
    "sensor.radar_period_s=0.05\nsensor.radar_range_m=150\nsensor.sd_gap_m=0\nsensor.sd_rr_mps=0\n"
    "sensor.sd_v_mps=0\nsensor.sd_a_mps2=0\n"
    "world.dt_s=0.001\nworld.log_period_s=0.01\nworld.watchdog_s=0.1\nworld.deadman_decel=2\n"
    "ctrl.period_s=0.01\nctrl.mode=cacc\nctrl.h_cacc_s=0.8\nctrl.h_acc_s=1.6\nctrl.d0_m=5\n"
    "ctrl.kp=0.2\nctrl.kd=0.7\nctrl.kp_acc=0.2\nctrl.kd_acc=0.7\nctrl.h_rate=0.1\n"
    "ctrl.v_set_mps=30\nctrl.kv=0.5\n"
    "ff.kind=ca\nff.fallback=zoh\nff.max_age_s=1\nff.max_extrap_s=0.5\nff.u_lo=-6\nff.u_hi=2\n"
    "ff.kf_q=4\nff.kf_r=0.0001\nff.pred_timeout_s=0.002\n"
    "sup.enabled=1\nsup.period_s=0.01\nsup.phase_s=0.005\nsup.t_r_s=0.61\nsup.d_min_m=2\n"
    "sup.trigger_m=0.3\nsup.warn_m=3\nsup.release_m=1\nsup.v2v_stale_s=0.5\nsup.v2v_recover_s=1\n"
    "sup.radar_stale_s=0.2\nsup.ctrl_stale_s=0.05\nsup.emerg_decel=3\nsup.fb_kp=0.2\n"
    "sup.fb_kd=0.7\nsup.fb_h_s=1.6\nsup.fb_d0_m=5\nsup.fb_a_max=0.3\nsup.fb_e_brake=1\n"
    "v2v.period_s=0.05\nv2v.delay_s=0.02\nv2v.jitter_s=0\nv2v.loss=0\nv2v.ge_p_gb=0\n"
    "v2v.ge_p_bg=1\nv2v.ge_loss_bad=1\n";

static void test_params_world(void)
{
    static conf_t c;
    static pl_params_t P;
    static scn_t scn;
    static world_t w;
    actuator_in_t act[PL_MAX_TRUCKS];
    event_row_t ev[16];
    sup_param_t sp;
    char err[160];
    int k, n, log_due, collided = 0, deadman = 0;

    CHECK(conf_load_text(&c, CONF_TEXT) == 0, "conf text");
    CHECK(params_load(&c, &P, err, sizeof(err)) == 0, "params: %s", err);
    CHECK(P.n == 3 && P.veh[2].a_min == -5.0 && P.veh[1].length_m == 16.5 && P.ff_kind == FF_CA,
          "per-truck lists and names");
    params_sup_for(&P, 1, &sp);
    CHECK(sp.b_self == 4.5 && sp.b_pred == 4.0 && sp.a_min == -4.5, "supervisor of truck 1");

    {
        static conf_t c2;

        conf_load_text(&c2, "platoon.n=3\n");
        CHECK(params_load(&c2, &P, err, sizeof(err)) != 0, "missing keys are an error");
        params_load(&c, &P, err, sizeof(err));
    }

    scn_load_text(&scn, "0,0\n");
    world_init(&w, &P, &scn, 0.0);
    CHECK(NEAR(veh_gap(&w.x[0], &P.veh[0], &w.x[1]), 5.0 + 0.8 * 20.0, 1e-9), "initial gap");

    /* nobody connected: the world waits; followers hold their speed */
    memset(act, 0, sizeof(act));
    for (k = 1; k <= 500; k++) world_step(&w, k * 0.001, act, ev, 16, &log_due);
    CHECK(w.run == RUN_WAIT && w.x[1].v == 20.0 && w.src[1] == SRC_NONE, "waiting");

    /* connected trucks command 0 -> warm-up, then the run starts */
    for (k = 1; k < 3; k++) {
        act[k].connected = 1;
        act[k].u = 0.0;
    }
    for (k = 501; k <= 2000; k++) {
        act[1].t_u = act[2].t_u = k * 0.001;
        world_step(&w, k * 0.001, act, ev, 16, &log_due);
    }
    CHECK(w.run == RUN_ACTIVE, "run started after the warm-up");

    /* truck 2 goes silent: watchdog dead-man; truck 1 brakes into... nothing; then
     * truck 2 accelerates into truck 1: collision */
    for (k = 2001; k <= 2300; k++) {
        act[1].t_u = k * 0.001;
        n = world_step(&w, k * 0.001, act, ev, 16, &log_due);
        while (n-- > 0)
            if (strcmp(ev[n].what, "deadman_watchdog") == 0) deadman = 1;
    }
    CHECK(deadman && w.src[2] == SRC_WATCHDOG && w.u[2] == -2.0, "watchdog dead-man");
    act[2].t_u = 2.3;
    act[2].u = 1.0;
    act[1].u = -4.5;
    for (k = 2301; k <= 12000 && !collided; k++) {
        act[1].t_u = act[2].t_u = k * 0.001;
        n = world_step(&w, k * 0.001, act, ev, 16, &log_due);
        while (n-- > 0)
            if (strcmp(ev[n].what, "collision") == 0) collided = 1;
    }
    CHECK(collided && w.collided[2] && veh_gap(&w.x[1], &P.veh[1], &w.x[2]) >= -1e-9,
          "collision detected and the trucks do not overlap");
    act[2].gone = 1;
    world_step(&w, 12.001, act, ev, 16, &log_due);
    CHECK(w.src[2] == SRC_GONE && w.u[2] == -2.0, "closed actuator: dead-man");
}

/* ---- truck core: a stale controller hands over to the fallback law ---------------------- */

static void test_truck_core(void)
{
    static conf_t c;
    static pl_params_t P;
    truck_core_t tc;
    sensor_view_t sv;
    ff_hist_t h;
    proposal_t prop;
    sup_out_t out;
    char err[160];

    conf_load_text(&c, CONF_TEXT);
    params_load(&c, &P, err, sizeof(err));
    truck_core_init(&tc, &P, 1);
    memset(&sv, 0, sizeof(sv));
    sv.radar_seq = 1;
    sv.radar_t = 0.99;
    sv.target = 1;
    sv.v = 20.0;
    sv.gap = 21.0;
    ff_hist_clear(&h);
    prop = truck_ctrl_tick(&tc, 1.0, &sv, MODE_CACC, &h, 1, 50.0, 0, 0.0);
    CHECK(prop.pred_rejected && prop.ff_src == FF_NONE, "implausible predictor answer rejected");
    truck_sup_tick(&tc, 1.005, 1, &sv, -1.0, &prop, &out);
    CHECK(out.mode == MODE_ACC, "no beacons: ACC");
    truck_sup_tick(&tc, 1.2, 1, &sv, -1.0, &prop, &out);
    CHECK(out.mode == MODE_EMERGENCY, "radar sample 0.21 s old: emergency (mode %d)", out.mode);
    sv.radar_t = 1.19;
    truck_sup_tick(&tc, 1.2, 1, &sv, -1.0, &prop, &out);
    CHECK(out.mode == MODE_FALLBACK, "proposal 0.2 s old: fallback (mode %d)", out.mode);
}

int main(void)
{
    test_vehicle();
    test_cacc();
    test_supervisor();
    test_ff();
    test_link();
    test_scenario();
    test_beacon();
    test_params_world();
    test_truck_core();
    printf("test_core: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
