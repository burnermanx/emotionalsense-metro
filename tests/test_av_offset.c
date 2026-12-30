/* Unit test for --audio-offset (-200..300), --video-offset (-200..200), and visual tick shift. */
#undef NDEBUG
#include "../game/av_offset.h"

#include <assert.h>
#include <stdio.h>

/* one event: u32 tick, u8 kind, f32 BPM of a tempo, u16 note type */
static void ev(uint8_t *list, int i, uint32_t tick, int kind, float bpm, unsigned type) {
    uint8_t *e = list + i * METRO_EVENT_SIZE;
    memset(e, 0, METRO_EVENT_SIZE);
    memcpy(e, &tick, 4);
    e[4] = (uint8_t)kind;
    memcpy(e + 8, &bpm, 4);
    if (kind == 1) { e[15] = (uint8_t)type; e[16] = (uint8_t)(type >> 8); }
}
#define TICK(l, i) metro_event_u32((l) + (i) * METRO_EVENT_SIZE, 0)

static void test_move(void) {
    /* 120 BPM up to tick 384 (1000 ms), then 240 BPM: 192 ticks are 500 ms, then 250 ms */
    uint8_t src[6 * METRO_EVENT_SIZE], out[6 * METRO_EVENT_SIZE], again[6 * METRO_EVENT_SIZE];
    ev(src, 0, 0, 1, 0, 0);          /* in the first ms: clamped at 0 */
    ev(src, 1, 384, 5, 240, 0);      /* a tempo does not move */
    ev(src, 2, 384, 1, 0, 0);
    ev(src, 3, 500, 1, 0, 0xF1);     /* a scene mark does not move */
    ev(src, 4, 576, 1, 0, 0);
    ev(src, 5, 768, 1, 0, 0);        /* the last tick: the end of the song */
    assert(metro_av_move_events(src, out, 6, 120.0f, 192, 250) == 3);
    /* 0; 384 is 1000 ms -> 750 ms = tick 288 (before the tempo now); 576 is 1250 ms -> 1000 ms = 384 */
    assert(TICK(out, 0) == 0 && TICK(out, 1) == 288 && out[METRO_EVENT_SIZE + 4] == 1);
    assert(TICK(out, 2) == 384 && out[2 * METRO_EVENT_SIZE + 4] == 5);
    assert(TICK(out, 3) == 384 && out[3 * METRO_EVENT_SIZE + 4] == 1 && TICK(out, 4) == 500 && TICK(out, 5) == 768);
    assert(metro_av_move_events(src, again, 6, 120.0f, 192, 250) == 3 && !memcmp(out, again, sizeof out));   /* from the disc's list, not moved twice */

    assert(metro_av_move_events(src, out, 6, 120.0f, 192, -250) == 4);
    /* 0 -> 250 ms = 96; 384: 1250 ms = 576; 576: 1500 ms = 768; 768: 1750 ms = 960, later than before */
    assert(TICK(out, 0) == 96 && TICK(out, 1) == 384 && out[METRO_EVENT_SIZE + 4] == 5);
    assert(TICK(out, 2) == 500 && TICK(out, 3) == 576 && TICK(out, 4) == 768 && TICK(out, 5) == 960);
    /* "Retry": the game rounded the moved ticks, still the same list; another note is not */
    memcpy(again, out, sizeof out);
    again[2 * METRO_EVENT_SIZE] ^= 2;
    assert(metro_av_same_notes(again, out, 6));
    again[2 * METRO_EVENT_SIZE + 9] ^= 1;
    assert(!metro_av_same_notes(again, out, 6));
    assert(metro_av_move_events(src, out, 6, 0.0f, 192, 100) == -1);
    int k = 7;
    assert(metro_keysounds_parse("music", &k) && k == 1 && metro_keysounds_parse("buttons", &k) && k == 0);
    assert(!metro_keysounds_parse("both", &k) && !metro_keysounds_parse(NULL, &k) && k == 0);
}

int main(void) {
    test_move();
    int v = 77;
    assert(metro_audio_offset_parse("0", &v) == 1 && v == 0);
    assert(metro_audio_offset_parse("50", &v) == 1 && v == 50);
    assert(metro_audio_offset_parse("-50", &v) == 1 && v == -50);
    assert(metro_audio_offset_parse("300", &v) == 1 && v == 300);
    assert(metro_audio_offset_parse("-200", &v) == 1 && v == -200);
    v = 77;
    assert(metro_audio_offset_parse("301", &v) == 0 && v == 77);
    assert(metro_audio_offset_parse("-201", &v) == 0);
    assert(metro_audio_offset_parse("1.5", &v) == 0);
    assert(metro_audio_offset_parse("abc", &v) == 0);
    assert(metro_audio_offset_parse("", &v) == 0);
    assert(metro_audio_offset_parse(NULL, &v) == 0);
    assert(v == 77);

    assert(metro_video_offset_parse("0", &v) == 1 && v == 0);
    assert(metro_video_offset_parse("200", &v) == 1 && v == 200);
    assert(metro_video_offset_parse("-200", &v) == 1 && v == -200);
    v = 55;
    assert(metro_video_offset_parse("201", &v) == 0 && v == 55);
    assert(metro_video_offset_parse("-201", &v) == 0 && v == 55);

    /* At 120 BPM, 1 beat = 500 ms = 192 ticks, so +125 ms = +48 ticks, -125 ms = -48 ticks. */
    assert(metro_video_offset_shift_tick(1000u, 0, 120.0f) == 1000u);
    assert(metro_video_offset_shift_tick(1000u, 125, 120.0f) == 1048u);
    assert(metro_video_offset_shift_tick(1000u, -125, 120.0f) == 952u);
    assert(metro_video_offset_shift_tick(20u, -125, 120.0f) == 0u);
    assert(metro_video_offset_shift_tick(1000u, 50, 0.0f) == 1000u);
    puts("av_offset: ok");
    return 0;
}
