#include "net_rel.h"

#include <string.h>

void metro_net_rel_reset(net_rel *r) {
    uint32_t resent = r->resent, dropped = r->dropped;
    memset(r, 0, sizeof *r);
    r->resent = resent;
    r->dropped = dropped;
}

int metro_net_rel_guaranteed(const uint8_t *g, int len) {
    if (len < 4) return 1;
    if (!g[0] && !g[1]) return 0;   /* channel 0: control and clock */
    int type = g[2] | g[3] << 8;
    return !(type == 0x01 || (type >= 0x0D && type <= 0x11));
}

int metro_net_rel_presence(const uint8_t *g, int len) {
    return len >= 4 && (g[0] || g[1]) && g[2] == 0x01 && !g[3];
}

uint16_t metro_net_rel_loose(net_rel *r) { return r->unext++; }

int metro_net_rel_push(net_rel *r, const uint8_t *data, int len, uint32_t now, uint16_t *seq) {
    int pending = (uint16_t)(r->next - r->base);
    if (pending == NREL_PENDING || len < 0 || len > NREL_DATA) return 0;
    /* shortcut: fixed pace, not measured from the round trip; revisit for play over the internet */
    if (!pending) { r->rto = NREL_RTO_MIN; r->due = now + r->rto; }
    r->q[r->next % NREL_PENDING].len = (uint8_t)len;
    memcpy(r->q[r->next % NREL_PENDING].data, data, (size_t)len);
    *seq = r->next++;
    return 1;
}

int metro_net_rel_due(net_rel *r, uint32_t now) {
    int pending = (uint16_t)(r->next - r->base);
    if (!pending || (int32_t)(now - r->due) < 0) return 0;
    if (pending > NREL_BURST) pending = NREL_BURST;
    r->rto = r->rto * 2u > NREL_RTO_MAX ? NREL_RTO_MAX : r->rto * 2u;
    r->due = now + r->rto;
    r->resent += (uint32_t)pending;
    return pending;
}

const uint8_t *metro_net_rel_pending(const net_rel *r, int i, uint16_t *seq, int *len) {
    *seq = (uint16_t)(r->base + i);
    *len = r->q[*seq % NREL_PENDING].len;
    return r->q[*seq % NREL_PENDING].data;
}

void metro_net_rel_ack(net_rel *r, uint16_t expected, uint32_t now) {
    uint16_t n = (uint16_t)(expected - r->base);
    if (!n || n > (uint16_t)(r->next - r->base)) return;   /* old, or of something never sent */
    r->base = expected;
    r->rto = NREL_RTO_MIN;
    r->due = now + r->rto;
}

int metro_net_rel_take(net_rel *r, int guaranteed, uint16_t seq, int room) {
    int16_t ahead = (int16_t)(uint16_t)(seq - (guaranteed ? r->rx : r->urx));
    if (!guaranteed) {
        if (ahead < 0) { r->dropped++; return 0; }
        r->urx = (uint16_t)(seq + 1u);
        return room;
    }
    if (ahead) {   /* a repeat is confirmed again (the confirmation may have been lost); one too early comes back later */
        r->dropped++;
        if (ahead < 0) r->ack_due = 1;
        return 0;
    }
    if (!room) return 0;
    r->rx++;
    r->ack_due = 1;
    return 1;
}

int metro_net_rel_ack_due(net_rel *r, uint16_t *expected) {
    if (!r->ack_due) return 0;
    r->ack_due = 0;
    *expected = r->rx;
    return 1;
}

/* the type of the first message, -1 on channel 0 or too short */
static int live_type(const uint8_t *body, int len) {
    if (len < 8 || (!body[4] && !body[5])) return -1;
    return body[6] | body[7] << 8;
}

void metro_net_live_note(net_live *l, const uint8_t *body, int len, int sending, uint32_t now) {
    const int type = live_type(body, len);
    if (type >= 0x13 && type <= 0x15) { l->over = 1; l->on = 0; }
    else if (type == 0x0D || type == 0x0E) l->over = 0;
    else if (type == 0x0F && sending && len >= 4 + 10) {
        memcpy(l->head, body, 6);
        l->head[6] = body[8];
        l->on = 1;
        l->game = now;
    }
}

int metro_net_live_make(net_live *l, uint32_t score, uint32_t combo, uint32_t now, uint8_t out[2][NLIVE_LEN]) {
    if (!l->on || l->over || now - l->game >= NLIVE_IDLE || now - l->sent < NLIVE_MS) return 0;
    l->sent = now;
    const uint32_t value[2] = { score, combo };
    for (int i = 0; i < 2; i++) {       /* one packet each: the game reads only the first message of a packet */
        uint8_t *m = out[i] + 6;
        memcpy(out[i], l->head, 6);
        m[0] = (uint8_t)(0x0F + i);
        m[1] = 0;
        m[2] = l->head[6];
        m[3] = 0;
        for (int b = 0; b < 4; b++) m[4 + b] = (uint8_t)(value[i] >> (8 * b));
    }
    return 1;
}

int metro_net_live_late(const net_live *l, const uint8_t *body, int len) {
    const int type = live_type(body, len);
    return l->over && (type == 0x0F || type == 0x10);
}
