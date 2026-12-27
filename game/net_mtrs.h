/* net_mtrs.c -- the client of the MTRS server (server/PROTOCOL.md): a session, one room and the public list. Pure: no socket, no clock, no
 * psprecomp. The caller hands in packets, the time (ms) and the nonce, and sends what metro_mtrs_tick() returns. */
#ifndef METRO_NET_MTRS_H
#define METRO_NET_MTRS_H

#include <stddef.h>
#include <stdint.h>

#define MTRS_HEADER     24
#define MTRS_PKT_MAX    1134   /* the longest the server sends us (ROOMS) */
#define MTRS_SEND_MAX   536
#define MTRS_DATA_MAX   512
#define MTRS_ROOMS      14
#define MTRS_NOTICE_MAX 64
#define MTRS_KEY        16

enum { MTRS_OFF, MTRS_CONNECTING, MTRS_UP, MTRS_NO_ANSWER, MTRS_OTHER_VERSION, MTRS_FULL, MTRS_LOST };   /* from NO_ANSWER on: over */
enum { MTRS_IN_NONE, MTRS_IN_DATA, MTRS_IN_ROOMS, MTRS_IN_HOST_REFUSED };
enum { MTRS_WANT_NONE, MTRS_WANT_OWN, MTRS_WANT_GUEST };

typedef struct {
    uint8_t id[8], len, fresh, notice[MTRS_NOTICE_MAX];
    uint32_t num;   /* our own number of this room, never used twice; 0: free entry */
} mtrs_room;

typedef struct {
    int status, want, dirty, have_state, joined, heard, cookie_got;
    uint8_t edition, nonce[MTRS_KEY], token[MTRS_KEY], cookie[MTRS_KEY];
    uint32_t start, state_at, due_connect, due_ping, due_list, due_req, slot_since, want_room, next_num;
    uint16_t number, slot, kick;
    uint8_t role, id[8], nlen, notice[MTRS_NOTICE_MAX];
    mtrs_room room[MTRS_ROOMS];
} net_mtrs;

/* a new session; the room numbers go on from the last one */
void metro_mtrs_start(net_mtrs *s, uint8_t edition, const uint8_t nonce[MTRS_KEY], uint32_t now);
/* what is wanted: repeated until the server's STATE shows it */
void metro_mtrs_host(net_mtrs *s, const uint8_t *notice, int len, uint32_t now);
void metro_mtrs_enter(net_mtrs *s, uint32_t room, uint32_t now);
void metro_mtrs_leave(net_mtrs *s, uint32_t now);
void metro_mtrs_kick(net_mtrs *s, uint16_t slot, uint32_t now);
/* the next packet due: its size, 0 when there is none left. Call until 0. */
int metro_mtrs_tick(net_mtrs *s, uint32_t now, uint8_t out[MTRS_SEND_MAX]);
/* one packet from the server. MTRS_IN_DATA: *data points into p. MTRS_IN_ROOMS: the rooms with `fresh` set are new notices */
int metro_mtrs_input(net_mtrs *s, const uint8_t *p, size_t n, uint32_t now, const uint8_t **data, int *len);
/* a DATA packet; 0 when there is no session */
int metro_mtrs_data(const net_mtrs *s, const void *body, int len, uint8_t out[MTRS_SEND_MAX]);
/* 0 once a room (room != 0) or the guest slot of ours (room == 0) is gone */
int metro_mtrs_alive(const net_mtrs *s, uint32_t room, uint16_t slot);
/* the guest of our room, or our room as its guest: 0 when nobody is there. room: 0 for a slot */
int metro_mtrs_peer(const net_mtrs *s, uint32_t *room, uint16_t *slot);
void metro_mtrs_heard(net_mtrs *s);   /* a valid game packet came from the guest: it is not removed for silence */
/* "a.b.c.d:port", numbers only; 0.0.0.0, multicast and broadcast refused. ip in host order. 1 on success */
int metro_mtrs_address(const char *text, uint32_t *ip, uint16_t *port);

#endif
