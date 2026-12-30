/* unlock_net.h -- inside the Network every song is open, only in memory (CE-KR and BS-KR): pure functions over the song table,
 * entries of `stride` bytes whose first byte holds the state in its 2 low bits (XOR xor_lo): 0 locked, 1 new, 2 open. */
#ifndef METRO_UNLOCK_NET_H
#define METRO_UNLOCK_NET_H

#include <stdint.h>

/* opens the locked entries and remembers them in map (one bit each, ceil(n/8) bytes); returns how many it opened now */
static inline uint32_t unlock_net_force(uint8_t *t, uint32_t n, uint32_t stride, unsigned xor_lo, uint8_t *map) {
    uint32_t opened = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t *e = t + i * stride, d = (uint8_t)(*e ^ xor_lo);
        if (d & 3u) continue;
        *e = (uint8_t)((d | 2u) ^ xor_lo);
        map[i >> 3] |= (uint8_t)(1u << (i & 7u));
        opened++;
    }
    return opened;
}

/* locks again the remembered entries still "open", keeping every other bit as it is now (a record written meanwhile stays);
 * an entry whose state the game changed is left alone. Clears the map; returns how many it locked. */
static inline uint32_t unlock_net_restore(uint8_t *t, uint32_t n, uint32_t stride, unsigned xor_lo, uint8_t *map) {
    uint32_t locked = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (!(map[i >> 3] & (1u << (i & 7u)))) continue;
        map[i >> 3] &= (uint8_t)~(1u << (i & 7u));
        uint8_t *e = t + i * stride, d = (uint8_t)(*e ^ xor_lo);
        if ((d & 3u) != 2u) continue;
        *e = (uint8_t)((d & ~3u) ^ xor_lo);
        locked++;
    }
    return locked;
}

#endif
