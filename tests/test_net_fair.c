/* The bonus rule on two ends: one winner per goal, the same on both, the earlier song time, the owner on a tie. */
#include "../game/net_fair.h"

#undef NDEBUG   /* the release build keeps these asserts */
#include <assert.h>
#include <string.h>

static uint32_t rnd(void) {   /* xorshift: a fixed seed, so a failure repeats */
    static uint32_t x = 0x1A1A1A1Au;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

static const uint32_t goal[NFAIR_GOALS] = { 10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110 };
static const uint8_t head[2][7] = { { 1, 0, 2, 0, 0x90, 0x01, 0 }, { 1, 0, 2, 0, 0x90, 0x01, 1 } };

static void deliver(net_fair *to, int from, int k, uint32_t tick, uint32_t now) {
    uint8_t m[NFAIR_LEN];
    metro_net_fair_make(head[from], k, tick, m);
    assert(metro_net_fair_hear(to, m, NFAIR_LEN, from, now));
}

static void rules(void) {
    net_fair a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);

    const uint8_t want[NFAIR_LEN] = { 1, 0, 2, 0, 0x90, 0x01, 0x1A, 0, 1, 3, 0x78, 0x56, 0x34, 0x12 };
    uint8_t m[NFAIR_LEN];
    metro_net_fair_make(head[1], 3, 0x12345678u, m);
    assert(!memcmp(m, want, sizeof want));

    /* invalid: size, type, player, goal, time */
    assert(!metro_net_fair_hear(&a, m, NFAIR_LEN - 1, 1, 0));
    assert(!metro_net_fair_hear(&a, m, NFAIR_LEN + 1, 1, 0));
    assert(!metro_net_fair_hear(&a, m, NFAIR_LEN, 0, 0));
    m[6] = 0x12; assert(!metro_net_fair_hear(&a, m, NFAIR_LEN, 1, 0)); m[6] = 0x1A;
    m[9] = NFAIR_GOALS; assert(!metro_net_fair_hear(&a, m, NFAIR_LEN, 1, 0));
    metro_net_fair_make(head[1], 0, 0, m); assert(!metro_net_fair_hear(&a, m, NFAIR_LEN, 1, 0));

    /* the earlier time wins on both; nobody wins with one answer; a repeat is ignored */
    assert(metro_net_fair_claim(&a, 9, goal, 500) == -1);
    assert(metro_net_fair_claim(&a, 10, goal, 500) == 0 && metro_net_fair_claim(&a, 10, goal, 600) == -1);
    assert(!metro_net_fair_won(&a, 0, 0));
    assert(metro_net_fair_claim(&b, 12, goal, 501) == 0);
    deliver(&a, 1, 0, 501, 0);
    deliver(&a, 1, 0, 1, 0);
    deliver(&b, 0, 0, 500, 0);
    assert(metro_net_fair_won(&a, 0, 0) && !metro_net_fair_won(&b, 0, 1));
    assert(metro_net_fair_pass(&a, 9999, 9999) == -1);   /* already answered */

    /* a tie is the owner's; two goals open at once */
    assert(metro_net_fair_claim(&a, 35, goal, 700) == 1 && metro_net_fair_claim(&a, 35, goal, 700) == 2);
    assert(metro_net_fair_claim(&b, 35, goal, 700) == 1 && metro_net_fair_claim(&b, 35, goal, 699) == 2);
    deliver(&a, 1, 1, 700, 0); deliver(&b, 0, 1, 700, 0);
    deliver(&a, 1, 2, 699, 0); deliver(&b, 0, 2, 700, 0);
    assert(metro_net_fair_won(&a, 1, 0) && !metro_net_fair_won(&b, 1, 1));
    assert(!metro_net_fair_won(&a, 2, 0) && metro_net_fair_won(&b, 2, 1));
    assert(!metro_net_fair_won(&a, -1, 0) && !metro_net_fair_won(&a, NFAIR_GOALS, 0));

    /* PASS only once my song is past his time, or after the wait, also across the clock's wrap */
    deliver(&a, 1, 3, 900, 0xFFFFFF00u);
    assert(metro_net_fair_pass(&a, 900, 0xFFFFFF00u) == -1);
    assert(metro_net_fair_pass(&a, 900, 0xFFFFFF00u + NFAIR_WAIT - 1) == -1);
    assert(metro_net_fair_pass(&a, 901, 0xFFFFFF00u) == 3 && a.mine[3] == NFAIR_PASS && !metro_net_fair_won(&a, 3, 0));
    deliver(&a, 1, 4, 900, 0xFFFFFF00u);
    assert(metro_net_fair_pass(&a, 1, 0xFFFFFF00u + NFAIR_WAIT) == 4);
    assert(metro_net_fair_claim(&a, 110, goal, 950) == 5);

    /* a time of 0 is sent as 1 */
    memset(&a, 0, sizeof a);
    assert(metro_net_fair_claim(&a, 10, goal, 0) == 0 && a.mine[0] == 1);
}

/* two ends with random speeds, delays and freezes: exactly one winner per goal reached, the same seen by both */
static void match(void) {
    net_fair f[2];
    memset(f, 0, sizeof f);
    struct { uint32_t at, tick; int k; } wire[2][2 * NFAIR_GOALS];   /* wire[to], in order */
    int head_[2] = { 0, 0 }, tail[2] = { 0, 0 };
    uint32_t combo[2] = { 0, 0 }, tick[2] = { 100, 100 + rnd() % 40 }, last[2] = { 0, 0 };
    const uint32_t delay = rnd() % 400, rate[2] = { 20 + rnd() % 80, 20 + rnd() % 80 };
    for (uint32_t now = 1; now < 6000; now++) {
        for (int s = 0; s < 2; s++) {
            tick[s]++;
            while (head_[s] < tail[s] && wire[s][head_[s]].at <= now) {
                deliver(&f[s], 1 - s, wire[s][head_[s]].k, wire[s][head_[s]].tick, now);
                head_[s]++;
            }
            if (now < 4000 && rnd() % 100 < rate[s]) combo[s]++;
            int k = now < 4000 ? metro_net_fair_claim(&f[s], combo[s] / 10, goal, tick[s]) : -1;
            for (int pass = 0; pass < 2; pass++) {
                if (k >= 0) {
                    uint32_t at = now + delay + rnd() % 50;
                    if (at < last[1 - s]) at = last[1 - s];
                    last[1 - s] = at;
                    wire[1 - s][tail[1 - s]].at = at;
                    wire[1 - s][tail[1 - s]].tick = f[s].mine[k];
                    wire[1 - s][tail[1 - s]++].k = k;
                }
                k = metro_net_fair_pass(&f[s], tick[s], now);
            }
        }
    }
    for (int k = 0; k < NFAIR_GOALS; k++) {
        const int claimed = (f[0].mine[k] && f[0].mine[k] != NFAIR_PASS) || (f[1].mine[k] && f[1].mine[k] != NFAIR_PASS);
        assert(metro_net_fair_won(&f[0], k, 0) + metro_net_fair_won(&f[1], k, 1) == claimed);
        if (claimed) assert(f[0].mine[k] == f[1].his[k] && f[1].mine[k] == f[0].his[k]);
    }
}

int main(void) {
    rules();
    for (int i = 0; i < 2000; i++) match();
    return 0;
}
