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
    metro_mtrs_host(&s, (const uint8_t *)"room", 4, 0, 10);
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
    /* K_VERSION carries no key anyone must know: it counts only if no CHALLENGE comes until the deadline */
    give(&s, E_VERSION, 1);
    assert(s.status == MTRS_CONNECTING);
    (void)metro_mtrs_tick(&s, 6000, out);
    assert(s.status == MTRS_OTHER_VERSION);
    metro_mtrs_start(&s, 1, nonce, 0);
    give(&s, E_VERSION, 1);
    give(&s, E_CHALLENGE, 2);
    (void)metro_mtrs_tick(&s, 6000, out);
    assert(s.status == MTRS_NO_ANSWER);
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
    static const uint8_t kinds[] = { 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x88, 0x10 };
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
            metro_mtrs_host(&s, p, (int)(rnd() % 80), (int)(i & 1), i);
            if (i % 3 == 0) metro_mtrs_search(&s, i % 4 ? "ABC234" : NULL, i);
            if (rnd() % 2) metro_mtrs_enter(&s, s.room[rnd() % MTRS_ROOMS].num, i);
            if (rnd() % 4 == 0) metro_mtrs_leave(&s, i);
            for (int k = 0; k < 8 && metro_mtrs_tick(&s, i, out); k++) {}
        }
        if (rnd() % 5000 == 0) metro_mtrs_start(&s, 1, nonce, i);
    }
}

#define TOKEN "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf"
#define ID    "5051525354555657"
#define E_HOSTP     "4d54525301050500" TOKEN "01726f6f6d"
#define E_BYCODE    "4d54525301060700" TOKEN "01414243323334"
#define E_BYCODE10  "4d54525301060b00" TOKEN "0141424332333444454647"
#define E_MOVED     "4d54525301880600" TOKEN "5db8d822ceb8"
#define E_MOVED_OWN "4d54525301880e00" TOKEN "5db8d822ceb8e0e1e2e3e4e5e6e7"

/* a STATE with the given role, code and notice */
static size_t state(uint8_t *p, uint16_t number, int role, const char *code, const char *notice) {
    const size_t cl = strlen(code), nl = strlen(notice);
    unhex("4d54525301850000" TOKEN, p);
    uint8_t *b = p + 24;
    memset(b, 0, 16);
    b[0] = (uint8_t)number; b[1] = (uint8_t)(number >> 8);
    b[2] = (uint8_t)role;
    b[4] = role == 2;
    if (role) unhex(ID, b + 6);
    b[14] = (uint8_t)cl;
    memcpy(b + 15, code, cl);
    b[15 + cl] = (uint8_t)nl;
    memcpy(b + 16 + cl, notice, nl);
    p[6] = (uint8_t)(16 + cl + nl);
    return 24 + 16 + cl + nl;
}

static void give_state(net_mtrs *s, uint16_t number, int role, const char *code, const char *notice, uint32_t now) {
    uint8_t p[256];
    const size_t n = state(p, number, role, code, notice);
    give_bytes(s, p, n, now);
}

static void give_refusal(net_mtrs *s, int reason, uint32_t now) {
    uint8_t p[64];
    const size_t n = unhex("4d54525301860200" TOKEN "0600", p);
    p[n - 1] = (uint8_t)reason;
    give_bytes(s, p, n, now);
}

/* the ENTERs sent up to `end` */
static int enters(net_mtrs *s, uint32_t now, uint32_t end) {
    uint8_t out[MTRS_SEND_MAX];
    int count = 0;
    for (; now <= end; now += 10)
        while (metro_mtrs_tick(s, now, out)) count += out[5] == 6;
    return count;
}

static void codes(void) {
    net_mtrs s;
    uint32_t room;
    uint16_t slot;

    /* a private room, and the code of its owner's STATE */
    up(&s);
    metro_mtrs_host(&s, (const uint8_t *)"room", 4, 1, 10);
    expect(&s, 10, E_HOSTP);
    give_state(&s, 1, 1, "ABC234", "", 20);
    assert(!strcmp(s.code, "ABC234"));
    give_state(&s, 2, 1, "ABCDEFGHJK", "", 30);
    assert(!strcmp(s.code, "ABCDEFGHJK"));
    give_state(&s, 3, 1, "ABC1", "", 40);   /* '1' is not in the alphabet */
    assert(!s.code[0]);
    give_state(&s, 4, 1, "ABC234", "", 50);
    metro_mtrs_leave(&s, 60);
    assert(!s.code[0]);
    give_state(&s, 5, 1, "ABC234", "", 70);   /* the LEAVE not there yet */
    assert(!s.code[0]);

    /* a STATE with code and notice, cut at every size */
    up(&s);
    {
        uint8_t p[256], q[256];
        const size_t n = state(p, 1, 2, "ABC234", "room");
        const net_mtrs before = s;
        for (size_t cut = 0; cut < n; cut++) {
            give_bytes(&s, p, cut, 1);
            if (cut >= MTRS_HEADER) {
                memcpy(q, p, cut);
                q[6] = (uint8_t)(cut - MTRS_HEADER);
                give_bytes(&s, q, cut, 1);
            }
            assert(!memcmp(&s, &before, sizeof s));
        }
    }

    /* search, leave, found, enter */
    up(&s);
    assert(give(&s, E_ROOMS, 1) == MTRS_IN_ROOMS && s.room[0].num);
    metro_mtrs_search(&s, "ABC234", 10);
    assert(s.search == MTRS_FIND_SEARCHING && !s.room[0].num);
    expect(&s, 10, E_BYCODE);
    assert(give(&s, E_ROOMS, 11) == MTRS_IN_NONE && !s.room[0].num);
    give_state(&s, 1, 2, "", "room", 20);
    assert(s.search == MTRS_FIND_SEARCHING && !s.room[0].fresh);
    expect(&s, 20, E_LEAVE);
    give_state(&s, 2, 0, "", "", 30);
    assert(s.search == MTRS_FIND_FOUND && s.room[0].fresh && s.room[0].len == 4 && !memcmp(s.room[0].notice, "room", 4));
    s.room[0].fresh = 0;
    for (uint32_t t = 40; t <= 3030; t += 10) {   /* no LIST, and new again after 3 s */
        uint8_t out[MTRS_SEND_MAX];
        while (metro_mtrs_tick(&s, t, out)) assert(out[5] == 3);
    }
    assert(s.room[0].fresh);
    const uint32_t num = s.room[0].num;
    metro_mtrs_enter(&s, num, 4000);
    {
        uint8_t out[MTRS_SEND_MAX], want[MTRS_SEND_MAX];
        const size_t n = unhex(E_BYCODE, want);
        while (metro_mtrs_tick(&s, 4000, out) && out[5] != 6) {}
        assert(!memcmp(out, want, n));
    }
    give_state(&s, 3, 2, "", "room", 4010);
    assert(s.joined && metro_mtrs_peer(&s, &room, &slot) && room == num);
    metro_mtrs_leave(&s, 4020);
    assert(s.search == MTRS_FIND_FOUND && s.room[0].num == num);
    give_state(&s, 4, 0, "", "", 4030);
    metro_mtrs_enter(&s, num, 4040);
    give_refusal(&s, 3, 4050);   /* busy: the room stays */
    assert(s.want == MTRS_WANT_NONE && s.room[0].num == num);
    metro_mtrs_enter(&s, num, 4060);
    give_refusal(&s, 2, 4070);   /* gone: off the list, the code out of use */
    assert(s.want == MTRS_WANT_NONE && !s.room[0].num && !s.find[0] && s.search == MTRS_FIND_ABSENT);

    /* every answer ends the search with one ENTER */
    static const struct { int reason, result; } r[] = {
        { 2, MTRS_FIND_ABSENT }, { 3, MTRS_FIND_BUSY }, { 6, MTRS_FIND_TRIES }, { 7, MTRS_FIND_EDITION },
    };
    for (unsigned i = 0; i < sizeof r / sizeof *r; i++) {
        up(&s);
        metro_mtrs_search(&s, "ABC234", 10);
        expect(&s, 10, E_BYCODE);
        give_refusal(&s, r[i].reason, 20);
        assert(s.search == r[i].result && !s.find[0] && s.want == MTRS_WANT_NONE);
        assert(!enters(&s, 30, 8000));
    }
    up(&s);
    metro_mtrs_search(&s, "ABCDEFGHJK", 10);
    assert(!enters(&s, 0, 0));
    metro_mtrs_search(&s, "abc", 10);   /* not a code: back to the list */
    assert(s.search == MTRS_FIND_NONE && !s.find[0] && s.want == MTRS_WANT_NONE);
    metro_mtrs_search(&s, "ABC234DEFG", 10);
    expect(&s, 10, E_BYCODE10);
    assert(give(&s, E_MOVED_OWN, 20) == MTRS_IN_NONE && s.search == MTRS_FIND_SEARCHING);
    s.follow = 0;   /* already on the other server */
    give(&s, E_MOVED, 20);
    assert(s.search == MTRS_FIND_ELSEWHERE && !enters(&s, 30, 8000));

    /* no answer: every 2 s, not every 500 ms */
    up(&s);
    metro_mtrs_search(&s, "ABC234", 0);
    assert(enters(&s, 0, 3990) == 2);

    /* started while still in a room: out first, and that room's STATE is not the answer */
    up(&s);
    assert(give(&s, E_ROOMS, 1) == MTRS_IN_ROOMS);
    metro_mtrs_enter(&s, s.room[0].num, 10);
    give_state(&s, 1, 2, "", "old!", 20);
    metro_mtrs_search(&s, "ABC234", 30);
    expect(&s, 30, E_LEAVE);
    give_state(&s, 2, 2, "", "old!", 40);
    assert(s.want == MTRS_WANT_SEARCH && !s.room[0].num);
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
    if (kind == 6 && srv.role == 0) { assert(b[0] ? !memcmp(b + 1, "ABC234", 6) : !memcmp(b + 1, theirs, 8)); srv.role = 2; srv.enters++; }
    if (kind == 7 && srv.role == 1) { srv.guest = 0; srv.kicks++; }
    if (kind == 8 && srv.role && !memcmp(b, srv.role == 1 ? mine : theirs, 8)) srv.role = srv.guest = 0;
    uint8_t st[32] = { 0 };
    ++srv.number;
    st[0] = (uint8_t)srv.number; st[1] = (uint8_t)(srv.number >> 8);
    st[2] = (uint8_t)srv.role;
    st[4] = (uint8_t)(srv.role == 1 ? srv.guest : srv.role == 2);
    if (srv.role) memcpy(st + 6, srv.role == 1 ? mine : theirs, 8);
    if (srv.role == 2) { st[15] = 4; memcpy(st + 16, "room", 4); }
    reply(now, 0x85, token, st, srv.role == 2 ? 20 : 16);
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
        metro_mtrs_host(&s, (const uint8_t *)"room", 4, 0, now);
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
        metro_mtrs_host(&s, (const uint8_t *)"room", 4, 0, now);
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

/* search, get out, then enter by code, over the same bad path */
static void lossy_codes(void) {
    for (int game = 0; game < 50; game++) {
        net_mtrs s;
        uint32_t now = 1000;
        memset(&s, 0, sizeof s);
        memset(&srv, 0, sizeof srv);
        memset(wire, 0, sizeof wire);
        srv.alive = 1;
        for (int tries = 0; tries < 3 && s.status != MTRS_UP; tries++) {
            metro_mtrs_start(&s, 1, nonce, now);
            run(&s, &now, 5000);
        }
        assert(s.status == MTRS_UP);
        metro_mtrs_search(&s, "ABC234", now);
        run(&s, &now, 12000);
        assert(s.search == MTRS_FIND_FOUND && !srv.role && !s.role && s.room[0].num);
        metro_mtrs_enter(&s, s.room[0].num, now);
        run(&s, &now, 4000);
        assert(srv.role == 2 && s.joined);
        metro_mtrs_leave(&s, now);
        run(&s, &now, 4000);
        assert(!srv.role && !s.role);
    }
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

#define E_SERVERS   "4d54525301090000a0a1a2a3a4a5a6a7a8a9aaabacadaeaf"
#define E_LIST_OF   "4d54525301870700a0a1a2a3a4a5a6a7a8a9aaabacadaeaf015db8d822ceb8"
#define E_MOVED     "4d54525301880600a0a1a2a3a4a5a6a7a8a9aaabacadaeaf5db8d822ceb8"
#define E_MEET      "4d545253010a1700a0a1a2a3a4a5a6a7a8a9aaabacadaeaf5db8d822ceb8e0e1e2e3e4e5e6e7005051525354555657"
#define E_KNOCK     "4d54525301260000000102030405060708090a0b0c0d0e0f"
#define FAR_IP      0x5DB8D822u   /* 93.184.216.34 */

/* a ROOMS of one room at ip:port */
static int give_room(net_mtrs *s, uint32_t ip, uint16_t port, uint8_t id) {
    uint8_t p[128];
    const size_t n = unhex(E_ROOMS, p);
    memset(p + MTRS_HEADER + 4, id, 8);
    uint8_t *e = p + MTRS_HEADER + 12;
    e[0] = (uint8_t)(ip >> 24); e[1] = (uint8_t)(ip >> 16); e[2] = (uint8_t)(ip >> 8); e[3] = (uint8_t)ip;
    e[4] = (uint8_t)port; e[5] = (uint8_t)(port >> 8);
    return give_bytes(s, p, n, 1);
}

static void mesh(void) {
    static const uint8_t ticket[8] = { 0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7 }, id[8] = { 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57 };
    net_mtrs s, far;
    uint8_t out[MTRS_SEND_MAX], want[MTRS_SEND_MAX], p[128];
    const uint8_t *data;
    int len;
    uint32_t ip;
    uint16_t port;
    up(&s);
    size_t n = unhex(E_SERVERS, want);
    assert(metro_mtrs_servers(&s, out) == (int)n && !memcmp(out, want, n));
    n = unhex(E_MEET, want);
    assert(metro_mtrs_meet(&s, FAR_IP, 47310, ticket, id, NULL, out) == (int)n && !memcmp(out, want, n));
    assert(metro_mtrs_meet(&s, FAR_IP, 47310, ticket, NULL, "ABCD", out) == MTRS_HEADER + 15 + 4 && out[MTRS_HEADER + 14] == 1);
    n = unhex(E_LIST_OF, p);
    assert(metro_mtrs_input(&s, p, n, 1, &data, &len) == MTRS_IN_SERVERS && len == 6);
    metro_mtrs_entry(data, 0, &ip, &port);
    assert(ip == FAR_IP && port == 47310);
    for (size_t cut = 0; cut < n; cut++) {   /* cut at every size, the header agreeing or not */
        assert(give_bytes(&s, p, cut, 1) == MTRS_IN_NONE);
        if (cut < MTRS_HEADER) continue;
        uint8_t q[128];
        memcpy(q, p, cut);
        q[6] = (uint8_t)(cut - MTRS_HEADER);
        assert(give_bytes(&s, q, cut, 1) == MTRS_IN_NONE);
    }
    assert(give(&s, E_KNOCK, 1) == MTRS_IN_NONE);

    /* another server's room: listed, and only entered through a session there */
    assert(give_room(&s, FAR_IP, 47310, 1) == MTRS_IN_ROOMS && s.room[0].num && s.room[0].ip == FAR_IP && s.room[0].port == 47310);
    metro_mtrs_enter(&s, s.room[0].num, 2);
    assert(s.want == MTRS_WANT_NONE);
    memset(&far, 0, sizeof far);
    metro_mtrs_start(&far, 1, nonce, 0);
    metro_mtrs_join(&far, &s.room[0], 0);
    assert(far.want == MTRS_WANT_GUEST && far.want_room == s.room[0].num && !far.room[0].ip);

    /* forbidden, private and blocked addresses, and a port under 1024 */
    static metro_server_list blocks;
    assert(metro_servers_parse((const uint8_t *)"{\"format\":1,\"servers\":[],\"blocked\":[\"93.184.216.0/24\"]}", strlen("{\"format\":1,\"servers\":[],\"blocked\":[\"93.184.216.0/24\"]}"), &blocks));
    static const struct { uint32_t ip; uint16_t port; int private_, listed; } k[] = {
        { 0x00000001u, 47310, 1, 0 }, { 0xE0000001u, 47310, 1, 0 }, { 0xA9FE0001u, 47310, 1, 0 }, { 0x0A000001u, 47310, 0, 0 },
        { 0x0A000001u, 47310, 1, 1 }, { 0x7F000001u, 47310, 0, 0 }, { 0x08080808u, 1023, 0, 0 }, { 0x08080808u, 47310, 0, 1 },
        { FAR_IP, 47310, 0, 0 } };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
        up(&s);
        s.blocks = &blocks;
        s.private_ = k[i].private_;
        assert(give_room(&s, k[i].ip, k[i].port, 1) == MTRS_IN_ROOMS && (s.room[0].num != 0) == k[i].listed);
    }

    /* MOVED: followed once; the second one is "elsewhere" */
    up(&s);
    metro_mtrs_search(&s, "ABCDEF2345", 1);
    n = unhex(E_MOVED, p);
    assert(metro_mtrs_input(&s, p, n, 2, &data, &len) == MTRS_IN_MOVED && len == 6 && s.search == MTRS_FIND_SEARCHING &&
           s.want == MTRS_WANT_NONE && s.find[0]);
    assert(metro_mtrs_input(&s, p, n, 3, &data, &len) == MTRS_IN_NONE);   /* no search is out here any more */
    up(&s);
    metro_mtrs_search(&s, "ABCDEF2345", 1);
    s.follow = 0;
    assert(metro_mtrs_input(&s, p, n, 2, &data, &len) == MTRS_IN_NONE && s.search == MTRS_FIND_ELSEWHERE && !s.find[0]);
}

/* a closed server: MOVED to the owner, HOST with the ticket as id, and "no such room" while it is awaited */
static void closed(void) {
    static const uint8_t ticket[8] = { 0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7 };
    static const char no_room[] = "4d54525301860200a0a1a2a3a4a5a6a7a8a9aaabacadaeaf0602";
    net_mtrs s;
    uint8_t out[MTRS_SEND_MAX], want[MTRS_SEND_MAX], p[128];
    const uint8_t *data;
    int len;
    up(&s);
    metro_mtrs_host(&s, (const uint8_t *)"room", 4, 0, 1);
    size_t n = unhex(E_MOVED_OWN, p);
    assert(metro_mtrs_input(&s, p, n, 2, &data, &len) == MTRS_IN_NONE);   /* the room is not there yet */
    s.role = 1;
    s.slot = 3;
    assert(metro_mtrs_input(&s, p, n, 2, &data, &len) == MTRS_IN_NONE);   /* there is a guest */
    s.slot = 0;
    for (int i = 0; i < 2; i++)   /* a repeated one says the same; net_link ignores it while moving */
        assert(metro_mtrs_input(&s, p, n, 2, &data, &len) == MTRS_IN_OWNER_MOVED && len == 14 && !memcmp(data + 6, ticket, 8));
    for (size_t cut = MTRS_HEADER; cut < n; cut++) {
        if (cut == MTRS_HEADER + 6) continue;   /* that is the guest's MOVED */
        uint8_t q[128];
        memcpy(q, p, cut);
        q[6] = (uint8_t)(cut - MTRS_HEADER);
        assert(give_bytes(&s, q, cut, 2) == MTRS_IN_NONE);
    }
    up(&s);
    metro_mtrs_host(&s, (const uint8_t *)"room", 4, 0, 1);
    metro_mtrs_host_id(&s, ticket);
    n = unhex("4d54525301050d00a0a1a2a3a4a5a6a7a8a9aaabacadaeaf02e0e1e2e3e4e5e6e7726f6f6d", want);
    int got = 0;
    for (int i = 0, k; i < 4 && (k = metro_mtrs_tick(&s, 1, out)) > 0; i++)
        if (out[5] == 5) got = k == (int)n && !memcmp(out, want, n);
    assert(got);

    static const mtrs_room kept = { .id = { 1 }, .len = 1, .num = 7, .ip = FAR_IP, .port = 47310 };
    up(&s);
    metro_mtrs_ticket(&s, &kept, ticket, 1);
    assert(s.want == MTRS_WANT_GUEST && s.want_room == 7 && !s.room[0].ip && !memcmp(s.room[0].id, ticket, 8) && s.wait);
    n = unhex(no_room, p);
    assert(metro_mtrs_input(&s, p, n, 2, &data, &len) == MTRS_IN_NONE && s.want == MTRS_WANT_GUEST && s.room[0].num == 7);
    s.wait = 0;   /* the time is over */
    assert(metro_mtrs_input(&s, p, n, 3, &data, &len) == MTRS_IN_NONE && s.want == MTRS_WANT_NONE && !s.room[0].num);

    up(&s);
    metro_mtrs_search(&s, "ABCDEF2345", 1);
    metro_mtrs_ticket(&s, NULL, ticket, 1);
    got = 0;
    for (int i = 0, k; i < 4 && (k = metro_mtrs_tick(&s, 1, out)) > 0; i++)
        if (out[5] == 6) got = k == MTRS_HEADER + 9 && !out[MTRS_HEADER] && !memcmp(out + MTRS_HEADER + 1, ticket, 8);
    assert(got);   /* by id, not by code */
    n = unhex(no_room, p);
    assert(metro_mtrs_input(&s, p, n, 2, &data, &len) == MTRS_IN_NONE && s.search == MTRS_FIND_SEARCHING);
}

int main(void) {
    for (int i = 0; i < 16; i++) nonce[i] = (uint8_t)i;
    mesh();
    closed();
    examples();
    refused();
    noise();
    codes();
    lossy();
    lossy_codes();
    addresses();
    puts("net_mtrs: ok");
    return 0;
}
