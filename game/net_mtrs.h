/* net_mtrs.c -- the client of the MTRS server (server/PROTOCOL.md): a session, one room and the public list. Pure: no socket, no clock, no
 * psprecomp. The caller hands in packets, the time (ms) and the nonce, and sends what metro_mtrs_tick() returns. */
#ifndef METRO_NET_MTRS_H
#define METRO_NET_MTRS_H

#include "net_servers.h"

#include <stddef.h>
#include <stdint.h>

#define MTRS_HEADER     24
#define MTRS_PKT_MAX    1134   /* the longest the server sends us (ROOMS) */
#define MTRS_SEND_MAX   536
#define MTRS_DATA_MAX   512
#define MTRS_ROOMS      14
#define MTRS_NOTICE_MAX 64
#define MTRS_KEY        16
#define MTRS_CODE_MAX   12

enum { MTRS_OFF, MTRS_CONNECTING, MTRS_UP, MTRS_NO_ANSWER, MTRS_OTHER_VERSION, MTRS_FULL, MTRS_LOST };   /* from NO_ANSWER on: over */
enum { MTRS_IN_NONE, MTRS_IN_DATA, MTRS_IN_ROOMS, MTRS_IN_HOST_REFUSED, MTRS_IN_SERVERS, MTRS_IN_MOVED, MTRS_IN_OWNER_MOVED };
enum { MTRS_WANT_NONE, MTRS_WANT_OWN, MTRS_WANT_GUEST, MTRS_WANT_SEARCH };
/* how a search for a code went; anything but NONE, SEARCHING and FOUND has put the code out of use */
enum { MTRS_FIND_NONE, MTRS_FIND_SEARCHING, MTRS_FIND_FOUND, MTRS_FIND_ABSENT, MTRS_FIND_BUSY, MTRS_FIND_TRIES, MTRS_FIND_EDITION,
       MTRS_FIND_ELSEWHERE };

typedef struct {
    uint8_t id[8], len, fresh, notice[MTRS_NOTICE_MAX];
    uint32_t num;   /* our own number of this room, never used twice; 0: free entry */
    uint32_t ip;    /* the server it is on, host order; 0: this one */
    uint16_t port;
} mtrs_room;

typedef struct {
    int status, want, dirty, have_state, joined, heard, cookie_got, old_version;
    uint8_t edition, nonce[MTRS_KEY], token[MTRS_KEY], cookie[MTRS_KEY];
    uint32_t start, state_at, due_connect, due_ping, due_list, due_req, slot_since, want_room, next_num;
    uint16_t number, slot, kick;
    uint8_t role, id[8], nlen, notice[MTRS_NOTICE_MAX];
    mtrs_room room[MTRS_ROOMS];
    uint8_t priv, asked;                                   /* our room is private; the search's ENTER went out */
    int search;                                            /* MTRS_FIND_* */
    char code[MTRS_CODE_MAX + 1], find[MTRS_CODE_MAX + 1]; /* our room's code (empty: none); the code in use */
    /* set by the caller after metro_mtrs_start(): which addresses of another server's room are taken */
    const metro_server_list *blocks;
    int private_;
    uint8_t follow;   /* a search may still be sent to another server: once per attempt */
    /* a closed server's room, brought here under a ticket (server/PROTOCOL.md, "For the game client") */
    uint8_t by_id;    /* the code's room is room[0], asked for by its id */
    uint8_t wait;     /* "no such room" is normal for now: its owner is on the way */
    uint8_t has_want_id, want_id[8];   /* our next room is created with this id */
} net_mtrs;

/* a new session; the room numbers go on from the last one */
void metro_mtrs_start(net_mtrs *s, uint8_t edition, const uint8_t nonce[MTRS_KEY], uint32_t now);
/* what is wanted: repeated until the server's STATE shows it */
/* priv: only counts when the room is created */
void metro_mtrs_host(net_mtrs *s, const uint8_t *notice, int len, int priv, uint32_t now);
/* use a code: its room, once found, is the only one listed; metro_mtrs_enter() on it goes by code. NULL or not a code: back to the list */
void metro_mtrs_search(net_mtrs *s, const char *code, uint32_t now);
void metro_mtrs_enter(net_mtrs *s, uint32_t room, uint32_t now);
void metro_mtrs_leave(net_mtrs *s, uint32_t now);
void metro_mtrs_kick(net_mtrs *s, uint16_t slot, uint32_t now);
/* the next packet due: its size, 0 when there is none left. Call until 0. */
int metro_mtrs_tick(net_mtrs *s, uint32_t now, uint8_t out[MTRS_SEND_MAX]);
/* one packet from the server. MTRS_IN_DATA: *data points into p. MTRS_IN_ROOMS: the rooms with `fresh` set are new notices */
int metro_mtrs_input(net_mtrs *s, const uint8_t *p, size_t n, uint32_t now, const uint8_t **data, int *len);
/* a DATA packet; 0 when there is no session */
int metro_mtrs_data(const net_mtrs *s, const void *body, int len, uint8_t out[MTRS_SEND_MAX]);
int metro_mtrs_servers(const net_mtrs *s, uint8_t out[MTRS_SEND_MAX]);
/* ask this server to introduce us to the server of a room: id, or (id NULL) the code */
int metro_mtrs_meet(const net_mtrs *s, uint32_t ip, uint16_t port, const uint8_t ticket[8], const uint8_t *id, const char *code,
                    uint8_t out[MTRS_SEND_MAX]);
/* in a session just started on the room's server: want that room there, under the same number */
void metro_mtrs_join(net_mtrs *s, const mtrs_room *room, uint32_t now);
/* want the room that will appear here with the ticket as its id: `room` under its number, or (NULL) the code's */
void metro_mtrs_ticket(net_mtrs *s, const mtrs_room *room, const uint8_t ticket[8], uint32_t now);
/* after metro_mtrs_host(): create the room with this id */
void metro_mtrs_host_id(net_mtrs *s, const uint8_t id[8]);
/* end the search with this MTRS_FIND_* */
void metro_mtrs_give_up(net_mtrs *s, int result, uint32_t now);
/* the i-th address of SERVERLIST's or MOVED's 6 byte entries, host order (MTRS_IN_OWNER_MOVED: entry 0, then the ticket) */
void metro_mtrs_entry(const uint8_t *data, int i, uint32_t *ip, uint16_t *port);
/* 0 once a room (room != 0) or the guest slot of ours (room == 0) is gone */
int metro_mtrs_alive(const net_mtrs *s, uint32_t room, uint16_t slot);
/* the guest of our room, or our room as its guest: 0 when nobody is there. room: 0 for a slot */
int metro_mtrs_peer(const net_mtrs *s, uint32_t *room, uint16_t *slot);
void metro_mtrs_heard(net_mtrs *s);   /* a valid game packet came from the guest: it is not removed for silence */
/* "a.b.c.d:port", numbers only; 0.0.0.0, multicast and broadcast refused. ip in host order. 1 on success */
int metro_mtrs_address(const char *text, uint32_t *ip, uint16_t *port);

#endif
