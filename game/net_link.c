#include "net_link.h"

#include <string.h>

int metro_net_parse(const uint8_t *p, size_t n, net_msg *out) {
    if (n < NET_HEADER || n > NET_PKT_MAX || memcmp(p, "MTRN", 4) != 0) return 0;
    uint8_t kind = p[4], from = p[5];
    size_t len = (size_t)p[6] | (size_t)p[7] << 8;
    if (from < 1 || from > NET_PLAYERS || len != n - NET_HEADER) return 0;
    switch (kind) {
    case NL_HELLO: if (len > NET_OPT_MAX) return 0; break;
    case NL_JOIN: case NL_ACCEPT: case NL_CANCEL: case NL_BYE: case NL_PING: if (len != 0) return 0; break;
    case NL_PDP: if (len < 4 + 1 || len > 4 + NET_DATA_MAX) return 0; break;
    default: return 0;
    }
    out->kind = kind; out->from = from; out->len = (uint16_t)len; out->data = p + NET_HEADER;
    return 1;
}

int metro_net_build(uint8_t *p, uint8_t kind, uint8_t from, const void *data, int len) {
    net_msg m;
    if (len < 0 || len > 4 + NET_DATA_MAX) return 0;
    memcpy(p, "MTRN", 4);
    p[4] = kind; p[5] = from; p[6] = (uint8_t)len; p[7] = (uint8_t)(len >> 8);
    if (len) memcpy(p + NET_HEADER, data, (size_t)len);
    return metro_net_parse(p, NET_HEADER + (size_t)len, &m) ? NET_HEADER + len : 0;
}

#if !defined(_WIN32) && !defined(NET_LINK_PARSER_ONLY)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#define NET_PORT 47300   /* + instance id */

static int g_sock = -1, g_id;

static struct sockaddr_in addr_of(int id) {
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons((uint16_t)(NET_PORT + id));
    return a;
}

int metro_net_link_open(int id) {
    if (g_sock >= 0) return 1;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    struct sockaddr_in a = addr_of(id);
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || fcntl(s, F_SETFL, O_NONBLOCK) != 0) { close(s); return 0; }
    g_sock = s;
    g_id = id;
    return 1;
}

void metro_net_link_send(int to, uint8_t kind, const void *data, int len) {
    uint8_t pkt[NET_PKT_MAX];
    int n = metro_net_build(pkt, kind, (uint8_t)g_id, data, len);
    if (g_sock < 0 || !n) return;
    for (int i = 1; i <= NET_PLAYERS; i++) {
        if (i == g_id || (to && i != to)) continue;
        struct sockaddr_in a = addr_of(i);
        (void)sendto(g_sock, pkt, (size_t)n, 0, (struct sockaddr *)&a, sizeof a);
    }
}

int metro_net_link_recv(net_msg *out, uint8_t pkt[NET_PKT_MAX + 1]) {
    while (g_sock >= 0) {
        struct sockaddr_in a;
        socklen_t al = sizeof a;
        ssize_t n = recvfrom(g_sock, pkt, NET_PKT_MAX + 1, 0, (struct sockaddr *)&a, &al);
        if (n < 0) break;
        /* only loopback, and only from the port that belongs to the sender id */
        if (metro_net_parse(pkt, (size_t)n, out) && out->from != g_id && a.sin_addr.s_addr == htonl(INADDR_LOOPBACK) &&
            ntohs(a.sin_port) == NET_PORT + out->from)
            return 1;
    }
    return 0;
}
#else
/* ponytail: the prototype runs on Linux and Android only; Winsock comes with the real network stage */
int metro_net_link_open(int id) { (void)id; return 0; }
void metro_net_link_send(int to, uint8_t kind, const void *data, int len) { (void)to; (void)kind; (void)data; (void)len; }
int metro_net_link_recv(net_msg *out, uint8_t pkt[NET_PKT_MAX + 1]) { (void)out; (void)pkt; return 0; }
#endif
