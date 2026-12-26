/* net_link.c -- the wire under the network mode prototype: UDP between instances on this machine (127.0.0.1). Every packet goes through
 * metro_net_parse(), which has no side effects and drops anything with an unknown kind or an unexpected size. */
#ifndef METRO_NET_LINK_H
#define METRO_NET_LINK_H

#include <stddef.h>
#include <stdint.h>

#define NET_PLAYERS  4
#define NET_OPT_MAX  15     /* the room's matching hello data */
#define NET_DATA_MAX 127    /* the game's receive buffer is 128 bytes and it asks for at most 127 */
#define NET_HEADER   8      /* "MTRN", kind, sender, payload length (LE) */
#define NET_PKT_MAX  (NET_HEADER + 4 + NET_DATA_MAX)

enum { NL_HELLO = 1, NL_JOIN, NL_ACCEPT, NL_CANCEL, NL_BYE, NL_PING, NL_PDP };

typedef struct {
    uint8_t kind, from;       /* NL_*, instance 1..NET_PLAYERS */
    uint16_t len;
    const uint8_t *data;      /* NL_HELLO: the room data; NL_PDP: source port, destination port (LE), game bytes */
} net_msg;

int metro_net_parse(const uint8_t *pkt, size_t n, net_msg *out);                        /* 1 when well formed */
int metro_net_build(uint8_t *pkt, uint8_t kind, uint8_t from, const void *data, int len); /* packet size, 0 when refused */

int  metro_net_link_open(int id);                                        /* 1 on success */
void metro_net_link_send(int to, uint8_t kind, const void *data, int len); /* to 0: every other instance */
int  metro_net_link_recv(net_msg *out, uint8_t pkt[NET_PKT_MAX + 1]);      /* 1: a message; 0: nothing left */

#endif
