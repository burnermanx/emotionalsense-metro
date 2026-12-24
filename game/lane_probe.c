/* lane_probe.c -- study, off unless EMOTIONALSENSE_METRO_LANE_LOG=<file>: which note is behind each quad of the lane.
 * "K vb clock_us panel_tick sp_tick left period last_ms bpm" once per frame with notes, then per quad
 * "N vb vaddr kind tick len lane type arg_y h8 h12 speed tpb line_y x0 y0 x1 y1 part clip_y b6 b7" (kind T tap, H hold, B bar line). scripts/study/lane_check.py. */
#include "edition.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef METRO_FN_RECT_4COL
static FILE *g_f;
static uint32_t g_note, g_panel, g_lane, g_type, g_spr, g_vtx;
static float g_arg_y;
static int g_part;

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

static void quad(char kind, uint32_t rect, uint32_t tick, uint32_t len, uint32_t type, float h8, float h12, float arg_y) {
    static unsigned long long last = ~0ull;
    const unsigned long long vb = (unsigned long long)psp_display_vblanks();
    static uint32_t song;
    const uint32_t chart = psp_read32(psp_read32(METRO_APP_PTR) + METRO_MG_OFF_SP), nev = psp_read32(chart + 140u);
    if (chart + nev != song && nev < 20000u) {      /* the chart's tempo events: "E tick kind bytes" for all kinds but notes */
        song = chart + nev;
        unsigned tempo[4][2] = { { 0 } };       /* EMOTIONALSENSE_METRO_LANE_TEMPO="tick:bpm,tick:bpm" */
        int tn = 0;
        const char *te = getenv("EMOTIONALSENSE_METRO_LANE_TEMPO");
        if (te) sscanf(te, "%u:%u,%u:%u,%u:%u,%u:%u", &tempo[0][0], &tempo[0][1], &tempo[1][0], &tempo[1][1], &tempo[2][0], &tempo[2][1], &tempo[3][0], &tempo[3][1]);
        for (uint32_t i = 0; i < nev; i++) {
            const uint32_t e = chart + 77740u + 36u * i, k = psp_read8(e + 4);
            if (k == 1 && tn < 4 && tempo[tn][0] && rd(e, 4) >= tempo[tn][0] && psp_read8(e + 5) > 12) {      /* study: a background track event becomes a tempo event */
                float b = (float)tempo[tn][1];
                uint32_t bits;
                memcpy(&bits, &b, sizeof bits);
                psp_write8(e + 4, 5); psp_write32(e + 8, bits);
                fprintf(g_f, "I %u %.1f\n", rd(e, 4), (double)b);
                tn++;
            }
            if (k != 1) fprintf(g_f, "E %u %u %.4f %.4f %.4f\n", rd(e, 4), k, (double)rf(e + 8), (double)rf(e + 12), (double)rf(e + 16));
        }
    }
    if (vb != last) {
        last = vb;
        const uint32_t mg = psp_read32(METRO_APP_PTR), sp = mg + METRO_MG_OFF_SP, t = sp + METRO_SP_OFF_TIMER;
        fprintf(g_f, "K %llu %llu %u %u %.4f %.4f %u %.3f\n", vb, (unsigned long long)psp_clock_us(), psp_read32(g_panel + METRO_PANEL_OFF_CUR_TICK),
                psp_read32(sp + METRO_SP_OFF_TICK), (double)rf(t + METRO_TIMER_OFF_LEFT), (double)rf(t + 12u), psp_read32(t + METRO_TIMER_OFF_LAST_MS),
                (double)rf(mg + METRO_MG_OFF_BPM_CUR));
    }
    fprintf(g_f, "N %llu %08x %c %u %u %u %u %.4f %.3f %.3f %.5f %u %.3f %.4f %.4f %.4f %.4f %d %.3f %u %u\n", vb, g_vtx & 0x0FFFFFFFu, kind, tick, len, g_lane, type,
            (double)arg_y, (double)h8, (double)h12, (double)rf(g_panel + METRO_PANEL_OFF_CUR_SPEED + 4u * g_lane), psp_read32(g_panel + METRO_PANEL_OFF_TPB),
            (double)rf(g_panel + METRO_PANEL_OFF_LINE_Y), (double)rf(rect), (double)rf(rect + 4), (double)rf(rect + 8), (double)rf(rect + 12), g_part,
            (double)rf(g_panel + 16u), g_note ? psp_read8(g_note + 6) : 0u, g_note ? psp_read8(g_note + 7) : 0u);
}

void METRO_REAL(METRO_FN_GU_GETMEM)(void);
void METRO_WRAP(METRO_FN_GU_GETMEM)(void) {
    METRO_REAL(METRO_FN_GU_GETMEM)();
    g_vtx = psp_cpu.r[2];
}

#ifdef METRO_FN_LANE_NOTE
void METRO_REAL(METRO_FN_LANE_NOTE)(void);
void METRO_WRAP(METRO_FN_LANE_NOTE)(void) {
    if (probe()) {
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
    if (probe() && METRO_LANE_RA_TAP(ra)) {
        g_note = psp_read32(sp + 72); g_panel = psp_cpu.r[20]; g_type = psp_cpu.r[19]; g_lane = psp_cpu.r[18]; g_spr = psp_cpu.r[30]; g_arg_y = rf(sp + 64);
        g_part = 0;
    } else if (probe() && hold) {
        g_note = psp_read32(sp + 108); g_panel = psp_cpu.r[18]; g_type = 0; g_lane = psp_read32(sp + 124); g_spr = psp_read32(sp + 136); g_arg_y = rf(sp + 84);
        g_part = hold - 1;
    }
#endif
    METRO_REAL(METRO_FN_RECT_4COL)();
    if (!g_f || !g_note) return;
    const uint32_t len = rd(g_note + 17, 2);
    quad(len < 7 ? 'T' : 'H', rect, rd(g_note, 4), len, g_type, rf(g_spr + 8), rf(g_spr + 12), g_arg_y);
    g_part++;
}

void METRO_REAL(METRO_FN_RECT_1COL)(void);
void METRO_WRAP(METRO_FN_RECT_1COL)(void) {
    const uint32_t rect = psp_cpu.r[4], sp = psp_cpu.r[29];
    const int bar = probe() && psp_cpu.r[31] == METRO_RA_BAR_SPRITE && psp_read32(sp + 44) == METRO_RA_BAR_LOOP;
    const uint32_t panel = psp_cpu.r[18], next = psp_cpu.r[19];
    METRO_REAL(METRO_FN_RECT_1COL)();
    if (!bar) return;
    g_panel = panel; g_lane = 0; g_part = 0;
    quad('B', rect, next - 4u * psp_read32(panel + METRO_PANEL_OFF_TPB), 0, 0, 0.f, rf(panel + METRO_PANEL_OFF_LINE_Y + 1712u), rf(panel + METRO_PANEL_OFF_LINE_Y));
}
#endif
