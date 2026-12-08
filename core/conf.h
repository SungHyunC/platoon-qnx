/*
 * conf.h - reader for platoon.conf, the flat key=value file generated from
 * config/platoon.yaml by host/platoon/config.py. The guest never parses YAML.
 *
 * Pure C11 (stdio only): also compiled with the host gcc (tests, reference sim).
 *
 * Reused from SpotOn Drone (same author, qnx/common/conf.h at commit 6ebe789);
 * changed: names, limits.
 */
#ifndef PL_CONF_H
#define PL_CONF_H

#include <stddef.h>

#define CONF_MAX_ENTRIES 192
#define CONF_MAX_KEY     48
#define CONF_MAX_VALUE   96

#define PL_CONF_DEFAULT "/data/platoon/platoon.conf"

typedef struct {
    char key[CONF_MAX_KEY];
    char value[CONF_MAX_VALUE];
} conf_entry_t;

typedef struct {
    conf_entry_t e[CONF_MAX_ENTRIES];
    int          n;
    int          missing; /* keys asked for with conf_need_* that were absent or malformed */
    char         first_missing[CONF_MAX_KEY];
} conf_t;

/* Both return 0 on success, -1 on error (file unreadable, line too long, table full). */
int conf_load_file(conf_t *c, const char *path);
int conf_load_text(conf_t *c, const char *text);

const char *conf_str(const conf_t *c, const char *key, const char *fallback);
double      conf_double(const conf_t *c, const char *key, double fallback);
long        conf_long(const conf_t *c, const char *key, long fallback);

/* Like the above, but a missing or malformed key is recorded in c->missing. */
double conf_need_double(conf_t *c, const char *key);
long   conf_need_long(conf_t *c, const char *key);

/*
 * Item `index` of a comma-separated value, copied to out. Returns 0, or -1 if the
 * key or the item does not exist.
 */
int conf_list_item(const conf_t *c, const char *key, int index, char *out, size_t out_size);

#endif /* PL_CONF_H */
