/*
 * beacon.h - the V2V beacon every truck broadcasts (UDP through the link
 * emulator). Pure C11. Fixed layout, little-endian (x86_64 guest and host).
 *
 * u_mps2 is the command the truck's actuator follows (after its supervisor): the
 * "desired acceleration" that CACC feeds forward. The CRC protects against
 * corruption, not against an attacker.
 */
#ifndef PL_BEACON_H
#define PL_BEACON_H

#include <stddef.h>
#include <stdint.h>

#define BEACON_MAGIC   0x4E544C50u /* "PLTN" in memory order */
#define BEACON_VERSION 1u

/* flags */
#define BEACON_F_BRAKE_OVERRIDE 0x1u /* the supervisor is braking for the gap */
#define BEACON_F_DEADMAN        0x2u /* the world reports a dead-man stop */

typedef struct {
    uint32_t magic;      /*  0 */
    uint16_t version;    /*  4 */
    uint8_t  sender;     /*  6: truck index */
    uint8_t  mode;       /*  7: MODE_* of the sender */
    uint32_t seq;        /*  8: per sender, starts at 1, +1 per beacon */
    uint32_t run_id;     /* 12 */
    int64_t  t_tx_ns;    /* 16: CLOCK_MONOTONIC when sent */
    float    s_m;        /* 24: position */
    float    v_mps;      /* 28 */
    float    a_mps2;     /* 32: measured acceleration */
    float    u_mps2;     /* 36: commanded acceleration */
    float    a_min_mps2; /* 40: braking capability */
    uint32_t flags;      /* 44 */
    uint32_t boot;       /* 48: sender process start counter (changes on restart) */
    uint32_t crc;        /* 52: CRC-32 of bytes 0..51 */
} beacon_t;

enum {
    BEACON_OK = 0,
    BEACON_BAD_SIZE = 1,
    BEACON_BAD_MAGIC = 2,
    BEACON_BAD_CRC = 3,
    BEACON_BAD_SENDER = 4
};

uint32_t crc32_ieee(const void *data, size_t len);

/* Fill magic, version and crc. */
void beacon_seal(beacon_t *b);

/* Check a received datagram. Returns BEACON_OK or the reason it is rejected. */
int beacon_check(const void *buf, size_t len, int n_trucks);

#endif /* PL_BEACON_H */
