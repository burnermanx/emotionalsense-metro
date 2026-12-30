/* net_rel.c -- delivery of the game's packets to the rival over UDP: numbering, confirmation and resending. No psprecomp and no clock of
 * its own (the time is an argument). Both ends start from zero at each pairing. */
#ifndef METRO_NET_REL_H
#define METRO_NET_REL_H

#include "net_link.h"

#define NREL_PENDING 64                  /* unconfirmed guaranteed messages */
#define NREL_BURST   8                   /* the oldest ones are what goes again: a freeze must not look like a flood */
#define NREL_DATA    (4 + NET_DATA_MAX)  /* what is kept: the two ports and the game bytes */
#define NREL_RTO_MIN 100u
#define NREL_RTO_MAX 1000u

typedef struct {
    uint16_t base, next;   /* sending: oldest unconfirmed, number of the next one */
    uint16_t unext;        /* sending, not guaranteed: its own numbers */
    uint16_t rx, urx;      /* receiving: the next one expected */
    int ack_due;
    uint32_t rto, due;
    uint32_t resent, dropped;
    struct { uint8_t len, data[NREL_DATA]; } q[NREL_PENDING];
} net_rel;

void metro_net_rel_reset(net_rel *r);                               /* the two counters stay */
int  metro_net_rel_guaranteed(const uint8_t *game, int len);        /* what the game does not repeat by itself */
int  metro_net_rel_presence(const uint8_t *game, int len);          /* the 01: "I am still here", good even after a newer packet */
uint16_t metro_net_rel_loose(net_rel *r);                           /* number for a packet without guarantee */
/* keeps the message until confirmed. 0: too many are waiting */
int  metro_net_rel_push(net_rel *r, const uint8_t *data, int len, uint32_t now, uint16_t *seq);
int  metro_net_rel_due(net_rel *r, uint32_t now);                   /* how many to send again now, 0 to NREL_BURST */
const uint8_t *metro_net_rel_pending(const net_rel *r, int i, uint16_t *seq, int *len);
void metro_net_rel_ack(net_rel *r, uint16_t expected, uint32_t now);
/* 1: hand it to the game. room 0: the game cannot take it, so it is not confirmed */
int  metro_net_rel_take(net_rel *r, int guaranteed, uint16_t seq, int room);
int  metro_net_rel_ack_due(net_rel *r, uint16_t *expected);         /* 1 once: send a confirmation */

/* the game's own 0F (score) and 10 (combo), sent again with the value of the moment.
 * body: the two ports and the game bytes, as kept for sending */
#define NLIVE_LEN    (4 + 10)   /* the two ports and one message with its channel, as the game sends it */
#define NLIVE_MS     12u        /* at most one per vblank */
#define NLIVE_IDLE   1000u      /* the game stopped sending its own: stop too */
typedef struct { uint8_t head[7]; int on, over; uint32_t game, sent; } net_live;   /* head: ports, channel, player */
void metro_net_live_note(net_live *l, const uint8_t *body, int len, int sending, uint32_t now);
int  metro_net_live_make(net_live *l, uint32_t score, uint32_t combo, uint32_t now, uint8_t out[2][NLIVE_LEN]);   /* 0F and 10; 0: nothing to send now */
int  metro_net_live_late(const net_live *l, const uint8_t *body, int len);   /* 1: a 0F or 10 after the match was decided */

#endif
