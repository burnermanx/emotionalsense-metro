#ifndef METRO_LANE_H
#define METRO_LANE_H
#include <stdint.h>
extern int metro_lane_exact;                /* mark the lane's quads with their exact place (high fps) */
void metro_lane_frame(int32_t shift);       /* the panel is about to draw, its tick moved by `shift` (the video offset) */
void metro_lane_note(void);                 /* the note loop is about to call its short note routine */
void metro_lane_bars(void);                 /* the bar line loop is about to start */
#endif
