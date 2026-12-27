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
    case NL_JOIN: case NL_ACCEPT: if (len != NET_SECRET) return 0; break;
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
static net_mtrs g_srv;                 /* online: the session with the server */
static int g_online, g_full, g_private;
static char g_find_code[MTRS_CODE_MAX + 1];
static uint32_t g_srv_ip, g_now;
static uint16_t g_srv_port;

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

static void to_server(const uint8_t *p, int n) {
    struct sockaddr_in a = addr_of(g_srv_ip, g_srv_port);
    if (n > 0) (void)sendto(g_data, (const char *)p, n, 0, (struct sockaddr *)&a, sizeof a);
}

void metro_net_link_tick(uint32_t now) {
    uint8_t out[MTRS_SEND_MAX];
    g_now = now;
    if (!g_online) return;
    for (int n, i = 0; i < 8 && (n = metro_mtrs_tick(&g_srv, now, out)) > 0; i++) to_server(out, n);
}

int metro_net_link_online(uint32_t ip, uint16_t port, uint32_t now) {
    uint8_t nonce[MTRS_KEY];
    if (g_data == BAD_SOCK || !metro_net_link_random(nonce, sizeof nonce)) return 0;
    shut_find();   /* nothing but the server is heard from here on */
    g_ifs = 0;
    g_srv_ip = ip;
    g_srv_port = port;
    g_online = 1;
    g_full = 0;
    metro_mtrs_start(&g_srv, g_edition, nonce, now);
    if (g_find_code[0]) metro_mtrs_search(&g_srv, g_find_code, now);
    metro_net_link_tick(now);
    return 1;
}

void metro_net_link_offline(uint32_t now) {
    if (!g_online) return;
    metro_mtrs_leave(&g_srv, now);
    metro_net_link_tick(now);   /* the LEAVE; if it is lost, the server forgets a silent session by itself */
    g_online = 0;
}

void metro_net_link_private(int on) { g_private = on; }

void metro_net_link_search(const char *code) {
    snprintf(g_find_code, sizeof g_find_code, "%s", code ? code : "");
    if (g_online) metro_mtrs_search(&g_srv, code, g_now);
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

int metro_net_link_alive(const net_addr *a) { return !g_online || metro_mtrs_alive(&g_srv, a->ip, a->port); }

void metro_net_link_leave(void) {
    if (g_online) metro_mtrs_leave(&g_srv, g_now);
}

void metro_net_link_drop(const net_addr *a) {
    if (!g_online) return;
    if (!a->ip) metro_mtrs_kick(&g_srv, a->port, g_now);
    else if (g_srv.want == MTRS_WANT_GUEST && g_srv.want_room == a->ip) metro_mtrs_leave(&g_srv, g_now);
}

/* the game's room notice becomes our public room; a JOIN to a room enters it first, and only goes once the server says we are in */
static void send_online(const net_addr *to, uint8_t kind, const uint8_t *pkt, int n) {
    uint8_t out[MTRS_SEND_MAX];
    if (!to) {
        if (kind == NL_HELLO) metro_mtrs_host(&g_srv, pkt, n, g_private, g_now);
        return;
    }
    if (kind == NL_JOIN && to->ip) {
        uint32_t room;
        uint16_t slot;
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
        if (ntohl(a.sin_addr.s_addr) != g_srv_ip || ntohs(a.sin_port) != g_srv_port) { *why = "not from the server"; return -1; }
        const uint8_t *data;
        int len;
        const int got = metro_mtrs_input(&g_srv, in, (size_t)n, g_now, &data, &len);
        if (got == MTRS_IN_HOST_REFUSED) g_full = 1;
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
            *why = "bad header or size";
            return find && metro_net_other_version(pkt, (size_t)n, g_edition) ? -2 : -1;
        }
        if (!memcmp(out->mac, g_mac, 6)) return -1;
        if (find != (out->kind == NL_HELLO)) { *why = "wrong port for its kind"; return -1; }
        return 1;
    }
    return 0;
}
#endif
