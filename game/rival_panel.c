/* rival_panel.c -- the Network match: the rival's panel is drawn tall and on the right, on both machines; the guest's own values take the left.
 * Only the game's quads and name positions change. EMOTIONALSENSE_METRO_RIVAL=original draws the match as the disc does. */
#include "rival_panel.h"
#include "rival_lane.h"
#include "edition.h"

#if defined(METRO_FN_GUM_DRAW)

/* In PSP pixels: the header goes UP, the footer DOWN, and only the blank strip A..B is stretched between them. */
#define CUT_A 194.5f
#define CUT_B 196.5f
#define CUT_F 200.f
#define UP    METRO_RIVAL_UP
#define DOWN  METRO_RIVAL_DOWN

float metro_rival_tall_y(float y) {
    if (y <= CUT_A) return y - UP;
    if (y < CUT_B) return CUT_A - UP + (y - CUT_A) * (CUT_F + DOWN - CUT_A + UP) / (CUT_B - CUT_A);
    return y + DOWN > CUT_F + DOWN ? y + DOWN : CUT_F + DOWN;
}

/* the two panels are mirrored, not shifted, so each group of parts has its own distance */
float metro_rival_pair_dx(int scene, uint32_t part) {
    if (scene != 1) return 344.f;                                   /* digits, fever, leader, game over, bonus effect */
    if (part == METRO_RIVAL_FRAME_L || part == METRO_RIVAL_FRAME_R || part == 23 || part == 29) return METRO_RIVAL_DX_PHOTO;  /* photo and its frame */
    if (part == 24 || part == 30 || part == 28 || part == 34) return METRO_RIVAL_DX_LEVEL;      /* level and its label */
    if (part == METRO_RIVAL_STRIP_L || part == METRO_RIVAL_STRIP_R) return 377.f;                    /* behind the local player's label */
    return (part >= 25 && part <= 27) || (part >= 31 && part <= 33) ? METRO_RIVAL_DX_LABEL : 0.f;
}

#endif

#if !defined(METRO_RIVAL_PURE_ONLY) && defined(METRO_FN_GUM_DRAW)

#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>

#include <stdlib.h>
#include <string.h>

#define FOOT     190.f     /* art starting here is the footer's */
#define STAMP_UP 39.f      /* the bonus stamp goes up only as far as the screen allows */

static int g_scene;
static float g_z;       /* depth of the panel's quads, for the rival's lane */

typedef struct { float u, v; uint32_t c; float x, y, z; } vtx;      /* the game's vertex, 24 bytes */

static float rf(uint32_t a) { uint32_t b = psp_read32(a); float f; memcpy(&f, &b, 4); return f; }
static void wf(uint32_t a, float f) { uint32_t b; memcpy(&b, &f, 4); psp_write32(a, b); }
static void put(uint32_t a, vtx t) { wf(a, t.u); wf(a + 4, t.v); psp_write32(a + 8, t.c); wf(a + 12, t.x); wf(a + 16, t.y); wf(a + 20, t.z); }

void METRO_REAL(METRO_FN_GUM_DRAW)(void);
void METRO_REAL(METRO_FN_GU_GETMEM)(void);

/* 4: this machine owns the room (player 0, on the left), 3: it is the guest; 0: draw the original */
static int rival_side(void) {
    static int on = -1;
    if (on < 0) { const char *p = getenv("EMOTIONALSENSE_METRO_RIVAL"); on = !(p && !strcmp(p, "original")); }
    const uint32_t n = on ? psp_read32(METRO_NET_OBJ_PTR) : 0u;
    if (!n || !psp_mem_ptr(n, METRO_NET_OFF_SIDE + 1u)) return 0;
    const int s = (int)psp_read8(n + METRO_NET_OFF_SIDE);
    return s == 3 || s == 4 ? s : 0;
}

/* display list memory for new vertices (the GE reads them later, on its own thread); 0 if the game gave none */
static uint32_t getmem(uint32_t size) {
    const psp_cpu_state keep = psp_cpu;
    psp_cpu.r[4] = size;
    METRO_REAL(METRO_FN_GU_GETMEM)();
    const uint32_t mem = psp_cpu.r[2];
    psp_cpu = keep;
    return psp_mem_ptr(mem, size) ? mem : 0u;
}

static int moves(int scene) { return (scene >= 1 && scene <= 3) || (scene >= 5 && scene <= 9); }

static void draw_quad(int side) {
    const uint32_t v = psp_cpu.r[8], part = psp_read32(psp_cpu.r[29] + METRO_HUD_PART_SP);
    const int swapped = side == 3;
    /* the guest's left frame would move right and be covered by the panel's later parts: the right one is drawn on both sides instead */
    if (swapped && g_scene == 1 && part == METRO_RIVAL_FRAME_L) return;
    vtx q[4];
    for (int i = 0; i < 4; i++) {
        const uint32_t a = v + 24u * (uint32_t)i;
        q[i] = (vtx){ rf(a), rf(a + 4), psp_read32(a + 8), rf(a + 12), rf(a + 16), rf(a + 20) };
    }
    const float cx = (q[0].x + q[1].x + q[2].x + q[3].x) / 4.f, cy = (q[0].y + q[1].y + q[2].y + q[3].y) / 4.f;
    int p = cx < 170.f ? 0 : cx > 310.f ? 1 : -1;
    float dx = 0.f;
    if (g_scene == 1) g_z = q[0].z;
    if (p >= 0 && swapped && metro_rival_pair_dx(g_scene, part) != 0.f) {
        dx = p ? -metro_rival_pair_dx(g_scene, part) : metro_rival_pair_dx(g_scene, part);
        p = 1 - p;
    }
    if (swapped && g_scene == 1 && part == METRO_RIVAL_STRIP_R) {      /* the left side's label strip has its texture the other way round */
        for (int i = 0; i < 2; i++) { const float u = q[i].u; q[i].u = q[i + 2].u; q[i + 2].u = u; }
        for (int i = 0; i < 4; i++) wf(v + 24u * (uint32_t)i, q[i].u);
    }
    for (int i = 0; i < 4; i++) wf(v + 24u * (uint32_t)i + 12, q[i].x + dx);
    if (swapped && g_scene == 1 && part == METRO_RIVAL_FRAME_R) {
        const psp_cpu_state keep = psp_cpu;
        const uint32_t mem = getmem(96u);
        if (mem) {
            for (int i = 0; i < 4; i++) { vtx t = q[i]; t.y -= UP; put(mem + 24u * (uint32_t)i, t); }
            psp_cpu.r[8] = mem;
            METRO_REAL(METRO_FN_GUM_DRAW)();
            psp_cpu = keep;
        }
    }
    for (int i = 0; i < 4; i++) q[i].x += dx;
    if (p == 1 && g_scene == 9) metro_rival_lane_over();
    const float y0 = q[0].y, y1 = q[1].y;
    if (p != 1 || g_scene == 9) { METRO_REAL(METRO_FN_GUM_DRAW)(); return; }      /* GAME OVER stays: lifted, it leaves the screen */
    const int straight = q[0].y == q[2].y && q[1].y == q[3].y && y1 > y0;
    if (g_scene != 1 || !straight || y1 <= CUT_A) {      /* one piece: up with the header or down with the footer */
        const float d = g_scene == 5 ? -STAMP_UP : (g_scene == 1 ? y0 >= FOOT : cy >= METRO_RIVAL_LOW_CY) ? DOWN : -UP;
        for (int i = 0; i < 4; i++) wf(v + 24u * (uint32_t)i + 16, q[i].y + d);
        METRO_REAL(METRO_FN_GUM_DRAW)();
        return;
    }
    /* the panel's art: cut at the strip, each piece with its share of the texture */
    float cut[5] = { y0 };
    int n = 1;
    const float at[3] = { CUT_A, CUT_B, CUT_F };
    for (int i = 0; i < 3; i++) if (at[i] > y0 && at[i] < y1) cut[n++] = at[i];
    cut[n++] = y1;
    const uint32_t mem = getmem(96u * 4u);
    if (!mem) {
        for (int i = 0; i < 4; i++) wf(v + 24u * (uint32_t)i + 12, q[i].x - dx);
        METRO_REAL(METRO_FN_GUM_DRAW)();
        return;
    }
    const psp_cpu_state keep = psp_cpu;
    for (int s = 0; s + 1 < n; s++) {
        if (metro_rival_tall_y(cut[s + 1]) - metro_rival_tall_y(cut[s]) < 0.01f) continue;
        /* the footer's corner pieces start above it: only what is below CUT_F is drawn */
        if (y0 >= FOOT && cut[s + 1] <= CUT_F) continue;
        const uint32_t out = mem + 96u * (uint32_t)s;
        for (int i = 0; i < 4; i++) {
            const vtx t = q[i & 2], b = q[(i & 2) + 1];       /* the column's top and bottom */
            const float y = cut[s + (i & 1)], k = (y - y0) / (y1 - y0);
            put(out + 24u * (uint32_t)i, (vtx){ t.u + (b.u - t.u) * k, t.v + (b.v - t.v) * k, q[i].c, q[i].x, metro_rival_tall_y(y), q[i].z });
        }
        psp_cpu = keep;
        psp_cpu.r[8] = out;
        METRO_REAL(METRO_FN_GUM_DRAW)();
    }
}

void METRO_REAL(METRO_FN_SCENE_DRAW)(void);
void METRO_WRAP(METRO_FN_SCENE_DRAW)(void) {
    g_scene = psp_cpu.r[31] == METRO_RA_HUD_SCENE ? (int)psp_cpu.r[18] : 0;
    METRO_REAL(METRO_FN_SCENE_DRAW)();
    const int drawn = g_scene;
    g_scene = 0;
    if (drawn == 1 && rival_side()) metro_rival_lane_draw(g_z);
}

void METRO_WRAP(METRO_FN_GUM_DRAW)(void) {
    const int side = moves(g_scene) && psp_cpu.r[31] == METRO_RA_HUD_PART ? rival_side() : 0;
    if (side) draw_quad(side);
    else METRO_REAL(METRO_FN_GUM_DRAW)();
}

void METRO_REAL(METRO_FN_TEXT)(void);
void METRO_WRAP(METRO_FN_TEXT)(void) {
    const uint32_t ra = psp_cpu.r[31], font = psp_cpu.r[4];
    const int side = ra == METRO_RA_NAME_P0 || ra == METRO_RA_NAME_P1 ? rival_side() : 0;
    if (side) {
        int p = ra == METRO_RA_NAME_P1;
        if (side == 3) { psp_cpu.f[12] += p ? -METRO_RIVAL_NAME_DX : METRO_RIVAL_NAME_DX; p = 1 - p; }
        if (p == 1) psp_cpu.f[13] -= UP;
    }
    METRO_REAL(METRO_FN_TEXT)();
    if (side && ra == METRO_RA_NAME_P1) metro_rival_lane_combo(side, font);
}

#endif
