/* unlock.c -- Optional unlock-all for EmotionalSense-Metro (CE-KR / ULKS-46190).
 *
 * Confirmed in generated C (0x000BA8A4/0x000BA914, 0x00016E9C/0x000170B4) and runtime:
 *   - Songs/modes/charts (900 entries @ METRO_UNLOCK_SONGS_BASE, stride 10):
 *       u16 h = read16(addr); u16 d = h ^ 0x5F67;
 *       (d & 3) == 0 -> locked; (d & 3) != 0 -> unlocked/played.
 *       Upper 14 bits (d >> 2) and bytes +2..+9 hold records; only locked entries are touched.
 *   - Items (Gears, Notes, Characters, Movies, Images, OST 1-3, Effectors, stride 8):
 *       u32 w0 == 1 -> locked; w0 == 0 -> unlocked. Only w0 == 1 entries are set to 0. */

#include "edition.h"
#include "unlock.h"

#if METRO_HAS_UNLOCK

/* An entry that is never locked once the profile is loaded (CE: song 0, first mode, first chart); edition tables may move it. */
#ifndef METRO_UNLOCK_PROBE_OFF
#define METRO_UNLOCK_PROBE_OFF 0u
#endif

#include <psprecomp/log.h>
#include <psprecomp/mem.h>

#include <stdint.h>
#include <string.h>

#include "unlock_net.h"

int metro_unlock_all = 1; /* default: on */

static uint32_t g_last_scene = 0xFFFFFFFFu;
static int      g_unlocked_once = 0;

static void apply_unlock_pass(void) {
    if (!psp_mem_ptr(METRO_UNLOCK_SONGS_BASE, METRO_UNLOCK_SONGS_COUNT * METRO_UNLOCK_SONGS_STRIDE)) {
        return;
    }

    int songs_unlocked = 0;
    for (uint32_t i = 0; i < METRO_UNLOCK_SONGS_COUNT; i++) {
        uint32_t addr = METRO_UNLOCK_SONGS_BASE + i * METRO_UNLOCK_SONGS_STRIDE;
        uint16_t h = psp_read16(addr);
        uint16_t d = (uint16_t)(h ^ METRO_UNLOCK_SONG_XOR);
        if ((d & 3u) == 0u) {
            psp_write16(addr, (uint16_t)((d | 2u) ^ METRO_UNLOCK_SONG_XOR));
            songs_unlocked++;
        }
    }

    static const struct { uint32_t base; uint32_t count; } item_tables[] = {
        { METRO_UNLOCK_GEARS_BASE,     METRO_UNLOCK_GEARS_COUNT     },
        { METRO_UNLOCK_NOTES_BASE,     METRO_UNLOCK_NOTES_COUNT     },
        { METRO_UNLOCK_CHARS_BASE,     METRO_UNLOCK_CHARS_COUNT     },
        { METRO_UNLOCK_MOVIES_BASE,    METRO_UNLOCK_MOVIES_COUNT    },
        { METRO_UNLOCK_IMAGES_BASE,    METRO_UNLOCK_IMAGES_COUNT    },
        { METRO_UNLOCK_OST1_BASE,      METRO_UNLOCK_OST1_COUNT      },
        { METRO_UNLOCK_OST2_BASE,      METRO_UNLOCK_OST2_COUNT      },
        { METRO_UNLOCK_OST3_BASE,      METRO_UNLOCK_OST3_COUNT      },
        { METRO_UNLOCK_EFFECTORS_BASE, METRO_UNLOCK_EFFECTORS_COUNT },
    };

    int items_unlocked = 0;
    for (unsigned t = 0; t < sizeof item_tables / sizeof item_tables[0]; t++) {
        uint32_t base = item_tables[t].base;
        uint32_t count = item_tables[t].count;
        if (!psp_mem_ptr(base, count * METRO_UNLOCK_ITEM_STRIDE)) continue;
        for (uint32_t i = 0; i < count; i++) {
            uint32_t addr = base + i * METRO_UNLOCK_ITEM_STRIDE;
            if (psp_read32(addr) == 1u) {
                psp_write32(addr, 0u);
                items_unlocked++;
            }
        }
    }

    if (!g_unlocked_once || songs_unlocked > 0 || items_unlocked > 0) {
        psp_log("unlock: applied (songs=%d items=%d)\n", songs_unlocked, items_unlocked);
    }
    g_unlocked_once = 1;
}

/* Confirm profile struct is initialized (the probe entry is always unlocked). */
static int profile_loaded(void) {
    uint16_t d0 = (uint16_t)(psp_read16(METRO_UNLOCK_SONGS_BASE + METRO_UNLOCK_PROBE_OFF) ^ METRO_UNLOCK_SONG_XOR);
    return (d0 & 3u) != 0u;
}

static uint8_t g_net_map[(METRO_UNLOCK_SONGS_COUNT + 7u) / 8u];
static uint32_t g_net_open;   /* entries in the map */
static int      g_net_in;     /* the entry was logged */

static uint8_t *song_table(void) {
    return psp_mem_ptr(METRO_UNLOCK_SONGS_BASE, METRO_UNLOCK_SONGS_COUNT * METRO_UNLOCK_SONGS_STRIDE);
}

static int net_scene(uint32_t s) { return s == METRO_SCENE_NETWORK || s == METRO_SCENE_NETWORK_ROOM; }

static int net_wanted(void) {
    return (net_scene(psp_read32(METRO_SCENE_WORD)) || net_scene(psp_read32(METRO_SCENE_NEXT_WORD))) && profile_loaded();
}

static void net_force(void) {
    uint8_t *t = song_table();
    if (t) g_net_open += unlock_net_force(t, METRO_UNLOCK_SONGS_COUNT, METRO_UNLOCK_SONGS_STRIDE, METRO_UNLOCK_SONG_XOR & 0xFFu, g_net_map);
}

static uint32_t net_restore(void) {
    uint8_t *t = song_table();
    const uint32_t n = g_net_open && t ?
        unlock_net_restore(t, METRO_UNLOCK_SONGS_COUNT, METRO_UNLOCK_SONGS_STRIDE, METRO_UNLOCK_SONG_XOR & 0xFFu, g_net_map) : 0;
    g_net_open = 0;
    return n;
}

static void net_tick(void) {
    if (net_wanted()) {
        net_force();
        if (!g_net_in) psp_log("unlock: network open=%u\n", (unsigned)g_net_open);
        g_net_in = 1;
    } else if (g_net_in) {
        psp_log("unlock: network restored=%u\n", (unsigned)net_restore());
        g_net_in = 0;
    }
}

void metro_unlock_net_reset(void) {
    memset(g_net_map, 0, sizeof g_net_map);
    g_net_open = 0;
    g_net_in = 0;
}

void metro_unlock_net_save_begin(void) { (void)net_restore(); }
void metro_unlock_net_save_end(void) { if (net_wanted()) net_force(); }

void metro_unlock_tick(void) {
    net_tick();
    if (!metro_unlock_all) return;

    uint32_t scene = psp_read32(METRO_SCENE_WORD);
    /* Wait until SD.BIN/profile is initialized (Title or menu scenes; 0x1E is pre-init). */
    if (scene < METRO_SCENE_TITLE || scene >= 0x1Eu) return;
    if (scene == METRO_SCENE_MAINGAME) {
        g_last_scene = scene;
        return;
    }

    if (g_unlocked_once && scene == g_last_scene) return;

    if (!profile_loaded()) return;

    g_last_scene = scene;
    apply_unlock_pass();
}
#else /* edition without this feature: the options stay accepted and have no effect */
int metro_unlock_all = 1;
void metro_unlock_tick(void) {}
void metro_unlock_net_reset(void) {}
void metro_unlock_net_save_begin(void) {}
void metro_unlock_net_save_end(void) {}
#endif
