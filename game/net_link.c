#define _CRT_RAND_S   /* rand_s */
#include "net_link.h"

#include <string.h>

int metro_net_parse(const uint8_t *p, size_t n, uint8_t edition, net_msg *out) {
    if (n < NET_HEADER || n > NET_PKT_MAX || memcmp(p, "MTRN", 4) != 0) return 0;
    if (p[4] != NET_VERSION || p[5] != edition) return 0;
    uint8_t kind = p[6];
    size_t len = (size_t)p[7] | (size_t)p[8] << 8;
    if (len != n - NET_HEADER) return 0;
    switch (kind) {
    case NL_HELLO: if (len < 1 || len > 1 + NET_OPT_MAX) return 0; break;
    case NL_JOIN: if (len != NET_SECRET + 1) return 0; break;   /* and the guest's rules byte */
    case NL_ACCEPT: if (len != NET_SECRET) return 0; break;
    case NL_CANCEL: case NL_BYE: case NL_PING: if (len != 0) return 0; break;
    case NL_PDP: case NL_PDPR: if (len < NET_PDP_HEAD + 1 || len > NET_PDP_HEAD + NET_DATA_MAX) return 0; break;
    case NL_ACK: if (len != 2) return 0; break;
    default: return 0;
    }
    out->kind = kind; out->len = (uint16_t)len; out->mac = p + 9; out->secret = p + 15; out->data = p + NET_HEADER;
    return 1;
}

int metro_net_other_version(const uint8_t *p, size_t n, uint8_t edition) {
    return n >= 7 && !memcmp(p, "MTRN", 4) && p[4] != NET_VERSION && p[5] == edition && p[6] == NL_HELLO;
}

int metro_net_other_edition(const uint8_t *p, size_t n, uint8_t edition) {
    return n >= 7 && !memcmp(p, "MTRN", 4) && p[4] == NET_VERSION && p[5] != edition && p[6] == NL_HELLO;
}

int metro_net_build(uint8_t *p, uint8_t edition, uint8_t kind, const uint8_t mac[6], const uint8_t secret[NET_SECRET],
                    const void *data, int len) {
    net_msg m;
    if (len < 0 || len > NET_PDP_HEAD + NET_DATA_MAX) return 0;
    memcpy(p, "MTRN", 4);
    p[4] = NET_VERSION; p[5] = edition; p[6] = kind; p[7] = (uint8_t)len; p[8] = (uint8_t)(len >> 8);
    memcpy(p + 9, mac, 6);
    memcpy(p + 15, secret, NET_SECRET);
    if (len) memcpy(p + NET_HEADER, data, (size_t)len);
    return metro_net_parse(p, NET_HEADER + (size_t)len, edition, &m) ? NET_HEADER + len : 0;
}

#ifndef NET_LINK_PARSER_ONLY
#include "net_mtrs.h"

#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
typedef int socklen_type;
#define BAD_SOCK INVALID_SOCKET
#define sock_close closesocket
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
typedef socklen_t socklen_type;
#define BAD_SOCK (-1)
#define sock_close close
#endif

#define NET_IFACES 16

static sock_t g_data = BAD_SOCK, g_find = BAD_SOCK;
static struct { uint32_t ip, mask; } g_if[NET_IFACES];
static int g_ifs, g_port, g_turn;
static uint8_t g_mac[6], g_edition;
#define RACE      16
#define MEET_MS   1000u
#define ASK_MS    2000u   /* the list of servers is asked for this long after coming in */
#define TICKET_MS 10000u  /* what the owner of a closed server's room gets to bring it to us */
#define OPEN_MS   2000u   /* no CHALLENGE from the server of the room for this long: it is closed to us */
#define MOVE_MS   10000u  /* and what we, as that owner, take to do it */

static net_mtrs g_srv;                 /* online: the session with the server */
static net_mtrs g_far;                 /* the server of another room, while we are not in that room yet */
static net_mtrs g_race[RACE];          /* one session per server until one answers */
static net_addr g_srv_at, g_far_at, g_home, g_set[RACE];
static int g_online, g_full, g_private;
static int g_nset, g_nrace, g_far_on, g_won, g_won_index, g_ask, g_up, g_nreserve;
static char g_find_code[MTRS_CODE_MAX + 1];
static uint32_t g_now, g_far_num, g_due_meet, g_raced_at, g_won_ms, g_up_at, g_next_num;
static net_addr g_reserve[64], g_entry[RACE];
static int g_nentry, g_moving;                /* g_moving: g_far is where our own room is going */
static uint32_t g_ticket_until, g_move_until; /* g_ticket_until 0: no ticket out */
static uint8_t g_ticket[8];
static const metro_server_list *g_blocks;

int metro_net_link_random(uint8_t *p, size_t n) {
#ifdef _WIN32
    for (size_t i = 0; i < n; i++) {
        unsigned v;
        if (rand_s(&v)) return 0;
        p[i] = (uint8_t)v;
    }
    return 1;
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return 0;
    int ok = fread(p, 1, n, f) == n;
    fclose(f);
    return ok;
#endif
}

static void add_iface(int local, int up, int loopback, uint32_t ip, uint32_t mask) {
    /* a mask of 0 would let the whole internet in; /32 has nobody else to talk to */
    if (!up || loopback != local || !mask || mask == 0xFFFFFFFFu || g_ifs == NET_IFACES) return;
    g_if[g_ifs].ip = ip;
    g_if[g_ifs++].mask = mask;
}

static void list_ifaces(int local) {
    g_ifs = 0;
#ifdef _WIN32
    INTERFACE_INFO list[32];
    DWORD bytes = 0;
    if (WSAIoctl(g_data, SIO_GET_INTERFACE_LIST, NULL, 0, list, sizeof list, &bytes, NULL, NULL) != 0) return;
    for (DWORD i = 0; i < bytes / sizeof *list; i++)
        add_iface(local, (list[i].iiFlags & IFF_UP) != 0, (list[i].iiFlags & IFF_LOOPBACK) != 0,
                  ntohl(list[i].iiAddress.AddressIn.sin_addr.s_addr), ntohl(list[i].iiNetmask.AddressIn.sin_addr.s_addr));
#else
    struct ifaddrs *all;
    if (getifaddrs(&all) != 0) return;
    for (struct ifaddrs *a = all; a; a = a->ifa_next)
        if (a->ifa_addr && a->ifa_netmask && a->ifa_addr->sa_family == AF_INET)
            add_iface(local, (a->ifa_flags & IFF_UP) != 0, (a->ifa_flags & IFF_LOOPBACK) != 0,
                      ntohl(((struct sockaddr_in *)a->ifa_addr)->sin_addr.s_addr),
                      ntohl(((struct sockaddr_in *)a->ifa_netmask)->sin_addr.s_addr));
    freeifaddrs(all);
#endif
}

static int from_our_net(uint32_t ip) {
    for (int i = 0; i < g_ifs; i++)
        if ((ip & g_if[i].mask) == (g_if[i].ip & g_if[i].mask)) return 1;
    return 0;
}

static struct sockaddr_in addr_of(uint32_t ip, int port) {
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    a.sin_port = htons((uint16_t)port);
    return a;
}

static sock_t open_udp(int port, int shared) {
    sock_t s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == BAD_SOCK) return BAD_SOCK;
    int one = 1, room = 1 << 20;   /* a burst must not push the rival's packets out */
    (void)setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&room, sizeof room);
    int ok = setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&one, sizeof one) == 0;
    if (shared) ok = ok && setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one) == 0;
    struct sockaddr_in a = addr_of(INADDR_ANY, port);
    ok = ok && bind(s, (struct sockaddr *)&a, sizeof a) == 0;
#ifdef _WIN32
    u_long nb = 1;
    ok = ok && ioctlsocket(s, FIONBIO, &nb) == 0;
#else
    ok = ok && fcntl(s, F_SETFL, O_NONBLOCK) == 0;
#endif
    if (!ok) { sock_close(s); return BAD_SOCK; }
    return s;
}

static void shut_find(void) {
    if (g_find != BAD_SOCK) sock_close(g_find);
    g_find = BAD_SOCK;
}

int metro_net_link_open(int mode, uint8_t edition) {
    if (g_data != BAD_SOCK) return 1;
    if (!metro_net_link_random(g_mac, sizeof g_mac)) return 0;
    g_mac[0] = (uint8_t)((g_mac[0] | 0x02) & ~0x01);   /* locally administered, one station */
    g_edition = edition;
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 0;
#endif
    for (g_port = NET_DATA_FIRST; g_port <= NET_DATA_LAST && g_data == BAD_SOCK; g_port++) g_data = open_udp(g_port, 0);
    g_port--;
    g_ifs = 0;
    g_online = g_full = 0;
    if (g_data != BAD_SOCK) {
        if (mode == NET_LINK_MENU) return 1;
        list_ifaces(mode == NET_LINK_LOCAL);
        if (g_ifs) g_find = open_udp(NET_FIND_PORT, 1);
        if (g_find != BAD_SOCK) return 1;
        sock_close(g_data);
        g_data = BAD_SOCK;
    }
#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}

void metro_net_link_close(void) {
    if (g_data == BAD_SOCK) return;
    metro_net_link_offline(g_now);
    sock_close(g_data);
    shut_find();
    g_data = BAD_SOCK;
#ifdef _WIN32
    WSACleanup();
#endif
}

const uint8_t *metro_net_link_mac(void) { return g_mac; }
int metro_net_link_port(void) { return g_port; }

int metro_net_link_lan(void) {
    if (g_data == BAD_SOCK) return 0;
    metro_net_link_offline(g_now);
    list_ifaces(0);
    if (g_ifs && g_find == BAD_SOCK) g_find = open_udp(NET_FIND_PORT, 1);
    return g_find != BAD_SOCK;
}

static void send_at(net_addr to, const uint8_t *p, int n) {
    struct sockaddr_in a = addr_of(to.ip, to.port);
    if (n > 0) (void)sendto(g_data, (const char *)p, n, 0, (struct sockaddr *)&a, sizeof a);
}

static void to_server(const uint8_t *p, int n) { send_at(g_srv_at, p, n); }

static void run(net_mtrs *s, net_addr at, uint32_t now) {
    uint8_t out[MTRS_SEND_MAX];
    for (int n, i = 0; i < 8 && (n = metro_mtrs_tick(s, now, out)) > 0; i++) send_at(at, out, n);
}

static int same_at(net_addr a, net_addr b) { return a.ip == b.ip && a.port == b.port; }

/* rooms and searches may name other servers: which ones are taken */
static void trust(net_mtrs *s, net_addr at) {
    s->blocks = g_blocks;
    s->private_ = !metro_servers_usable(NULL, at.ip, at.port, 0);   /* private ones only when this one is */
}

static int begin(net_mtrs *s, net_addr at, uint32_t now) {
    uint8_t nonce[MTRS_KEY];
    if (!metro_net_link_random(nonce, sizeof nonce)) return 0;
    s->next_num = g_next_num;
    metro_mtrs_start(s, g_edition, nonce, now);
    trust(s, at);
    return 1;
}

/* HELLO to all of g_set at once */
static int start_race(uint32_t now) {
    g_nrace = 0;
    if (g_srv.next_num > g_next_num) g_next_num = g_srv.next_num;
    for (int i = 0; i < g_nset; i++)
        if (!begin(&g_race[i], g_set[i], now)) return 0;
    g_nrace = g_nset;
    g_raced_at = now;
    memset(&g_srv, 0, sizeof g_srv);
    memset(&g_srv_at, 0, sizeof g_srv_at);
    g_srv.status = MTRS_CONNECTING;
    g_up = 0;
    return 1;
}

static void chosen(int i, uint32_t now) {
    g_srv = g_race[i];
    g_srv_at = g_home = g_set[i];
    g_nrace = 0;
    g_won = 1;
    g_won_index = i;
    g_won_ms = now - g_raced_at;
    if (g_find_code[0]) metro_mtrs_search(&g_srv, g_find_code, now);
}

static void ticket_stop(void) {
    if (!g_ticket_until) return;
    g_ticket_until = 0;
    g_srv.wait = 0;
}

static void far_close(void) {
    ticket_stop();
    g_moving = 0;
    if (!g_far_on) return;
    g_far_on = 0;
    if (g_far.status != MTRS_UP) return;
    if (g_far.next_num > g_next_num) g_next_num = g_far.next_num;
    metro_mtrs_leave(&g_far, g_now);
    run(&g_far, g_far_at, g_now);
}

/* room: join it there; NULL: look for the code there */
static int far_open(net_addr at, const mtrs_room *room) {
    far_close();
    if (same_at(at, g_srv_at) || !metro_servers_usable(g_blocks, at.ip, at.port, g_srv.private_) || !begin(&g_far, at, g_now)) return 0;
    g_far_at = at;
    g_far_on = 1;
    g_far_num = room ? room->num : 0;
    g_due_meet = g_now;
    if (room) metro_mtrs_join(&g_far, room, g_now);
    else {
        metro_mtrs_search(&g_far, g_srv.find, g_now);
        g_far.follow = 0;
    }
    return 1;
}

/* the other server becomes ours: we are in its room, or it has the code's room */
static void far_take(void) {
    const uint32_t num = g_srv.next_num;
    g_far_on = 0;
    g_srv = g_far;
    if (g_srv.next_num < num) g_srv.next_num = num;
    g_srv_at = g_far_at;
    g_up = 0;
}

/* the room's server never answered: it is closed, and its owner is asked to bring the room here. g_far keeps the room's id */
static int ticket_start(uint32_t now) {
    if (!metro_net_link_random(g_ticket, sizeof g_ticket)) return 0;
    g_far_on = 0;
    g_ticket_until = (now + TICKET_MS) | 1;
    g_due_meet = now;
    metro_mtrs_ticket(&g_srv, g_far_num ? &g_far.room[0] : NULL, g_ticket, now);
    return 1;
}

static void ticket_tick(uint32_t now) {
    uint8_t out[MTRS_SEND_MAX];
    if (!g_ticket_until) return;
    const int code = !g_far_num;
    const int over = code ? g_srv.search != MTRS_FIND_SEARCHING
                          : g_srv.joined || g_srv.want != MTRS_WANT_GUEST || g_srv.want_room != g_far_num;
    if (over) { ticket_stop(); return; }
    if ((int32_t)(now - g_ticket_until) >= 0) {
        ticket_stop();
        if (code) { metro_mtrs_give_up(&g_srv, MTRS_FIND_ELSEWHERE, now); return; }
        metro_mtrs_leave(&g_srv, now);
        for (int i = 0; i < MTRS_ROOMS; i++)
            if (g_srv.room[i].num == g_far_num) memset(&g_srv.room[i], 0, sizeof g_srv.room[i]);
    } else if ((int32_t)(now - g_due_meet) >= 0) {
        g_due_meet = now + MEET_MS;
        to_server(out, metro_mtrs_meet(&g_srv, g_far_at.ip, g_far_at.port, g_ticket, code ? NULL : g_far.room[0].id, g_srv.find, out));
    }
}

/* our room, nobody in it, to the server of the player who asked for it: there with the ticket as its id, then gone from here */
static void move_start(net_addr at, const uint8_t ticket[8]) {
    int i = 0;
    while (i < g_nentry && !same_at(at, g_entry[i])) i++;
    if (g_far_on || i == g_nentry || same_at(at, g_srv_at) || !metro_servers_usable(g_blocks, at.ip, at.port, g_srv.private_) ||
        !begin(&g_far, at, g_now)) return;
    g_far_at = at;
    g_far_on = g_moving = 1;
    g_far_num = 0;
    g_move_until = g_now + MOVE_MS;
    metro_mtrs_host(&g_far, g_srv.notice, g_srv.nlen, g_srv.priv, g_now);
    metro_mtrs_host_id(&g_far, ticket);
}

static void far_tick(uint32_t now) {
    uint8_t out[MTRS_SEND_MAX];
    static const uint8_t ticket[8];   /* zero: the server is not asked to move the room */
    if (!g_far_on) return;
    run(&g_far, g_far_at, now);
    if (g_moving) {
        /* a guest came in, the room is not wanted any more, or it does not work out: it stays where it is */
        if (g_srv.want != MTRS_WANT_OWN || g_srv.slot || g_far.status >= MTRS_NO_ANSWER || (int32_t)(now - g_move_until) >= 0) far_close();
        else if (g_far.role == 1) {
            metro_mtrs_leave(&g_srv, now);
            run(&g_srv, g_srv_at, now);
            g_moving = 0;
            far_take();
        }
        return;
    }
    /* the game gives up on a silent rival after about 3 s, so a closed server is asked for its ticket before the session times out */
    if (g_far.status == MTRS_CONNECTING && !g_far.cookie_got && now - g_far.start >= OPEN_MS && ticket_start(now)) return;
    const int failed = g_far.status >= MTRS_NO_ANSWER || (g_far_num ? g_far.want != MTRS_WANT_GUEST : g_far.search > MTRS_FIND_FOUND);
    if (failed) {
        if (g_far.status == MTRS_NO_ANSWER && !g_far.cookie_got && ticket_start(now)) return;
        if (!g_far_num)   /* the code's answer goes to whoever asked */
            metro_mtrs_give_up(&g_srv, g_far.search > MTRS_FIND_FOUND ? g_far.search : MTRS_FIND_ELSEWHERE, now);
        else for (int i = 0; i < MTRS_ROOMS; i++)
            if (g_srv.room[i].num == g_far_num) memset(&g_srv.room[i], 0, sizeof g_srv.room[i]);
        far_close();
    } else if (g_far_num ? g_far.joined : g_far.search == MTRS_FIND_FOUND) far_take();
    else if ((int32_t)(now - g_due_meet) >= 0) {
        const uint8_t *id = NULL;
        for (int i = 0; g_far_num && i < MTRS_ROOMS; i++)
            if (g_far.room[i].num == g_far_num) id = g_far.room[i].id;
        g_due_meet = now + MEET_MS;
        if (id || !g_far_num) to_server(out, metro_mtrs_meet(&g_srv, g_far_at.ip, g_far_at.port, ticket, id, g_srv.find, out));
    }
}

void metro_net_link_tick(uint32_t now) {
    uint8_t out[MTRS_SEND_MAX];
    g_now = now;
    if (!g_online) return;
    if (g_nrace) {
        int alive = 0, other = 0;
        for (int i = 0; i < g_nrace; i++) {
            run(&g_race[i], g_set[i], now);
            alive += g_race[i].status < MTRS_NO_ANSWER;
            other |= g_race[i].status == MTRS_OTHER_VERSION;
        }
        if (!alive) {
            g_srv.status = other ? MTRS_OTHER_VERSION : MTRS_NO_ANSWER;
            g_nrace = 0;
        }
        return;
    }
    run(&g_srv, g_srv_at, now);
    if (g_srv.next_num > g_next_num) g_next_num = g_srv.next_num;
    if (g_srv.status == MTRS_UP && !g_up) { g_up = 1; g_up_at = now; }
    if (g_srv.status >= MTRS_NO_ANSWER) {
        far_close();
        /* full, or silent after all, before we ever got in: the others run again */
        if (!g_up) {
            int k = 0;
            for (int i = 0; i < g_nset; i++)
                if (!same_at(g_set[i], g_srv_at)) g_set[k++] = g_set[i];
            if (k && k < g_nset) { g_nset = k; (void)start_race(now); }
        }
        return;
    }
    if (g_ask && g_srv.status == MTRS_UP && now - g_up_at >= ASK_MS) {
        g_ask = 0;
        to_server(out, metro_mtrs_servers(&g_srv, out));
    }
    far_tick(now);
    ticket_tick(now);
    /* nothing keeps us here any more: back to the server that answered first, so that our next room is born near us */
    if (!g_far_on && g_srv.status == MTRS_UP && g_srv.want == MTRS_WANT_NONE && !g_srv.role && !g_srv.find[0] && !same_at(g_srv_at, g_home)) {
        if (begin(&g_srv, g_home, now)) {
            g_srv_at = g_home;
            g_up = 0;
            run(&g_srv, g_srv_at, now);
        }
    }
}

int metro_net_link_online(const net_addr *servers, int n, int ask, uint32_t now) {
    if (g_data == BAD_SOCK || n < 1) return 0;
    shut_find();   /* nothing but the servers is heard from here on */
    g_ifs = 0;
    far_close();
    g_nset = n < RACE ? n : RACE;
    memcpy(g_set, servers, (size_t)g_nset * sizeof *g_set);
    g_full = g_won = g_nreserve = 0;
    g_ask = ask;
    g_now = now;
    if (!start_race(now)) return 0;
    g_online = 1;
    metro_net_link_tick(now);
    return 1;
}

void metro_net_link_offline(uint32_t now) {
    if (!g_online) return;
    g_now = now;
    far_close();
    if (!g_nrace) {
        metro_mtrs_leave(&g_srv, now);
        run(&g_srv, g_srv_at, now);   /* the LEAVE; if it is lost, the server forgets a silent session by itself */
    }
    g_nrace = 0;
    g_online = 0;
}

void metro_net_link_blocks(const metro_server_list *list) { g_blocks = list; }

void metro_net_link_entries(const net_addr *servers, int n) {
    g_nentry = n < 0 ? 0 : n < RACE ? n : RACE;
    if (g_nentry) memcpy(g_entry, servers, (size_t)g_nentry * sizeof *g_entry);
}

net_addr metro_net_link_server(void) {
    static const net_addr none;
    return g_online && !g_nrace ? g_srv_at : none;
}

int metro_net_link_winner(int *index, int *total, uint32_t *ms) {
    if (!g_won) return 0;
    g_won = 0;
    *index = g_won_index;
    *total = g_nset;
    *ms = g_won_ms;
    return 1;
}

int metro_net_link_reserve(net_addr out[64], int *n) {
    if (!g_nreserve) return 0;
    memcpy(out, g_reserve, (size_t)g_nreserve * sizeof *out);
    *n = g_nreserve;
    g_nreserve = 0;
    return 1;
}

void metro_net_link_private(int on) { g_private = on; }

void metro_net_link_search(const char *code) {
    snprintf(g_find_code, sizeof g_find_code, "%s", code ? code : "");
    if (!g_online) return;
    far_close();
    metro_mtrs_search(&g_srv, code, g_now);
}

int metro_net_link_by_code(void) { return g_find_code[0] != 0; }

int metro_net_link_found(void) { return g_online ? g_srv.search : MTRS_FIND_NONE; }

const char *metro_net_link_code(void) { return g_online && g_srv.status == MTRS_UP ? g_srv.code : ""; }

int metro_net_link_state(void) { return g_online ? g_srv.status : MTRS_OFF; }

int metro_net_link_full(void) {
    const int full = g_full;
    g_full = 0;
    return full;
}

static int far_room(const net_addr *a) { return g_far_on && a->ip && a->ip == g_far_num; }

int metro_net_link_alive(const net_addr *a) { return !g_online || far_room(a) || metro_mtrs_alive(&g_srv, a->ip, a->port); }

void metro_net_link_leave(void) {
    if (!g_online) return;
    far_close();
    metro_mtrs_leave(&g_srv, g_now);
}

void metro_net_link_drop(const net_addr *a) {
    if (!g_online) return;
    if (g_ticket_until && a->ip && a->ip == g_far_num) far_close();   /* and leave the room we were waiting for */
    if (far_room(a)) far_close();
    else if (!a->ip) metro_mtrs_kick(&g_srv, a->port, g_now);
    else if (g_srv.want == MTRS_WANT_GUEST && g_srv.want_room == a->ip) metro_mtrs_leave(&g_srv, g_now);
}

/* the game's room notice becomes our public room; a JOIN to a room enters it first, and only goes once the server says we are in */
static void send_online(const net_addr *to, uint8_t kind, const uint8_t *pkt, int n) {
    uint8_t out[MTRS_SEND_MAX];
    if (!to) {
        if (kind != NL_HELLO) return;
        if (g_moving) metro_mtrs_host(&g_far, pkt, n, g_private, g_now);   /* the newest notice goes with the room */
        else far_close();
        metro_mtrs_host(&g_srv, pkt, n, g_private, g_now);
        return;
    }
    if (kind == NL_JOIN && to->ip) {
        uint32_t room;
        uint16_t slot;
        if (far_room(to)) return;   /* on the way there */
        for (int i = 0; i < MTRS_ROOMS; i++) {
            const mtrs_room *r = &g_srv.room[i];
            if (r->num == to->ip && r->ip) {
                const net_addr at = { r->ip, r->port };
                (void)far_open(at, r);
                return;
            }
        }
        if (!g_ticket_until || g_far_num != to->ip) far_close();
        metro_mtrs_enter(&g_srv, to->ip, g_now);
        if (!metro_mtrs_peer(&g_srv, &room, &slot) || room != to->ip) return;
    }
    if (metro_mtrs_alive(&g_srv, to->ip, to->port)) to_server(out, metro_mtrs_data(&g_srv, pkt, n, out));
}

/* as metro_net_link_recv, from the server alone */
static int recv_online(net_msg *out, net_addr *from, uint8_t pkt[NET_PKT_MAX + 1], const char **why) {
    uint8_t in[MTRS_PKT_MAX + 1];
    for (;;) {
        for (int i = 0; i < MTRS_ROOMS; i++) {   /* one new notice per call, as a HELLO of that neighbour */
            mtrs_room *r = &g_srv.room[i];
            if (!r->fresh) continue;
            r->fresh = 0;
            if (r->len > NET_PKT_MAX) { *why = "bad room notice"; return -1; }
            memcpy(pkt, r->notice, r->len);
            from->ip = r->num;
            from->port = 1;
            if (!metro_net_parse(pkt, r->len, g_edition, out) || out->kind != NL_HELLO) {
                *why = "bad room notice";
                return metro_net_other_version(pkt, r->len, g_edition) ? -2 : -1;
            }
            if (!memcmp(out->mac, g_mac, 6)) return -1;
            return 1;
        }
        struct sockaddr_in a;
        socklen_type al = sizeof a;
        const int n = (int)recvfrom(g_data, (char *)in, sizeof in, 0, (struct sockaddr *)&a, &al);
        if (n < 0) {
#ifdef _WIN32
            const int e = WSAGetLastError();
            if (e == WSAECONNRESET || e == WSAEMSGSIZE) return -1;
#endif
            return 0;
        }
        const net_addr at = { ntohl(a.sin_addr.s_addr), ntohs(a.sin_port) };
        const uint8_t *data;
        int len;
        if (g_nrace) {
            int i = 0;
            while (i < g_nrace && !same_at(at, g_set[i])) i++;
            if (i == g_nrace) { *why = "not from the server"; return -1; }
            (void)metro_mtrs_input(&g_race[i], in, (size_t)n, g_now, &data, &len);
            if (g_race[i].cookie_got) chosen(i, g_now);
            continue;
        }
        if (g_far_on && same_at(at, g_far_at)) {   /* nothing of the game comes through it */
            (void)metro_mtrs_input(&g_far, in, (size_t)n, g_now, &data, &len);
            far_tick(g_now);
            continue;
        }
        if (!same_at(at, g_srv_at)) { *why = "not from the server"; return -1; }
        const int got = metro_mtrs_input(&g_srv, in, (size_t)n, g_now, &data, &len);
        if (got == MTRS_IN_HOST_REFUSED) g_full = 1;
        if (got == MTRS_IN_SERVERS)
            for (g_nreserve = 0; g_nreserve < len / 6; g_nreserve++)
                metro_mtrs_entry(data, g_nreserve, &g_reserve[g_nreserve].ip, &g_reserve[g_nreserve].port);
        if (got == MTRS_IN_OWNER_MOVED) {
            net_addr there;
            metro_mtrs_entry(data, 0, &there.ip, &there.port);
            move_start(there, data + 6);
        }
        if (got == MTRS_IN_MOVED) {
            net_addr there;
            metro_mtrs_entry(data, 0, &there.ip, &there.port);
            if (!far_open(there, NULL)) metro_mtrs_give_up(&g_srv, MTRS_FIND_ELSEWHERE, g_now);
        }
        if (got != MTRS_IN_DATA) continue;
        uint32_t room;
        uint16_t slot;
        if (!metro_mtrs_peer(&g_srv, &room, &slot) || len > NET_PKT_MAX) return -1;
        memcpy(pkt, data, (size_t)len);
        from->ip = room;
        from->port = room ? 1 : slot;
        if (!metro_net_parse(pkt, (size_t)len, g_edition, out) || out->kind == NL_HELLO) { *why = "bad header or size"; return -1; }
        if (!memcmp(out->mac, g_mac, 6)) return -1;
        metro_mtrs_heard(&g_srv);
        return 1;
    }
}

void metro_net_link_send(const net_addr *to, uint8_t kind, const uint8_t secret[NET_SECRET], const void *data, int len) {
    uint8_t pkt[NET_PKT_MAX];
    int n = metro_net_build(pkt, g_edition, kind, g_mac, secret, data, len);
    if (g_data == BAD_SOCK || !n) return;
    if (g_online) { send_online(to, kind, pkt, n); return; }
    if (to) {
        struct sockaddr_in a = addr_of(to->ip, to->port);
        (void)sendto(g_data, (const char *)pkt, n, 0, (struct sockaddr *)&a, sizeof a);
        return;
    }
    for (int i = 0; i < g_ifs; i++) {
        struct sockaddr_in a = addr_of(g_if[i].ip | ~g_if[i].mask, NET_FIND_PORT);
        (void)sendto(g_data, (const char *)pkt, n, 0, (struct sockaddr *)&a, sizeof a);
    }
}

int metro_net_link_recv(net_msg *out, net_addr *from, uint8_t pkt[NET_PKT_MAX + 1], const char **why) {
    *why = NULL;
    if (g_data == BAD_SOCK) return 0;
    if (g_online) return recv_online(out, from, pkt, why);
    if (g_find == BAD_SOCK) {   /* the window has not decided yet: what arrives is thrown away */
        while (recvfrom(g_data, (char *)pkt, NET_PKT_MAX + 1, 0, NULL, NULL) >= 0) {}
        return 0;
    }
    /* the two sockets take turns: a flood on one does not starve the other */
    for (int k = 0; k < 2; k++) {
        int find = (g_turn + k) & 1;
        struct sockaddr_in a;
        socklen_type al = sizeof a;
        int n = (int)recvfrom(find ? g_find : g_data, (char *)pkt, NET_PKT_MAX + 1, 0, (struct sockaddr *)&a, &al);
        if (n < 0) {
#ifdef _WIN32
            /* an ICMP "port unreachable" of an earlier send, or a datagram longer than the buffer: the queue goes on */
            int e = WSAGetLastError();
            if (e != WSAECONNRESET && e != WSAEMSGSIZE) continue;
            g_turn = !find;
            return -1;
#else
            continue;
#endif
        }
        g_turn = !find;
        from->ip = ntohl(a.sin_addr.s_addr);
        from->port = ntohs(a.sin_port);
        if (!from_our_net(from->ip)) { *why = "address outside our network"; return -1; }
        if (!metro_net_parse(pkt, (size_t)n, g_edition, out)) {
            *why = find && metro_net_other_edition(pkt, (size_t)n, g_edition) ? "a room of another edition" : "bad header or size";
            return find && metro_net_other_version(pkt, (size_t)n, g_edition) ? -2 : -1;
        }
        if (!memcmp(out->mac, g_mac, 6)) return -1;
        if (find != (out->kind == NL_HELLO)) { *why = "wrong port for its kind"; return -1; }
        return 1;
    }
    return 0;
}
#endif
