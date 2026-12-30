/* av_offset.h -- Optional score delay (--audio-offset, ms) and visual note shift (--video-offset, ms). */
#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define METRO_AUDIO_OFFSET_MIN (-200)
#define METRO_AUDIO_OFFSET_MAX 300
#define METRO_VIDEO_OFFSET_MIN (-200)
#define METRO_VIDEO_OFFSET_MAX 200

/* >0 delays notes and Judge against the BGM (use when the sound arrives late), <0 advances them. Default 0. */
extern int metro_audio_offset_ms;

/* >0 draws notes earlier on the lane (compensates display latency) without shifting Judge or audio. Default 0. */
extern int metro_video_offset_ms;

/* Keysounds: 0 the buttons play them (the game's way), 1 they play with the music and the buttons make no sound. */
extern int metro_keysounds_music;

static inline int metro_keysounds_parse(const char *s, int *out) {
    if (!s || (strcmp(s, "buttons") && strcmp(s, "music"))) return 0;
    *out = s[0] == 'm';
    return 1;
}

/* ---- The chart's event list (chart + 77740), the one only the ScorePlayer plays. 36 bytes an event: u32 tick, u8 kind at +4
 * (1 note, 5 tempo, its f32 BPM at +8), u16 note type at +15 (0xF0 / 0xF1: scene marks). The audio offset runs the score clock
 * late (or early), so the notes' sounds move the other way to stay on the music. */
#define METRO_EVENT_SIZE 36u
#define METRO_EVENT_MAX  3000u             /* what the chart object holds */

static inline uint32_t metro_event_u32(const uint8_t *e, int off) { uint32_t v; memcpy(&v, e + off, 4); return v; }
static inline float metro_event_f32(const uint8_t *e, int off) { float v; memcpy(&v, e + off, 4); return v; }

/* dst = src with every note's tick moved by -offset_ms, in time order again. Returns the notes moved, -1 if there is no tempo.
 * With a positive offset the notes on the last tick stay: the end of the list is the end of the song. */
/* the same events whatever their ticks (the first u32 of each) */
static inline int metro_av_same_notes(const uint8_t *a, const uint8_t *b, uint32_t n) {
    for (uint32_t i = 0; i < n; i++)
        if (memcmp(a + i * METRO_EVENT_SIZE + 4, b + i * METRO_EVENT_SIZE + 4, METRO_EVENT_SIZE - 4)) return 0;
    return 1;
}

static inline int metro_av_move_events(const uint8_t *src, uint8_t *dst, uint32_t n, float bpm, int beat_ticks, int offset_ms) {
    struct { double tick, ms, tick_ms; } map[128];
    if (!(bpm > 1.0f && bpm < 10000.0f) || beat_ticks <= 0 || n > METRO_EVENT_MAX) return -1;
    int n_map = 1, moved = 0;
    uint32_t last = 0;
    map[0].tick = map[0].ms = 0;
    map[0].tick_ms = 60000.0 / ((double)bpm * beat_ticks);
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = src + i * METRO_EVENT_SIZE;
        const uint32_t tick = metro_event_u32(e, 0);
        if (tick > last) last = tick;
        const float t = e[4] == 5 ? metro_event_f32(e, 8) : 0.0f;
        if (!(t > 1.0f && t < 10000.0f) || n_map >= 128) continue;     /* shortcut: 127 tempo changes, raise if a chart has more */
        map[n_map].tick = tick;
        map[n_map].ms = map[n_map - 1].ms + (tick - map[n_map - 1].tick) * map[n_map - 1].tick_ms;
        map[n_map].tick_ms = 60000.0 / ((double)t * beat_ticks);
        n_map++;
    }
    memcpy(dst, src, n * METRO_EVENT_SIZE);
    for (uint32_t i = 0; i < n; i++) {
        uint8_t *e = dst + i * METRO_EVENT_SIZE;
        const uint32_t tick = metro_event_u32(e, 0), type = e[15] | (uint32_t)e[16] << 8;
        if (e[4] != 1 || type == 0xF0u || type == 0xF1u || (offset_ms > 0 && tick == last)) continue;
        int k = n_map - 1;
        while (k > 0 && map[k].tick > tick) k--;
        const double ms = map[k].ms + (tick - map[k].tick) * map[k].tick_ms - offset_ms;
        k = n_map - 1;
        while (k > 0 && map[k].ms > ms) k--;
        const double at = map[k].tick + (ms - map[k].ms) / map[k].tick_ms;
        const uint32_t to = at > 0 ? (uint32_t)(at + 0.5) : 0u;
        memcpy(e, &to, 4);
        moved++;
    }
    for (uint32_t i = 1; i < n; i++) {                  /* stable, and the list is nearly in order already */
        uint8_t ev[METRO_EVENT_SIZE];
        memcpy(ev, dst + i * METRO_EVENT_SIZE, METRO_EVENT_SIZE);
        uint32_t j = i;
        for (; j > 0 && metro_event_u32(dst + (j - 1) * METRO_EVENT_SIZE, 0) > metro_event_u32(ev, 0); j--)
            memcpy(dst + j * METRO_EVENT_SIZE, dst + (j - 1) * METRO_EVENT_SIZE, METRO_EVENT_SIZE);
        memcpy(dst + j * METRO_EVENT_SIZE, ev, METRO_EVENT_SIZE);
    }
    return moved;
}

/* Event i of the chart as the disc has it (rival lane, tribute): the host's copy while the ScorePlayer's list is the moved one.
 * The caller checked that the list is mapped. */
const uint8_t *metro_chart_event(uint32_t chart, uint32_t i);

/* <data>/logs/sync.log: for every song, how far what was heard is from the note clock (diagnostic, a few lines a song). */
void metro_sync_log_dir(const char *logs_dir);
void metro_sync_tick(void);      /* every vblank */

static inline int metro_offset_parse_range(const char *s, int min_ms, int max_ms, int *out) {
    char *end = NULL;
    long v;
    if (!s || !*s) return 0;
    v = strtol(s, &end, 10);
    if (*end != '\0' || v < min_ms || v > max_ms) return 0;
    *out = (int)v;
    return 1;
}

/* Whole milliseconds in -200..300 (optional sign). Returns 1 and sets *out, else 0 and leaves *out alone. */
static inline int metro_audio_offset_parse(const char *s, int *out) {
    return metro_offset_parse_range(s, METRO_AUDIO_OFFSET_MIN, METRO_AUDIO_OFFSET_MAX, out);
}

/* Whole milliseconds in -200..200 (optional sign). Returns 1 and sets *out, else 0 and leaves *out alone. */
static inline int metro_video_offset_parse(const char *s, int *out) {
    return metro_offset_parse_range(s, METRO_VIDEO_OFFSET_MIN, METRO_VIDEO_OFFSET_MAX, out);
}

/* Shifts Panel::cur_tick visually by video_offset_ms at the active BPM (192 ticks/beat), clamped at 0. */
static inline uint32_t metro_video_offset_shift_tick(uint32_t cur_tick, int video_offset_ms, float bpm) {
    if (video_offset_ms == 0 || !(bpm >= 20.0f && bpm <= 1000.0f)) return cur_tick;
    double d = (double)video_offset_ms * (double)bpm * 192.0 / 60000.0;
    int64_t delta = (int64_t)(d >= 0.0 ? d + 0.5 : d - 0.5);
    int64_t shifted = (int64_t)cur_tick + delta;
    return shifted < 0 ? 0u : (uint32_t)shifted;
}
