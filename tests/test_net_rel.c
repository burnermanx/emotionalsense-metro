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

/* ports 1 and 2, channel 200, one message of the game: its type, the player and a value */
static int body(uint8_t *b, int type, uint32_t value) {
    const uint8_t x[14] = { 1, 0, 2, 0, 200, 0, (uint8_t)type, 0, 1, 0, (uint8_t)value, (uint8_t)(value >> 8), 0, 0 };
    memcpy(b, x, sizeof x);
    return type == 0x0F || type == 0x10 ? 14 : 10;
}

static void live(void) {
    static net_live l;
    uint8_t b[14], out[2][NLIVE_LEN];
    const uint8_t want[2][NLIVE_LEN] = { { 1, 0, 2, 0, 200, 0, 0x0F, 0, 1, 0, 0x78, 0x56, 0x34, 0x12 },
                                        { 1, 0, 2, 0, 200, 0, 0x10, 0, 1, 0, 0x2A, 0, 0, 0 } };
    assert(!metro_net_live_make(&l, 1, 1, 5000, out));                       /* nothing before the game's first 0F */
    metro_net_live_note(&l, b, body(b, 0x0F, 7), 0, 5000);                   /* the rival's 0F starts nothing */
    assert(!metro_net_live_make(&l, 1, 1, 5000, out));
    metro_net_live_note(&l, b, body(b, 0x0F, 7), 1, 5000);
    assert(metro_net_live_make(&l, 0x12345678u, 42, 5000, out) && !memcmp(out, want, sizeof want));
    assert(!metro_net_live_make(&l, 1, 1, 5000 + NLIVE_MS - 1, out) && metro_net_live_make(&l, 1, 1, 5000 + NLIVE_MS, out));
    assert(metro_net_live_make(&l, 1, 1, 5000 + NLIVE_IDLE - 1, out) && !metro_net_live_make(&l, 1, 1, 5000 + NLIVE_IDLE + NLIVE_MS, out));

    for (int type = 0x13; type <= 0x15; type++)
        for (int sending = 0; sending < 2; sending++) {
            metro_net_live_note(&l, b, body(b, 0x0F, 7), 1, 6000);
            assert(!metro_net_live_late(&l, b, 14));
            metro_net_live_note(&l, b, body(b, type, 0), sending, 6000);
            assert(!metro_net_live_make(&l, 1, 1, 6100, out));
            assert(metro_net_live_late(&l, b, body(b, 0x0F, 7)) && metro_net_live_late(&l, b, body(b, 0x10, 7)));
            assert(!metro_net_live_late(&l, b, body(b, 0x14, 0)));
            metro_net_live_note(&l, b, body(b, 0x0F, 7), 1, 6100);           /* a late one of ours changes nothing */
            assert(!metro_net_live_make(&l, 1, 1, 6200, out));
            metro_net_live_note(&l, b, body(b, sending ? 0x0D : 0x0E, 0), sending, 6200);   /* the next song */
            assert(!metro_net_live_late(&l, b, body(b, 0x0F, 7)));
        }

    /* the 32-bit clock goes round */
    memset(&l, 0, sizeof l);
    metro_net_live_note(&l, b, body(b, 0x0F, 7), 1, 0xFFFFFFF0u);
    assert(metro_net_live_make(&l, 1, 1, 0xFFFFFFF8u, out) && !metro_net_live_make(&l, 1, 1, 2, out) && metro_net_live_make(&l, 1, 1, 8, out));

    /* short, or channel 0: ignored */
    memset(&l, 0, sizeof l);
    body(b, 0x0F, 7);
    metro_net_live_note(&l, b, 13, 1, 100);
    b[4] = 0;
    metro_net_live_note(&l, b, 14, 1, 100);
    assert(!l.on);
    body(b, 0x14, 0);
    metro_net_live_note(&l, b, 7, 1, 100);
    assert(!l.over && !metro_net_live_late(&l, b, 7));
}

int main(void) {
    live();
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

    const uint8_t here[6] = { 0xC8, 0, 0x01 }, menu[6] = { 0, 0, 0x01 };
    assert(metro_net_rel_presence(here, 6) && !metro_net_rel_presence(tick, 6) && !metro_net_rel_presence(menu, 6) && !metro_net_rel_presence(here, 3));
    return 0;
}
