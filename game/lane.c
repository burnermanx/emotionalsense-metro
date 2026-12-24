/* lane.c -- exact notes for high fps: each quad of the lane (notes, long notes, bar lines) is marked, as the game writes it, with the place it has at the
 * exact time (psprecomp/hfps.h), so the presenter does not guess which draws are notes. The game's own arithmetic, with the tick's fraction that its
 * whole ticks drop: y = line - (tick - now) * speed * 48 / ticks per beat + 3. Judging and score are not touched, nor the draws, but for notes
 * and bar lines about to come in at the top, which are drawn a little earlier (metro_lane_note, metro_lane_bars).
 *
 * EMOTIONALSENSE_METRO_LANE_LOG=<file> writes what is behind each quad (scripts/study/lane_check.py): "K vb clock_us panel_tick sp_tick left period
 * last_ms bpm exact_tick" once per frame with notes, then "N vb vaddr kind tick len lane type arg_y h8 h12 speed tpb line_y x0 y0 x1 y1 part clip_y b6 b7"
 * (kind T note, H long note, B bar line). */
#include "edition.h"
#include "lane.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hfps.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int metro_lane_exact = 0;

#ifdef METRO_FN_RECT_4COL
static FILE *g_f;
static uint32_t g_note, g_panel, g_lane, g_type, g_spr, g_vtx;
static float g_arg_y;
static int g_part;
static float g_lead;                /* how far down a note still above the screen was moved, to be drawn all the same */
static char g_kind;                 /* the lane rectangle being drawn, 0 = none */
static uint32_t g_rect, g_bar;
static struct { int ok; double tick, period; uint64_t t_us; } g_now;      /* the lane's exact tick, once per frame */

static FILE *probe(void) {
    static int init;
    if (!init) {
        init = 1;
        const char *p = getenv("EMOTIONALSENSE_METRO_LANE_LOG");
        if (p && *p) g_f = fopen(p, "w");
    }
    return g_f;
}

static float rf(uint32_t a) {
    const uint32_t b = psp_read32(a);
    float f;
    memcpy(&f, &b, sizeof f);
    return f;
}

static uint32_t rd(uint32_t a, int n) {      /* the note record is unaligned */
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v |= (uint32_t)psp_read8(a + (uint32_t)i) << (8 * i);
    return v;
}

/* The song's timer: a 1 ms thread of the game takes the passed ms off `left` and adds a tick whenever it runs out, every `period` ms. */
static void exact_now(int32_t shift) {
    static double tick, ms_off, last_was;
    static uint64_t t_us;
    static uint32_t of_song;
    const int was = g_now.ok;
    g_now.ok = 0;
    const uint32_t mg = psp_read32(METRO_APP_PTR), sp = mg + METRO_MG_OFF_SP, t = sp + METRO_SP_OFF_TIMER;
    if (psp_read32(mg + METRO_MG_OFF_SP_STATE) != 1u) return;
    const uint64_t us = psp_clock_us();
    const double left = rf(t + METRO_TIMER_OFF_LEFT), period = rf(t + 12u), last = (double)(int32_t)psp_read32(t + METRO_TIMER_OFF_LAST_MS);
    if (!(period > 0.05 && period < 100.0)) return;
    const int stopped = last == last_was;       /* a whole frame without the 1 ms thread: a pause, the end of the song */
    last_was = last;
    if (stopped) return;
    /* the game's ms count starts at another moment than psp_clock_us: the smallest difference seen is the one with no wait in it */
    const double d = (double)us / 1000.0 - last;
    if (sp != of_song || d < ms_off || d > ms_off + 100.0) ms_off = d;
    of_song = sp;
    double late = d - ms_off;
    if (late > 50.0) return;
    const double seen = (double)(int32_t)psp_read32(sp + METRO_SP_OFF_TICK) + 1.0 - (left - late) / period;
    const double want = tick + (double)(us - t_us) / 1000.0 / period, err = seen - want;
    tick = was && fabs(err) < 2.0 ? want + err / 8.0 : seen;      /* steady; a jump (a new tempo, a restart) is taken at once */
    t_us = us;
    g_now.ok = 1; g_now.tick = tick + shift; g_now.period = period; g_now.t_us = us;
}

void metro_lane_frame(int32_t shift) {
    if (probe() || metro_lane_exact) exact_now(shift);
}

/* Where the quad is at the exact tick. The bottom never goes past the place of a perfect hit before the note's time has come: a note hit is gone in the
 * next frame of the game. Same clamps as the game's: a long note's top at the top of the screen, its bottom at the panel's clip or, held, at the line. */
static void mark(char kind, uint32_t rect, uint32_t tick, uint32_t len, uint32_t type, float h8, float h12, float arg_y) {
    const double px = (double)rf(g_panel + METRO_PANEL_OFF_CUR_SPEED + 4u * g_lane) * 48.0 / (double)psp_read32(g_panel + METRO_PANEL_OFF_TPB);
    const double dt = (double)(int32_t)tick - g_now.tick;
    const float hit = arg_y + 3.f, b = (float)((double)hit - dt * px), none = 1e6f, stop = dt >= 0 ? hit : none;
    hfps_mark m = { g_vtx, rf(rect), rf(rect + 4), rf(rect + 8), rf(rect + 12), { { b, b }, { stop, stop }, -none, 0.f, g_now.t_us } };
    float d0 = 0.f, d1 = 0.f;              /* the two edges, from b */
    if (kind == 'T') {
        d0 = -h12 + (type == 13 ? 4.f : 0.f);
        d1 = d0 + (type == 13 ? h8 / 1.3f : h8);
    } else if (kind == 'B') {
        d0 = 4.f - h12;
        d1 = d0 + h12;
    } else {
        const float body = (float)((double)len * px), clip = rf(g_panel + 16u), line = rf(g_panel + METRO_PANEL_OFF_LINE_Y);
        const int held = psp_read8(g_note + 6) >= 2 && psp_read8(g_note + 7) == 0;
        const float end = held && line < clip ? line : stop < clip ? stop : clip;       /* where the bottom stops */
        /* a long note too short for its three pieces is one quad, down to the bottom the game drew */
        float drawn = (float)((double)hit - (double)(int32_t)(tick - psp_read32(g_panel + METRO_PANEL_OFF_CUR_TICK)) * px);
        if (drawn > clip) drawn = clip;
        if (held && drawn > line) drawn = line;
        const int whole = g_part == 0 && fabsf(m.y1 - drawn) < 0.02f;
        m.at.lo = 0.f;
        m.at.hi[0] = m.at.hi[1] = end;
        if (g_part == 0) { d0 = -body; d1 = whole ? 0.f : h12 - body; }
        else if (g_part == 1) { d0 = h12 - body; d1 = -h12; m.at.hi[1] = end - h12; }
        else { d0 = -h12; m.at.hi[0] = end - h12; }
        m.at.y[0] += d0; m.at.y[1] += d1;
        m.at.vy = (float)(px * (1001.0 / 60.0) / g_now.period);
        hfps_mark_put(&m);
        return;
    }
    m.at.y[0] += d0; m.at.y[1] += d1;
    m.at.hi[0] += d0; m.at.hi[1] += d1;
    m.at.vy = (float)(px * (1001.0 / 60.0) / g_now.period);
    hfps_mark_put(&m);
}

static void quad(char kind, uint32_t rect, uint32_t tick, uint32_t len, uint32_t type, float h8, float h12, float arg_y) {
    if (metro_lane_exact && g_now.ok) mark(kind, rect, tick, len, type, h8, h12, arg_y);
    if (!g_f) return;
    static unsigned long long last = ~0ull;
    const unsigned long long vb = (unsigned long long)psp_display_vblanks();
    if (vb != last) {
        last = vb;
        const uint32_t mg = psp_read32(METRO_APP_PTR), sp = mg + METRO_MG_OFF_SP, t = sp + METRO_SP_OFF_TIMER;
        fprintf(g_f, "K %llu %llu %u %u %.4f %.4f %u %.3f %.4f\n", vb, (unsigned long long)psp_clock_us(), psp_read32(g_panel + METRO_PANEL_OFF_CUR_TICK),
                psp_read32(sp + METRO_SP_OFF_TICK), (double)rf(t + METRO_TIMER_OFF_LEFT), (double)rf(t + 12u), psp_read32(t + METRO_TIMER_OFF_LAST_MS),
                (double)rf(mg + METRO_MG_OFF_BPM_CUR), g_now.ok ? g_now.tick : -1.0);
    }
    fprintf(g_f, "N %llu %08x %c %u %u %u %u %.4f %.3f %.3f %.5f %u %.3f %.4f %.4f %.4f %.4f %d %.3f %u %u\n", vb, g_vtx & 0x0FFFFFFFu, kind, tick, len, g_lane, type,
            (double)arg_y, (double)h8, (double)h12, (double)rf(g_panel + METRO_PANEL_OFF_CUR_SPEED + 4u * g_lane), psp_read32(g_panel + METRO_PANEL_OFF_TPB),
            (double)rf(g_panel + METRO_PANEL_OFF_LINE_Y), (double)rf(rect), (double)rf(rect + 4), (double)rf(rect + 8), (double)rf(rect + 12), g_part,
            (double)rf(g_panel + 16u), g_note ? psp_read8(g_note + 6) : 0u, g_note ? psp_read8(g_note + 7) : 0u);
}

/* The game draws a note once it is on the screen, and the presenter shows it up to 3 vblanks further down: it would come up below the top. One that
 * arrives within LEAD vblanks is moved down past the game's test here, and its rectangle back up in RECT_4COL. */
#define LEAD 4.0
void metro_lane_note(void) {
    g_lead = 0.f;
    if (!metro_lane_exact || !g_now.ok) return;
    const uint32_t panel = psp_cpu.r[4], spr = psp_cpu.r[8];
    const double px = (double)rf(panel + METRO_PANEL_OFF_CUR_SPEED + 4u * psp_cpu.r[7]) * 48.0 / (double)psp_read32(panel + METRO_PANEL_OFF_TPB);
    const double away = (double)(int32_t)(rd(psp_cpu.r[5], 4) - psp_read32(panel + METRO_PANEL_OFF_CUR_TICK)) * px;
    const double bottom = (double)psp_cpu.f[12] + 3.0 - away - (double)rf(spr + 12) + (double)rf(spr + 8), lead = LEAD * px * (1001.0 / 60.0) / g_now.period;
    if (bottom >= 0 || bottom < -lead) return;
    g_lead = (float)lead;
    psp_cpu.f[12] += g_lead;
}

/* The bar line loop ends at the first line above f24, which it keeps at 0, the top of the screen: the same LEAD as the notes. */
void metro_lane_bars(void) {
    if (!metro_lane_exact || !g_now.ok) return;
    const double px = (double)psp_cpu.f[20] * 48.0 / (double)psp_read32(psp_cpu.r[16] + METRO_PANEL_OFF_TPB);
    psp_cpu.f[24] = (float)(-LEAD * px * (1001.0 / 60.0) / g_now.period);
}

static void wf(uint32_t a, float f) {
    uint32_t b;
    memcpy(&b, &f, sizeof b);
    psp_write32(a, b);
}

void METRO_REAL(METRO_FN_GU_GETMEM)(void);
void METRO_WRAP(METRO_FN_GU_GETMEM)(void) {
    METRO_REAL(METRO_FN_GU_GETMEM)();
    if (!g_kind) return;
    /* the vertices of the rectangle being drawn: marked here, before the list has the draw (the GE runs on its own thread) */
    const char kind = g_kind;
    g_kind = 0;
    g_vtx = psp_cpu.r[2];
    if (kind == 'B') {
        quad('B', g_rect, g_bar, 0, 0, 0.f, rf(g_panel + METRO_PANEL_OFF_LINE_Y + 1712u), rf(g_panel + METRO_PANEL_OFF_LINE_Y));
        return;
    }
    const uint32_t len = rd(g_note + 17, 2);
    quad(kind, g_rect, rd(g_note, 4), len, g_type, rf(g_spr + 8), rf(g_spr + 12), g_arg_y);
}

#ifdef METRO_FN_LANE_NOTE
void METRO_REAL(METRO_FN_LANE_NOTE)(void);
void METRO_WRAP(METRO_FN_LANE_NOTE)(void) {
    if (probe() || metro_lane_exact) {
        g_panel = psp_cpu.r[4]; g_note = psp_cpu.r[5]; g_type = psp_cpu.r[6]; g_lane = psp_cpu.r[7]; g_spr = psp_cpu.r[8];
        g_arg_y = psp_cpu.f[12];
        g_part = 0;
    }
    METRO_REAL(METRO_FN_LANE_NOTE)();
    g_note = 0;
}
#endif

void METRO_REAL(METRO_FN_RECT_4COL)(void);
void METRO_WRAP(METRO_FN_RECT_4COL)(void) {
    const uint32_t rect = psp_cpu.r[4];
#ifdef METRO_LANE_RA_TAP
    const uint32_t ra = psp_cpu.r[31], sp = psp_cpu.r[29];
    const int hold = METRO_LANE_RA_HOLD(ra);
    g_note = 0;
    const int on = probe() || metro_lane_exact;
    if (on && METRO_LANE_RA_TAP(ra)) {
        g_note = psp_read32(sp + 72); g_panel = psp_cpu.r[20]; g_type = psp_cpu.r[19]; g_lane = psp_cpu.r[18]; g_spr = psp_cpu.r[30]; g_arg_y = rf(sp + 64);
        g_part = 0;
    } else if (on && hold) {
        g_note = psp_read32(sp + 108); g_panel = psp_cpu.r[18]; g_type = 0; g_lane = psp_read32(sp + 124); g_spr = psp_read32(sp + 136); g_arg_y = rf(sp + 84);
        g_part = hold - 1;
    }
#endif
    if (g_note) { g_kind = rd(g_note + 17, 2) < 7 ? 'T' : 'H'; g_rect = rect; }
    const int up = g_kind == 'T' && g_lead != 0.f;
    const float y0 = up ? rf(rect + 4) : 0.f, y1 = up ? rf(rect + 12) : 0.f;
    if (up) { wf(rect + 4, y0 - g_lead); wf(rect + 12, y1 - g_lead); }
    METRO_REAL(METRO_FN_RECT_4COL)();
    if (up) { wf(rect + 4, y0); wf(rect + 12, y1); }
    g_kind = 0;
    g_part++;
}

void METRO_REAL(METRO_FN_RECT_1COL)(void);
void METRO_WRAP(METRO_FN_RECT_1COL)(void) {
    const uint32_t sp = psp_cpu.r[29];
    if ((probe() || metro_lane_exact) && psp_cpu.r[31] == METRO_RA_BAR_SPRITE && psp_read32(sp + 44) == METRO_RA_BAR_LOOP) {
        g_panel = psp_cpu.r[18]; g_lane = 0; g_part = 0;
        g_rect = psp_cpu.r[4];
        g_bar = psp_cpu.r[19] - 4u * psp_read32(g_panel + METRO_PANEL_OFF_TPB);      /* the loop is already at the next one */
        g_kind = 'B';
    }
    METRO_REAL(METRO_FN_RECT_1COL)();
    g_kind = 0;
}
#endif
