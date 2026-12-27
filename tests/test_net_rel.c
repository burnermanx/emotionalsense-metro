/* Two ends over a wire that loses, repeats and reorders: every guaranteed message arrives once and in order, and none without guarantee
 * arrives after a newer one. */
#include "../game/net_rel.h"

#undef NDEBUG   /* the release build keeps these asserts */
#include <assert.h>
#include <string.h>

/* xorshift: a fixed seed, so a failure repeats */
static uint32_t rnd(void) {
    static uint32_t x = 0x98989898u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

#define TOTAL 100000u
#define WIRE  4096
static struct flight { uint32_t at, value; uint16_t seq; uint8_t to, kind; } wire[WIRE];
enum { LOOSE, SURE, ACK };
static int flying;

static void post(uint32_t now, int to, int kind, uint16_t seq, uint32_t value) {
    for (int n = rnd() % 10 == 0 ? 2 : 1; n > 0; n--) {
        if (rnd() % 5 == 0) continue;
        assert(flying < WIRE);
        wire[flying++] = (struct flight){ now + 1 + rnd() % 80, value, seq, (uint8_t)to, (uint8_t)kind };
    }
}

static void post_sure(net_rel *r, uint32_t now, int to, int i) {
    uint16_t seq;
    int len;
    const uint8_t *p = metro_net_rel_pending(r, i, &seq, &len);
    uint32_t v;
    assert(len == sizeof v);
    memcpy(&v, p, sizeof v);
    post(now, to, SURE, seq, v);
}

int main(void) {
    static net_rel r[2];
    uint32_t sent[2] = { 0 }, got[2] = { 0 }, loose[2] = { 0 }, loose_got[2] = { 0 }, loose_n[2] = { 0 }, now;
    for (now = 0; got[0] < TOTAL || got[1] < TOTAL; now++) {
        assert(now < 500000000u);
        for (int e = 0; e < 2; e++) {
            uint16_t seq;
            if (sent[e] < TOTAL && rnd() % 2 && metro_net_rel_push(&r[e], (const uint8_t *)&sent[e], 4, now, &seq)) {
                sent[e]++;
                post_sure(&r[e], now, !e, (uint16_t)(seq - r[e].base));
            }
            if (rnd() % 4 == 0) post(now, !e, LOOSE, metro_net_rel_loose(&r[e]), ++loose[e]);
            for (int i = 0, n = metro_net_rel_due(&r[e], now); i < n; i++) post_sure(&r[e], now, !e, i);
        }
        for (int i = 0; i < flying; ) {
            struct flight f = wire[i];
            if (f.at > now) { i++; continue; }
            wire[i] = wire[--flying];
            net_rel *x = &r[f.to];
            int room = rnd() % 16 != 0;   /* the game's port closed, or its queue full */
            if (f.kind == ACK) metro_net_rel_ack(x, f.seq, now);
            else if (metro_net_rel_take(x, f.kind == SURE, f.seq, room)) {
                if (f.kind == SURE) assert(f.value == got[f.to]++);
                else { assert(f.value > loose_got[f.to]); loose_got[f.to] = f.value; loose_n[f.to]++; }
            }
        }
        for (int e = 0; e < 2; e++) {
            uint16_t expected;
            if (metro_net_rel_ack_due(&r[e], &expected)) post(now, !e, ACK, expected, 0);
        }
    }
    assert(got[0] == TOTAL && got[1] == TOTAL && loose_n[0] > 1000 && loose_n[1] > 1000 && r[0].resent && r[0].dropped);

    /* a confirmation of something never sent is ignored; 64 waiting is the limit; the reset keeps the counters */
    static net_rel a;
    uint16_t seq;
    for (int i = 0; i < NREL_PENDING; i++) assert(metro_net_rel_push(&a, (const uint8_t *)"x", 1, 0, &seq));
    assert(!metro_net_rel_push(&a, (const uint8_t *)"x", 1, 0, &seq));
    metro_net_rel_ack(&a, NREL_PENDING + 1, 0);
    metro_net_rel_ack(&a, 60000, 0);
    assert(a.base == 0 && metro_net_rel_due(&a, NREL_RTO_MIN - 1) == 0 && metro_net_rel_due(&a, NREL_RTO_MIN) == NREL_BURST);
    metro_net_rel_reset(&a);
    assert(a.next == 0 && a.resent == NREL_BURST);

    const uint8_t clock[6] = { 0, 0, 2 }, ready[6] = { 0xC8, 0, 0x08 }, tick[6] = { 0xC8, 0, 0x0F }, goal[6] = { 0xC8, 0, 0x12 };
    assert(!metro_net_rel_guaranteed(clock, 6) && !metro_net_rel_guaranteed(tick, 6));
    assert(metro_net_rel_guaranteed(ready, 6) && metro_net_rel_guaranteed(goal, 6) && metro_net_rel_guaranteed(tick, 2));
    return 0;
}
