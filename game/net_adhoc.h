/* net_adhoc.c -- the PSP's ad hoc functions (PDP, Matching, AdhocCtl) over net_link. Prototype of the network mode, for tests only:
 * on when EMOTIONALSENSE_METRO_NET_ID=1..4 is set (each instance its own number), otherwise the single player stubs stay. */
#ifndef METRO_NET_ADHOC_H
#define METRO_NET_ADHOC_H

void metro_net_register(void);  /* after the stubs: replaces them */
void metro_net_tick(void);      /* on a guest thread, at a vblank wait: receives and calls the game's matching handler */

#endif
