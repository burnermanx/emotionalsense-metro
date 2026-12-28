/* net_link.c -- the wire under the network mode: UDP on the local network (or 127.0.0.0/8 only, for tests). Every datagram goes through
 * metro_net_parse(), which has no side effects and drops another version or edition, an unknown kind or an unexpected size. Who may say
 * what (rooms, pairing, secrets) is net_adhoc.c's. */
#ifndef METRO_NET_LINK_H
#define METRO_NET_LINK_H

#include <stddef.h>
#include <stdint.h>

#define NET_VERSION   5      /* the first 7 bytes of the header never change between versions: metro_net_other_version() */
#define NET_OPT_MAX   15     /* the room's matching hello data; NL_HELLO carries one rules byte before it */
#define NET_DATA_MAX  127    /* the game's receive buffer is 128 bytes and it asks for at most 127 */
#define NET_SECRET    8
#define NET_HEADER    23     /* "MTRN", version, edition, kind, payload length (LE), sender's address (6), secret (8) */
#define NET_PDP_HEAD  6      /* number (LE), source port, destination port (LE), before the game bytes */
#define NET_PKT_MAX   (NET_HEADER + NET_PDP_HEAD + NET_DATA_MAX)

#define NET_FIND_PORT  47300   /* room notices only, shared between instances */
#define NET_DATA_FIRST 47301   /* each instance takes the first free one */
#define NET_DATA_LAST  47309

enum { NL_HELLO = 1, NL_JOIN, NL_ACCEPT, NL_CANCEL, NL_BYE, NL_PING, NL_PDP, NL_PDPR, NL_ACK };   /* NL_PDPR: guaranteed; NL_ACK: next number expected (LE) */

typedef struct {
    uint8_t kind;
    uint16_t len;
    const uint8_t *mac, *secret;
    const uint8_t *data;   /* NL_HELLO: the rules byte (NET_RULE_*) and the room data; NL_JOIN, NL_ACCEPT: a new secret (NL_JOIN: then the guest's rules byte); NL_PDP, NL_PDPR: number, ports (NET_PDP_HEAD), game bytes */
} net_msg;

typedef struct { uint32_t ip; uint16_t port; } net_addr;   /* host order */

int metro_net_parse(const uint8_t *pkt, size_t n, uint8_t edition, net_msg *out);   /* 1 when well formed */
#define NET_RULE_LINK_CHARTS 1u   /* what must be the same on both sides */
#define NET_RULE_SEASON2     2u
#define NET_RULE_ALL_SONGS   4u   /* no song hidden by the player level: an older build, with a shorter list, refuses it as another version */

int metro_net_other_version(const uint8_t *pkt, size_t n, uint8_t edition);   /* 1: a room notice of this edition, another version */
int metro_net_other_edition(const uint8_t *pkt, size_t n, uint8_t edition);   /* 1: a room notice of this version, another edition */
int metro_net_build(uint8_t *pkt, uint8_t edition, uint8_t kind, const uint8_t mac[6], const uint8_t secret[NET_SECRET],
                    const void *data, int len);                                     /* packet size, 0 when refused */

/* NET_LINK_MENU: the connection window decides later; only the data socket opens. */
enum { NET_LINK_LAN, NET_LINK_LOCAL, NET_LINK_MENU };
/* 1 on success. LOCAL: loopback addresses only. Draws this session's address. */
int  metro_net_link_open(int mode, uint8_t edition);
/* MENU only: "local network" was chosen. 0 when there is no usable network. */
int  metro_net_link_lan(void);
/* MENU only: a session with the server that answers first among these (1 to 16), or give it up. From here send/recv speak through it:
 * each public room, of this server or of another, is a neighbour at {room number, 1} and the guest of our room is {0, slot}.
 * ask: fetch that server's list of servers, once. */
int  metro_net_link_online(const net_addr *servers, int n, int ask, uint32_t now);
struct metro_server_list_s;
void metro_net_link_blocks(const struct metro_server_list_s *list);       /* kept, not copied; NULL: none */
/* the list's own entries (up to 16): the only servers our room is ever moved to */
void metro_net_link_entries(const net_addr *servers, int n);
net_addr metro_net_link_server(void);                                    /* the one in use; {0, 0} while none answered */
/* 1 once per race: which of the list answered, and how soon */
int  metro_net_link_winner(int *index, int *total, uint32_t *ms);
/* 1 once, when the server's list of servers arrived: up to 64 addresses, unchecked */
int  metro_net_link_reserve(net_addr out[64], int *n);
void metro_net_link_offline(uint32_t now);
void metro_net_link_tick(uint32_t now);                                  /* online: sends what is due */
/* both are kept here and given again to every new session: our next room is private; the code in use (NULL: none) */
void metro_net_link_private(int on);
void metro_net_link_search(const char *code);
int  metro_net_link_by_code(void);                                       /* 1: a code is in use */
int  metro_net_link_found(void);                                         /* MTRS_FIND_*; NONE when not online */
const char *metro_net_link_code(void);                                   /* our room's code; "" without one */
int  metro_net_link_state(void);                                         /* MTRS_*; MTRS_OFF when not online */
int  metro_net_link_full(void);                                          /* 1 once: the server refused the room */
/* online: 0 once that room or guest is gone; on the local network always 1 */
int  metro_net_link_alive(const net_addr *a);
void metro_net_link_leave(void);                                         /* give up our room, or the one we are in */
void metro_net_link_drop(const net_addr *a);                             /* remove that guest, or leave that room */
void metro_net_link_close(void);
int  metro_net_link_random(uint8_t *p, size_t n);                        /* 1 on success */
const uint8_t *metro_net_link_mac(void);
int  metro_net_link_port(void);                                          /* the data port */
/* to NULL: broadcast to the finding port of every interface */
void metro_net_link_send(const net_addr *to, uint8_t kind, const uint8_t secret[NET_SECRET], const void *data, int len);
/* 1: a message; 0: nothing left; -1: a datagram was dropped (*why: what to log, NULL for our own broadcast) */
int  metro_net_link_recv(net_msg *out, net_addr *from, uint8_t pkt[NET_PKT_MAX + 1], const char **why);

#endif
