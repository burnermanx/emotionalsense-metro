#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../game/net_mtrs.h"

/* the examples of server/PROTOCOL.md */
#define E_HELLO     "4d54525301011000000102030405060708090a0b0c0d0e0f00000000000000000000000000000000"
#define E_OPEN      "4d54525301021100000102030405060708090a0b0c0d0e0fc0c1c2c3c4c5c6c7c8c9cacbcccdcecf01"
#define E_PING      "4d54525301030000a0a1a2a3a4a5a6a7a8a9aaabacadaeaf"
#define E_LIST      "4d54525301040100a0a1a2a3a4a5a6a7a8a9aaabacadaeaf00"
#define E_HOST      "4d54525301050500a0a1a2a3a4a5a6a7a8a9aaabacadaeaf00726f6f6d"
#define E_ENTER     "4d54525301060900a0a1a2a3a4a5a6a7a8a9aaabacadaeaf005051525354555657"
#define E_KICK      "4d54525301070200a0a1a2a3a4a5a6a7a8a9aaabacadaeaf0100"
#define E_LEAVE     "4d54525301080800a0a1a2a3a4a5a6a7a8a9aaabacadaeaf5051525354555657"
#define E_DATA      "4d54525301100500a0a1a2a3a4a5a6a7a8a9aaabacadaeaf68656c6c6f"
#define E_CHALLENGE "4d54525301811000000102030405060708090a0b0c0d0e0fc0c1c2c3c4c5c6c7c8c9cacbcccdcecf"
#define E_WELCOME   "4d54525301821000000102030405060708090a0b0c0d0e0fa0a1a2a3a4a5a6a7a8a9aaabacadaeaf"
#define E_VERSION   "4d54525301830200000000000000000000000000000000000101"
#define E_ROOMS     "4d54525301841700a0a1a2a3a4a5a6a7a8a9aaabacadaeaf00010001505152535455565700000000000004726f6f6d"
#define E_OWNER     "4d54525301851600a0a1a2a3a4a5a6a7a8a9aaabacadaeaf02000100010050515253545556570641424332333400"
#define E_GUEST     "4d54525301851400a0a1a2a3a4a5a6a7a8a9aaabacadaeaf02000200010050515253545556570004726f6f6d"
#define E_ERROR     "4d54525301860200a0a1a2a3a4a5a6a7a8a9aaabacadaeaf0602"

static size_t unhex(const char *h, uint8_t *out) {
    size_t n = 0;
    for (; h[0] && h[1]; h += 2, n++) { unsigned v; assert(sscanf(h, "%2x", &v) == 1); out[n] = (uint8_t)v; }
    return n;
}

static volatile uint8_t sink;

/* in a block of its exact size, so that the sanitizer sees any read past it */
static int give_bytes(net_mtrs *s, const uint8_t *p, size_t n, uint32_t now) {
    uint8_t *m = malloc(n ? n : 1);
    memcpy(m, p, n);
    const uint8_t *data = NULL;
    int len = 0;
    const int r = metro_mtrs_input(s, m, n, now, &data, &len);
    if (r == MTRS_IN_DATA) for (int i = 0; i < len; i++) sink = data[i];
    free(m);
    return r;
}

static int give(net_mtrs *s, const char *hex, uint32_t now) {
    uint8_t p[2048];
    const size_t n = unhex(hex, p);
    return give_bytes(s, p, n, now);
}

static void expect(net_mtrs *s, uint32_t now, const char *hex) {
    uint8_t want[2048], out[MTRS_SEND_MAX];
    const size_t n = unhex(hex, want);
    assert(metro_mtrs_tick(s, now, out) == (int)n);
    assert(!memcmp(out, want, n));
}

static uint8_t nonce[16];

static void up(net_mtrs *s) {
    memset(s, 0, sizeof *s);
    metro_mtrs_start(s, 1, nonce, 0);
    expect(s, 0, E_HELLO);
    give(s, E_CHALLENGE, 0);
    expect(s, 0, E_OPEN);
    give(s, E_WELCOME, 0);
    assert(s->status == MTRS_UP);
    expect(s, 0, E_PING);
    expect(s, 0, E_LIST);
}

static void examples(void) {
    net_mtrs s;
    uint8_t out[MTRS_SEND_MAX], want[MTRS_SEND_MAX];
    uint32_t room;
    uint16_t slot;
    up(&s);
    assert((size_t)metro_mtrs_data(&s, "hello", 5, out) == unhex(E_DATA, want) && !memcmp(out, want, 29));
    metro_mtrs_host(&s, (const uint8_t *)"room", 4, 10);
    expect(&s, 10, E_HOST);
    give(&s, E_OWNER, 20);
    assert(s.role == 1 && s.slot == 1 && metro_mtrs_alive(&s, 0, 1) && !metro_mtrs_alive(&s, 0, 2));
    assert(metro_mtrs_peer(&s, &room, &slot) && !room && slot == 1);
    metro_mtrs_kick(&s, 1, 30);
    expect(&s, 30, E_KICK);
    assert(!metro_mtrs_alive(&s, 0, 1));
    metro_mtrs_leave(&s, 40);
    expect(&s, 40, E_LEAVE);

    up(&s);
    assert(give(&s, E_ROOMS, 5) == MTRS_IN_ROOMS && s.room[0].num && s.room[0].fresh && s.room[0].len == 4);
    const uint32_t num = s.room[0].num;
    assert(give(&s, E_ROOMS, 6) == MTRS_IN_ROOMS && s.room[0].num == num);   /* the same room keeps its number */
    metro_mtrs_enter(&s, num, 10);
    expect(&s, 10, E_ENTER);
    assert(metro_mtrs_alive(&s, num, 1));
    give(&s, E_GUEST, 20);
    assert(s.joined && metro_mtrs_peer(&s, &room, &slot) && room == num);
    give(&s, E_GUEST, 25);   /* the same number again: ignored */
    assert(s.state_at == 20);
    assert(give(&s, E_DATA, 30) == MTRS_IN_DATA);
    metro_mtrs_start(&s, 1, nonce, 100);
    assert(s.next_num == num);   /* a number is never used twice */

    up(&s);
    assert(give(&s, E_ERROR, 5) == MTRS_IN_NONE);
    memset(&s, 0, sizeof s);
    metro_mtrs_start(&s, 1, nonce, 0);
    give(&s, E_VERSION, 1);
    assert(s.status == MTRS_OTHER_VERSION);
    up(&s);
    give(&s, E_VERSION, 1);
    assert(s.status == MTRS_UP);   /* only while connecting */
}

/* every received example: truncated at every size, the key wrong, and each count wrong: nothing changes */
static void refused(void) {
    static const char *const in[] = { E_CHALLENGE, E_WELCOME, E_VERSION, E_ROOMS, E_OWNER, E_GUEST, E_ERROR, E_DATA };
    for (unsigned i = 0; i < sizeof in / sizeof *in; i++) {
        uint8_t p[256];
        const size_t n = unhex(in[i], p);
        net_mtrs s, before;
        if (i < 3) { memset(&s, 0, sizeof s); metro_mtrs_start(&s, 1, nonce, 0); }
        else up(&s);
        before = s;
        for (size_t cut = 0; cut < n; cut++) {
            give_bytes(&s, p, cut, 1);
            assert(!memcmp(&s, &before, sizeof s));
            if (cut >= MTRS_HEADER && p[5] != 0x10) {   /* the header agrees: the counts inside must not */
                uint8_t q[256];
                memcpy(q, p, cut);
                q[6] = (uint8_t)(cut - MTRS_HEADER);
                q[7] = 0;
                give_bytes(&s, q, cut, 1);
                assert(!memcmp(&s, &before, sizeof s));
            }
        }
        for (int k = 0; k < 16; k++) {
            uint8_t q[256];
            memcpy(q, p, n);
            q[8 + k] ^= 1;
            assert(give_bytes(&s, q, n, 1) == MTRS_IN_NONE);
            assert(!memcmp(&s, &before, sizeof s));
        }
    }
    static const struct { const char *ex; int at; } counts[] = {
        { E_ROOMS, 27 }, { E_ROOMS, 42 }, { E_OWNER, 38 }, { E_OWNER, 45 }, { E_GUEST, 38 }, { E_GUEST, 39 },
    };
    for (unsigned i = 0; i < sizeof counts / sizeof *counts; i++) {
        net_mtrs s, before;
        up(&s);
        before = s;
        uint8_t p[256];
        const size_t n = unhex(counts[i].ex, p);
        const uint8_t good = p[counts[i].at];
        for (int v = 0; v < 256; v++) {
            if (v == good) continue;
            p[counts[i].at] = (uint8_t)v;
            assert(give_bytes(&s, p, n, 1) == MTRS_IN_NONE);
            assert(!memcmp(&s, &before, sizeof s));
        }
    }
}

static uint32_t rnd(void) {
    static uint32_t x = 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

static void noise(void) {
    static uint8_t p[1400];
    static const uint8_t kinds[] = { 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x10 };
    net_mtrs s;
    up(&s);
    for (uint32_t i = 0; i < 1000000; i++) {
        const size_t n = rnd() % (i % 100 ? 96 : sizeof p);
        for (size_t k = 0; k < n; k++) p[k] = (uint8_t)(rnd() % (rnd() % 2 ? 4 : 256));
        if (n >= MTRS_HEADER && rnd() % 8) {   /* mostly a good header, to reach the parsers */
            memcpy(p, "MTRS", 4);
            p[4] = 1;
            p[5] = kinds[rnd() % sizeof kinds];
            p[6] = (uint8_t)(n - MTRS_HEADER);
            p[7] = (uint8_t)((n - MTRS_HEADER) >> 8);
            memcpy(p + 8, s.status == MTRS_UP ? s.token : s.nonce, 16);
        }
        give_bytes(&s, p, n, i);
        if (rnd() % 64 == 0) {
            uint8_t out[MTRS_SEND_MAX];
            metro_mtrs_host(&s, p, (int)(rnd() % 80), i);
            if (rnd() % 2) metro_mtrs_enter(&s, s.room[rnd() % MTRS_ROOMS].num, i);
            if (rnd() % 4 == 0) metro_mtrs_leave(&s, i);
            for (int k = 0; k < 8 && metro_mtrs_tick(&s, i, out); k++) {}
        }
        if (rnd() % 5000 == 0) metro_mtrs_start(&s, 1, nonce, i);
    }
}

/* a model of the server behind a path that loses 30%, repeats and reorders */
static struct { uint8_t p[128]; size_t n; uint32_t at; } wire[256];
static struct { int role, alive, guest, kicks, enters; uint16_t number; } srv;

static void reply(uint32_t now, uint8_t kind, const uint8_t *key, const void *body, size_t len) {
    uint8_t p[128];
    memcpy(p, "MTRS", 4);
    p[4] = 1; p[5] = kind; p[6] = (uint8_t)len; p[7] = 0;
    memcpy(p + 8, key, 16);
    memcpy(p + 24, body, len);
    if (rnd() % 10 < 3) return;
    for (int copy = 0; copy < (rnd() % 10 ? 1 : 2); copy++)
        for (int i = 0; i < 256; i++)
            if (!wire[i].n) {
                memcpy(wire[i].p, p, 24 + len);
                wire[i].n = 24 + len;
                wire[i].at = now + 10 + rnd() % 80;
                break;
            }
}

static void serve(const uint8_t *p, int n, uint32_t now) {
    static const uint8_t token[16] = { 7, 7, 7 };
    static const uint8_t mine[8] = { 1 }, theirs[8] = { 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57 };
    if (!srv.alive || rnd() % 10 < 3) return;
    const uint8_t kind = p[5], *key = p + 8, *b = p + 24;
    (void)n;
    if (kind == 1) { reply(now, 0x81, key, nonce, 16); return; }
    if (kind == 2) { reply(now, 0x82, key, token, 16); return; }
    assert(!memcmp(key, token, 16));
    if (kind == 4) {
        uint8_t l[64] = { 0, 1, 0, 1 };
        memcpy(l + 4, theirs, 8);
        l[18] = 4;
        memcpy(l + 19, "room", 4);
        reply(now, 0x84, token, l, 23);
        return;
    }
    if (kind == 5 && srv.role == 0) srv.role = 1;
    if (kind == 6 && srv.role == 0) { assert(!memcmp(b + 1, theirs, 8)); srv.role = 2; srv.enters++; }
    if (kind == 7 && srv.role == 1) { srv.guest = 0; srv.kicks++; }
    if (kind == 8 && srv.role && !memcmp(b, srv.role == 1 ? mine : theirs, 8)) srv.role = srv.guest = 0;
    uint8_t st[32] = { 0 };
    ++srv.number;
    st[0] = (uint8_t)srv.number; st[1] = (uint8_t)(srv.number >> 8);
    st[2] = (uint8_t)srv.role;
    st[4] = (uint8_t)(srv.role == 1 ? srv.guest : srv.role == 2);
    if (srv.role) memcpy(st + 6, srv.role == 1 ? mine : theirs, 8);
    reply(now, 0x85, token, st, 16);
}

static void run(net_mtrs *s, uint32_t *now, uint32_t ms) {
    for (const uint32_t end = *now + ms; *now < end; *now += 10) {
        uint8_t out[MTRS_SEND_MAX];
        int n, k = 0;
        while ((n = metro_mtrs_tick(s, *now, out)) != 0) { assert(++k < 8); serve(out, n, *now); }
        for (int i = 0; i < 256; i++)
            if (wire[i].n && *now >= wire[i].at) { give_bytes(s, wire[i].p, wire[i].n, *now); wire[i].n = 0; }
    }
}

static void lossy(void) {
    for (int game = 0; game < 50; game++) {
        net_mtrs s;
        uint32_t now = 1000;
        memset(&s, 0, sizeof s);
        memset(&srv, 0, sizeof srv);
        memset(wire, 0, sizeof wire);
        srv.alive = 1;
        /* 30% each way is half of the round trips: the 5 s are now and then not enough, and the player tries again */
        for (int tries = 0; tries < 3 && s.status != MTRS_UP; tries++) {
            metro_mtrs_start(&s, 1, nonce, now);
            run(&s, &now, 5000);
        }
        assert(s.status == MTRS_UP);
        metro_mtrs_host(&s, (const uint8_t *)"room", 4, now);
        run(&s, &now, 4000);
        assert(srv.role == 1 && s.role == 1);
        metro_mtrs_leave(&s, now);
        run(&s, &now, 8000);
        assert(!srv.role && !s.role && s.room[0].num);
        const uint32_t num = s.room[0].num;
        for (int again = 0; again < 2; again++) {   /* enter, leave, return to the same room */
            metro_mtrs_enter(&s, num, now);
            run(&s, &now, 4000);
            assert(srv.role == 2 && s.joined && metro_mtrs_alive(&s, num, 1));
            metro_mtrs_leave(&s, now);
            run(&s, &now, 4000);
            assert(!srv.role && !s.role);
        }
        metro_mtrs_host(&s, (const uint8_t *)"room", 4, now);
        run(&s, &now, 3000);
        srv.guest = 3;   /* sends nothing: removed after 5 s */
        run(&s, &now, 4500);
        assert(srv.guest == 3 && !srv.kicks);
        run(&s, &now, 10000);
        assert(!srv.guest && srv.kicks);
        srv.kicks = 0;
        srv.guest = 4;   /* this one sends game packets */
        for (int i = 0; i < 100; i++) { run(&s, &now, 100); if (s.slot == 4) metro_mtrs_heard(&s); }
        assert(srv.guest == 4 && !srv.kicks);
        srv.alive = 0;
        memset(wire, 0, sizeof wire);
        run(&s, &now, s.state_at + 14900 - now);
        assert(s.status == MTRS_UP);
        run(&s, &now, 200);
        assert(s.status == MTRS_LOST && !metro_mtrs_alive(&s, 0, 4));
    }
    net_mtrs s;
    uint32_t now = 0;
    memset(&s, 0, sizeof s);
    srv.alive = 0;
    metro_mtrs_start(&s, 1, nonce, now);
    run(&s, &now, 4900);
    assert(s.status == MTRS_CONNECTING);
    run(&s, &now, 200);
    assert(s.status == MTRS_NO_ANSWER);
}

static void addresses(void) {
    uint32_t ip;
    uint16_t port;
    assert(metro_mtrs_address("127.0.0.1:47310", &ip, &port) && ip == 0x7F000001u && port == 47310);
    assert(metro_mtrs_address("10.97.1.1:1", &ip, &port) && port == 1);
    assert(metro_mtrs_address("192.168.0.10:65535", &ip, &port));
    static const char *const bad[] = { "", "1.2.3.4", "1.2.3.4:", "1.2.3.4:0", "1.2.3.4:65536", "0.0.0.0:47310", "224.0.0.1:47310",
                                       "255.255.255.255:47310", "256.1.1.1:5", "1.2.3:5", "1.2.3.4.5:6", "host:47310", " 1.2.3.4:5",
                                       "1.2.3.4:5 ", "1.2.3.4:-5", "::1:5", "1.2.3.4:4294967297" };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) assert(!metro_mtrs_address(bad[i], &ip, &port));
    assert(!metro_mtrs_address(NULL, &ip, &port));
}

int main(void) {
    for (int i = 0; i < 16; i++) nonce[i] = (uint8_t)i;
    examples();
    refused();
    noise();
    lossy();
    addresses();
    puts("net_mtrs: ok");
    return 0;
}
