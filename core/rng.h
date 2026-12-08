/*
 * rng.h - small deterministic random number generator (xorshift64*, seeded through
 * splitmix64) with uniform and Gaussian draws. Every random draw in Platoon (sensor
 * noise, link loss and delay) comes from a generator seeded from the run seed, so a
 * run is repeatable as far as the scheduling of the threads allows.
 */
#ifndef PL_RNG_H
#define PL_RNG_H

#include <math.h>
#include <stdint.h>

typedef struct {
    uint64_t s;
    int      have_spare;
    double   spare;
} rng_t;

static inline uint64_t rng_splitmix64(uint64_t *x)
{
    uint64_t z = (*x += 0x9E3779B97F4A7C15ull);

    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

/* Different streams of one run: rng_seed(&r, seed, stream). */
static inline void rng_seed(rng_t *r, uint64_t seed, uint64_t stream)
{
    uint64_t x = seed * 0x100000001B3ull + stream * 0x9E3779B97F4A7C15ull + 1u;

    r->s = rng_splitmix64(&x);
    if (r->s == 0) r->s = 0x2545F4914F6CDD1Dull;
    r->have_spare = 0;
    r->spare = 0.0;
}

static inline uint64_t rng_u64(rng_t *r)
{
    uint64_t x = r->s;

    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    r->s = x;
    return x * 0x2545F4914F6CDD1Dull;
}

/* Uniform in [0, 1). */
static inline double rng_uniform(rng_t *r)
{
    return (double)(rng_u64(r) >> 11) * (1.0 / 9007199254740992.0);
}

/* Standard normal (Box-Muller, polar form). */
static inline double rng_gauss(rng_t *r)
{
    double u, v, s, f;

    if (r->have_spare) {
        r->have_spare = 0;
        return r->spare;
    }
    do {
        u = 2.0 * rng_uniform(r) - 1.0;
        v = 2.0 * rng_uniform(r) - 1.0;
        s = u * u + v * v;
    } while (s >= 1.0 || s == 0.0);
    f = sqrt(-2.0 * log(s) / s);
    r->spare = v * f;
    r->have_spare = 1;
    return u * f;
}

#endif /* PL_RNG_H */
