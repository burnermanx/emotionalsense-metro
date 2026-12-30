/* net_fair.c -- who reached a combo goal first in a Network match: each side sends the song time it got there, or says it did not get
 * there first, and both then do the same comparison. No psprecomp and no clock of its own, as net_rel.c. */
#ifndef METRO_NET_FAIR_H
#define METRO_NET_FAIR_H

#include <stdint.h>

#define NFAIR_GOALS 11
#define NFAIR_PASS  0xFFFFFFFFu  /* "I did not get there first" */
#define NFAIR_WAIT  1000u        /* the rival's song runs ahead of mine by more than this (ms): stop waiting */
#define NFAIR_LEN   (4 + 10)     /* the two ports and the message with its channel */

/* per goal: my answer, the rival's and when his was heard; 0: no answer yet. Zeroed at each song. */
typedef struct { uint32_t mine[NFAIR_GOALS], his[NFAIR_GOALS], heard[NFAIR_GOALS]; } net_fair;

int  metro_net_fair_claim(net_fair *f, uint32_t combo, const uint32_t goal[NFAIR_GOALS], uint32_t tick);  /* the goal to announce now, -1: none */
int  metro_net_fair_pass(net_fair *f, uint32_t tick, uint32_t now);                                      /* the goal to answer PASS now, -1: none */
int  metro_net_fair_hear(net_fair *f, const uint8_t *body, int len, int rival, uint32_t now);            /* 0: not valid, ignored */
int  metro_net_fair_won(const net_fair *f, int goal, int player);                                        /* 1: both answered and it is mine */
void metro_net_fair_make(const uint8_t head[7], int goal, uint32_t tick, uint8_t out[NFAIR_LEN]);        /* head: ports, channel, my player */

#endif
