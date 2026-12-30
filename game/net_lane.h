/* net_lane.c -- what the rival is doing in the song, for his small lane: the keys he holds and the result of each note. Each side reads its own from the
 * game's memory and sends the keys and the last results, repeated, so a lost message is covered by the next one. No psprecomp and no clock of its own. */
#ifndef METRO_NET_LANE_H
#define METRO_NET_LANE_H

#include <stdint.h>

#define NLANE_NOTES   4096u     /* notes per side; a higher index is ignored */
#define NLANE_LAST    24u       /* results repeated in each message */
#define NLANE_BREAKS  8u
#define NLANE_EVERY   100u      /* ms between messages with nothing new */
/* a note's state: bits 0..3 are the judgment (1 BREAK, 2 MAX 1%, 3..11 10..90%, 12 100%), 0 alone is pending */
#define NLANE_HELD    0x10u
#define NLANE_DROPPED 0x20u
#define NLANE_HEAD    17        /* the two ports, channel (2), 1B 00, player, song time (4), events (2), keys, n */
#define NLANE_MAX     (NLANE_HEAD + 3 * NLANE_LAST)

typedef struct {
    uint8_t st[NLANE_NOTES];
    uint16_t last[NLANE_LAST];  /* the indexes that changed, oldest first, each once */
    uint32_t n, changes, sent_changes, sent_ms, sent_frame;
    uint8_t sent_keys, sent;
} net_lane_mine;

typedef struct {
    uint8_t st[NLANE_NOTES];
    uint8_t keys, grade;                                            /* grade: the last judgment heard */
    uint16_t total;                                                 /* events in his chart */
    uint32_t heard, grade_at, break_at[NLANE_BREAKS], breaks;       /* frames, plus 1: 0 is never */
    uint16_t break_of[NLANE_BREAKS];
    float behind, shown;                                            /* how late his news are, and how late the lane is drawn (song ticks) */
    int32_t at;
} net_lane_his;

/* note i of my chart: the two result bytes of the game's note table, held: it is a long note */
void metro_net_lane_mine(net_lane_mine *m, uint32_t i, uint8_t j6, uint8_t j7, int held);
/* the message to send now, its length; 0: nothing. head: the two ports, channel, my player */
int  metro_net_lane_make(net_lane_mine *m, const uint8_t head[7], uint32_t tick, uint16_t total, uint8_t keys, uint32_t ms, uint32_t frame, uint8_t out[NLANE_MAX]);
/* 0: not valid, nothing changed. tick: my song time now, 0 outside a song */
int  metro_net_lane_hear(net_lane_his *h, const uint8_t *body, int len, int rival, uint32_t tick, uint32_t frame);
/* the song time to draw his lane at, given mine; never goes back while mine goes forward */
int32_t metro_net_lane_time(net_lane_his *h, int32_t now, uint32_t tpb);
void metro_net_lane_text(uint32_t grade, char out[12]);

#endif
