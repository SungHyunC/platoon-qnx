/* scenario.c - see scenario.h. Pure C11. */
#include "scenario.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Returns 1 if a point was added, 0 for a line to skip, -1 on error. */
static int add_line(scn_t *s, const char *line)
{
    char *end;
    double t, u;

    while (*line && isspace((unsigned char)*line)) line++;
    if (*line == '\0' || *line == '#' || isalpha((unsigned char)*line)) return 0;
    t = strtod(line, &end);
    if (end == line || *end != ',') return -1;
    line = end + 1;
    u = strtod(line, &end);
    if (end == line) return -1;
    while (*end && isspace((unsigned char)*end)) end++;
    if (*end != '\0') return -1;
    if (s->n >= SCN_MAX_POINTS) return -1;
    if (s->n > 0 && t <= s->t[s->n - 1]) return -1;
    s->t[s->n] = t;
    s->u[s->n] = u;
    s->n++;
    return 1;
}

int scn_load_text(scn_t *s, const char *text)
{
    char line[128];

    s->n = 0;
    while (*text) {
        const char *nl = strchr(text, '\n');
        size_t len = nl ? (size_t)(nl - text) : strlen(text);

        if (len >= sizeof(line)) return -1;
        memcpy(line, text, len);
        line[len] = '\0';
        if (add_line(s, line) < 0) return -1;
        text += len;
        if (*text == '\n') text++;
    }
    return 0;
}

int scn_load_csv(scn_t *s, const char *path)
{
    char line[128];
    FILE *f = fopen(path, "r");
    int rc = 0;

    s->n = 0;
    if (f == NULL) return -1;
    while (fgets(line, sizeof(line), f) != NULL) {
        size_t len = strlen(line);

        if (len > 0 && line[len - 1] == '\n') line[--len] = '\0';
        else if (!feof(f)) {
            rc = -1;
            break;
        }
        if (len > 0 && line[len - 1] == '\r') line[--len] = '\0';
        if (add_line(s, line) < 0) {
            rc = -1;
            break;
        }
    }
    fclose(f);
    return rc;
}

double scn_u(const scn_t *s, double t)
{
    int lo = 0, hi;

    if (s->n == 0 || t < s->t[0]) return 0.0;
    if (t >= s->t[s->n - 1]) return s->u[s->n - 1];
    hi = s->n - 1;
    while (hi - lo > 1) {
        int mid = (lo + hi) / 2;

        if (s->t[mid] <= t) lo = mid;
        else hi = mid;
    }
    return s->u[lo] + (s->u[hi] - s->u[lo]) * (t - s->t[lo]) / (s->t[hi] - s->t[lo]);
}
