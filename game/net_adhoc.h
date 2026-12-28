/* net_adhoc.c -- the PSP's ad hoc functions (PDP, Matching, AdhocCtl) over net_link. The network mode:
 * on when EMOTIONALSENSE_METRO_NET=menu (a window asks "local network or online"), lan or local is set (not yet for players), otherwise the
 * single player stubs stay. Sockets are only
 * open between the game's sceNetInit and sceNetTerm. */
#ifndef METRO_NET_ADHOC_H
#define METRO_NET_ADHOC_H

void metro_net_register(void);  /* after the stubs: replaces them */
void metro_net_tick(void);      /* on a guest thread, at a vblank wait: receives and calls the game's matching handler */
void metro_net_shutdown(void);  /* the game is being unloaded: close what is open */
int metro_net_active(void);     /* 1 while the game is in Network */
int metro_net_room_owner(void); /* 1 on the side that made the match: its panel is the left one of the room */
void metro_net_left(void);      /* any thread: the player left the app, the next tick ends the match */

#endif
