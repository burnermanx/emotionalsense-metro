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
