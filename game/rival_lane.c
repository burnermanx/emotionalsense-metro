/* rival_lane.c -- the Network match: a small lane in the rival's panel, with the song's notes falling in time (from the chart the game loaded), the
 * rival's combo, the keys he holds, his last judgment and the notes he missed or let go (net_lane.c). Until the news of a note comes, it is taken
 * as hit. Off with the tall panel (EMOTIONALSENSE_METRO_RIVAL=original), which is who calls this. */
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

/* the columns the game draws in blue, by pattern: 4B the two middle ones, 5B the 2nd and 4th, 6B the 2nd and 5th; 2B none */
int metro_rival_lane_blue(uint32_t pattern, uint32_t code) {
    static const uint8_t k_blue[6] = { 0, 0x06, 0x0A, 0x12, 0x06, 0x12 };
    return pattern < 6u && code - 3u < 6u && (k_blue[pattern] >> (code - 3u) & 1u);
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
#define MAX_RECTS (MAX_NOTES + 40u)     /* the box, its border, separators, line, keys and missed columns */
#define TEXTURE 9u
/* ABGR */
#define C_BACK   0xFF1C1616u
#define C_BORDER 0xFF3CA0C8u
#define C_SEP    0xFF3A3434u
#define C_KEY    0xFF48403Cu
#define C_LINE   0xFF463CE6u
#define C_NOTE   0xFFFAF0F0u
#define C_BLUE   0xFFFFA028u
#define C_SIDE   0xB0E69646u
#define C_LABEL  0xFF32B4F0u
#define C_DOWN   0xFFE6DCD2u    /* a key held */
#define C_DARK   0xFF6E605Au    /* a long note let go or missed */
#define C_MISS   0xFF2828DCu
#define BREAK_FRAMES 18u
#define GRADE_FRAMES 30u
#define KEYS_FRAMES  60u        /* no news for this long: no key is held */

typedef struct { float x0, y0, x1, y1; uint32_t c; } rect;

/* the stick's note, one stripe per colour from the left */
static const uint32_t k_rainbow[6] = { 0xC03C3CF0u, 0xC01E96FAu, 0xC028E6F0u, 0xC050D246u, 0xC0F08232u, 0xC0DC50A0u };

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

typedef struct { uint32_t mg, panel, chart, n, tpb, pattern; } song;

/* the chart being played; 0 pattern or any doubt: none */
static int current_song(song *s) {
    if (psp_read32(METRO_SCENE_WORD) != METRO_SCENE_MAINGAME) return 0;
    s->mg = psp_read32(METRO_APP_PTR);
    if (!psp_mem_ptr(s->mg, METRO_MG_OFF_JUDGE) || psp_read32(s->mg + METRO_MG_OFF_SP_STATE) > 1u) return 0;   /* 0: the intro, notes still */
    s->panel = s->mg + METRO_MG_OFF_PANEL;
    s->pattern = psp_read32(s->panel + METRO_PANEL_OFF_PATTERN);
    if (s->pattern > 5u) return 0;
    s->chart = psp_read32(s->mg + METRO_MG_OFF_SP + METRO_SP_OFF_CHART);
    s->n = psp_mem_ptr(s->chart, METRO_CHART_OFF_EVENTS) ? psp_read32(s->chart + METRO_CHART_OFF_COUNT) : 0u;
    s->tpb = psp_read32(s->panel + METRO_PANEL_OFF_TPB);
    return s->n && s->n <= MAX_EVENTS && s->tpb && psp_mem_ptr(s->chart + METRO_CHART_OFF_EVENTS, s->n * 36u);
}

static uint32_t event_len(uint32_t e) { return psp_read8(e + 4u) == 1u ? rd(e + 17u, 2) : 0u; }

#ifdef METRO_JUDGE_OFF_KEYS
/* The judge's results are in the note table (grouped by column), not in the list of events (in time order): at the start of a song, before any
 * judgment, each event finds its entry by time and column. A long note let go is rewritten in place, with another time. */
#define TABLE_SLOTS ((METRO_CHART_OFF_EVENTS - METRO_CHART_OFF_NOTES) / 36u)
#define NO_SLOT 0xFFFFu
static uint16_t g_slot[NLANE_NOTES];

static void link_table(const song *s) {
    const uint32_t slots = TABLE_SLOTS;      /* the whole table is inside the chart, which is all mapped */
    uint32_t from[16] = { 0 };     /* per column: the events of one come in the table's order */
    for (uint32_t i = 0; i < s->n && i < NLANE_NOTES; i++) {
        const uint32_t e = s->chart + METRO_CHART_OFF_EVENTS + i * 36u, code = psp_read8(e + 5u);
        g_slot[i] = NO_SLOT;
        if (psp_read8(e + 4u) != 1u || code >= 16u) continue;
        const uint32_t time = rd(e, 4);
        for (uint32_t k = from[code]; k < slots; k++) {
            const uint32_t t = s->chart + METRO_CHART_OFF_NOTES + k * 36u;
            if (psp_read8(t + 4u) == 1u && psp_read8(t + 5u) == code && rd(t, 4) == time) {
                g_slot[i] = (uint16_t)k;
                from[code] = k + 1u;
                break;
            }
        }
    }
}

int metro_rival_lane_mine(net_lane_mine *m, uint8_t *keys, uint16_t *total) {
    static uint32_t of_chart, cursor;
    static int32_t last_now;
    song s;
    if (!current_song(&s) || !psp_mem_ptr(s.mg + METRO_MG_OFF_JUDGE, METRO_JUDGE_OFF_KEYS + 1u)) return 0;
    const int32_t now = (int32_t)psp_read32(s.panel + METRO_PANEL_OFF_CUR_TICK);
    if (s.chart != of_chart || now < last_now) {
        of_chart = s.chart;
        cursor = 0;
        memset(m->st, 0, sizeof m->st);
        m->n = 0;
        link_table(&s);
    }
    last_now = now;
    int done = 1;
    for (uint32_t i = cursor; i < s.n && i < NLANE_NOTES; i++) {
        const uint32_t e = s.chart + METRO_CHART_OFF_EVENTS + i * 36u;
        const int32_t dt = (int32_t)rd(e, 4) - now;
        if (dt > (int32_t)s.tpb) break;
        const uint32_t len = event_len(e);
        if (g_slot[i] != NO_SLOT) {
            const uint32_t t = s.chart + METRO_CHART_OFF_NOTES + g_slot[i] * 36u;
            metro_net_lane_mine(m, i, psp_read8(t + 6u), psp_read8(t + 7u), len > TAP_TICKS);
        }
        /* judged, or long past: not looked at again */
        const int final = g_slot[i] == NO_SLOT || ((m->st[i] & 0x0Fu) && !(m->st[i] & NLANE_HELD)) || (int64_t)dt + len < -4 * (int64_t)s.tpb;
        if (done && final) cursor = i + 1u;
        else done = 0;
    }
    *keys = psp_read8(s.mg + METRO_MG_OFF_JUDGE + METRO_JUDGE_OFF_KEYS);
    *total = (uint16_t)s.n;
    return 1;
}
#endif

/* The notes on screen now: sides (L, R and stick, drawn behind) and the others, then the columns of the notes just missed. */
static void read_notes(net_lane_his *his, rect *back, uint32_t *nback, rect *front, uint32_t *nfront, rect *miss, uint32_t *nmiss, uint32_t *pattern_out) {
    static uint32_t of_chart, cursor;
    static int32_t last_now;
    song s;
    if (!current_song(&s)) return;
    *pattern_out = s.pattern;

    /* the panel's judgment line moves (196..202): the span's scale is by the fixed METRO_LANE_LINE_Y */
    const float line = rf(s.panel + METRO_PANEL_OFF_LINE_Y);
    const float fit = line > 100.f && line < 272.f ? METRO_LANE_LINE_Y / line : 1.f;
    float px[11], slowest = 0.f;
    for (uint32_t i = 0; i < 11u; i++) {
        const float speed = rf(s.panel + METRO_PANEL_OFF_CUR_SPEED + 4u * i);
        px[i] = speed > 0.f && speed < 1000.f ? speed * METRO_LANE_K / (float)s.tpb * fit : 0.f;
        if (px[i] > 0.f && (slowest == 0.f || px[i] < slowest)) slowest = px[i];
    }
    if (slowest == 0.f) return;

    int32_t now = (int32_t)psp_read32(s.panel + METRO_PANEL_OFF_CUR_TICK);
    if (his) now = metro_net_lane_time(his, now, s.tpb);
    if (s.chart != of_chart || now < last_now) { of_chart = s.chart; cursor = 0; }
    last_now = now;
    const int same = his && his->total == s.n;      /* another chart: his results are not of these notes */
    int done = 1;
    for (uint32_t i = cursor; i < s.n; i++) {
        const uint32_t e = s.chart + METRO_CHART_OFF_EVENTS + i * 36u;
        const int32_t dt = (int32_t)rd(e, 4) - now;
        const uint32_t len = event_len(e);
        if (done && (int64_t)dt + len < 0) { cursor = i + 1u; continue; }
        done = 0;
        if ((float)dt * slowest > METRO_LANE_LINE_Y) break;     /* above the box in every column; the events are in time order */
        if (psp_read8(e + 4u) != 1u) continue;
        rect r;
        uint32_t lane = 0;
        const int kind = metro_rival_lane_column(s.pattern, psp_read8(e + 5u), &r.x0, &r.x1, &lane);
        if (!kind || lane >= 11u || px[lane] == 0.f) continue;
        const uint32_t st = same && i < NLANE_NOTES ? his->st[i] : 0u, grade = st & 0x0Fu;
        const int held = len > TAP_TICKS;
        if (st && !(held && (st == 1u || (st & (NLANE_HELD | NLANE_DROPPED))))) continue;        /* judged: gone */
        if (!metro_rival_lane_span(dt, len, px[lane], &r.y0, &r.y1)) continue;
        const int dark = (st & NLANE_DROPPED) || grade == 1u;
        const uint32_t parts = kind == METRO_RLANE_ANALOG && !dark ? 6u : 1u;
        if (*nback + *nfront + parts > MAX_NOTES) break;       /* shortcut: the farthest notes are left out; raise it if a chart ever shows more */
        r.c = dark ? C_DARK : kind == METRO_RLANE_SIDE ? C_SIDE : metro_rival_lane_blue(s.pattern, psp_read8(e + 5u)) ? C_BLUE : C_NOTE;
        if (kind == METRO_RLANE_NOTE) front[(*nfront)++] = r;
        else if (parts == 1u) back[(*nback)++] = r;
        else {
            const float x0 = r.x0, w = (r.x1 - r.x0) / 6.f;
            for (uint32_t k = 0; k < 6u; k++) {
                r.x0 = x0 + w * (float)k;
                r.x1 = r.x0 + w;
                r.c = k_rainbow[k];
                back[(*nback)++] = r;
            }
        }
    }
    const uint32_t frame = (uint32_t)psp_display_vblanks() + 1u;
    for (uint32_t i = 0; same && i < NLANE_BREAKS; i++) {
        if (!his->break_at[i] || frame - his->break_at[i] >= BREAK_FRAMES || his->break_of[i] >= s.n) continue;
        rect r;
        uint32_t lane;
        if (!metro_rival_lane_column(s.pattern, psp_read8(s.chart + METRO_CHART_OFF_EVENTS + his->break_of[i] * 36u + 5u), &r.x0, &r.x1, &lane)) continue;
        r.y0 = METRO_RLANE_LINE - 8.f;
        r.y1 = METRO_RLANE_LINE;
        r.c = C_MISS;
        miss[(*nmiss)++] = r;
    }
}

static uint32_t add(rect *out, uint32_t n, float x0, float y0, float x1, float y1, uint32_t c) {
    out[n] = (rect){ x0, y0, x1, y1, c };
    return n + 1u;
}

void metro_rival_lane_draw(float z) {
    rect all[MAX_RECTS], back[MAX_NOTES], front[MAX_NOTES], miss[NLANE_BREAKS];
    uint32_t n = 0, nb = 0, nf = 0, nm = 0, pattern = 1u, keys = 0;
    net_lane_his *his = metro_net_lane_theirs();
    if (!out_of_game()) {
        read_notes(his, back, &nb, front, &nf, miss, &nm, &pattern);
        if (his && his->heard && (uint32_t)psp_display_vblanks() + 1u - his->heard < KEYS_FRAMES) keys = his->keys;
    }
    n = add(all, n, METRO_RLANE_X0, METRO_RLANE_TOP, METRO_RLANE_X1, METRO_RLANE_END, C_BACK);
    for (uint32_t code = 3; code < 9u; code++) {        /* a key per column, a separator at its left */
        float x0, x1;
        uint32_t lane;
        if (metro_rival_lane_column(pattern, code, &x0, &x1, &lane) != METRO_RLANE_NOTE) continue;
        if (x0 > METRO_RLANE_X0 + 2.f) n = add(all, n, x0 - 1.5f, METRO_RLANE_TOP, x0 - .5f, METRO_RLANE_LINE, C_SEP);
        n = add(all, n, x0, METRO_RLANE_LINE + 2.f, x1, METRO_RLANE_END - 1.f, lane < 8u && (keys >> lane & 1u) ? C_DOWN : C_KEY);
    }
    for (uint32_t code = 10; code < 12u; code++) {      /* L and R, under the keys */
        float x0, x1;
        uint32_t lane;
        if (metro_rival_lane_column(pattern, code, &x0, &x1, &lane) == METRO_RLANE_SIDE && lane < 8u && (keys >> lane & 1u))
            n = add(all, n, x0, METRO_RLANE_END - 3.f, x1, METRO_RLANE_END - 1.f, C_SIDE);
    }
    for (uint32_t i = 0; i < nb; i++) all[n++] = back[i];
    for (uint32_t i = 0; i < nf; i++) all[n++] = front[i];
    for (uint32_t i = 0; i < nm; i++) all[n++] = miss[i];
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

/* after the second name, with its font: the combo and the last judgment */
void metro_rival_lane_combo(int side, uint32_t font) {
    if (out_of_game() || psp_read32(METRO_SCENE_WORD) != METRO_SCENE_MAINGAME || !psp_mem_ptr(font, 16u)) return;
    const uint32_t obj = metro_net_play_obj(), at = obj + 848u + 4u * (side == 4 ? 1u : 0u);
    uint32_t combo = obj && psp_mem_ptr(at, 4u) ? psp_read32(at) : 0u;
    if (combo > 99999u) combo = 0;
    const net_lane_his *his = metro_net_lane_theirs();
    const uint32_t grade = his && his->grade_at && (uint32_t)psp_display_vblanks() + 1u - his->grade_at < GRADE_FRAMES ? his->grade : 0u;
    if (!combo && !grade) return;
    const psp_cpu_state keep = psp_cpu;
    const uint32_t mem = getmem(48u);
    if (mem) {
        char text[3][16] = { "COMBO" };
        snprintf(text[1], sizeof text[1], "%u", (unsigned)combo);
        if (grade) metro_net_lane_text(grade, text[2]);
        for (uint32_t i = 0; i < 48u; i++) psp_write8(mem + i, (uint8_t)text[i / 16u][i % 16u]);
        const uint8_t align = psp_read8(font + 4);
        const uint32_t sx = psp_read32(font + 8), sy = psp_read32(font + 12);
        psp_write8(font + 4, 2u);
        if (combo) {
            line(&keep, font, mem, 148.f, 0.55f, C_LABEL);
            line(&keep, font, mem + 16u, 158.f, 1.1f, C_NOTE);
        }
        if (grade) line(&keep, font, mem + 32u, 200.f, 0.6f, grade == 1u ? C_MISS : C_NOTE);
        psp_write8(font + 4, align);
        psp_write32(font + 8, sx);
        psp_write32(font + 12, sy);
    }
    psp_cpu = keep;
}

#endif
