/* unlock.h -- Optional unlock-all for CE-KR (enabled by default: 1 = on, 0 = off). */
#pragma once

/* 1 = on (default, unlocks all locked songs/modes/items), 0 = off (original progression). */
extern int metro_unlock_all;

/* Called once per vblank from host.c. Only modifies entries currently in locked state. */
void metro_unlock_tick(void);

/* Inside the Network (scenes 13 and 14) every song is open in memory, whatever unlock_all says (unlock_net.h).
 * reset: forget what was opened (a new game in the same process); save_begin/save_end: around every savedata request,
 * so that no save carries the temporary unlock. */
void metro_unlock_net_reset(void);
void metro_unlock_net_save_begin(void);
void metro_unlock_net_save_end(void);
