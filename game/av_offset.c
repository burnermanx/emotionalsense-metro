/* av_offset.c -- --audio-offset (ScorePlayer against BGM) and --video-offset (visual note position only). */
#include "edition.h"
#include "av_offset.h"
#include "bsplay.h"
#include "calibrate.h"
#include "lane.h"

#include <psprecomp/audio_hist.h>
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/log.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef PSPRECOMP_SDL2
#include <SDL_audio.h>
#endif

int metro_audio_offset_ms = 0;
int metro_video_offset_ms = 0;
int metro_keysounds_music = 0;

/* the chart whose list was moved: the disc's events and what was written in their place */
static uint8_t g_orig[METRO_EVENT_MAX * METRO_EVENT_SIZE], g_moved[METRO_EVENT_MAX * METRO_EVENT_SIZE];
static uint32_t g_ev_chart, g_ev_n;

const uint8_t *metro_chart_event(uint32_t chart, uint32_t i) {
    const uint8_t *e = psp_mem_ptr(chart + METRO_CHART_OFF_EVENTS + i * METRO_EVENT_SIZE, METRO_EVENT_SIZE);
    const uint8_t *m = g_moved + i * METRO_EVENT_SIZE;    /* the tick may have been rounded down by the game since */
    if (chart == g_ev_chart && i < g_ev_n && metro_av_same_notes(e, m, 1) && metro_event_u32(m, 0) - metro_event_u32(e, 0) < 4u)
        return g_orig + i * METRO_EVENT_SIZE;
    return e;
}

#if METRO_HAS_AUDIO_OFFSET
/* the list of the chart at sp, its size in *n; NULL if the chart is not readable */
static uint8_t *event_list(uint32_t sp, uint32_t *chart, uint32_t *n) {
    *chart = psp_read32(sp + METRO_SP_OFF_CHART);
    if (!psp_mem_ptr(*chart, METRO_CHART_OFF_EVENTS)) return NULL;
    *n = psp_read32(*chart + METRO_CHART_OFF_COUNT);
    if (!*n || *n > METRO_EVENT_MAX) return NULL;
    return psp_mem_ptr(*chart + METRO_CHART_OFF_EVENTS, *n * METRO_EVENT_SIZE);
}

/* "Retry" starts on the list already moved, its ticks rounded by the game in between: put the disc's back, so nothing moves it twice */
static void restore_events(uint32_t sp) {
    uint32_t chart, n;
    uint8_t *list = event_list(sp, &chart, &n);
    if (list && chart == g_ev_chart && n == g_ev_n && metro_av_same_notes(list, g_moved, n))
        memcpy(list, g_orig, n * METRO_EVENT_SIZE);
    g_ev_n = 0;
}

static void move_events(uint32_t sp, int offset_ms) {
    uint32_t chart, n;
    uint8_t *list = event_list(sp, &chart, &n);
    if (!list) return;
    float bpm;
    const uint32_t bits = psp_read32(chart + METRO_CHART_OFF_BPM);
    memcpy(&bpm, &bits, sizeof bpm);
    memcpy(g_orig, list, n * METRO_EVENT_SIZE);
    const int moved = metro_av_move_events(g_orig, g_moved, n, bpm, (int)psp_read32(chart + METRO_CHART_OFF_RESOLUTION) / 4, offset_ms);
    if (moved < 0) { psp_log("av_offset: no tempo in the chart, the sounds stay where they are\n"); return; }
    memcpy(list, g_moved, n * METRO_EVENT_SIZE);
    g_ev_chart = chart;
    g_ev_n = n;
    psp_log("av_offset: %d note sounds moved %d ms\n", moved, -offset_ms);
}

#ifdef METRO_FN_TRACK_MODE
/* Keysounds with the music: the player's tracks become automatic ones (what the game's own debug autoplay does) and the sound
 * calls of the player's side (the Judge's, and the press function) do nothing. The ScorePlayer's own calls must go through
 * unchanged, and they are told apart by $ra: GNU ld never wraps a call inside one translation unit, but lld (the player's
 * kit, Windows, Android) does. The option is read when a song sets its tracks up. */
static int g_music;

void METRO_REAL(METRO_FN_TRACK_MODE)(void);
void METRO_WRAP(METRO_FN_TRACK_MODE)(void) {
    if (psp_cpu.r[PSP_REG_RA] == METRO_RA_SCORE_TRACK_MODE) { METRO_REAL(METRO_FN_TRACK_MODE)(); return; }
    g_music = metro_keysounds_music && !metro_calibrate_in_stage();
    if (g_music && psp_cpu.r[PSP_REG_A2] == 1u) psp_cpu.r[PSP_REG_A2] = 2u;
    METRO_REAL(METRO_FN_TRACK_MODE)();
}

void METRO_REAL(METRO_FN_NOTE_SOUND)(void);
void METRO_WRAP(METRO_FN_NOTE_SOUND)(void) {
    if (!g_music || psp_cpu.r[PSP_REG_RA] == METRO_RA_SCORE_NOTE_SOUND) METRO_REAL(METRO_FN_NOTE_SOUND)();
}

void METRO_REAL(METRO_FN_PRESS_SOUND)(void);
void METRO_WRAP(METRO_FN_PRESS_SOUND)(void) {
    if (!g_music) METRO_REAL(METRO_FN_PRESS_SOUND)();
}

void METRO_REAL(METRO_FN_NOTE_STOP)(void);
void METRO_WRAP(METRO_FN_NOTE_STOP)(void) {
    if (!g_music) METRO_REAL(METRO_FN_NOTE_STOP)();
}
#endif

void METRO_REAL(METRO_FN_SCORE_START)(void);
void METRO_WRAP(METRO_FN_SCORE_START)(void) {
    uint32_t sp = psp_cpu.r[PSP_REG_A0];
    const int first_start = psp_read32(sp + METRO_SP_OFF_STARTED) == 0; /* not a pause/resume */
    int eff_offset = metro_audio_offset_ms;
    if (first_start) {
        restore_events(sp);
        if (!metro_calibrate_in_stage()) metro_bsplay_on_start(sp);
        metro_calibrate_on_score_start(sp, &eff_offset);
#ifdef METRO_FN_TRACK_MODE
        if (g_music) psp_log("keysounds: with the music\n");
#endif
    }
    int fresh = eff_offset != 0 && first_start;
    METRO_REAL(METRO_FN_SCORE_START)();
    if (!fresh) return;
    if (!metro_calibrate_in_stage()) move_events(sp, eff_offset);
    uint32_t t = sp + METRO_SP_OFF_TIMER;
    if (eff_offset > 0) {
        float left = (float)eff_offset;
        uint32_t bits;
        memcpy(&bits, &left, sizeof bits);
        psp_write32(t + METRO_TIMER_OFF_LEFT, bits);
    } else {
        psp_write32(t + METRO_TIMER_OFF_LAST_MS, psp_read32(t + METRO_TIMER_OFF_LAST_MS) + (uint32_t)eff_offset);
    }
    psp_log("av_offset: score %s %d ms at song start\n", eff_offset > 0 ? "delayed" : "advanced",
            eff_offset < 0 ? -eff_offset : eff_offset);
}
#endif

#if defined(METRO_FN_PANEL_RENDER) && defined(METRO_PANEL_OFF_CUR_TICK)
static float read_f32(uint32_t addr) {
    uint32_t bits = psp_read32(addr);
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

void METRO_REAL(METRO_FN_PANEL_RENDER)(void);
void METRO_WRAP(METRO_FN_PANEL_RENDER)(void) {
    const int off = metro_calibrate_effective_video_offset();
    const uint32_t panel = psp_cpu.r[PSP_REG_A0];
    if (off == 0 || psp_read32(METRO_SCENE_WORD) != METRO_SCENE_MAINGAME ||
        panel < 0x08000000u || panel >= 0x0A000000u ||
        !psp_mem_ptr(panel + METRO_PANEL_OFF_CUR_TICK, 4)) {
        metro_lane_frame(0);
        METRO_REAL(METRO_FN_PANEL_RENDER)();
        return;
    }
    const uint32_t app = psp_read32(METRO_APP_PTR);
    float bpm = 0.0f;
    if (app >= 0x08000000u && app < 0x0A000000u && psp_mem_ptr(app + METRO_MG_OFF_BPM_CUR, 4)) {
        bpm = read_f32(app + METRO_MG_OFF_BPM_CUR);
        if (!(bpm >= 20.0f && bpm <= 1000.0f)) bpm = read_f32(app + METRO_MG_OFF_BPM_BASE);
    }
    const uint32_t saved = psp_read32(panel + METRO_PANEL_OFF_CUR_TICK);
    const uint32_t shifted = metro_video_offset_shift_tick(saved, off, bpm);
    if (shifted != saved) psp_write32(panel + METRO_PANEL_OFF_CUR_TICK, shifted);
    metro_lane_frame((int32_t)(shifted - saved));
    METRO_REAL(METRO_FN_PANEL_RENDER)();
    if (shifted != saved) psp_write32(panel + METRO_PANEL_OFF_CUR_TICK, saved);
}
#endif

/* ---- sync.log ---------------------------------------------------------------
 * The notes run on the system clock and the music is a stream started beside them; nothing ties the two afterwards. So this
 * compares, song by song, the time the note clock ran (state "playing") with the sound each channel really played. "behind" is
 * their difference: tens of ms on the music channel are the normal queue; a value that differs between starts is the bug. */
static char g_sync_path[1300];

void metro_sync_log_dir(const char *logs_dir) { snprintf(g_sync_path, sizeof g_sync_path, "%s/sync.log", logs_dir); }

static uint64_t mono_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static void sync_line(const char *line) {
    static int started;
    FILE *f = g_sync_path[0] ? fopen(g_sync_path, started ? "a" : "w") : NULL;
    if (f) { fprintf(f, "%s\n", line); fclose(f); started = 1; }
    psp_log("sync: %s\n", line);
}

void metro_sync_tick(void) {
    static uint32_t app0, last_tick, last_state;
    static uint64_t prev_us, play_us, next_us, played0[16], silence0[16];
    static int armed = 1;
    if (psp_read32(METRO_SCENE_WORD) != METRO_SCENE_MAINGAME) { armed = 1; last_state = 0; return; }
    const uint32_t app = psp_read32(METRO_APP_PTR);
    if (app < 0x08000000u || app >= 0x0A000000u) return;
    const uint32_t state = psp_read32(app + METRO_MG_OFF_SP_STATE), tick = psp_read32(app + METRO_MG_OFF_SP + METRO_SP_OFF_TICK);
    const uint64_t now = mono_us();
    if (app != app0 || tick < last_tick) armed = 1;     /* a new song, or "Retry" */
    app0 = app;
    last_tick = tick;
    char line[512];
    if (armed && state == 1) {
        armed = 0;
        play_us = 0;
        next_us = 1000000u;
        uint32_t q;
        for (int c = 0; c < 16; c++)
            if (!psp_audio_channel_stats(c, &played0[c], &silence0[c], &q)) played0[c] = silence0[c] = 0;
        const char *drv = "none";
#ifdef PSPRECOMP_SDL2
        if (SDL_GetCurrentAudioDriver()) drv = SDL_GetCurrentAudioDriver();
#endif
        snprintf(line, sizeof line, "song start vblank=%llu driver=%s queue_target=%u ms", (unsigned long long)psp_display_vblanks(), drv,
                 psp_audio_host_target_frames() * 10u / 441u);
        sync_line(line);
    } else if (state == 1 && last_state == 1) {
        play_us += now - prev_us;
    } else if (state == 1 && last_state == 2 && !armed) {
        sync_line("resumed");
        next_us = play_us + 2000000u;
    }
    prev_us = now;
    last_state = state;
    if (armed || state != 1 || play_us < next_us) return;
    int n = snprintf(line, sizeof line, "  at %llu ms:", (unsigned long long)(play_us / 1000u));
    for (int c = 0; c < 16 && n < (int)sizeof line - 80; c++) {
        uint64_t played, silence;
        uint32_t queued;
        if (!psp_audio_channel_stats(c, &played, &silence, &queued) || played == played0[c]) continue;
        const long long ms = (long long)((played - played0[c]) * 10u / 441u);
        n += snprintf(line + n, sizeof line - (size_t)n, " ch%d played=%lld behind=%lld silence=%llu queued=%u;", c, ms,
                      (long long)(play_us / 1000u) - ms, (unsigned long long)((silence - silence0[c]) * 10u / 441u), queued * 10u / 441u);
    }
    sync_line(line);
    next_us = play_us < 32000000u ? play_us * 2u : ~(uint64_t)0;
}
