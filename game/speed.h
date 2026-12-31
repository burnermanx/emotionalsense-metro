/* speed.h -- Optional Respect Auto Velocity (BPM-normalized lane speed in 0.1 steps). */
#pragma once

#include <stdint.h>

/* 0 = original (default), 1 = respect (Auto Velocity). Club Tour always plays original; in the Network each side picks its own
 * speed (it only changes how that side sees the notes). */
extern int metro_speed_respect;

/* Non-zero in Club Tour / Mission mode and in the Network, where Fever, score and judgment stay original: both ends of a
 * match must play by the disc's rules. Speed has its own gate, metro_club_tour_for. */
int metro_original_rules(void);

/* The conditions, on the scene ID and the game mode byte (pure, unit-tested). Auto Velocity is off only in Club Tour. */
int metro_club_tour_for(uint32_t scene, uint8_t mode);
int metro_original_rules_for(uint32_t scene, uint8_t mode);

/* Configure data directory for <data>/metro_speed.json persistence. */
void metro_speed_set_dir(const char *dir);

/* Registers the host overlay of the selection's speed box (the window may not exist: then a no-op). */
void metro_speed_init(void);

/* Called once per vblank from host.c. */
void metro_speed_tick(void);

/* Flush pending speed changes to <data>/metro_speed.json on exit. */
void metro_speed_flush(void);

/* Pure formula exposed for unit tests and diagnostics:
 * target = base_scale * (tenths / 10.0f) * (100.0f / bpm), clamped to [0.05f, 60.0f]. */
float metro_speed_calc_target(int tenths, float bpm, float base_scale);

/* Return current Respect speed in tenths (10..70, i.e., 1.0..7.0). */
int metro_speed_get_tenths(void);

/* Hook called by fever.c when Fever attempts a speed step; returns 1 if blocked by Fever Respect. */
int metro_fever_should_block_speedup(uint32_t ra);
