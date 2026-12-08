/*
 * scenario.h - the lead truck's driver: a desired acceleration over time, given as
 * breakpoints and interpolated linearly. Pure C11.
 *
 * The breakpoints come from a CSV file "t_s,u_mps2" written by
 * host/platoon/scenario.py (time 0 = start of the run, after the warm-up). Before
 * the first breakpoint the driver demands 0; after the last one, the last value.
 */
#ifndef PL_SCENARIO_H
#define PL_SCENARIO_H

#define SCN_MAX_POINTS 2048

typedef struct {
    int    n;
    double t[SCN_MAX_POINTS];
    double u[SCN_MAX_POINTS];
} scn_t;

/* Both return 0, or -1 if the input is malformed (times not increasing, too many
 * points, unreadable). Lines starting with '#' and a header line are skipped. */
int scn_load_csv(scn_t *s, const char *path);
int scn_load_text(scn_t *s, const char *text);

double scn_u(const scn_t *s, double t);

#endif /* PL_SCENARIO_H */
