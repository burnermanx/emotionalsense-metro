#ifndef METRO_RIVAL_LANE_H
#define METRO_RIVAL_LANE_H
#include <stdint.h>

/* The small lane in the rival's panel (PSP pixels): box, judgment line, and the key row under it */
#define METRO_RLANE_X0   367.f
#define METRO_RLANE_X1   456.f
#define METRO_RLANE_TOP  134.f
#define METRO_RLANE_LINE 232.f
#define METRO_RLANE_END  242.f

enum { METRO_RLANE_NONE, METRO_RLANE_NOTE, METRO_RLANE_SIDE, METRO_RLANE_ANALOG };

/* where the chart's lane code goes in that pattern (0..5); returns the kind, *lane: the panel's lane, for its speed */
int metro_rival_lane_column(uint32_t pattern, uint32_t code, float *x0, float *x1, uint32_t *lane);
/* the note's height: dt ticks ahead of now, len ticks long, px of the player's lane per tick; 0: not in the box */
int metro_rival_lane_span(int32_t dt, uint32_t len, float px, float *y0, float *y1);

uint32_t metro_net_play_obj(void);                  /* net_adhoc.c; 0 before the first frame of a match */
void metro_rival_lane_over(void);                   /* the rival's GAME OVER was drawn in this frame */
void metro_rival_lane_draw(float z);                /* box and notes, in the game's display list */
void metro_rival_lane_combo(int side, uint32_t font);
#endif
