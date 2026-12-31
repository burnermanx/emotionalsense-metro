/* net_lane.c -- see net_lane.h. The message is little-endian: after the fields of NLANE_HEAD, n times {index (2), state}. */
#include "net_lane.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define LATE_MAX 65536   /* song ticks: minutes, far past any real delay */

void metro_net_lane_mine(net_lane_mine *m, uint32_t i, uint8_t j6, uint8_t j7, int held) {
    if (i >= NLANE_NOTES) return;
    const uint8_t was = m->st[i];
    uint8_t now = was;
    if (!j6 && !j7) {
        if (was & NLANE_HELD) now = NLANE_DROPPED;      /* the game rewrites a long note let go as a new one, still to be judged */
    } else if (j6 == j7 && j6 <= 12u) {
        now = j6;
    } else if (held && j6 >= 2u && j6 <= 12u && !j7) {
        now = (uint8_t)(NLANE_HELD | j6);
    }
    if (now == was) return;
    m->st[i] = now;
    m->changes++;
    uint32_t k = 0;
    while (k < m->n && m->last[k] != i) k++;
    if (k == m->n && m->n == NLANE_LAST) k = 0;         /* full: the oldest goes */
    if (k < m->n) {
        memmove(m->last + k, m->last + k + 1u, (m->n - k - 1u) * sizeof m->last[0]);
        m->n--;
    }
    m->last[m->n++] = (uint16_t)i;
}

int metro_net_lane_make(net_lane_mine *m, const uint8_t head[7], uint32_t tick, uint16_t total, uint8_t keys, uint32_t ms, uint32_t frame, uint8_t out[NLANE_MAX]) {
    if (m->sent && (frame == m->sent_frame || (m->changes == m->sent_changes && keys == m->sent_keys && ms - m->sent_ms < NLANE_EVERY))) return 0;
    m->sent = 1;
    m->sent_frame = frame;
    m->sent_ms = ms;
    m->sent_changes = m->changes;
    m->sent_keys = keys;
    memcpy(out, head, 6);
    out[6] = 0x1B;
    out[7] = 0;
    out[8] = head[6];
    for (int b = 0; b < 4; b++) out[9 + b] = (uint8_t)(tick >> (8 * b));
    out[13] = (uint8_t)total;
    out[14] = (uint8_t)(total >> 8);
    out[15] = keys;
    out[16] = (uint8_t)m->n;
    for (uint32_t k = 0; k < m->n; k++) {
        uint8_t *e = out + NLANE_HEAD + 3u * k;
        e[0] = (uint8_t)m->last[k];
        e[1] = (uint8_t)(m->last[k] >> 8);
        e[2] = m->st[m->last[k]];
    }
    return NLANE_HEAD + 3 * (int)m->n;
}

int metro_net_lane_hear(net_lane_his *h, const uint8_t *body, int len, int rival, uint32_t tick, uint32_t frame) {
    if (len < NLANE_HEAD || body[6] != 0x1B || body[7] || body[8] != rival || body[16] > NLANE_LAST || len != NLANE_HEAD + 3 * body[16]) return 0;
    const uint32_t his = body[9] | (uint32_t)body[10] << 8 | (uint32_t)body[11] << 16 | (uint32_t)body[12] << 24;
    const uint16_t total = (uint16_t)(body[13] | body[14] << 8);
    for (uint32_t k = 0; k < body[16]; k++) {
        const uint8_t *e = body + NLANE_HEAD + 3u * k;
        if ((e[0] | (uint32_t)e[1] << 8) >= total || (e[2] & 0xC0u) || (e[2] & 0x30u) == 0x30u || (e[2] & 0x0Fu) > 12u) return 0;
    }
    h->total = total;
    h->keys = body[15];
    h->heard = frame + 1u;
    if (tick && his) {
        int32_t late = (int32_t)(tick - his);
        late = late > LATE_MAX ? LATE_MAX : late < -LATE_MAX ? -LATE_MAX : late;   /* his tick is whatever he says */
        h->behind += ((float)late - h->behind) / 16.f;
    }
    for (uint32_t k = 0; k < body[16]; k++) {
        const uint8_t *e = body + NLANE_HEAD + 3u * k;
        const uint32_t i = e[0] | (uint32_t)e[1] << 8;
        if (i >= NLANE_NOTES || h->st[i] == e[2]) continue;
        h->st[i] = e[2];
        const uint32_t grade = e[2] == NLANE_DROPPED ? 1u : e[2] & 0x0Fu;     /* a long note let go is a BREAK on his screen */
        if (grade) { h->grade = (uint8_t)grade; h->grade_at = frame + 1u; }
        if (grade == 1u && !(e[2] & NLANE_HELD)) {
            h->break_of[h->breaks % NLANE_BREAKS] = (uint16_t)i;
            h->break_at[h->breaks++ % NLANE_BREAKS] = frame + 1u;
        }
    }
    return 1;
}

int32_t metro_net_lane_time(net_lane_his *h, int32_t now, uint32_t tpb) {
    int32_t passed = (int32_t)((uint32_t)now - (uint32_t)h->at);
    if (passed < 0) { passed = 0; h->shown = 0.f; }     /* another song */
    h->at = now;
    const float want = h->behind > (float)tpb / 2.f ? h->behind : 0.f, step = (float)passed / 8.f, off = want - h->shown;
    h->shown += off > step ? step : off < -step ? -step : off;
    return (int32_t)((uint32_t)now - (uint32_t)(int32_t)ceilf(h->shown));
}

void metro_net_lane_text(uint32_t grade, char out[12]) {
    if (grade <= 1u) snprintf(out, 12, "BREAK");
    else snprintf(out, 12, "MAX %u%%", grade >= 12u ? 100u : grade == 2u ? 1u : (unsigned)(grade - 2u) * 10u);
}
