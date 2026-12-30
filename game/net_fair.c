/* net_fair.c -- see net_fair.h. The message, after the two ports: channel (2), 1A 00, player, goal, song time (u32 little-endian). */
#include "net_fair.h"

#include <string.h>

int metro_net_fair_claim(net_fair *f, uint32_t combo, const uint32_t goal[NFAIR_GOALS], uint32_t tick) {
    for (int k = 0; k < NFAIR_GOALS; k++) {
        if (f->mine[k]) continue;
        if (combo < goal[k]) return -1;
        f->mine[k] = tick ? tick : 1u;   /* 0 means no answer */
        return k;
    }
    return -1;
}

int metro_net_fair_pass(net_fair *f, uint32_t tick, uint32_t now) {
    for (int k = 0; k < NFAIR_GOALS; k++) {
        if (f->mine[k] || !f->his[k] || f->his[k] == NFAIR_PASS) continue;
        if (tick <= f->his[k] && now - f->heard[k] < NFAIR_WAIT) continue;
        f->mine[k] = NFAIR_PASS;
        return k;
    }
    return -1;
}

int metro_net_fair_hear(net_fair *f, const uint8_t *body, int len, int rival, uint32_t now) {
    if (len != NFAIR_LEN || body[6] != 0x1A || body[7] || body[8] != rival || body[9] >= NFAIR_GOALS) return 0;
    const int k = body[9];
    const uint32_t tick = body[10] | (uint32_t)body[11] << 8 | (uint32_t)body[12] << 16 | (uint32_t)body[13] << 24;
    if (!tick) return 0;
    if (!f->his[k]) {   /* the first answer counts */
        f->his[k] = tick;
        f->heard[k] = now;
    }
    return 1;
}

int metro_net_fair_won(const net_fair *f, int goal, int player) {
    if (goal < 0 || goal >= NFAIR_GOALS) return 0;
    const uint32_t mine = f->mine[goal], his = f->his[goal];
    if (!mine || !his || mine == NFAIR_PASS) return 0;
    return mine < his || (mine == his && player == 0);   /* a tie goes to the room's owner */
}

void metro_net_fair_make(const uint8_t head[7], int goal, uint32_t tick, uint8_t out[NFAIR_LEN]) {
    memcpy(out, head, 6);
    out[6] = 0x1A;
    out[7] = 0;
    out[8] = head[6];
    out[9] = (uint8_t)goal;
    for (int b = 0; b < 4; b++) out[10 + b] = (uint8_t)(tick >> (8 * b));
}
