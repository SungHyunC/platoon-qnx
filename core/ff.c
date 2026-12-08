/* ff.c - see ff.h. Pure C11. */
#include "ff.h"

#include <math.h>
#include <string.h>

#include "mlp.h"
#include "ptypes.h"

void ff_hist_clear(ff_hist_t *h)
{
    memset(h, 0, sizeof(*h));
}

int ff_hist_push(ff_hist_t *h, const ff_sample_t *x)
{
    int i, pos;

    /* position by send time: beacons may arrive out of order (jitter) */
    for (pos = 0; pos < h->n; pos++) {
        if (x->t == h->s[pos].t) return 0;
        if (x->t > h->s[pos].t) break;
    }
    if (pos >= FF_HIST) return 0;
    if (h->n < FF_HIST) h->n++;
    for (i = h->n - 1; i > pos; i--) h->s[i] = h->s[i - 1];
    h->s[pos] = *x;
    return 1;
}

static double clampd(double x, double lo, double hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

static double est_ca(const ff_param_t *p, const ff_hist_t *h, double age)
{
    double dt, slope;

    if (h->n < 2) return h->s[0].u;
    dt = h->s[0].t - h->s[1].t;
    if (dt < 1e-3) return h->s[0].u;
    slope = (h->s[0].u - h->s[1].u) / dt;
    return h->s[0].u + slope * fmin(age, p->max_extrap_s);
}

/* Kalman filter on x = [u, du/dt] over the history, oldest to newest, then the
 * prediction to the present. Rebuilt from the history at every call: no state. */
static double est_kalman(const ff_param_t *p, const ff_hist_t *h, double age)
{
    double x0, x1, p00 = 1.0, p01 = 0.0, p11 = 1.0;
    double t_prev;
    int k;

    k = h->n - 1;
    x0 = h->s[k].u;
    x1 = 0.0;
    t_prev = h->s[k].t;
    for (k = h->n - 2; k >= 0; k--) {
        double dt = h->s[k].t - t_prev;
        double q = p->kf_q, n00, n01, n11, s, k0, k1, y;

        if (dt < 0.0) dt = 0.0;
        /* predict: F = [1 dt; 0 1], Q = q [dt^3/3 dt^2/2; dt^2/2 dt] */
        x0 += x1 * dt;
        n00 = p00 + 2.0 * dt * p01 + dt * dt * p11 + q * dt * dt * dt / 3.0;
        n01 = p01 + dt * p11 + q * dt * dt / 2.0;
        n11 = p11 + q * dt;
        /* update with z = u_k, H = [1 0] */
        s = n00 + p->kf_r;
        k0 = n00 / s;
        k1 = n01 / s;
        y = h->s[k].u - x0;
        x0 += k0 * y;
        x1 += k1 * y;
        p00 = (1.0 - k0) * n00;
        p01 = (1.0 - k0) * n01;
        p11 = n11 - k1 * n01;
        t_prev = h->s[k].t;
    }
    return x0 + x1 * fmin(age, p->max_extrap_s);
}

int ff_estimate(int kind, const ff_param_t *p, const ff_hist_t *h, double now, double *u)
{
    double age, est;

    if (h->n <= 0 || kind == FF_NONE) return 0;
    age = now - h->s[0].t;
    if (age > p->max_age_s) return 0;
    if (age < 0.0) age = 0.0;

    switch (kind) {
    case FF_CA:
        est = est_ca(p, h, age);
        break;
    case FF_KALMAN:
        est = est_kalman(p, h, age);
        break;
    case FF_MLP: {
        float x[FF_MLP_NF];

        ff_mlp_features(h, now, x);
        est = clampd(est_ca(p, h, age), p->u_lo, p->u_hi) + FF_U_SCALE * (double)mlp_forward(x);
        break;
    }
    case FF_ZOH:
    default:
        est = h->s[0].u;
        break;
    }
    if (!isfinite(est)) return 0;
    *u = clampd(est, p->u_lo, p->u_hi);
    return 1;
}

void ff_mlp_features(const ff_hist_t *h, double now, float x[FF_MLP_NF])
{
    int j;

    for (j = 0; j < FF_MLP_K; j++) {
        const ff_sample_t *s = &h->s[j < h->n ? j : (h->n > 0 ? h->n - 1 : 0)];

        x[j] = (float)(s->u / FF_U_SCALE);
        x[FF_MLP_K + j] = (float)((now - s->t) / FF_AGE_SCALE);
    }
    x[2 * FF_MLP_K] = (float)(h->s[0].a / FF_U_SCALE);
    x[2 * FF_MLP_K + 1] = (float)(h->s[0].v / FF_V_SCALE);
}
