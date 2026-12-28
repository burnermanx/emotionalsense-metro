/* net_link.c's sessions against made-up MTRS servers on loopback: the race, a room and a code of another server, going home, loss. */
#undef NDEBUG
#include <assert.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../game/net_link.h"
#include "../game/net_mtrs.h"

#define N 3
enum { OK, SILENT, FULL, OLD };

static struct srv {
    int fd, mode, delay, moved;   /* moved: the server a code is sent to, -1: the code's room is here */
    int lists;                    /* the server whose room LIST shows, -1: none */
    int role;
    uint16_t number;
    uint8_t key[16];
    struct sockaddr_in peer;
    int hello, open, enter, meet, data, leave;
} S[N];

static struct { uint32_t due; int s, n; uint8_t p[256]; } Q[256];
static int nq, loss;
static uint32_t now;
static uint8_t notice[NET_PKT_MAX];
static int notice_len;

static int lost(void) {
    static uint32_t x = 0x1234567u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return (int)(x % 100) < loss;
}

static net_addr at(int i) {
    struct sockaddr_in a;
    socklen_t l = sizeof a;
    assert(!getsockname(S[i].fd, (struct sockaddr *)&a, &l));
    net_addr r = { 0x7F000001u, ntohs(a.sin_port) };
    return r;
}

static void put_addr(uint8_t *p, int i) {
    const net_addr a = at(i);
    p[0] = 127; p[1] = 0; p[2] = 0; p[3] = 1;
    p[4] = (uint8_t)a.port; p[5] = (uint8_t)(a.port >> 8);
}

static void reply(int s, int kind, const uint8_t *key, const void *body, int len) {
    if (lost()) return;
    assert(nq < 256 && len <= 200);
    uint8_t *p = Q[nq].p;
    memcpy(p, "MTRS", 4);
    p[4] = 1; p[5] = (uint8_t)kind; p[6] = (uint8_t)len; p[7] = 0;
    memcpy(p + 8, key, 16);
    if (len) memcpy(p + 24, body, (size_t)len);
    Q[nq].due = now + (uint32_t)S[s].delay;
    Q[nq].s = s;
    Q[nq++].n = 24 + len;
}

static void state(int s) {
    uint8_t b[64 + NET_PKT_MAX] = { 0 }, tok[16];
    memset(tok, 0x50 + s, 16);
    ++S[s].number;
    b[0] = (uint8_t)S[s].number; b[1] = (uint8_t)(S[s].number >> 8);
    b[2] = (uint8_t)S[s].role;
    b[4] = 1;
    memset(b + 6, 0x77, 8);
    int n = S[s].role == 2 ? notice_len : 0;
    b[15] = (uint8_t)n;
    memcpy(b + 16, notice, (size_t)n);
    reply(s, 0x85, tok, b, 16 + n);
}

static void serve(int s) {
    struct srv *v = &S[s];
    uint8_t p[1200], tok[16];
    memset(tok, 0x50 + s, 16);
    for (;;) {
        socklen_t al = sizeof v->peer;
        const int n = (int)recvfrom(v->fd, p, sizeof p, 0, (struct sockaddr *)&v->peer, &al);
        if (n < 0) return;
        if (v->mode == SILENT || lost()) continue;
        const uint8_t *key = p + 8, *b = p + 24;
        switch (p[5]) {
        case 0x01:
            v->hello++;
            if (v->mode == OLD) {
                static const uint8_t zero[16], ver[2] = { 1, 1 };
                reply(s, 0x83, zero, ver, 2);
            } else {
                memcpy(v->key, key, 16);
                v->role = 0;
                reply(s, 0x81, key, tok, 16);
            }
            break;
        case 0x02:
            v->open++;
            if (v->mode == FULL) { static const uint8_t e[2] = { 0x02, 4 }; reply(s, 0x86, key, e, 2); }
            else reply(s, 0x82, key, tok, 16);
            break;
        case 0x03: state(s); break;
        case 0x04:
            if (v->lists >= 0) {
                uint8_t r[200] = { 0, 1, 0, 1 };
                memset(r + 4, 0x77, 8);
                if (v->lists != s) put_addr(r + 12, v->lists);
                r[18] = (uint8_t)notice_len;
                memcpy(r + 19, notice, (size_t)notice_len);
                reply(s, 0x84, tok, r, 19 + notice_len);
            }
            break;
        case 0x05: v->role = 1; state(s); break;
        case 0x06:
            v->enter++;
            if (b[0] == 1 && v->moved >= 0) { uint8_t to[6]; put_addr(to, v->moved); reply(s, 0x88, tok, to, 6); }
            else { v->role = 2; state(s); }
            break;
        case 0x08: v->leave++; v->role = 0; state(s); break;
        case 0x09: {
            uint8_t l[13] = { 2 };
            put_addr(l + 1, 0);
            put_addr(l + 7, 1);
            reply(s, 0x87, tok, l, 13);
            break;
        }
        case 0x0A: v->meet++; break;
        case 0x10: v->data++; break;
        }
    }
}

static uint32_t room;   /* the last notice's number */

static void step(void) {
    now += 10;
    metro_net_link_tick(now);
    for (int i = 0; i < N; i++) serve(i);
    int k = 0;
    for (int i = 0; i < nq; i++)
        if ((int32_t)(now - Q[i].due) >= 0) (void)sendto(S[Q[i].s].fd, Q[i].p, (size_t)Q[i].n, 0, (struct sockaddr *)&S[Q[i].s].peer, sizeof S[0].peer);
        else Q[k++] = Q[i];
    nq = k;
    net_msg m;
    net_addr from;
    uint8_t pkt[NET_PKT_MAX + 1];
    const char *why;
    for (int r; (r = metro_net_link_recv(&m, &from, pkt, &why)) != 0;)
        if (r == 1 && m.kind == NL_HELLO) room = from.ip;
}

static void wait(uint32_t ms) { for (uint32_t end = now + ms; (int32_t)(now - end) < 0;) step(); }

static void reset(void) {
    metro_net_link_search(NULL);
    metro_net_link_offline(now);
    wait(200);
    for (int i = 0; i < N; i++) {
        struct srv *v = &S[i];
        const int fd = v->fd;
        memset(v, 0, sizeof *v);
        v->fd = fd;
        v->moved = v->lists = -1;
    }
    nq = loss = 0;
    room = 0;
}

static void online(int n) {
    net_addr a[N];
    for (int i = 0; i < n; i++) a[i] = at(i);
    assert(metro_net_link_online(a, n, 1, now));
}

static int on(int i) { const net_addr a = metro_net_link_server(), b = at(i); return a.ip == b.ip && a.port == b.port; }

static void join(void) {
    const net_addr to = { room, 1 };
    static const uint8_t secret[NET_SECRET] = { 9 };
    metro_net_link_send(&to, NL_JOIN, secret, secret, NET_SECRET);
}

static void race(void) {
    int i, total;
    uint32_t ms;
    reset();
    S[0].mode = SILENT; S[1].delay = 90; S[2].delay = 30;
    online(3);
    wait(1000);
    assert(metro_net_link_state() == MTRS_UP && on(2) && !S[1].open && S[2].open == 1);
    assert(metro_net_link_winner(&i, &total, &ms) && i == 2 && total == 3 && ms >= 30 && ms < 90 && !metro_net_link_winner(&i, &total, &ms));
    reset();
    S[0].mode = FULL; S[1].delay = 50; S[2].mode = SILENT;
    online(3);
    wait(1000);
    assert(metro_net_link_state() == MTRS_UP && on(1) && S[0].open == 1);
    reset();
    S[0].mode = S[1].mode = SILENT;
    online(2);
    wait(4900);
    assert(metro_net_link_state() == MTRS_CONNECTING);
    wait(200);
    assert(metro_net_link_state() == MTRS_NO_ANSWER && !metro_net_link_server().port);
    reset();
    S[0].mode = OLD; S[1].mode = SILENT;
    online(2);
    wait(5200);
    assert(metro_net_link_state() == MTRS_OTHER_VERSION);
    reset();
    S[0].mode = FULL;
    online(1);
    wait(500);
    assert(metro_net_link_state() == MTRS_FULL);
}

/* the room of server 1, listed by server 0: the game repeats JOIN every 500 ms */
static void other_room(int percent) {
    reset();
    S[0].lists = 1;
    S[1].delay = 40;
    online(1);
    wait(500);
    assert(metro_net_link_state() == MTRS_UP);
    loss = percent;
    wait(3500);
    assert(room);
    const uint32_t num = room;
    const net_addr a = { num, 1 };
    for (int i = 0; i < 60 && !on(1); i++) { join(); assert(metro_net_link_alive(&a)); wait(500); }
    assert(on(1) && metro_net_link_alive(&a) && S[1].enter && S[0].meet && !S[0].enter);
    const int meets = S[0].meet;
    for (int i = 0; i < 4; i++) { join(); wait(500); }
    assert(S[1].data && !S[0].data && S[0].meet == meets);
    const int hellos = S[0].hello;
    metro_net_link_leave();
    wait(12000);
    assert(on(0) && S[0].hello > hellos && metro_net_link_state() == MTRS_UP);   /* home again */
    loss = 0;
}

static void other_code(void) {
    reset();
    S[0].moved = 1;
    metro_net_link_search("ABCDEF2345");
    online(1);
    wait(3000);
    assert(on(1) && metro_net_link_found() == MTRS_FIND_FOUND && S[0].meet && S[1].enter && room);
    wait(3000);
    assert(on(1));   /* the code is in use: we stay */
    metro_net_link_search(NULL);
    wait(1000);
    assert(on(0) && metro_net_link_state() == MTRS_UP);
    reset();   /* a second MOVED is not followed */
    S[0].moved = 1;
    S[1].moved = 2;
    metro_net_link_search("ABCDEF2345");
    online(1);
    wait(3000);
    assert(metro_net_link_found() == MTRS_FIND_ELSEWHERE && on(0) && !S[2].hello);
    const int meets = S[0].meet;
    const int hellos = S[1].hello;
    wait(2000);
    assert(S[0].meet == meets && S[1].hello == hellos);
    reset();   /* the other server says nothing */
    S[0].moved = 1;
    S[1].mode = SILENT;
    metro_net_link_search("ABCDEF2345");
    online(1);
    wait(4000);
    assert(metro_net_link_found() == MTRS_FIND_SEARCHING);
    wait(2000);
    assert(metro_net_link_found() == MTRS_FIND_ELSEWHERE && on(0));
}

/* a join given up half way: no MEET and no HELLO left a second later */
static void given_up(void) {
    reset();
    S[0].lists = 1;
    S[1].mode = SILENT;
    online(1);
    wait(1000);
    const net_addr a = { room, 1 };
    join();
    wait(1500);
    assert(S[0].meet && metro_net_link_alive(&a));
    metro_net_link_drop(&a);
    wait(100);
    const int meets = S[0].meet;
    wait(2000);
    assert(S[0].meet == meets && !metro_net_link_alive(&a));
    wait(2000);
    assert(room);   /* listed again; this time nobody cancels */
    const net_addr b = { room, 1 };
    join();
    wait(4900);
    assert(metro_net_link_alive(&b));
    wait(200);
    assert(!metro_net_link_alive(&b) && on(0));
}

static void reserve(void) {
    net_addr a[64];
    int n = 0;
    reset();
    online(1);
    wait(1900);
    assert(!metro_net_link_reserve(a, &n));
    wait(300);
    assert(metro_net_link_reserve(a, &n) && n == 2 && a[1].port == at(1).port && !metro_net_link_reserve(a, &n));
}

int main(void) {
    for (int i = 0; i < N; i++) {
        struct sockaddr_in a = { .sin_family = AF_INET };
        a.sin_addr.s_addr = htonl(0x7F000001u);
        S[i].fd = socket(AF_INET, SOCK_DGRAM, 0);
        assert(S[i].fd >= 0 && !bind(S[i].fd, (struct sockaddr *)&a, sizeof a) && !fcntl(S[i].fd, F_SETFL, O_NONBLOCK));
    }
    assert(metro_net_link_open(NET_LINK_MENU, 1));
    static const uint8_t mac[6] = { 2, 1, 1, 1, 1, 1 }, secret[NET_SECRET] = { 1 }, data[2] = { 0 };
    notice_len = metro_net_build(notice, 1, NL_HELLO, mac, secret, data, 2);
    assert(notice_len);
    race();
    other_room(0);
    other_room(30);
    other_code();
    given_up();
    reserve();
    metro_net_link_close();
    puts("net_mesh: ok");
    return 0;
}
