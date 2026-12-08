/* beacon.c - see beacon.h. Pure C11. */
#include "beacon.h"

#include <string.h>

_Static_assert(sizeof(beacon_t) == 56, "beacon layout changed");
_Static_assert(offsetof(beacon_t, crc) == 52, "beacon layout changed");

uint32_t crc32_ieee(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

void beacon_seal(beacon_t *b)
{
    b->magic = BEACON_MAGIC;
    b->version = BEACON_VERSION;
    b->crc = crc32_ieee(b, offsetof(beacon_t, crc));
}

int beacon_check(const void *buf, size_t len, int n_trucks)
{
    beacon_t b;

    if (len != sizeof(beacon_t)) return BEACON_BAD_SIZE;
    memcpy(&b, buf, sizeof(b));
    if (b.magic != BEACON_MAGIC || b.version != BEACON_VERSION) return BEACON_BAD_MAGIC;
    if (crc32_ieee(&b, offsetof(beacon_t, crc)) != b.crc) return BEACON_BAD_CRC;
    if ((int)b.sender >= n_trucks) return BEACON_BAD_SENDER;
    return BEACON_OK;
}
