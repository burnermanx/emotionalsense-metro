/* rival_lane.c -- the Network match: a small lane in the rival's panel, with the song's notes falling in time (from the chart the game loaded) and the
 * rival's combo. It does not show what the rival pressed or missed: every note goes away at the line. Off with the tall panel
 * (EMOTIONALSENSE_METRO_RIVAL=original), which is who calls this. */
#include "rival_lane.h"
#include "edition.h"

#define PLAYER_W 132.f      /* the player's lane: 174..306 */
#define TAP_TICKS 6u        /* a longer note is held */
#define NOTE_H 3.f

/* edges of the columns inside the player's lane, by pattern: 2B, 4B, 5B, 6B (the FX ones use 4B's and 6B's) */
static const float k_edge[4][7] = { { 0, 33, 99, 132 }, { 0, 33, 66, 99, 132 }, { 0, 24, 48, 84, 108, 132 }, { 0, 22, 44, 66, 88, 110, 132 } };
static const uint8_t k_cols[4] = { 3, 4, 5, 6 };

int metro_rival_lane_column(uint32_t pattern, uint32_t code, float *x0, float *x1, uint32_t *lane) {
    if (pattern > 5u) return METRO_RLANE_NONE;
    const int fx = pattern >= 4u;
    const uint32_t base = fx ? (pattern == 4u ? 1u : 3u) : pattern, n = k_cols[base], i = code - 3u;
    float a, b;
    int kind = METRO_RLANE_NOTE;
    if (i < n && !(base == 0u && i == 1u)) {
        a = k_edge[base][i]; b = k_edge[base][i + 1u]; *lane = i + (uint32_t)fx;
    } else if (fx && (code == 10u || code == 11u)) {        /* L and R: half of the lane each */
        kind = METRO_RLANE_SIDE;
        a = code == 10u ? 0.f : PLAYER_W / 2.f; b = a + PLAYER_W / 2.f; *lane = code == 10u ? 0u : n + 1u;
    } else if (code == 13u) {                               /* the stick */
        kind = METRO_RLANE_ANALOG;
        a = base == 0u ? 33.f : 44.f; b = PLAYER_W - a; *lane = fx ? n + 2u : n;
    } else {
        return METRO_RLANE_NONE;
    }
    const float k = (METRO_RLANE_X1 - METRO_RLANE_X0) / PLAYER_W;
    *x0 = METRO_RLANE_X0 + a * k + 1.f;
    *x1 = METRO_RLANE_X0 + b * k - 1.f;
    return kind;
}

/* the same stretch of time as the player's lane, in the box's height */
int metro_rival_lane_span(int32_t dt, uint32_t len, float px, float *y0, float *y1) {
    const float k = px * (METRO_RLANE_LINE - METRO_RLANE_TOP) / METRO_LANE_LINE_Y;
    const int held = len > TAP_TICKS;
    if (held ? (int64_t)dt + len < 0 : dt < 0) return 0;
    float bottom = METRO_RLANE_LINE - (float)dt * k, top = bottom - NOTE_H;
    if (bottom > METRO_RLANE_LINE) bottom = METRO_RLANE_LINE;
    if (held) top = METRO_RLANE_LINE - ((float)dt + (float)len) * k;
    if (top > bottom - NOTE_H) top = bottom - NOTE_H;
    if (bottom <= METRO_RLANE_TOP) return 0;
    *y0 = top < METRO_RLANE_TOP ? METRO_RLANE_TOP : top;
    *y1 = bottom;
    return 1;
}

#if !defined(METRO_RIVAL_PURE_ONLY) && defined(METRO_FN_GUM_DRAW)

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <string.h>

#define MAX_NOTES 48u
#define MAX_EVENTS 20000u
#define MAX_RECTS (MAX_NOTES + 24u)     /* the box, its border, separators, line and keys */
#define TEXTURE 9u
/* ABGR */
#define C_BACK   0xFF1C1616u
#define C_BORDER 0xFF3CA0C8u
#define C_SEP    0xFF3A3434u
#define C_KEY    0xFF48403Cu
#define C_LINE   0xFF463CE6u
#define C_NOTE   0xFFFAF0F0u
#define C_SIDE   0xB0E69646u
#define C_ANALOG 0xC02896F0u
#define C_LABEL  0xFF32B4F0u

typedef struct { float x0, y0, x1, y1; uint32_t c; } rect;

static uint64_t g_over;     /* vblank of the last GAME OVER on the rival's side */

void METRO_REAL(METRO_FN_GUM_DRAW)(void);
void METRO_REAL(METRO_FN_GU_GETMEM)(void);
void METRO_REAL(METRO_FN_TEXT)(void);
void METRO_CAT(psp_func_, METRO_CALL_GU_ENABLE)(void);
void METRO_CAT(psp_func_, METRO_CALL_GU_DISABLE)(void);

void metro_rival_lane_over(void) { g_over = psp_display_vblanks() + 1u; }
static int out_of_game(void) { return g_over && psp_display_vblanks() + 1u - g_over <= 4u; }

static float rf(uint32_t a) { uint32_t b = psp_read32(a); float f; memcpy(&f, &b, 4); return f; }
static void wf(uint32_t a, float f) { uint32_t b; memcpy(&b, &f, 4); psp_write32(a, b); }
static uint32_t rd(uint32_t a, int n) {      /* the events are not aligned */
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v |= (uint32_t)psp_read8(a + (uint32_t)i) << (8 * i);
    return v;
}

static uint32_t getmem(uint32_t size) {      /* the caller saves psp_cpu */
    psp_cpu.r[4] = size;
    METRO_REAL(METRO_FN_GU_GETMEM)();
    const uint32_t mem = psp_cpu.r[2];
    return psp_mem_ptr(mem, size) ? mem : 0u;
}

/* The notes on screen now: sides (L, R and stick, drawn behind) and the others. 0 pattern or any doubt: none. */
static void read_notes(rect *back, uint32_t *nback, rect *front, uint32_t *nfront, uint32_t *pattern_out) {
    static uint32_t of_chart, cursor;
    static int32_t last_now;
    if (psp_read32(METRO_SCENE_WORD) != METRO_SCENE_MAINGAME) return;
    const uint32_t mg = psp_read32(METRO_APP_PTR);
    if (!psp_mem_ptr(mg, METRO_MG_OFF_JUDGE) || psp_read32(mg + METRO_MG_OFF_SP_STATE) > 1u) return;   /* 0: the intro, notes still */
    const uint32_t panel = mg + METRO_MG_OFF_PANEL, pattern = psp_read32(panel + METRO_PANEL_OFF_PATTERN);
    if (pattern > 5u) return;
    *pattern_out = pattern;
    const uint32_t chart = psp_read32(mg + METRO_MG_OFF_SP + METRO_SP_OFF_CHART);
    const uint32_t n = psp_mem_ptr(chart, METRO_CHART_OFF_EVENTS) ? psp_read32(chart + METRO_CHART_OFF_COUNT) : 0u;
    const uint32_t tpb = psp_read32(panel + METRO_PANEL_OFF_TPB);
    if (!n || n > MAX_EVENTS || !tpb || !psp_mem_ptr(chart + METRO_CHART_OFF_EVENTS, n * 36u)) return;

    /* the panel's judgment line moves (196..202): the span's scale is by the fixed METRO_LANE_LINE_Y */
    const float line = rf(panel + METRO_PANEL_OFF_LINE_Y);
    const float fit = line > 100.f && line < 272.f ? METRO_LANE_LINE_Y / line : 1.f;
    float px[11], slowest = 0.f;
    for (uint32_t i = 0; i < 11u; i++) {
        const float speed = rf(panel + METRO_PANEL_OFF_CUR_SPEED + 4u * i);
        px[i] = speed > 0.f && speed < 1000.f ? speed * METRO_LANE_K / (float)tpb * fit : 0.f;
        if (px[i] > 0.f && (slowest == 0.f || px[i] < slowest)) slowest = px[i];
    }
    if (slowest == 0.f) return;

    const int32_t now = (int32_t)psp_read32(panel + METRO_PANEL_OFF_CUR_TICK);
    if (chart != of_chart || now < last_now) { of_chart = chart; cursor = 0; }
    last_now = now;
    int done = 1;
    for (uint32_t i = cursor; i < n; i++) {
        const uint32_t e = chart + METRO_CHART_OFF_EVENTS + i * 36u;
        const int32_t dt = (int32_t)rd(e, 4) - now;
        const uint32_t len = psp_read8(e + 4u) == 1u ? rd(e + 17u, 2) : 0u;
        if (done && (int64_t)dt + len < 0) { cursor = i + 1u; continue; }
        done = 0;
        if ((float)dt * slowest > METRO_LANE_LINE_Y) break;     /* above the box in every column; the events are in time order */
        if (psp_read8(e + 4u) != 1u) continue;
        rect r;
        uint32_t lane = 0;
        const int kind = metro_rival_lane_column(pattern, psp_read8(e + 5u), &r.x0, &r.x1, &lane);
        if (!kind || lane >= 11u || px[lane] == 0.f || !metro_rival_lane_span(dt, len, px[lane], &r.y0, &r.y1)) continue;
        if (*nback + *nfront >= MAX_NOTES) break;       /* shortcut: the farthest notes are left out; raise it if a chart ever shows more */
        r.c = kind == METRO_RLANE_SIDE ? C_SIDE : kind == METRO_RLANE_ANALOG ? C_ANALOG : C_NOTE;
        if (kind == METRO_RLANE_NOTE) front[(*nfront)++] = r;
        else back[(*nback)++] = r;
    }
}

static uint32_t add(rect *out, uint32_t n, float x0, float y0, float x1, float y1, uint32_t c) {
    out[n] = (rect){ x0, y0, x1, y1, c };
    return n + 1u;
}

void metro_rival_lane_draw(float z) {
    rect all[MAX_RECTS], back[MAX_NOTES], front[MAX_NOTES];
    uint32_t n = 0, nb = 0, nf = 0, pattern = 1u;
    if (!out_of_game()) read_notes(back, &nb, front, &nf, &pattern);
    n = add(all, n, METRO_RLANE_X0, METRO_RLANE_TOP, METRO_RLANE_X1, METRO_RLANE_END, C_BACK);
    for (uint32_t code = 3; code < 9u; code++) {        /* a key per column, a separator at its left */
        float x0, x1;
        uint32_t lane;
        if (metro_rival_lane_column(pattern, code, &x0, &x1, &lane) != METRO_RLANE_NOTE) continue;
        if (x0 > METRO_RLANE_X0 + 2.f) n = add(all, n, x0 - 1.5f, METRO_RLANE_TOP, x0 - .5f, METRO_RLANE_LINE, C_SEP);
        n = add(all, n, x0, METRO_RLANE_LINE + 2.f, x1, METRO_RLANE_END - 1.f, C_KEY);
    }
    for (uint32_t i = 0; i < nb; i++) all[n++] = back[i];
    for (uint32_t i = 0; i < nf; i++) all[n++] = front[i];
    n = add(all, n, METRO_RLANE_X0, METRO_RLANE_LINE, METRO_RLANE_X1, METRO_RLANE_LINE + 1.f, C_LINE);
    n = add(all, n, METRO_RLANE_X0, METRO_RLANE_TOP, METRO_RLANE_X1, METRO_RLANE_TOP + 1.f, C_BORDER);
    n = add(all, n, METRO_RLANE_X0, METRO_RLANE_END - 1.f, METRO_RLANE_X1, METRO_RLANE_END, C_BORDER);
    n = add(all, n, METRO_RLANE_X0, METRO_RLANE_TOP, METRO_RLANE_X0 + 1.f, METRO_RLANE_END, C_BORDER);
    n = add(all, n, METRO_RLANE_X1 - 1.f, METRO_RLANE_TOP, METRO_RLANE_X1, METRO_RLANE_END, C_BORDER);

    const psp_cpu_state keep = psp_cpu;
    const uint32_t mem = getmem(n * 6u * 24u);
    if (mem) {
        for (uint32_t i = 0; i < n; i++) {
            const rect r = all[i];
            const float xy[6][2] = { { r.x0, r.y0 }, { r.x0, r.y1 }, { r.x1, r.y0 }, { r.x1, r.y0 }, { r.x0, r.y1 }, { r.x1, r.y1 } };
            for (uint32_t v = 0; v < 6u; v++) {
                const uint32_t a = mem + (i * 6u + v) * 24u;
                wf(a, 0.f); wf(a + 4, 0.f); psp_write32(a + 8, r.c); wf(a + 12, xy[v][0]); wf(a + 16, xy[v][1]); wf(a + 20, z);
            }
        }
        psp_cpu = keep;
        psp_cpu.r[4] = TEXTURE;
        METRO_CAT(psp_func_, METRO_CALL_GU_DISABLE)();
        psp_cpu = keep;
        psp_cpu.r[4] = 3u;          /* triangles */
        psp_cpu.r[5] = 0x19Fu;      /* the panel's vertex format */
        psp_cpu.r[6] = n * 6u;
        psp_cpu.r[7] = 0u;
        psp_cpu.r[8] = mem;
        METRO_REAL(METRO_FN_GUM_DRAW)();
        psp_cpu = keep;
        psp_cpu.r[4] = TEXTURE;
        METRO_CAT(psp_func_, METRO_CALL_GU_ENABLE)();
    }
    psp_cpu = keep;
}

/* one line centred on the lane, with the names' font; `text` is game memory */
static void line(const psp_cpu_state *keep, uint32_t font, uint32_t text, float y, float scale, uint32_t color) {
    psp_cpu = *keep;
    wf(font + 8, scale);
    wf(font + 12, scale);
    psp_cpu.r[4] = font;
    psp_cpu.r[5] = text;
    psp_cpu.r[6] = color;
    psp_cpu.f[12] = (METRO_RLANE_X0 + METRO_RLANE_X1) / 2.f;
    psp_cpu.f[13] = y;
    METRO_REAL(METRO_FN_TEXT)();
}

/* after the second name, with its font */
void metro_rival_lane_combo(int side, uint32_t font) {
    if (out_of_game() || psp_read32(METRO_SCENE_WORD) != METRO_SCENE_MAINGAME || !psp_mem_ptr(font, 16u)) return;
    const uint32_t obj = metro_net_play_obj(), at = obj + 848u + 4u * (side == 4 ? 1u : 0u);
    const uint32_t combo = obj && psp_mem_ptr(at, 4u) ? psp_read32(at) : 0u;
    if (!combo || combo > 99999u) return;
    const psp_cpu_state keep = psp_cpu;
    const uint32_t mem = getmem(32u);
    if (mem) {
        char text[16];
        snprintf(text, sizeof text, "%u", (unsigned)combo);
        for (uint32_t i = 0; i < 16u; i++) psp_write8(mem + i, (uint8_t)"COMBO\0\0\0\0\0\0\0\0\0\0\0"[i]);
        for (uint32_t i = 0; i < 16u; i++) psp_write8(mem + 16u + i, (uint8_t)text[i]);
        const uint8_t align = psp_read8(font + 4);
        const uint32_t sx = psp_read32(font + 8), sy = psp_read32(font + 12);
        psp_write8(font + 4, 2u);
        line(&keep, font, mem, 148.f, 0.55f, C_LABEL);
        line(&keep, font, mem + 16u, 158.f, 1.1f, C_NOTE);
        psp_write8(font + 4, align);
        psp_write32(font + 8, sx);
        psp_write32(font + 12, sy);
    }
    psp_cpu = keep;
}

#endif
