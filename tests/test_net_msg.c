/* Every message of the network mode is accepted only with its size, its direction, its player and its fields in range. */
#include "../game/net_msg.h"

#undef NDEBUG   /* the release build keeps these asserts */
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static uint8_t levels[30 * NET_LEVEL_STRIDE];   /* every chart of every song has a level, set in main */
static const net_limits lim = { 20, 30, 0, 4, levels };
static const uint8_t mac[6] = { 0x02, 0, 0, 0x46, 0, 0 };   /* has zeros, as a real one may */
static const char *check(const uint8_t *p, size_t n, int sender) { int t; return metro_net_msg_check(p, n, sender, mac, &lim, &t); }

/* channel 200 and one message of zeros; returns the packet's size */
static size_t msg(uint8_t *p, int type, int size, int player) {
    memset(p, 0, 80);
    p[0] = 200; p[2] = (uint8_t)type;
    if (size > 2) p[4] = (uint8_t)player;
    if (type == 0x04 || type == 0x05) memcpy(p + 6, mac, 6);
    return 2u + (size_t)size;
}

/* xorshift: a fixed seed, so a failure repeats */
static uint32_t rnd(void) {
    static uint32_t x = 0x96969696u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

#define IS(why, expr) do { const char *w = (expr); assert(w && !strcmp(w, why)); } while (0)

int main(void) {
    memset(levels, 1, sizeof levels);
    for (int i = 0; i < 30; i++) levels[i * NET_LEVEL_STRIDE + 65] = 0;   /* the mode that has a fourth column */
    /* type, size, a sender that may send it, the player byte it sends, 1 when the other side may not */
    static const int t[][5] = {
        { 0x01, 4, 0, 0, 0 }, { 0x01, 4, 1, 1, 0 }, { 0x02, 4, 0, 1, 1 }, { 0x03, 2, 0, 0, 0 }, { 0x04, 56, 1, 1, 1 },
        { 0x05, 56, 0, 0, 1 }, { 0x06, 12, 0, 9, 1 }, { 0x07, 10, 1, 1, 0 }, { 0x08, 4, 1, 1, 1 }, { 0x09, 4, 0, 1, 1 },
        { 0x0A, 4, 0, 1, 0 }, { 0x0B, 4, 1, 0, 0 }, { 0x0C, 12, 0, 0, 1 }, { 0x0D, 4, 1, 1, 1 }, { 0x0E, 8, 0, 0x13, 1 },
        { 0x0F, 8, 1, 1, 0 }, { 0x10, 8, 0, 0, 0 }, { 0x11, 4, 1, 1, 0 }, { 0x12, 4, 0, 0, 0 }, { 0x13, 4, 1, 1, 0 },
        { 0x14, 4, 0, 2, 0 }, { 0x15, 4, 1, 2, 0 }, { 0x16, 20, 1, 1, 1 }, { 0x17, 20, 0, 0, 1 }, { 0x18, 4, 1, 1, 1 },
        { 0x19, 4, 0, 0, 1 },
    };
    uint8_t p[160];
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        int type = t[i][0], size = t[i][1], sender = t[i][2], player = t[i][3];
        size_t n = msg(p, type, size, player);
        assert(!check(p, n, sender));
        assert(check(p, n - 1, sender));                             /* truncated */
        IS("leftover byte", check(p, n + 1, sender));
        if (t[i][4]) IS("wrong direction", check(p, n, !sender));
        if (size > 2 && type != 0x06 && type != 0x0C && type != 0x0E) { p[4] = 200; assert(check(p, n, sender)); }
    }
    size_t n = msg(p, 0x1A, 4, 0);
    IS("unknown type", check(p, n, 0));
    n = msg(p, 0, 4, 0);
    IS("unknown type", check(p, n, 0));
    p[0] = 200; IS("too short", check(p, 3, 0));

    /* each range: the last value that passes and the first that does not */
    const struct { int type, size, sender, at, last; } r[] = {
        { 0x04, 56, 1, 45, 30 }, { 0x04, 56, 1, 47, 8 }, { 0x05, 56, 0, 47, 8 }, { 0x06, 12, 0, 4, 19 }, { 0x06, 12, 0, 8, 3 },
        { 0x06, 12, 0, 9, 4 }, { 0x0C, 12, 0, 2, 4 }, { 0x0C, 12, 0, 3, 3 }, { 0x0C, 12, 0, 4, 29 }, { 0x12, 4, 0, 3, 10 },
    };
    for (unsigned i = 0; i < sizeof r / sizeof *r; i++) {
        n = msg(p, r[i].type, r[i].size, r[i].sender);
        p[2 + r[i].at] = (uint8_t)r[i].last;
        assert(!check(p, n, r[i].sender));
        p[2 + r[i].at]++;
        assert(check(p, n, r[i].sender));
    }
    /* the key mode: 0..4 on the CE, 1..5 on the BS; 06 byte 9, 0C byte 2 */
    const net_limits bs = { 20, 30, 1, 5, levels };
    const int at[][2] = { { 0x06, 9 }, { 0x0C, 2 } };
    for (int i = 0; i < 2; i++) {
        int t2;
        n = msg(p, at[i][0], 12, 0);
        p[2 + at[i][1]] = 5;
        IS("mode out of range", check(p, n, 0));
        assert(!metro_net_msg_check(p, n, 0, mac, &bs, &t2));
        p[2 + at[i][1]] = 6;
        IS("mode out of range", check(p, n, 0));
        IS("mode out of range", metro_net_msg_check(p, n, 0, mac, &bs, &t2));
    }
    {   /* a chart of level 0 does not exist, and the BS has no key mode 0 */
        int t2;
        const int song = 3 * NET_LEVEL_STRIDE;
        n = msg(p, 0x0C, 12, 0);
        p[4] = 1; p[5] = 2; p[6] = 3;                      /* mode 1, MX, song 3 */
        assert(!check(p, n, 0));
        levels[song + 40 + 3 * 1 + 2] = 0;
        IS("no such chart", check(p, n, 0));
        p[5] = 3;                                          /* the fourth column: only in the mode of byte 65 */
        IS("no such chart", check(p, n, 0));
        p[4] = 0;
        assert(!check(p, n, 0));
        levels[song + 66] = 0;
        IS("no such chart", check(p, n, 0));
        levels[song + 40 + 3 * 1 + 2] = levels[song + 66] = 1;
        p[4] = 0; p[5] = 0;
        assert(!check(p, n, 0));
        IS("mode out of range", metro_net_msg_check(p, n, 0, mac, &bs, &t2));
        n = msg(p, 0x06, 12, 0);
        assert(!check(p, n, 0));
        IS("mode out of range", metro_net_msg_check(p, n, 0, mac, &bs, &t2));
    }
    {   /* the rival's name: ASCII the game's font has, ended inside its 12 bytes */
        n = msg(p, 0x04, 56, 1);
        memcpy(p + 14, "DJ.AAAAAAAA", 12);
        assert(!check(p, n, 1));
        p[14] = 0x80;
        IS("bad name", check(p, n, 1));
        p[14] = 0x1F;
        IS("bad name", check(p, n, 1));
        memset(p + 14, 'a', 12);
        IS("bad name", check(p, n, 1));
        uint8_t h[NET_HELLO_LEN] = "r\x80m";
        IS("bad name", metro_net_hello_check(h, NET_HELLO_LEN));
        memcpy(h, "DJ.AAAAAAAA\x02\x02", 14);            /* 11 letters and the game's own bytes */
        assert(!metro_net_hello_check(h, NET_HELLO_LEN));
    }
    n = msg(p, 0x0E, 8, 0);
    p[6] = 60000 & 255; p[7] = 60000 >> 8; assert(!check(p, n, 0));
    p[6]++; IS("elapsed time out of range", check(p, n, 0));
    n = msg(p, 0x04, 56, 1);
    n = msg(p, 0x05, 56, 0);
    p[7] = 1; IS("not the sender's address", check(p, n, 0));
    n = msg(p, 0x06, 12, 0);                      /* the list is not built yet */
    const net_limits none = { 0, 30, 0, 4, NULL };
    int type;
    IS("song list cursor out of range", metro_net_msg_check(p, n, 0, mac, &none, &type));
    assert(type == 6);

    /* two messages: the second one decides too */
    n = msg(p, 0x11, 4, 0);
    memcpy(p + n, p + 2, 4);
    assert(!check(p, n + 4, 0));
    p[n + 2] = 200; IS("wrong player", check(p, n + 4, 0));

    /* channel 0 */
    memset(p, 0, sizeof p);
    for (int cmd = 0; cmd < 4; cmd++) {
        p[2] = (uint8_t)cmd;
        size_t body = cmd == 3 ? 12 : 8;
        assert(!check(p, 2 + body, 0));
        IS("bad size", check(p, 2 + body + 1, 0));
        IS("bad size", check(p, 2 + body - 1, 0));
    }
    p[2] = 4; IS("unknown command", check(p, 10, 0));

    /* the room's notice */
    uint8_t hello[NET_HELLO_LEN] = "room";
    assert(!metro_net_hello_check(hello, NET_HELLO_LEN));
    IS("bad size", metro_net_hello_check(hello, NET_HELLO_LEN - 1));
    memset(hello, 'a', 10); hello[10] = 0; assert(!metro_net_hello_check(hello, NET_HELLO_LEN));
    memset(hello, 'a', 11); hello[11] = 0; assert(!metro_net_hello_check(hello, NET_HELLO_LEN));   /* 11 letters: ended by the next byte */
    memset(hello, 'a', NET_HELLO_LEN); IS("name without end", metro_net_hello_check(hello, NET_HELLO_LEN));

    /* a million random and mutated packets, each in a buffer of its exact size (ASan sees a read past it) */
    for (int k = 0; k < 1000000; k++) {
        unsigned r = rnd() % (sizeof t / sizeof *t);
        size_t whole = msg(p, t[r][0], t[r][1], t[r][3]), size = rnd() % 3 ? whole : rnd() % 140;
        if (size > whole) memset(p + whole, 0, size - whole);
        for (unsigned j = rnd() % 4; j && size; j--) p[rnd() % size] = (uint8_t)rnd();
        uint8_t *q = malloc(size ? size : 1);
        assert(q);
        for (size_t j = 0; j < size; j++) q[j] = k % 4 ? p[j] : (uint8_t)rnd();
        (void)check(q, size, (int)(rnd() % 2));
        (void)metro_net_hello_check(q, size);
        free(q);
    }
    {   /* net_name: hello data and both info messages, wherever they sit in a packet; nothing else */
        uint8_t h[NET_HELLO_LEN], p[2 + 56 + 56], want[sizeof p];
        memset(h, 'z', sizeof h);
        metro_net_hello_name(h, sizeof h, "");
        assert(h[0] == 'z');
        metro_net_hello_name(h, sizeof h, "METRO-109");
        assert(!memcmp(h, "METRO-109\0\0", 11) && h[11] == 'z');
        memset(p, 'z', sizeof p);
        p[0] = 0xC8; p[1] = 0; p[2] = 0x04; p[3] = 0; p[58] = 0x05; p[59] = 0;
        memcpy(want, p, sizeof p);
        metro_net_msg_name(p, sizeof p, "");
        assert(!memcmp(p, want, sizeof p));
        for (size_t at = 14; at <= 70; at += 56) { memset(want + at, 0, 12); memcpy(want + at, "METRO-109", 9); }
        metro_net_msg_name(p, sizeof p, "METRO-109");
        assert(!memcmp(p, want, sizeof p));
        memset(p, 'z', sizeof p);
        p[0] = 0xC8; p[1] = 0; p[2] = 0x04; p[3] = 0;
        memcpy(want, p, sizeof p);
        metro_net_msg_name(p, 57, "METRO-109");   /* a truncated one is left alone */
        assert(!memcmp(p, want, sizeof p));
    }
    {   /* response time: command 2 out with T, command 3 back with the same T */
        net_rtt r = { 0 };
        uint8_t ask[10] = { 0, 0, 2, 0, 0, 0, 7, 0, 0, 0 }, back[14] = { 0, 0, 3, 0, 0, 0, 7, 0, 0, 0 };
        assert(metro_net_rtt_ms(&r, 0) == -1);
        metro_net_rtt_sent(&r, ask, sizeof ask, 100);
        back[6] = 8;
        metro_net_rtt_got(&r, back, sizeof back, 130);   /* a T never sent */
        assert(metro_net_rtt_ms(&r, 130) == -1);
        back[6] = 7;
        metro_net_rtt_got(&r, back, sizeof back, 145);
        assert(metro_net_rtt_ms(&r, 145) == 45);
        metro_net_rtt_got(&r, back, sizeof back, 900);   /* the same answer twice counts once */
        assert(metro_net_rtt_ms(&r, 900) == 45);
        assert(metro_net_rtt_ms(&r, 145 + NET_RTT_STALE_MS + 1) == -1);
        for (int i = 0; i < 5; i++) { ask[6] = (uint8_t)(20 + i); metro_net_rtt_sent(&r, ask, sizeof ask, 1000); }
        back[6] = 20;
        metro_net_rtt_got(&r, back, sizeof back, 1999);   /* pushed out by four newer ones */
        assert(metro_net_rtt_ms(&r, 1999) == 45);
    }
    return 0;
}
