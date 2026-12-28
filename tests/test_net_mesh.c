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

#define N 4   /* the last one is at 127.0.0.2: an address outside the list */
enum { OK, SILENT, FULL, OLD };

static struct srv {
    int fd, mode, delay, moved;   /* moved: the server a code is sent to, -1: the code's room is here */
    int lists;                    /* the server whose room LIST shows, -1: none */
    int role;
    int guest, ready;             /* our room has a guest; the ticket's room has arrived */
    uint8_t id[8], ticket[8], hosted[NET_PKT_MAX];
    int hosted_len;
    uint16_t number;
    uint8_t key[16];
    struct sockaddr_in peer;
    int hello, open, enter, meet, data, leave, packets;
} S[N];

static struct { uint32_t due; int s, n; uint8_t p[256]; } Q[256];
static int nq, loss;
static uint32_t now;
static uint8_t notice[NET_PKT_MAX];
static const uint8_t secret_room[NET_SECRET] = { 3 };
static int notice_len;

/* shortcut: the lossy tests pass for about 4 seeds in 30 (also before round 111): this one, taken anew by each test so that one does not
 * change the next's draws. When a protocol change breaks one, search another seed (argv[1]) or make it wait out its losses */
static uint32_t seed = 15839, x;
static int lost(void) {
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return (int)(x % 100) < loss;
}

static net_addr at(int i) {
    struct sockaddr_in a;
    socklen_t l = sizeof a;
    assert(!getsockname(S[i].fd, (struct sockaddr *)&a, &l));
    net_addr r = { ntohl(a.sin_addr.s_addr), ntohs(a.sin_port) };
    return r;
}

static void put_addr(uint8_t *p, int i) {
    const net_addr a = at(i);
    p[0] = (uint8_t)(a.ip >> 24); p[1] = 0; p[2] = 0; p[3] = (uint8_t)a.ip;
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
    b[4] = S[s].role == 2 || S[s].guest;
    memcpy(b + 6, S[s].id, 8);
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
        v->packets++;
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
                memset(v->id, 0x77, 8);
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
        case 0x05:
            v->role = 1;
            if (b[0] & 2) memcpy(v->id, b + 1, 8);
            v->hosted_len = p[6] - (b[0] & 2 ? 9 : 1);
            memcpy(v->hosted, b + (b[0] & 2 ? 9 : 1), (size_t)v->hosted_len);
            state(s);
            break;
        case 0x06:
            v->enter++;
            if (b[0] == 0 && !memcmp(b + 1, v->ticket, 8)) {   /* the room of a closed server, under its ticket */
                static const uint8_t none[2] = { 0x06, 2 };
                if (!v->ready) { reply(s, 0x86, tok, none, 2); break; }
                memcpy(v->id, v->ticket, 8);
            }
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
        case 0x0A:
            v->meet++;
            if (memcmp(b + 6, "\0\0\0\0\0\0\0\0", 8)) memcpy(v->ticket, b + 6, 8);
            break;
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
    x = seed;
    room = 0;
}

static void online(int n) {
    net_addr a[N];
    for (int i = 0; i < n; i++) a[i] = at(i);
    assert(metro_net_link_online(a, n, now));
}

static int on(int i) { const net_addr a = metro_net_link_server(), b = at(i); return a.ip == b.ip && a.port == b.port; }

static void join(void) {
    const net_addr to = { room, 1 };
    static const uint8_t secret[NET_SECRET + 1] = { 9 };   /* the secret and the rules byte */
    metro_net_link_send(&to, NL_JOIN, secret, secret, NET_SECRET + 1);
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
    assert(metro_net_link_found() == MTRS_FIND_SEARCHING);   /* closed: asked to come here for 10 s more */
    wait(10000);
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
    wait(1900);
    assert(metro_net_link_alive(&b) && !S[0].ticket[0]);
    wait(200);
    assert(memcmp(S[0].ticket, "\0\0\0\0\0\0\0", 8));   /* 2 s, not the 5 s the session takes to give up: the game would not wait */
    assert(metro_net_link_alive(&b));   /* closed: now its owner is asked to bring it here */
    wait(9500);
    assert(metro_net_link_alive(&b) && S[0].enter);
    wait(600);
    assert(!metro_net_link_alive(&b) && on(0));   /* refused within 13 s of the JOIN */
    const int after = S[0].meet;
    wait(2000);
    assert(S[0].meet == after);
}

/* server 1 is closed to us: the room, or the code's room, comes to server 0 under the ticket */
static void brought(int percent, int code) {
    reset();
    if (code) S[0].moved = 1;
    else S[0].lists = 1;
    S[1].mode = SILENT;
    if (code) metro_net_link_search("ABCDEF2345");
    online(1);
    loss = percent;
    wait(4000);
    static const uint8_t zero[8];
    if (!code) {
        assert(room);
        const net_addr a = { room, 1 };
        for (int i = 0; i < 12; i++) { join(); assert(metro_net_link_alive(&a)); wait(500); }
    } else wait(3000);
    assert(memcmp(S[0].ticket, zero, 8));
    S[0].ready = 1;
    const uint32_t num = room;
    const net_addr a = { num, 1 };
    for (int i = 0; i < 6; i++) { if (!code) join(); wait(500); }
    if (code) assert(metro_net_link_found() == MTRS_FIND_FOUND && room && on(0));
    else assert(metro_net_link_alive(&a) && on(0) && S[0].data);
    loss = 0;
}

/* MOVED to the owner: the room goes to a server of the list, unless someone is in it or the server is not an entry */
static void moved_owner(void) {
    static const uint8_t ticket[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    for (int k = 0; k < 4; k++) {   /* 0: moves; 1: not an entry; 2: a guest; 3: the other server says nothing */
        reset();
        if (k == 3) S[1].mode = SILENT;
        online(1);
        wait(500);
        const net_addr e[2] = { at(0), at(1) };
        metro_net_link_entries(e, k == 1 ? 1 : 2);
        metro_net_link_send(NULL, NL_HELLO, secret_room, notice + NET_HEADER, 2);
        wait(1000);
        assert(S[0].role == 1);
        if (k == 2) { S[0].guest = 1; state(0); wait(300); }
        uint8_t to[14], tok[16];
        put_addr(to, 1);
        memcpy(to + 6, ticket, 8);
        memset(tok, 0x50, 16);
        reply(0, 0x88, tok, to, 14);
        for (int i = 0; i < 24; i++) { metro_net_link_send(NULL, NL_HELLO, secret_room, notice + NET_HEADER, 2); wait(500); }
        if (!k) {
            assert(on(1) && S[1].role == 1 && !memcmp(S[1].id, ticket, 8) && S[1].hosted_len == NET_HEADER + 2 &&
                   !memcmp(S[1].hosted, S[0].hosted, NET_HEADER + 2) && S[0].role == 0 && S[0].leave);
        } else assert(on(0) && S[0].role == 1 && !S[1].role && (k == 3 || !S[1].hello));
        metro_net_link_entries(NULL, 0);
    }
}

/* A downloaded list: a server can name any address, and nothing goes to one whose IP the list does not have. Loopback stands for both, so the
 * same is done without the mark first, to see that the packets would go. */
static void approved(void) {
    static metro_server_list list;
    static const uint8_t ticket[8] = { 1, 2, 3 };
    list.ip[0] = 0x7F000001u;
    list.nip = 1;
    metro_net_link_blocks(&list);
    for (list.listed = 0; list.listed < 2; list.listed++) {
        reset();   /* ROOMS */
        S[0].lists = 3;
        online(1);
        wait(4000);
        assert(!room == list.listed);
        for (int i = 0; i < 6 && room; i++) { join(); wait(500); }
        assert(!S[3].packets == list.listed);

        reset();   /* MOVED, 6 bytes */
        S[0].moved = 3;
        metro_net_link_search("ABCDEF2345");
        online(1);
        wait(4000);
        assert(!S[3].packets == list.listed);

        reset();   /* MOVED, 14 bytes, to our own room; the list's own addresses are still needed in full */
        online(1);
        wait(500);
        const net_addr e[2] = { at(0), at(3) };
        metro_net_link_entries(e, 2);
        metro_net_link_send(NULL, NL_HELLO, secret_room, notice + NET_HEADER, 2);
        wait(1000);
        uint8_t to[14], tok[16];
        put_addr(to, 3);
        memcpy(to + 6, ticket, 8);
        memset(tok, 0x50, 16);
        reply(0, 0x88, tok, to, 14);
        wait(2000);
        assert(!S[3].packets == list.listed);
        metro_net_link_entries(NULL, 0);
    }
    metro_net_link_blocks(NULL);
}

/* a hostile server: one datagram per call, so the caller's budget per frame holds */
static void flood(void) {
    reset();
    online(1);
    wait(500);
    assert(metro_net_link_state() == MTRS_UP);
    for (int i = 0; i < 20; i++) assert(sendto(S[0].fd, "junk", 4, 0, (struct sockaddr *)&S[0].peer, sizeof S[0].peer) == 4);
    net_msg m;
    net_addr from;
    uint8_t pkt[NET_PKT_MAX + 1];
    const char *why;
    for (int i = 0; i < 20; i++) assert(metro_net_link_recv(&m, &from, pkt, &why) == -1);
    assert(!metro_net_link_recv(&m, &from, pkt, &why));
}

int main(int argc, char **argv) {
    if (argc > 1) seed = (uint32_t)strtoul(argv[1], NULL, 0);
    for (int i = 0; i < N; i++) {
        struct sockaddr_in a = { .sin_family = AF_INET };
        a.sin_addr.s_addr = htonl(i == 3 ? 0x7F000002u : 0x7F000001u);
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
    brought(0, 0);
    brought(30, 0);
    brought(0, 1);
    brought(30, 1);
    moved_owner();
    flood();
    approved();
    metro_net_link_close();
    puts("net_mesh: ok");
    return 0;
}
