/* The rival's lane: the message there and back, every bad field, random bytes, 30 % loss, let go and held again, and the late drawing. */
#include "../game/net_lane.h"

#undef NDEBUG   /* the release build keeps these asserts */
#include <assert.h>
#include <string.h>

static uint32_t rnd(void) {   /* xorshift: a fixed seed, so a failure repeats */
    static uint32_t x = 0x1B1B1B1Bu;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

static const uint8_t head[7] = { 1, 0, 2, 0, 0x90, 0x01, 1 };
static net_lane_mine mine;
static net_lane_his his, keep;
static uint32_t frame;

static int make(uint8_t *out, uint8_t keys) {
    frame += 10;
    return metro_net_lane_make(&mine, head, 1000, NLANE_NOTES, keys, frame * 16u, frame, out);
}

static void there_and_back(void) {
    uint8_t m[NLANE_MAX], bad[NLANE_MAX + 3];
    const int sizes[] = { 0, 1, (int)NLANE_LAST };
    assert(NLANE_MAX <= 4 + 127);          /* the two ports and NET_DATA_MAX */
    for (int s = 0; s < 3; s++) {
        memset(&mine, 0, sizeof mine);
        memset(&his, 0, sizeof his);
        for (int i = 0; i < sizes[s]; i++) metro_net_lane_mine(&mine, (uint32_t)i * 3u, 12, 12, 0);
        const int len = make(m, 5);
        assert(len == NLANE_HEAD + 3 * sizes[s] && m[6] == 0x1B && m[8] == 1 && m[16] == sizes[s]);
        assert(metro_net_lane_hear(&his, m, len, 1, 1000, 7));
        assert(his.keys == 5 && his.total == NLANE_NOTES && !memcmp(his.st, mine.st, sizeof his.st) && (his.grade == 12) == (sizes[s] > 0));

        keep = his;
        assert(!metro_net_lane_hear(&his, m, len - 1, 1, 0, 8) && !metro_net_lane_hear(&his, m, len + 1, 1, 0, 8));
        assert(!metro_net_lane_hear(&his, m, len, 0, 0, 8));
        const struct { int at, v; } wrong[] = { { 6, 0x1A }, { 7, 1 }, { 8, 0 }, { 16, (int)NLANE_LAST + 1 } };
        for (int k = 0; k < 4; k++) {
            memcpy(bad, m, (size_t)len);
            bad[wrong[k].at] = (uint8_t)wrong[k].v;
            assert(!metro_net_lane_hear(&his, bad, len, 1, 0, 8));
        }
        if (sizes[s]) {     /* index, judgment and unknown bits of the last entry */
            const int e = len - 3;
            const uint8_t st[] = { 13, 0x40, 0x80, NLANE_HELD | NLANE_DROPPED };
            for (int k = 0; k < 4; k++) {
                memcpy(bad, m, (size_t)len);
                bad[e + 2] = st[k];
                assert(!metro_net_lane_hear(&his, bad, len, 1, 0, 8));
            }
            memcpy(bad, m, (size_t)len);
            bad[e] = (uint8_t)NLANE_NOTES; bad[e + 1] = (uint8_t)(NLANE_NOTES >> 8);
            assert(!metro_net_lane_hear(&his, bad, len, 1, 0, 8));
        }
        assert(!memcmp(&keep, &his, sizeof his));
    }
}

/* a long note let go is shown as the BREAK it is on his screen */
static void let_go(void) {
    uint8_t m[NLANE_MAX];
    memset(&mine, 0, sizeof mine);
    memset(&his, 0, sizeof his);
    metro_net_lane_mine(&mine, 7, 12, 0, 1);
    assert(metro_net_lane_hear(&his, m, make(m, 0), 1, 0, 1) && his.grade == 12 && !his.breaks);
    metro_net_lane_mine(&mine, 7, 0, 0, 1);
    assert(metro_net_lane_hear(&his, m, make(m, 0), 1, 0, 2) && his.grade == 1 && his.breaks == 1 && his.break_of[0] == 7);
}

static void noise(void) {
    static struct { net_lane_his h; uint8_t guard[64]; } box;
    memset(&box, 0, sizeof box);
    for (int i = 0; i < 200000; i++) {
        uint8_t m[NLANE_MAX + 8];
        for (size_t k = 0; k < sizeof m; k++) m[k] = (uint8_t)rnd();
        int len = (int)(rnd() % sizeof m);
        if (i & 1) {    /* mostly well formed, any index */
            m[6] = 0x1B; m[7] = 0; m[8] = 1; m[13] = m[14] = 0xFF; m[16] = (uint8_t)(rnd() % (NLANE_LAST + 1u));
            len = NLANE_HEAD + 3 * m[16];
            for (int k = 0; k < m[16]; k++) m[NLANE_HEAD + 3 * k + 2] = (uint8_t)(rnd() % 13u);
        }
        metro_net_lane_hear(&box.h, m, len, 1, rnd(), rnd());
        for (int k = 0; k < 64; k++) assert(!box.guard[k]);
    }
}

static void loss(void) {
    uint8_t m[NLANE_MAX];
    memset(&mine, 0, sizeof mine);
    memset(&his, 0, sizeof his);
    for (uint32_t i = 0; i < 1000u; i++) {
        const int held = !(i % 5u);
        if (held) metro_net_lane_mine(&mine, i, 8, 0, 1);
        if (held && !(i % 10u)) {       /* let go, held again, and the end */
            metro_net_lane_mine(&mine, i, 0, 0, 1);
            assert(mine.st[i] == NLANE_DROPPED);
            metro_net_lane_mine(&mine, i, 0, 0, 1);
            assert(mine.st[i] == NLANE_DROPPED);
            metro_net_lane_mine(&mine, i, 5, 0, 1);
            assert(mine.st[i] == (NLANE_HELD | 5u));
        }
        int len = make(m, (uint8_t)i);
        if (len && rnd() % 10u >= 3u) assert(metro_net_lane_hear(&his, m, len, 1, 0, frame));
        metro_net_lane_mine(&mine, i, (uint8_t)(1u + i % 12u), (uint8_t)(1u + i % 12u), held);
        len = make(m, 0);
        if (len && rnd() % 10u >= 3u) assert(metro_net_lane_hear(&his, m, len, 1, 0, frame));
    }
    assert(metro_net_lane_hear(&his, m, make(m, 0), 1, 0, frame));      /* one arrives at the end */
    assert(!memcmp(his.st, mine.st, sizeof his.st));
    metro_net_lane_mine(&mine, NLANE_NOTES, 1, 1, 0);                   /* past the last index: ignored */
    assert(!memcmp(his.st, mine.st, sizeof his.st));
}

static void pace(void) {
    uint8_t m[NLANE_MAX];
    memset(&mine, 0, sizeof mine);
    assert(metro_net_lane_make(&mine, head, 1, 10, 0, 1000, 1, m));
    assert(!metro_net_lane_make(&mine, head, 1, 10, 0, 1050, 2, m));     /* nothing new */
    assert(metro_net_lane_make(&mine, head, 1, 10, 1, 1060, 3, m));      /* a key */
    assert(!metro_net_lane_make(&mine, head, 1, 10, 0, 1061, 3, m));     /* one a frame */
    assert(metro_net_lane_make(&mine, head, 1, 10, 1, 1160, 4, m));      /* 100 ms */
}

static void late(void) {
    memset(&his, 0, sizeof his);
    int32_t now = 0, drawn = 0;
    for (int i = 0; i < 4000; i++) {
        now += (int32_t)(rnd() % 8u);
        his.behind = i < 1000 ? 10.f : i < 2500 ? 300.f : 0.f;     /* tpb 192: 10 is not late */
        const int32_t t = metro_net_lane_time(&his, now, 192);
        assert(t >= drawn && t <= now);
        drawn = t;
        if (i == 999) assert(t == now);
        if (i == 2499) assert(now - t == 300);
    }
    assert(now == drawn);
    assert(metro_net_lane_time(&his, 0, 192) == 0);                  /* a new song starts on time */

    uint8_t m[NLANE_MAX];
    memset(&mine, 0, sizeof mine);
    memset(&his, 0, sizeof his);
    const int len = make(m, 0);                                      /* his song time: 1000 */
    for (int i = 0; i < 200; i++) assert(metro_net_lane_hear(&his, m, len, 1, 1150, (uint32_t)i));
    assert(his.behind > 149.f && his.behind < 151.f);
}

/* a made-up song time must not push the lane out of an int32 (fuzzer, round 111) */
static void far(void) {
    memset(&mine, 0, sizeof mine);
    memset(&his, 0, sizeof his);
    uint8_t m[NLANE_MAX];
    const int len = make(m, 0);
    for (int i = 0; i < 200; i++) assert(metro_net_lane_hear(&his, m, len, 1, 0x80000000u, (uint32_t)i));
    assert(his.behind >= -65536.f && his.behind <= 65536.f);
    for (int i = 0; i < 200; i++) assert(metro_net_lane_hear(&his, m, len, 1, 0x7FFFFFFFu, (uint32_t)i));
    assert(his.behind >= -65536.f && his.behind <= 65536.f);
    (void)metro_net_lane_time(&his, 0, 192);
    (void)metro_net_lane_time(&his, INT32_MAX, 192);
    (void)metro_net_lane_time(&his, INT32_MIN + 1, 192);
}

int main(void) {
    far();
    there_and_back();
    noise();
    loss();
    let_go();
    pace();
    late();
    char t[12];
    metro_net_lane_text(1, t); assert(!strcmp(t, "BREAK"));
    metro_net_lane_text(2, t); assert(!strcmp(t, "MAX 1%"));
    metro_net_lane_text(3, t); assert(!strcmp(t, "MAX 10%"));
    metro_net_lane_text(11, t); assert(!strcmp(t, "MAX 90%"));
    metro_net_lane_text(12, t); assert(!strcmp(t, "MAX 100%"));
    return 0;
}
