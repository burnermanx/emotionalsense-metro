/* dialog.c -- the host's dialogs on the title screen (Round 23, docs/options-dialog.md).
 *
 * Cancel (the game's cross in a menu; circle with --confirm cross) or Esc on the title asks "Quit the game?". OPTION in the title's
 * carousel opens the options screen, the recomp's and the game's own, in place of the game's. Both are drawn by the host over the
 * presented frame (overlay.c): the question box as the game's (a light grey panel with a thin gold border, the chosen answer on a
 * red bar), the screen as an imitation of the game's OPTION.
 * Shapes are distance functions, texts are Noto Sans through mfont.c at run time: nothing of the game's art is used or read.
 * While a dialog is open the game reads no button at all.
 *
 * The title is told by the scene machine: scene METRO_SCENE_TITLE, whose object (vtable METRO_TITLE_CLASS) has a byte at
 * METRO_TITLE_FLAG_OFF that is 1 on the title proper and 0 in the mode list after START (cancel there goes back by itself). */

#include "edition.h"
#include "hfps.h"
#include "code_entry.h"
#include "dialog.h"
#include "linkdisc.h"

int metro_switch_enabled, metro_skip_opening, metro_shell_mode, metro_link_from;
static volatile int g_skip_done;
int metro_skip_active(void) { return metro_skip_opening && !g_skip_done; }
static volatile int g_switch_req;
/* the switch fades: the title goes to black before the game is unloaded, the next title comes up from black */
#define FADE_FRAMES 15u                          /* 0.25 s each way */
static volatile uint64_t g_fade_out_vb, g_fade_in_vb;   /* vblank + 1 the fade started; 0 = none */
static volatile int g_fade_target;
int metro_switch_request(void) { return g_switch_req; }

#if METRO_HAS_DIALOG

#include "av_offset.h"
#include "buttons.h"
#include "calibrate.h"
#include "edition.h"
#include "fever.h"
#include "bsplay.h"
#include "dialog_text.h"
#include "mfont.h"
#include "net_opts.h"
#include "opt_json.h"
#include "overlay.h"
#include "score.h"
#include "sdbin.h"
#include "speed.h"
#include "version.h"

#include <psprecomp/render.h>
#include <psprecomp/hle.h>
#include <psprecomp/audio_hist.h>
#include <psprecomp/log.h>
#include <psprecomp/mem.h>
#include <psprecomp/window.h>

#include <SDL_keyboard.h>

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "host_compat.h"

#define PAD_SELECT 0x0001u
#define PAD_UP     0x0010u
#define PAD_RIGHT  0x0020u
#define PAD_DOWN   0x0040u
#define PAD_LEFT   0x0080u
#define PAD_LT     0x0100u
#define PAD_RT     0x0200u
#define PAD_START  0x0008u
/* the filter sees the pad after the face swap: the game's own "OK" and "Cancel" */
#define PAD_CONFIRM (METRO_NATIVE_CONFIRM_CROSS ? 0x4000u : 0x2000u)
#define PAD_CANCEL  (METRO_NATIVE_CONFIRM_CROSS ? 0x2000u : 0x4000u)
#define ARM_FRAMES  20          /* the title steady for this many reads before a press counts */

/* ---- the options: only what the recomp has and can change with the game open (or by restarting it) ---- */
enum { LIVE_NO, LIVE_YES };
/* cat: the screen's category. off: the game's own option, the byte at METRO_OPT_BYTES + off (RAM and SD.BIN, never
 * launcher.json); 0 for the recomp's. bs: only where METRO_HAS_BSPLAY; ce: only where METRO_HAS_FEVER (both editions since R71) */
typedef struct { const char *key, *label; int cat, live, n; const char *val[8], *str[8]; int bs, ce, off; const char *help; } opt_def;
enum { CAT_SCREEN, CAT_GAME, CAT_CONTROLS, CAT_VIDEO, CAT_AUDIO, CAT_NETWORK, CAT_GENERAL, CAT_EXIT, NCATS };
static const char *const k_cats[] = { "Game screen", "Game", "Controls", "Video", "Audio", "Network", "General", "Exit" };
static const char *const k_cat_help[NCATS] = { "How the song screen looks.", "Rules and extras.", "Buttons, keys and control type.",
    "Image, frame rate and textures.", "Sound and calibration.", "Online and local play.", "Language, saving and the program.",
    "Back to the title." };
static const opt_def k_opt[] = {
    { "o_gear", "Gear position", 0, LIVE_YES, 3, { "0", "1", "2" }, { "Left", "Center", "Right" }, 0, 0, 1, "Where the gear is on the screen." },
    { "o_combo", "Combo display", 0, LIVE_YES, 2, { "0", "1" }, { "IN", "OUT" }, 0, 0, 2, "Where the combo counter is shown." },
    { "o_fever", "Fever style", 0, LIVE_YES, 2, { "0", "1" }, { "New", "Classic" }, 0, 0, 3, "Look of the Fever effect." },
    { "speed", "Auto velocity", 1, LIVE_YES, 2, { "original", "respect" }, { "Original", "Respect" } },
    { "fever", "Auto fever", 1, LIVE_YES, 2, { "original", "respect" }, { "Original", "Respect" }, 0, 1 },
    { "score", "Score (1,000,000 points)", 1, LIVE_YES, 2, { "original", "respect" }, { "Original", "Respect" } },
    { "judgment", "Judgment windows", 1, LIVE_YES, 3, { "original", "portable3", "respect" }, { "Original", "Portable 3", "Respect" } },
    { "unlock_all", "Unlock everything", 1, LIVE_NO, 2, { "on", "off" }, { "On", "Off" } },
    { "key_match", "Wrong key on a note", 1, LIVE_YES, 2, { "original", "strict" }, { "Counts (original)", "Strict (BREAK)" }, 1 },
    { "green_notes", "Green notes", 1, LIVE_YES, 2, { "original", "normal" }, { "Original", "Normal" }, 1 },
    { "o_difficulty", "Difficulty", 1, LIVE_YES, 3, { "0", "1", "2" }, { "Easy", "Normal", "Hard" }, 0, 0, 7, "Difficulty of the game." },
    { "buttons", "Button symbols", 2, LIVE_NO, 6, { "auto", "playstation", "xbox", "steamdeck", "nintendo", "keyboard" },
      { "Auto", "PlayStation", "Xbox", "Steam Deck", "Nintendo", "Keyboard" } },
    { "confirm", "Confirm button", 2, LIVE_NO, 3, { "auto", "cross", "circle" }, { "Auto", "\xC3\x97", "\xE2\x97\x8B" } },   /* x and o */
#ifndef __ANDROID__
    { "keymap", "Keyboard", 2, LIVE_YES, 1, { "open" }, { "Set keys >" } },
    { "padmap", "Controller", 2, LIVE_YES, 1, { "open" }, { "Set buttons >" } },
#endif
#ifdef __ANDROID__
    { "touch_haptics", "Touch haptics", 2, LIVE_YES, 4,
      { "off", "low", "medium", "high" }, { "Off", "Low", "Medium", "High" } },
#endif
    { "o_control", "Control type", 2, LIVE_YES, 3, { "0", "1", "2" }, { "Type A", "Type B", "Custom" }, 0, 0, 6, "Button layout during songs." },
    { "high_fps", "Frame rate limit", 3, LIVE_NO, 8, { "auto", "off", "on", "75", "90", "120", "144", "240" },
      { "Auto", "Fixed", "Unlimited", "75 Hz", "90 Hz", "120 Hz", "144 Hz", "240 Hz" } },
    { "video_upscale", "Video upscaling", 3, LIVE_YES, 2, { "on", "off" }, { "On", "Off" } },
#ifndef __ANDROID__
    { "vrr", "VRR (G-Sync/FreeSync)", 3, LIVE_NO, 3, { "auto", "on", "off" }, { "Auto", "On", "Off" } },
#endif
    { "tex_pack", "AI texture pack", 3, LIVE_NO, 3, { "auto", "on", "off" }, { "Auto", "On", "Off" } },
    { "tex_model", "AI texture model", 3, LIVE_NO, 2, { "avideo4", "dat2" }, { "avideo4", "DAT2" } },
    { "tex_filter", "Texture filter", 3, LIVE_NO, 2, { "off", "lanczos" }, { "Off", "Lanczos 4x" } },
    { "audio_buf", "Audio buffer", 4, LIVE_NO, 4, { "auto", "low", "normal", "high" }, { "Auto", "Low", "Normal", "High" } },
    { "keysounds", "Keysounds", 4, LIVE_YES, 2, { "buttons", "music" }, { "From the buttons", "With the music" }, 0, 0, 0,
      "When the note sounds play. Takes effect at the next song." },
    { "calibrate_av", "Calibrate audio & video", 4, LIVE_YES, 1, { "open" }, { "Open >" } },
    { "o_sound", "Sound output", 4, LIVE_YES, 2, { "0", "1" }, { "Speaker", "Earphone" }, 0, 0, 5, "Tune the sound for speakers or earphones." },
    /* the two action rows of the Network show their value; str[0] is what they say when it is empty */
    { "net_name", "Player name", 5, LIVE_YES, 1, { "open" }, { "Profile name" } },
    { "net_server", "Own server", 5, LIVE_YES, 1, { "open" }, { "Server list" } },
    { "rival_lane", "Rival lane", 5, LIVE_YES, 2, { "on", "original" }, { "On", "Original" } },
    { "net_rtt", "Response time", 5, LIVE_YES, 2, { "off", "on" }, { "Off", "On" } },
    /* General: the game reads its language when it starts */
    { "o_language", "Language", 6, LIVE_NO, 3, { "0", "1", "2" }, { "\xed\x95\x9c\xea\xb5\xad\xec\x96\xb4", "English", "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e" }, 0, 0, 8, "Language of the game." },
    { "o_autosave", "Auto save", 6, LIVE_YES, 2, { "0", "1" }, { "Off", "On" }, 0, 0, 0xB, "Save progress automatically." },
    { "check_update", "Check for updates", 6, LIVE_YES, 1, { "open" }, { "Check >" } },
    { "restart", "Restart the game", 6, LIVE_YES, 1, { "open" }, { "" } },
    { "launcher", "Open the launcher", 6, LIVE_YES, 1, { "open" }, { "" } },
};
#define NOPT ((int)(sizeof k_opt / sizeof k_opt[0]))
#define OPT_ROWS 6          /* the keyboard list */
#define SCREEN_ROWS 8       /* a column of the options screen */

/* The "Keyboard" and "Controller" rows: a list of the actions of the window's map (17 keys, 12 buttons) and "Restore default". OK on
 * an action waits for a key or a button (the window hands it over, nothing reaches the game); Esc or, for a key, the pad's cancel gives
 * up. launcher.json keeps the whole map ("kbmap", "padmap") and one entry per action ("kb_cross", "pad_cross"), as RecompLauncher. */
static const char *const k_kb_act[] = { "D-pad up", "D-pad down", "D-pad left", "D-pad right", "Cross", "Circle", "Square", "Triangle",
                                        "L", "R", "START", "SELECT", "Stick left", "Stick right", "Trigger L (LT)", "Trigger R (RT)", "Spin the stick (hold)" };
#define KB_ACTIONS ((int)(sizeof k_kb_act / sizeof k_kb_act[0]))
/* The keyboard list says what each key does in a song (menus have fixed keys, psp_window_set_menu_keys). */
static const char *const k_kb_play[] = { "Track 2", "Not used in songs", "Track 1", "Track 3", "Fever", "Track 6", "Track 4", "Track 5",
                                        "Speed Down / Track L", "Speed Up / Track R", "Pause", "Not used in songs", "Turntable or stick left", "Turntable or stick right",
                                        "Analog trigger L", "Analog trigger R", "Spin the stick" };
/* the keyboard list's rows: Track 1 to 6 as DJMAX RESPECT numbers them, then the rest (metro_keymap.SHOWN; no Down, no SELECT) */
static const int k_kb_order[] = { 2, 0, 3, 6, 7, 5, 4, 8, 9, 10, 12, 13, 14, 15, 16 };
#define KB_SHOWN ((int)(sizeof k_kb_order / sizeof k_kb_order[0]))
#define ROW_ACTION(r) (atomic_load(&g_kb) == 2 ? (r) : k_kb_order[r])
#define LIST_ACTIONS (atomic_load(&g_kb) == 2 ? PSP_PAD_ACTIONS : KB_SHOWN)
#define KB_ROWS (LIST_ACTIONS + 1)
static atomic_int g_kb;             /* the list open: 1 keyboard, 2 controller */
static int g_kb_row, g_kb_top;
static int g_kb_cap;                /* waiting for a key or a button: reads left (they only run out for a button) */
static int g_kb_msg;                /* reads left of "That key cannot be used" */
static int g_kb_wait;               /* ignore the pad until every button is up (the key may still be held) */

static atomic_int g_open;           /* the yes/no box */
static atomic_int g_sel;            /* 0 yes, 1 no */
static atomic_int g_opt_open;       /* the options */
static atomic_int g_opt_req;        /* external request (e.g. Android title overlay) to open options */
static atomic_int g_on_title;
static atomic_int g_on_link;          /* the Link Disc title reached from a menu entry */
static atomic_int g_note;             /* a box with one OK: 1, 2 a Link Disc entry that cannot work here (metro_linkdisc_blocked()), 3+ METRO_NOTE_* */
static atomic_int g_touch_haptics = 2; /* 0=off, 1=low, 2=medium, 3=high */
static int g_restart;               /* the yes/no box was opened from the options: 1 "Restart the game?", 2 "Restart to apply the changes?" */
static int g_enabled = 1;
static int g_col;                   /* 0 categories, 1 rows, 2 values */
static int g_cat, g_row, g_top, g_vsel;
static int g_vis[NOPT], g_nvis;     /* option indexes of the current category */
static uint8_t g_orig[ES_SDBIN_N];  /* the game's option bytes */
static es_sdbin g_sd;
static int g_custom;                /* the save had the CUSTOM control layout: it stays in the list */
static int g_launcher_row;          /* "Restart the game" and "Open the launcher" are offered, when a launcher started the game */
static int g_val[NOPT];             /* current value index; -1 until the first open */
static int g_run[NOPT];             /* the values this run of the game started with */
static int g_val_init;
static atomic_int g_rtt_ms = METRO_RTT_HIDDEN;
static atomic_int g_disc_note;           /* the room is mixed: no Link Disc charts */
static atomic_int g_menu, g_menu_sel;   /* METRO_MENU_*; the line chosen: 0 online, 1 local network, 2 enter a code */
static code_entry g_entry;               /* the letters stay until the window closes */
static atomic_int g_edit;                /* the options' typing screen: 1 the player name, 2 the own server */
static int g_edit_bad;                   /* reads left of "Not a valid ..." */
static char g_typed[CODE_CELLS + 1];
static uint64_t g_hold_vb;               /* up or down held: when it last stepped */
static int g_code_cap;                   /* the keyboard is ours, for the code */
static int g_menu_ans, g_menu_armed, g_menu_btns;
static atomic_int g_code;                /* the room code banner: 0 none, else a number for each new text */
static char g_code_text[16];
static uint64_t g_goto_vb;             /* SELECT on the title: taking the carousel to OPTION since this vblank + 1 */
static int g_moved_seen;
/* The game's own OPTION runs under our screen, so its music and its way back to the title stay (editions with METRO_OPTION_MARK).
 * The game gets the button that opens it and, once ours is done, its cancel: nothing else. The frame is black whenever ours has
 * nothing over it. BACK: the game is on the title again but still draws its OPTION for a few frames (6 on Black Square, 7 on
 * Clazziquai), so black stays. STUCK: the game did not come back by itself; it gets the pad and is shown until it does. */
#define COVER_BACK_FRAMES 8
enum { COVER_OFF, COVER_ENTER, COVER_IN, COVER_LEAVE, COVER_BACK, COVER_STUCK };
static atomic_int g_cover;
static uint32_t g_cover_mark, g_cover_press;
static uint64_t g_cover_vb;
static int g_cover_frames;             /* game frames read in BACK */
static int g_cover_cal;                /* calibration was chosen: it opens once the game is back on the title */
static int g_goto_open;                /* g_goto_vb ends by opening OPTION (the options button) */
static int title_reads, prev_cancel, prev_dir, prev_confirm, prev_select, prev_ok, hold_mask, prev_sw, prev_l;
static const char *g_seed[NOPT];
static char g_root[1100];
const char *metro_dialog_root(void) { return g_root; }
static int g_exit_code;

int metro_dialog_exit_code(void) {
    int cal = metro_calibrate_exit_code();
    return cal ? cal : g_exit_code;
}

int metro_dialog_on_title(void) {
    return atomic_load(&g_on_title) && !atomic_load(&g_opt_open) && !atomic_load(&g_open) && !atomic_load(&g_note) && !metro_calibrate_active();
}

int metro_dialog_active(void) {
    if (atomic_load(&g_opt_open)) return 2;
    if (atomic_load(&g_open) || atomic_load(&g_note) || atomic_load(&g_menu)) return 1;
    return 0;
}

int metro_dialog_touch_haptics(void) {
    return atomic_load(&g_touch_haptics);
}

void metro_dialog_request_options(void) {
    if (metro_dialog_on_title()) atomic_store(&g_opt_req, 1);
}

static int opt_find(int o, const char *v) {
    for (int i = 0; v && i < k_opt[o].n; i++) if (!strcmp(k_opt[o].val[i], v)) return i;
    return -1;
}

void metro_dialog_seed(const char *key, const char *val) {
    for (int o = 0; o < NOPT; o++) if (!strcmp(k_opt[o].key, key)) g_seed[o] = (val && *val) ? val : NULL;
}

/* under RecompLauncher or Quiver they update the program: nothing is offered */
static int managed_install(void) { return getenv("RECOMPLAUNCHER") || getenv("RECOMPLAUNCHER_DATA"); }

static void select_cat(int c) {
    g_cat = c; g_row = 0; g_top = 0; g_nvis = 0;
    for (int o = 0; o < NOPT; o++) {
        const opt_def *d = &k_opt[o];
        if (d->cat != c || (d->bs && !METRO_HAS_BSPLAY) || (d->ce && !METRO_HAS_FEVER)) continue;
        if (!strcmp(d->key, "check_update") && (managed_install() || !g_launcher_row)) continue;
        if ((!strcmp(d->key, "restart") || !strcmp(d->key, "launcher")) && !g_launcher_row) continue;
        g_vis[g_nvis++] = o;
    }
}

static int cat_next(int c, int d) {
    do c = (c + d + NCATS) % NCATS;
#ifdef METRO_NET_LIST_COUNT
    while (0);
#else
    while (c == CAT_NETWORK);       /* only where there is a Network */
#endif
    return c;
}

static int opt_n(int o) { return k_opt[o].off == 6 && !g_custom ? 2 : k_opt[o].n; }

/* The update dialog. The network and the download are the launcher's (metro_appupdate.py, AppUpdate.kt): it writes
 * <data>/new_version.txt after its daily check, and answers <data>/update_check.req with <data>/update_check.ans. */
enum { UPD_NONE, UPD_CHECKING, UPD_AVAILABLE, UPD_LATEST, UPD_FAILED };
static atomic_int g_upd;
static char g_new[24];              /* the newer version */
static uint64_t g_upd_vb;           /* when the check was asked for, then when its answer came up */
#define UPD_ARM_VB 60               /* a press meant for the opening or the title does not answer the dialog */
#define UPD_SHOWN "EMOTIONALSENSE_UPDATE_SHOWN"   /* in the environment: the shell reloads this library on every switch */

static void data_path(char *out, size_t n, const char *name) { snprintf(out, n, "%s/%s", g_root, name); }

/* the first line of <data>/name */
static int read_line(const char *name, char *out, size_t n) {
    char path[1100];
    data_path(path, sizeof path, name);
    FILE *f = g_root[0] ? fopen(path, "rb") : NULL;
    if (!f) return 0;
    const int ok = fgets(out, (int)n, f) != NULL;
    fclose(f);
    if (ok) out[strcspn(out, "\r\n")] = 0;
    return ok;
}

/* what the file says if it is a version number, else "" */
static void take_version(const char *s) {
    char v[sizeof g_new];
    snprintf(v, sizeof v, "%s", s);
    if (v[0] < '0' || v[0] > '9') v[0] = 0;
    v[strspn(v, "0123456789.-rc")] = 0;
    memcpy(g_new, v, sizeof g_new);
}

static void update_open(int state) {
    atomic_store(&g_sel, state == UPD_AVAILABLE ? 1 : 0);   /* default: Later */
    atomic_store(&g_upd, state);
    if (state != UPD_CHECKING) g_upd_vb = psp_display_vblanks();
    if (state == UPD_AVAILABLE) host_setenv_if_unset(UPD_SHOWN, "1");
    psp_log("update: dialog %d\n", state);
}

static void update_ask(void) {
    char path[1100];
    data_path(path, sizeof path, "update_check.ans");
    remove(path);
    data_path(path, sizeof path, "update_check.req");
    FILE *f = fopen(path, "wb");
    if (f) fclose(f);
    g_upd_vb = psp_display_vblanks();
    update_open(f ? UPD_CHECKING : UPD_FAILED);
}

static void update_poll(void) {
    char s[sizeof g_new];
    if (read_line("update_check.ans", s, sizeof s)) {
        char path[1100];
        data_path(path, sizeof path, "update_check.ans");
        remove(path);
        take_version(s);
        update_open(g_new[0] ? UPD_AVAILABLE : !strcmp(s, "none") ? UPD_LATEST : UPD_FAILED);
    } else if (psp_display_vblanks() - g_upd_vb > 30 * 60) {
        update_open(UPD_FAILED);
    }
}

/* the values come from what the game started with, then launcher.json, then the first one (the launcher's default); once the
 * dialog has been open they stay as the player left them */
static void sd_path(char *out, size_t n) { snprintf(out, n, "%s/%s", psp_io_root(), METRO_SD_FILE); }

/* The game's bytes changed under its own OPTION reach RAM only after it has closed: on leaving, it saves its whole block to
 * SD.BIN when a byte differs from what it had on entry, and that block holds what unlock_all opened in RAM only. */
static uint8_t g_late[ES_SDBIN_N];
static uint32_t g_late_mask;

static void late_flush(void) {
    for (int i = 0; i < ES_SDBIN_N; i++) if (g_late_mask >> i & 1u) psp_write8(METRO_OPT_BYTES + (uint32_t)i, g_late[i]);
    g_late_mask = 0;
}

static void open_options(void) {
    for (int i = 0; i < ES_SDBIN_N; i++) g_orig[i] = g_late_mask >> i & 1u ? g_late[i] : psp_read8(METRO_OPT_BYTES + (uint32_t)i);
    char path[1100];
    sd_path(path, sizeof path);
    es_sdbin_open(&g_sd, path, METRO_SD_AT, METRO_SD_SIZE, g_orig);
    if (g_orig[6] == 2) g_custom = 1;
    for (int o = 0; o < NOPT; o++) if (k_opt[o].off) {      /* read at every opening; a value the list lacks shows the first */
        g_val[o] = g_orig[k_opt[o].off] < opt_n(o) ? g_orig[k_opt[o].off] : 0;
        if (!g_val_init) g_run[o] = g_val[o];
    }
    if (!g_val_init) {
        char buf[64];
        for (int o = 0; o < NOPT; o++) {
            if (k_opt[o].off) continue;
            int i = opt_find(o, g_seed[o]);
            if (i < 0 && g_root[0] && es_json_get(g_root, k_opt[o].key, buf, sizeof buf)) i = opt_find(o, buf);
            if (i < 0 && !strcmp(k_opt[o].key, "touch_haptics")) i = 2;
            /* the Network's: what the game reads, the environment included */
            if (!strcmp(k_opt[o].key, "rival_lane")) i = metro_net_opts()->rival_original;
            if (!strcmp(k_opt[o].key, "net_rtt")) i = metro_net_opts()->rtt;
            g_val[o] = g_run[o] = i < 0 ? 0 : i;
        }
        g_val_init = 1;
    }
    g_col = 0;
    select_cat(CAT_SCREEN);
    atomic_store(&g_opt_open, 1);
    psp_log("options: dialog opened at vblank %llu\n", (unsigned long long)psp_display_vblanks());
}

/* once per install (a file, since the launcher drops the keys it does not know from launcher.json): where the options went */
static void moved_note(void) {
    char path[1100];
    data_path(path, sizeof path, "options_note_seen");
    FILE *f = g_root[0] ? fopen(path, "r") : NULL;
    if (f) { fclose(f); return; }
    if (g_moved_seen || !metro_dialog_net_note(METRO_NOTE_OPTIONS)) return;
    g_moved_seen = 1;
    if (g_root[0] && (f = fopen(path, "w")) != NULL) fclose(f);
}

/* the game's bytes that changed go into its SD.BIN, only while it is still the file read at opening */
static void sd_commit(void) {
    char path[1100];
    sd_path(path, sizeof path);
    const int n = es_sdbin_commit(&g_sd, path, g_orig);
    if (n) psp_log(n > 0 ? "options: SD.BIN updated (%d byte(s))\n" : "options: SD.BIN has another size or changed, not written (%d)\n", n);
}

static void screen_hide(void) {
    atomic_store(&g_opt_open, 0);
    sd_commit();
}

/* writes the value to launcher.json and applies it when the option is live */
static void opt_set(int o, int i) {
    const opt_def *d = &k_opt[o];
    g_val[o] = i;
    if (d->off) {
        g_orig[d->off] = (uint8_t)i;
        if (atomic_load(&g_cover) == COVER_OFF) psp_write8(METRO_OPT_BYTES + (uint32_t)d->off, (uint8_t)i);
        else { g_late[d->off] = (uint8_t)i; g_late_mask |= 1u << d->off; }
        psp_log("options: game value +%d = %d\n", d->off, i);
        return;
    }
    int w = g_root[0] ? es_json_set(g_root, d->key, d->val[i]) : -1;
    /* an "off" chosen here is the player's: without the mark the launcher would take it for the old default */
    if (g_root[0] && !strcmp(d->key, "tex_pack")) es_json_set(g_root, "tex_pack_migrated", "true");
    if (g_root[0] && !strcmp(d->key, "high_fps")) es_json_set(g_root, "high_fps_migrated", "true");
    if (!strcmp(d->key, "speed")) metro_speed_respect = i;
    else if (!strcmp(d->key, "fever")) metro_fever_respect = i;
    else if (!strcmp(d->key, "score")) metro_score_respect = i;
    else if (!strcmp(d->key, "judgment")) metro_judgment = i;
    else if (!strcmp(d->key, "key_match")) metro_bs_key_strict = i;
    else if (!strcmp(d->key, "green_notes")) metro_bs_green_normal = i;
    else if (!strcmp(d->key, "video_upscale")) psp_render_video_fsr = !i;
    else if (!strcmp(d->key, "keysounds")) metro_keysounds_music = i;
    else if (!strcmp(d->key, "touch_haptics")) atomic_store(&g_touch_haptics, i);
    else if (d->cat == CAT_NETWORK) metro_net_opts_reload();
    psp_log("options: %s = %s (%s, %s)\n", d->key, d->val[i], d->live ? "live" : "after a restart", w == 0 ? "saved" : "not saved");
}

/* a restart-only option differs from what the game runs with, and something can restart it (the shell, or the launcher that waits) */
static int restart_pending(void) {
    if (!metro_shell_mode && !g_launcher_row) return 0;
    for (int o = 0; o < NOPT; o++) if (!k_opt[o].live && g_val[o] != g_run[o]) return 1;
    return 0;
}

static void restart_undo(void) {
    for (int o = 0; o < NOPT; o++) if (!k_opt[o].live && g_val[o] != g_run[o]) opt_set(o, g_run[o]);
    sd_commit();
}

static int map_write(const char *prefix, const char *action, const char *value) {
    char k[40], v[64];
    snprintf(k, sizeof k, "%s_%s", prefix, action);
    snprintf(v, sizeof v, "%s", strcmp(value, "none") ? value : "");
    if (v[0] >= 'a' && v[0] <= 'z' && !v[1]) v[0] = (char)(v[0] - 32);      /* a letter as RecompLauncher writes it */
    return es_json_set(g_root, k, v);
}

static void kb_save(void) {   /* the map is applied already */
    char spec[1100], nm[64];
    if (psp_window_get_keymap(spec, sizeof spec) != 0 || !g_root[0]) return;
    int w = es_json_set(g_root, "kbmap", spec);
    for (int i = 0; i < KB_ACTIONS; i++)
        if (psp_window_key_name(psp_window_action_name(i), nm, sizeof nm) == 0) w |= map_write("kb", psp_window_action_name(i), nm);
    psp_log("options: keymap = '%s' (%s)\n", spec, w == 0 ? "saved" : "not saved");
}

static void pad_save(void) {
    static const char *const def[PSP_PAD_ACTIONS] = { "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right", "A", "B", "X", "Y", "LB", "RB", "Start", "Back" };
    char nm[64], spec[400] = "";
    if (!g_root[0]) return;
    int w = 0;
    for (int i = 0; i < PSP_PAD_ACTIONS; i++) {
        const char *a = psp_window_action_name(i);
        if (psp_window_pad_button_name(a, nm, sizeof nm) != 0) continue;
        w |= map_write("pad", a, nm);
        const size_t o = strlen(spec);
        if (strcmp(nm, def[i])) snprintf(spec + o, sizeof spec - o, "%s%s=%s", o ? "," : "", a, nm);
    }
    w |= es_json_set(g_root, "padmap", spec);
    psp_log("options: padmap = '%s' (%s)\n", spec, w == 0 ? "saved" : "not saved");
}

/* the row's action gets this key or button; NULL: the last row, back to the default map */
static void kb_apply(const char *name) {
    if (atomic_load(&g_kb) == 2) {
        if (!name) psp_window_padmap_reset();
        else if (psp_window_set_pad_button(psp_window_action_name(g_kb_row), name) != 0) return;
        pad_save();
        return;
    }
    if (!name) psp_window_keymap_reset();
    else if (psp_window_set_key(psp_window_action_name(k_kb_order[g_kb_row]), name) != 0) { g_kb_msg = 150; return; }
    kb_save();
}

static void cap_start(void) { g_kb_cap = 600; g_kb_msg = 0; if (atomic_load(&g_kb) == 2) psp_window_pad_capture(1); else psp_window_capture(1); }
static void cap_end(void) { psp_window_capture(0); psp_window_pad_capture(0); g_kb_cap = 0; g_kb_wait = 1; }

/* "kbmap" / "padmap" hold the last resolved maps; a "kb_*" / "pad_*" entry counts only when it differs from them, because
 * RecompLauncher writes just the action the player changed (launcher/metro_keymap.from_file is the same rule).
 * Again on the title and on the list: a layout's own key ("\xC3\xA7") may only get a name once the window has the keyboard.
 * shortcut: a key the current layout lacks is dropped by the next change made in this list */
void metro_inputmap_load(const char *root) {
    char spec[1100], base[KB_ACTIONS][64], k[40], v[64];
    psp_window_set_default_key("stick_spin", "Left Shift");      /* the Black Square's stick notes; either Shift, as in DJMAX RESPECT */
    if (!root || !root[0]) { psp_window_keymap_reset(); return; }
    es_json_get(root, "kbmap", spec, (int)sizeof spec);
    const int bad = psp_window_set_keymap(spec);
    if (bad) psp_log("keymap: '%s' (%d refused)\n", spec, bad);
    for (int i = 0; i < KB_ACTIONS; i++) psp_window_key_name(psp_window_action_name(i), base[i], sizeof base[i]);
    for (int i = 0; i < KB_ACTIONS; i++) {
        snprintf(k, sizeof k, "kb_%s", psp_window_action_name(i));
        if (es_json_get(root, k, v, (int)sizeof v) && strcasecmp(*v ? v : "none", base[i]) && psp_window_set_key(psp_window_action_name(i), v) != 0)
            psp_log("keymap: %s = '%s' refused\n", k, v);
    }
    psp_window_padmap_reset();
    es_json_get(root, "padmap", spec, (int)sizeof spec);         /* "cross=B,up=Y" */
    for (char *p = spec, *next; p && *p; p = next) {
        next = strchr(p, ',');
        if (next) *next++ = 0;
        char *eq = strchr(p, '=');
        if (eq) { *eq = 0; psp_window_set_pad_button(p, eq + 1); }
    }
    for (int i = 0; i < PSP_PAD_ACTIONS; i++) psp_window_pad_button_name(psp_window_action_name(i), base[i], sizeof base[i]);
    for (int i = 0; i < PSP_PAD_ACTIONS; i++) {
        snprintf(k, sizeof k, "pad_%s", psp_window_action_name(i));
        if (es_json_get(root, k, v, (int)sizeof v) && strcasecmp(v, base[i]) && psp_window_set_pad_button(psp_window_action_name(i), v) != 0)
            psp_log("padmap: %s = '%s' refused\n", k, v);
    }
}

static int on_title(void) {
    if (psp_read32(METRO_SCENE_WORD) != METRO_SCENE_TITLE) return 0;
    const uint32_t app = psp_read32(METRO_APP_PTR);
    if (app < 0x08000000u || app >= 0x0A000000u) return 0;
    return psp_read32(app) == METRO_TITLE_CLASS && psp_read8(app + METRO_TITLE_FLAG_OFF) == 1u;
}

static uint32_t cover_start(uint32_t press) {
    g_cover_mark = psp_read32(METRO_OPTION_MARK);
    g_cover_press = press;
    g_cover_vb = psp_display_vblanks();
    atomic_store(&g_cover, COVER_ENTER);
    atomic_store(&g_on_title, 0);
    psp_log("options: opening the game's OPTION under ours at vblank %llu\n", (unsigned long long)g_cover_vb);
    return press;
}

static void open_dialog(int restart) {
    g_restart = restart;
    atomic_store(&g_sel, 1);        /* default: No */
    atomic_store(&g_open, 1);
    psp_log("exit: %s opened\n", restart ? "restart confirmation" : "confirmation");
}

static float fade_alpha(void) {
    const uint64_t vb = psp_display_vblanks() + 1;
    if (g_fade_out_vb) { const float a = (float)(vb - g_fade_out_vb) / FADE_FRAMES; return a > 1.0f ? 1.0f : a; }
    if (g_fade_in_vb && vb - g_fade_in_vb < FADE_FRAMES) return 1.0f - (float)(vb - g_fade_in_vb) / FADE_FRAMES;
    return 0.0f;
}

static void code_capture(int on) {
    if (on != g_code_cap) psp_window_capture(g_code_cap = on);
}

/* the cells: the controller's buttons, and the keyboard's keys while it is captured; CODE_KEY_* */
static int entry_input(int dir, int nd, int cf, int back) {
    const uint64_t vb = psp_display_vblanks();
    if (nd & (PAD_UP | PAD_DOWN)) g_hold_vb = vb;
    else if ((dir & (PAD_UP | PAD_DOWN)) && vb - g_hold_vb >= 20) { nd = dir; g_hold_vb = vb - 16; }   /* then every 4 */
    if (nd & PAD_UP) code_cycle(&g_entry, 1);
    if (nd & PAD_DOWN) code_cycle(&g_entry, -1);
    if (nd & PAD_LEFT) code_move(&g_entry, -1);
    if (nd & PAD_RIGHT) code_move(&g_entry, 1);
    char nm[64];
    /* shortcut: one key per read of the pad; a second one in the same frame is dropped by the window */
    int key = CODE_KEY_NONE;
    if (psp_window_capture_key(nm, sizeof nm)) {
        /* a key's name says nothing of the case: where both exist (the player name), Shift or Caps Lock give the capital */
        if (strchr(code_abc(&g_entry), 'a') && !nm[1]) {
            const int mod = SDL_GetModState();
            if (nm[0] >= 'A' && nm[0] <= 'Z' && !(mod & (KMOD_SHIFT | KMOD_CAPS))) nm[0] = (char)(nm[0] - 'A' + 'a');
            if (nm[0] == '-' && (mod & KMOD_SHIFT)) nm[0] = '_';
        }
        key = code_key(&g_entry, nm);
    }
    return back || key == CODE_KEY_BACK ? CODE_KEY_BACK : cf || key == CODE_KEY_CONFIRM ? CODE_KEY_CONFIRM : CODE_KEY_NONE;
}

static void code_input(int dir, int nd, int cf, int back) {
    const int k = entry_input(dir, nd, cf, back);
    if (k == CODE_KEY_BACK) g_menu_ans = METRO_ANSWER_CANCEL;
    else if (k == CODE_KEY_CONFIRM && code_text(&g_entry, g_typed)) g_menu_ans = METRO_ANSWER_CODE;
}

static void edit_open(int which) {
    memset(&g_entry, 0, sizeof g_entry);
    g_entry.abc = which == 1 ? NAME_ABC : SERVER_ABC;
    g_entry.n = which == 1 ? 10 : ENTRY_MAX;
    code_set(&g_entry, which == 1 ? metro_net_opts()->name : metro_net_opts()->server);
    g_edit_bad = 0;
    atomic_store(&g_edit, which);
    code_capture(1);
    psp_log("options: typing the %s\n", which == 1 ? "player name" : "own server");
}

/* OK writes a valid value and leaves; an invalid one stays on screen; Back leaves everything as it was */
static void edit_input(int dir, int nd, int cf, int back) {
    if (g_edit_bad > 0) g_edit_bad--;
    const int k = entry_input(dir, nd, cf, back), name = atomic_load(&g_edit) == 1;
    if (k == CODE_KEY_NONE) return;
    if (k == CODE_KEY_CONFIRM) {
        char v[ENTRY_MAX + 1];
        code_string(&g_entry, v);
        if (!(name ? metro_net_name_ok(v) : metro_net_server_ok(v))) { g_edit_bad = 180; return; }
        const int w = g_root[0] ? es_json_set(g_root, name ? "net_name" : "net_server", v) : -1;
        metro_net_opts_reload();
        psp_log("options: %s = %s (%s)\n", name ? "net_name" : "net_server", *v ? "set" : "empty", w == 0 ? "saved" : "not saved");   /* never the value */
    }
    atomic_store(&g_edit, 0);
    code_capture(0);
}

/* Called by psprecomp for every read of the pad; returns what the game sees. */
static uint32_t dialog_filter(uint32_t btns) {
    psp_audio_mute(metro_linkdisc_driving());   /* no sound while the menus are driven to the Link Disc title */
    if (metro_skip_opening) {   /* START, two vblanks in ten, until the opening ends (title, or save creation on an empty ms/) */
        int done = g_skip_done;
        const uint64_t vb = psp_display_vblanks();
        const uint32_t sc = psp_read32(METRO_SCENE_WORD);
        if (!done && sc != METRO_SCENE_BOOT && sc < 0x1Eu) {
            done = 1;
            if (sc == METRO_SCENE_TITLE)
                psp_log("skip: title at vblank %llu, %llu video frame(s) of the opening were drawn\n", (unsigned long long)vb, metro_mpeg_frames);
            else
                psp_log("skip: left boot (scene %u) at vblank %llu, %llu video frame(s) of the opening were drawn\n", sc, (unsigned long long)vb, metro_mpeg_frames);
        } else if (!done && vb >= 900) {
            done = 1;
            psp_log("skip: gave up at vblank %llu, no title\n", (unsigned long long)vb);
        } else if (!done && vb >= 6 && vb % 10 < 2) btns |= 0x0008u;
        if (done && !g_skip_done && sc == METRO_SCENE_TITLE && (metro_switch_enabled || metro_shell_mode)) g_fade_in_vb = vb + 1;
        g_skip_done = done;
    }
    const int esc = psp_window_take_escape() > 0;
    const int was_cal = metro_calibrate_active();
    uint32_t cal_res = metro_calibrate_filter_pad(btns, esc);
    if (metro_calibrate_active()) {
        atomic_store(&g_on_title, 0);
        g_fade_in_vb = 0;
        return cal_res;
    }
    if (was_cal) {
        hold_mask = (int)btns;
        title_reads = 0;
        prev_dir = (int)(btns & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT));
        prev_select = (btns & PAD_SELECT) != 0;
        prev_cancel = (btns & PAD_CANCEL) != 0;
        prev_confirm = (btns & PAD_CONFIRM) != 0;
        return 0;
    }
    if (metro_linkdisc_driving() && !metro_skip_active()) {   /* the menus up to the Link Disc title, under a black screen */
        title_reads = on_title() ? title_reads + 1 : 0;
        hold_mask = (int)btns;
        const uint32_t v = metro_linkdisc_drive(psp_display_vblanks(), psp_read32(METRO_SCENE_WORD), title_reads >= ARM_FRAMES, PAD_CONFIRM);
        if (!metro_linkdisc_driving()) { g_fade_in_vb = psp_display_vblanks() + 1; title_reads = 0; }
        atomic_store(&g_on_title, 0);
        return v;
    }
#ifdef METRO_LINK_SCENE_TITLE
    atomic_store(&g_on_link, metro_link_from && psp_read32(METRO_SCENE_WORD) == METRO_LINK_SCENE_TITLE);
    if (atomic_load(&g_on_link)) {   /* Cancel: back to the game it was asked from */
        if ((btns & PAD_CANCEL) && !prev_cancel && !g_fade_out_vb) {
            g_fade_target = metro_link_from == 1 ? METRO_SWITCH_CE : METRO_SWITCH_BS;
            g_fade_out_vb = psp_display_vblanks() + 1;
        }
        prev_cancel = (btns & PAD_CANCEL) != 0;
        if (g_fade_out_vb) {
            if (!g_switch_req && psp_display_vblanks() + 1 - g_fade_out_vb >= FADE_FRAMES) g_switch_req = g_fade_target;
            return 0;
        }
        return btns & ~(uint32_t)PAD_CANCEL;
    }
#endif
    const uint32_t cancel = btns & PAD_CANCEL;
    const int dir = (int)(btns & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT)), nd = dir & ~prev_dir;
    const int sel = (btns & PAD_SELECT) != 0, cf = (btns & PAD_CONFIRM) != 0 && !prev_confirm;

    if (atomic_load(&g_upd)) {            /* the update dialog: the game sees nothing */
        if (atomic_load(&g_upd) == UPD_CHECKING) update_poll();
        const int st = atomic_load(&g_upd), cancel_edge = (cancel && !prev_cancel) || esc;
        if (st == UPD_AVAILABLE && (nd & (PAD_LEFT | PAD_UP))) atomic_store(&g_sel, 0);
        if (st == UPD_AVAILABLE && (nd & (PAD_RIGHT | PAD_DOWN))) atomic_store(&g_sel, 1);
        if ((cf || cancel_edge) && (st == UPD_CHECKING || psp_display_vblanks() - g_upd_vb >= UPD_ARM_VB)) {
            const int update = cf && st == UPD_AVAILABLE && atomic_load(&g_sel) == 0;
            atomic_store(&g_upd, UPD_NONE);
            title_reads = 0;
            hold_mask = (int)btns;
            if (update) {
                psp_log("update: yes, closing the game (exit code %d)\n", METRO_EXIT_UPDATE);
                g_exit_code = METRO_EXIT_UPDATE;
                psp_window_request_close();
            }
        }
        prev_dir = dir; prev_select = sel; prev_cancel = cancel != 0; prev_confirm = (btns & PAD_CONFIRM) != 0;
        return 0;
    }

    if (atomic_load(&g_opt_open) && atomic_load(&g_edit)) {   /* typing a name or a server: the game sees nothing */
        edit_input(dir, nd, cf, (cancel && !prev_cancel) || esc);
        prev_dir = dir; prev_select = sel; prev_cancel = cancel != 0; prev_confirm = (btns & PAD_CONFIRM) != 0;
        return 0;
    }

    if (atomic_load(&g_opt_open) && atomic_load(&g_kb)) {   /* the keyboard list: the game sees nothing */
        if (g_kb_msg > 0) g_kb_msg--;
        if (g_kb_wait) {
            if (!btns) g_kb_wait = 0;
        } else if (g_kb_cap) {
            const int pad = atomic_load(&g_kb) == 2;
            char nm[64];
            if (pad ? psp_window_pad_capture_name(nm, sizeof nm) : psp_window_capture_key(nm, sizeof nm)) {
                cap_end();
                if (strcmp(nm, "Escape")) kb_apply(nm);
            } else if (pad ? esc || --g_kb_cap == 0 : cancel && !prev_cancel) cap_end();   /* no controller: Esc, or 10 s */
        } else {
            if (nd & PAD_UP) g_kb_row = (g_kb_row + KB_ROWS - 1) % KB_ROWS;
            if (nd & PAD_DOWN) g_kb_row = (g_kb_row + 1) % KB_ROWS;
            if (g_kb_row < g_kb_top) g_kb_top = g_kb_row;
            if (g_kb_row >= g_kb_top + OPT_ROWS) g_kb_top = g_kb_row - OPT_ROWS + 1;
            if (cf && g_kb_row >= LIST_ACTIONS) kb_apply(NULL);
            else if (cf) cap_start();
            else if ((sel && !prev_select) || (cancel && !prev_cancel) || esc) atomic_store(&g_kb, 0);
        }
        prev_dir = dir; prev_select = sel; prev_cancel = cancel != 0; prev_confirm = (btns & PAD_CONFIRM) != 0;
        return 0;
    }

    if (atomic_load(&g_opt_open)) {       /* the options screen: the game sees nothing */
        const int step = nd & PAD_DOWN ? 1 : nd & PAD_UP ? -1 : 0, back = (cancel && !prev_cancel) || esc;
        const int left = (nd & PAD_LEFT) != 0, enter = cf || (nd & PAD_RIGHT);
        prev_dir = dir; prev_select = sel; prev_cancel = cancel != 0; prev_confirm = (btns & PAD_CONFIRM) != 0;
        int close = 0;
        if (g_col == 0) {
            if (step) select_cat(cat_next(g_cat, step));
            if (back || (g_cat == CAT_EXIT && enter)) close = 1;
            else if (enter && g_nvis) g_col = 1;
        } else if (g_col == 1) {
            if (step) g_row = (g_row + g_nvis + step) % g_nvis;
            if (g_row < g_top) g_top = g_row;
            if (g_row >= g_top + SCREEN_ROWS) g_top = g_row - SCREEN_ROWS + 1;
            const opt_def *d = &k_opt[g_vis[g_row]];
            if (back || left) g_col = 0;
            else if (d->n > 1) { if (enter) { g_col = 2; g_vsel = g_val[g_vis[g_row]]; } }
            else if (!strcmp(d->key, "launcher")) {          /* a clean exit with its own code; only confirm */
                if (cf) {
                    psp_log("options: open the launcher (exit code %d)\n", METRO_EXIT_OPEN_LAUNCHER);
                    g_exit_code = METRO_EXIT_OPEN_LAUNCHER;
                    screen_hide();
                    psp_window_request_close();
                }
            } else if (!enter) {
            } else if (!strcmp(d->key, "calibrate_av")) {
                screen_hide();
                if (atomic_load(&g_cover)) g_cover_cal = 1;
                else metro_calibrate_open(0);
            } else if (!strcmp(d->key, "keymap") || !strcmp(d->key, "padmap")) {
                const int pad = d->key[0] == 'p';
                g_kb_row = g_kb_top = g_kb_cap = g_kb_msg = 0; g_kb_wait = 1;
                atomic_store(&g_kb, pad ? 2 : 1);
                metro_inputmap_load(g_root);
                psp_log("options: %s list opened\n", pad ? "controller" : "keyboard");
            } else if (!strcmp(d->key, "net_name") || !strcmp(d->key, "net_server")) {
                edit_open(d->key[4] == 'n' ? 1 : 2);
            } else if (!strcmp(d->key, "check_update")) {
                screen_hide();
                update_ask();
            } else if (!strcmp(d->key, "restart")) {          /* the yes/no box first */
                screen_hide();
                open_dialog(1);
            }
        } else {
            const int o = g_vis[g_row];
            if (step) g_vsel = (g_vsel + opt_n(o) + step) % opt_n(o);
            if (back || left) g_col = 1;
            else if (enter) { if (g_vsel != g_val[o]) opt_set(o, g_vsel); g_col = 1; }
        }
        if (close && restart_pending()) {                 /* restart now or undo */
            screen_hide();
            open_dialog(2);
        } else if (close) {
            psp_log("options: dialog closed at vblank %llu\n", (unsigned long long)psp_display_vblanks());
            screen_hide();
            title_reads = 0;
            hold_mask = (int)btns;
        }
        return 0;
    }
    code_capture(atomic_load(&g_menu) == METRO_MENU_CODE && !atomic_load(&g_note));   /* a note over it wants its OK */
    if (atomic_load(&g_note)) {           /* the game sees nothing */
        if (cf || (cancel && !prev_cancel) || esc) {
            atomic_store(&g_note, 0);
            title_reads = 0;
            hold_mask = (int)btns;
        }
        prev_dir = dir; prev_select = sel; prev_cancel = cancel != 0; prev_confirm = (btns & PAD_CONFIRM) != 0;
        return 0;
    }
    if (atomic_load(&g_menu)) {           /* the game sees nothing */
        const int menu = atomic_load(&g_menu), back = (cancel && !prev_cancel) || esc;
        if (!g_menu_armed) {              /* what opened the Network must be released before it can choose */
            g_menu_armed = 1;
        } else if (menu == METRO_MENU_CODE) {
            code_input(dir, nd, cf, back);
        } else if (menu == METRO_MENU_NOTICE) {
            int i = atomic_load(&g_menu_sel);
            if (nd & PAD_UP) i = 0;
            else if (nd & PAD_DOWN) i = 1;
            atomic_store(&g_menu_sel, i);
            if (back || (cf && i)) g_menu_ans = METRO_ANSWER_CANCEL;
            else if (cf) g_menu_ans = METRO_ANSWER_ACCEPT;
        } else if (menu == METRO_MENU_CHOICE || menu == METRO_MENU_ROOM) {
            const int last = menu == METRO_MENU_CHOICE ? 2 : 1;
            int i = atomic_load(&g_menu_sel);
            if ((nd & PAD_UP) && i > 0) i--;
            else if ((nd & PAD_DOWN) && i < last) i++;
            atomic_store(&g_menu_sel, i);
            if (menu == METRO_MENU_ROOM) {   /* only confirm closes it */
                if (cf) g_menu_ans = i ? METRO_ANSWER_PRIVATE : METRO_ANSWER_PUBLIC;
            } else if (back) g_menu_ans = METRO_ANSWER_CANCEL;
            else if (cf) g_menu_ans = i == 2 ? METRO_ANSWER_TYPE : i ? METRO_ANSWER_LAN : METRO_ANSWER_ONLINE;
        } else if (back) g_menu_ans = METRO_ANSWER_CANCEL;   /* connecting, or looking for the room */
        g_menu_btns = (int)btns;
        prev_dir = dir; prev_select = sel; prev_cancel = cancel != 0; prev_confirm = (btns & PAD_CONFIRM) != 0;
        return 0;
    }
    if (!atomic_load(&g_open)) {
        if (g_fade_out_vb && g_fade_target == METRO_SWITCH_RESTART) {   /* the game sees nothing while it fades */
            if (!g_switch_req && psp_display_vblanks() + 1 - g_fade_out_vb >= FADE_FRAMES) {
                g_switch_req = METRO_SWITCH_RESTART;
                psp_log("restart: asked at vblank %llu (the shell runs this edition again)\n", (unsigned long long)psp_display_vblanks());
            }
            return 0;
        }
        if (hold_mask) {                      /* just closed: hide the keys still held */
            hold_mask &= (int)btns;
            btns &= ~(uint32_t)(PAD_CANCEL | PAD_CONFIRM | PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT | PAD_SELECT);
            if (hold_mask) btns &= ~(uint32_t)hold_mask;
        }
        const int title = on_title() && g_enabled;
        if (title && !atomic_load(&g_on_title)) metro_inputmap_load(g_root);
        if (title != atomic_load(&g_on_title)) psp_log("title: %s at vblank %llu\n", title ? "shown" : "left", (unsigned long long)psp_display_vblanks());
        atomic_store(&g_on_title, title);
        title_reads = title ? title_reads + 1 : 0;
        if (title_reads >= ARM_FRAMES && g_launcher_row && !g_fade_out_vb && !getenv(UPD_SHOWN) && !managed_install()) {
            char s[sizeof g_new];          /* once a run; the launcher may still be asking, so look once a second */
            if (title_reads % 60 == ARM_FRAMES % 60 && read_line("new_version.txt", s, sizeof s)) {
                take_version(s);
                if (g_new[0]) { update_open(UPD_AVAILABLE); prev_cancel = cancel != 0; prev_dir = dir; return 0; }
            }
        }
        prev_confirm = (btns & PAD_CONFIRM) != 0;
#ifdef METRO_TITLE_ITEM_LINK
        if (!metro_switch_enabled && title && (btns & (PAD_START | PAD_CONFIRM)) && metro_linkdisc_blocked() &&
            psp_read32(psp_read32(METRO_APP_PTR) + METRO_TITLE_ITEM_OFF) == METRO_TITLE_ITEM_LINK) {
            atomic_store(&g_note, metro_linkdisc_blocked());
            psp_log("link disc: not possible here (note %d)\n", metro_linkdisc_blocked());
            prev_cancel = cancel != 0;
            return 0;
        }
#endif
        if (metro_switch_enabled && title && title_reads >= ARM_FRAMES) {   /* R on the title: the other game, both ways (the shell loads it) */
            int pick = 0;                     /* the menu's Link Disc entry opens our Link Disc (the shell swaps the game) */
#ifdef METRO_TITLE_ITEM_LINK
            if (psp_read32(psp_read32(METRO_APP_PTR) + METRO_TITLE_ITEM_OFF) == METRO_TITLE_ITEM_LINK) {
                pick = (btns & (PAD_START | PAD_CONFIRM)) != 0;
                btns &= ~(uint32_t)(PAD_START | PAD_CONFIRM);
            }
#endif
            const int r = (btns & PAD_RT) != 0;
            if (((r && !prev_sw) || pick) && !g_fade_out_vb) {
                g_fade_target = pick ? METRO_SWITCH_LINK : !strncmp(METRO_EDITION_KEY, "ce", 2) ? METRO_SWITCH_BS : METRO_SWITCH_CE;
                g_fade_out_vb = psp_display_vblanks() + 1;
            }
            prev_sw = r;
            if (g_fade_out_vb && !g_switch_req && psp_display_vblanks() + 1 - g_fade_out_vb >= FADE_FRAMES) g_switch_req = g_fade_target;
            if (g_fade_out_vb) btns = 0;   /* fading to the other game: this one sees no buttons */
            if (g_switch_req) psp_log("switch: %s asked at vblank %llu\n", g_switch_req == METRO_SWITCH_CE ? "ce" : g_switch_req == METRO_SWITCH_LINK ? "link disc" : "bs", (unsigned long long)psp_display_vblanks());
            btns &= ~(uint32_t)PAD_RT;
        }
#ifdef METRO_TITLE_ITEM_LINK
        /* OPTION is the carousel's entry before Link Disc: START or confirm on it opens our screen over the game's own
         * (cover_start; without METRO_OPTION_MARK the game never gets the button and its screen never opens) */
        const int ok = (btns & (PAD_START | PAD_CONFIRM)) != 0;
        /* SELECT, which opened the options before, takes the carousel to OPTION with the game's own left and right */
        if (title && !g_fade_out_vb) {
            const uint64_t vb = psp_display_vblanks() + 1;
            if (sel && !prev_select && title_reads >= ARM_FRAMES) { g_goto_vb = vb; g_goto_open = 0; psp_log("title: SELECT, to OPTION\n"); }
            if (METRO_OPTION_MARK && atomic_exchange(&g_opt_req, 0)) { g_goto_vb = vb; g_goto_open = 1; }
            if (g_goto_vb) {
                const uint32_t item = psp_read32(psp_read32(METRO_APP_PTR) + METRO_TITLE_ITEM_OFF);
                const int d = (((int)(METRO_TITLE_ITEM_LINK - 3u) - (int)item) / 3 + 7) % 7;   /* seven entries, wrapping */
                if (ok || cancel || (btns & (PAD_LEFT | PAD_RIGHT)) || vb - g_goto_vb > 300) g_goto_vb = 0;   /* the player's */
                else if (!d && !g_goto_open) { g_goto_vb = 0; moved_note(); }
                else if (!d) {   /* late in a turn's slot: the carousel has stopped */
                    if ((vb - g_goto_vb) % 24 >= 20) { g_goto_vb = 0; return cover_start(0x0008u); }
                }
                else if ((vb - g_goto_vb) % 24 < 4) btns |= d <= 3 ? PAD_RIGHT : PAD_LEFT;
            }
            btns &= ~(uint32_t)PAD_SELECT;
        } else g_goto_vb = 0;
        prev_select = sel;
        if (title && !g_fade_out_vb && psp_read32(psp_read32(METRO_APP_PTR) + METRO_TITLE_ITEM_OFF) == METRO_TITLE_ITEM_LINK - 3u) {
            if (ok && !prev_ok && title_reads >= ARM_FRAMES) {
                if (METRO_OPTION_MARK) { prev_ok = ok; return cover_start(btns & (PAD_START | PAD_CONFIRM)); }
                atomic_store(&g_opt_req, 1);
            }
            btns &= ~(uint32_t)(PAD_START | PAD_CONFIRM);
        }
        prev_ok = ok;
#endif
        if (atomic_exchange(&g_opt_req, 0) && title && !g_fade_out_vb) {
            open_options();
            prev_select = sel; prev_cancel = cancel != 0; prev_dir = dir;
            return 0;
        }
        if (g_launcher_row && title) {     /* L on the title: the launcher, as "Open the launcher" in the options */
            const int l = (btns & PAD_LT) != 0;
            if (title_reads >= ARM_FRAMES && l && !prev_l && !g_fade_out_vb) {
                psp_log("title: L, open the launcher (exit code %d)\n", METRO_EXIT_OPEN_LAUNCHER);
                g_exit_code = METRO_EXIT_OPEN_LAUNCHER;
                psp_window_request_close();
            }
            prev_l = l;
            btns &= ~(uint32_t)PAD_LT;
        } else prev_l = 1;                    /* a press must start on the title itself */
        if (title_reads >= ARM_FRAMES && ((cancel && !prev_cancel) || esc)) {
            open_dialog(0);
            prev_cancel = cancel != 0; prev_dir = dir;
            return btns & ~(uint32_t)PAD_CANCEL;
        }
        prev_cancel = cancel != 0; prev_dir = dir;
        return btns;
    }

    /* the yes/no box: the game sees nothing */
    int s = atomic_load(&g_sel);
    if (nd & (PAD_LEFT | PAD_UP)) s = 0;
    if (nd & (PAD_RIGHT | PAD_DOWN)) s = 1;
    atomic_store(&g_sel, s);
    const int cancel_edge = (cancel && !prev_cancel) || esc;
    prev_dir = dir; prev_confirm = (btns & PAD_CONFIRM) != 0; prev_cancel = cancel != 0;
    if (cf && s == 0) {
        psp_log("exit: yes, closing the game%s\n", g_restart ? " to restart it (exit code 76)" : "");
        atomic_store(&g_open, 0);
        if (g_restart && metro_shell_mode) {   /* in the shell: fade out, then the shell runs this edition again in the same window */
            g_fade_target = METRO_SWITCH_RESTART;
            g_fade_out_vb = psp_display_vblanks() + 1;
            return 0;
        }
        if (g_restart) g_exit_code = METRO_EXIT_RESTART;
        psp_window_request_close();
        return 0;
    }
    if ((cf && s == 1) || cancel_edge) {
        psp_log("exit: dialog closed, staying\n");
        atomic_store(&g_open, 0);
        if (g_restart == 2 && !cancel_edge) {   /* CANCEL: the restart-only changes go back to what the game runs with */
            restart_undo();
            psp_log("options: restart-only changes undone, dialog closed\n");
            g_restart = 0;
        } else if (g_restart) { g_restart = 0; atomic_store(&g_opt_open, 1); return 0; }   /* back to the options */
        title_reads = 0;                      /* wait for a steady title again */
        hold_mask = (int)btns;
    }
    return 0;
}

static uint32_t cover_filter(uint32_t btns) {
    const int st = atomic_load(&g_cover);
    if (st == COVER_OFF) return dialog_filter(btns);
    const uint64_t vb = psp_display_vblanks();
    if (st == COVER_IN) {
        const uint32_t v = dialog_filter(btns);
        if (!atomic_load(&g_opt_open) && !atomic_load(&g_open) && !atomic_load(&g_upd) && !atomic_load(&g_note) &&
            !atomic_load(&g_menu) && !g_fade_out_vb) {
            g_cover_vb = vb;
            atomic_store(&g_cover, COVER_LEAVE);
        }
        return v;
    }
    if (st != COVER_STUCK) psp_window_take_escape();   /* an Esc now must not open the quit box later */
    const int back = psp_read32(METRO_OPTION_MARK) == g_cover_mark;
    const uint64_t t = vb - g_cover_vb;
    if (st == COVER_ENTER) {
        if (!back) {
            open_options();
            atomic_store(&g_cover, COVER_IN);
            prev_dir = (int)(btns & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT));
            prev_select = (btns & PAD_SELECT) != 0;
            prev_cancel = (btns & PAD_CANCEL) != 0;
            prev_confirm = (btns & PAD_CONFIRM) != 0;
            return 0;
        }
        if (t > 120) { atomic_store(&g_cover, COVER_OFF); psp_log("options: the game's OPTION did not open\n"); }
        return t < 8 ? g_cover_press : 0;
    }
    if (st == COVER_BACK) {
        if (vb == g_cover_vb || (g_cover_vb = vb, ++g_cover_frames < COVER_BACK_FRAMES)) return 0;
    } else if (back && st != COVER_STUCK) {
        g_cover_vb = vb;
        g_cover_frames = 0;
        atomic_store(&g_cover, COVER_BACK);
        return 0;
    }
    if (st == COVER_BACK || back || psp_read32(METRO_SCENE_WORD) != METRO_SCENE_TITLE) {
        atomic_store(&g_cover, COVER_OFF);
        late_flush();
        title_reads = 0;
        hold_mask = (int)btns;
        psp_log("options: back on the title at vblank %llu\n", (unsigned long long)vb);
        if (g_cover_cal) { g_cover_cal = 0; metro_calibrate_open(0); }
        return 0;
    }
    if (st == COVER_LEAVE && t > 600) { atomic_store(&g_cover, COVER_STUCK); late_flush(); psp_log("options: the game's OPTION did not close\n"); }
    if (st == COVER_STUCK) return btns;
    return t % 24 >= 4 && t % 24 < 8 ? PAD_CANCEL : 0;   /* again until it leaves: one is ignored while it fades in */
}

/* ---- drawing ------------------------------------------------------------------------------------------------------
 * All sizes are in 480 x 272 units times the scale `S` (the overlay also runs on a larger internal frame). The look is measured
 * on the game's own question box (docs/options-dialog.md): panel 449 x 141 units, #EEEEEE, radius 6, a gold border about 1.5
 * units wide (dark at the top left, bright at the bottom right) that fades into the grey; answers on bars of 97 x 25 units whose
 * ends fade out over 23 units, red #990000, the chosen text white, the other black. */

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static void put(uint32_t *px, int w, int x, int y, float r, float g, float b, float a) {
    if (a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    const uint32_t o = px[y * w + x];
    const float orr = (float)(o & 255), og = (float)((o >> 8) & 255), ob = (float)((o >> 16) & 255);
    px[y * w + x] = 0xFF000000u | ((uint32_t)(b * a + ob * (1 - a) + 0.5f) << 16) | ((uint32_t)(g * a + og * (1 - a) + 0.5f) << 8) |
                    (uint32_t)(r * a + orr * (1 - a) + 0.5f);
}

static float sd_rrect(float x, float y, float hx, float hy, float r) {
    const float qx = fabsf(x) - (hx - r), qy = fabsf(y) - (hy - r);
    const float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0, in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
}

static void fill_rrect(uint32_t *px, int w, int h, float cx, float cy, float hx, float hy, float r, unsigned rgb, float alpha) {
    for (int y = (int)(cy - hy) - 1; y <= (int)(cy + hy) + 1; y++)
        for (int x = (int)(cx - hx) - 1; x <= (int)(cx + hx) + 1; x++) {
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            const float c = clampf(0.5f - sd_rrect((float)x + 0.5f - cx, (float)y + 0.5f - cy, hx, hy, r), 0.0f, 1.0f);
            put(px, w, x, y, (float)(rgb >> 16 & 255), (float)(rgb >> 8 & 255), (float)(rgb & 255), c * alpha);
        }
}

static void ring_rrect(uint32_t *px, int w, int h, float cx, float cy, float hx, float hy, float r, float t, unsigned rgb) {
    for (int y = (int)(cy - hy) - 2; y <= (int)(cy + hy) + 2; y++)
        for (int x = (int)(cx - hx) - 2; x <= (int)(cx + hx) + 2; x++) {
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            const float d = sd_rrect((float)x + 0.5f - cx, (float)y + 0.5f - cy, hx, hy, r);
            put(px, w, x, y, (float)(rgb >> 16 & 255), (float)(rgb >> 8 & 255), (float)(rgb & 255),
                clampf(0.5f - (fabsf(d + t * 0.5f) - t * 0.5f), 0.0f, 1.0f));
        }
}

static float scale_of(int w) { const float s = (float)w / 480.0f; return s < 1.0f ? 1.0f : s; }

/* the panel: grey inside, the gold border, anti-aliased; (cx, cy) its centre, hx / hy half sizes */
/* METRO_DIALOG_BS (the BS): the game's own box -- black, a #FF0033 frame, white text, the answer on a #FF0033 bar in black.
 * Otherwise the CE's: grey panel with a gold frame, dark text, white on a #990000 bar. */
#ifndef METRO_DIALOG_BS
#define METRO_DIALOG_BS 0
#endif
#define DLG_INK     (METRO_DIALOG_BS ? 0xFFFFFFu : 0x202020u)   /* text off the bar */
#define DLG_ON      (METRO_DIALOG_BS ? 0x000000u : 0xFFFFFFu)   /* text on the bar */
#define DLG_ACCENT  (METRO_DIALOG_BS ? 0xFF0033u : 0x990000u)   /* bar, tab pill, notes */
#define DLG_DIM     (METRO_DIALOG_BS ? 0x909090u : 0x606060u)   /* the other tabs */

static void draw_panel(uint32_t *px, int w, int h, float cx, float cy, float hx, float hy, float S) {
    if (METRO_DIALOG_BS) {
        fill_rrect(px, w, h, cx, cy, hx, hy, 0.0f, 0xFF0033, 1.0f);
        fill_rrect(px, w, h, cx, cy, hx - 2.0f * S, hy - 2.0f * S, 0.0f, 0x000000, 1.0f);
        return;
    }
    const float rr = 6.0f * S, bw = 1.5f * S;
    for (int y = (int)(cy - hy) - 2; y < (int)(cy + hy) + 2; y++)
        for (int x = (int)(cx - hx) - 2; x < (int)(cx + hx) + 2; x++) {
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            const float d = sd_rrect((float)x + 0.5f - cx, (float)y + 0.5f - cy, hx, hy, rr);
            const float cover = clampf(0.5f - d, 0.0f, 1.0f);
            if (cover <= 0.0f) continue;
            const float depth = -d;                                          /* how far inside the edge */
            const float u = clampf((((float)x - (cx - hx)) / (2 * hx) + ((float)y - (cy - hy)) / (2 * hy)) * 0.5f, 0.0f, 1.0f);
            const float gr = 176.0f + 79.0f * u, gg = 108.0f + 80.0f * u, gb = 0.0f;           /* dark gold to bright gold */
            const float in = clampf((depth - bw) / S, 0.0f, 1.0f);           /* 0 on the border, 1 inside it, over one unit */
            const float shade = 216.0f + 22.0f * in;                         /* the grey ramps up from 216 to 238 */
            const float k = clampf((depth - bw) / (S * 1.0f), 0.0f, 1.0f);
            put(px, w, x, y, gr * (1 - k) + shade * k, gg * (1 - k) + shade * k, gb * (1 - k) + shade * k, cover);
        }
}

static int g_lang;                  /* set in metro_dialog_init, as the calibration picks it */
static const char *tr(const char *en) {
    for (size_t i = 0; g_lang && i < sizeof k_dialog_text / sizeof k_dialog_text[0]; i++)
        if (!strcmp(k_dialog_text[i][0], en)) return k_dialog_text[i][g_lang];
    return en;
}
static float text_width(const char *s, int bold, float em) { return mfont_width(tr(s), bold, em); }

/* text: `em_u` is the em height in units; left edge x or centre cx, baseline y, in pixels */
static void text_at(uint32_t *px, int w, int h, const char *s, int bold, float em_u, float S, float x, float y, unsigned rgb, float a) {
    mfont_draw(px, w, h, tr(s), bold, em_u * S, x, y, rgb, a);
}
static void text_c(uint32_t *px, int w, int h, const char *s, int bold, float em_u, float S, float cx, float cy, unsigned rgb, float a) {
    const float em = em_u * S;
    text_at(px, w, h, s, bold, em_u, S, cx - text_width(s, bold, em) * 0.5f, cy + 0.357f * em, rgb, a);   /* cy is the middle of the capitals */
}

/* the red bar: solid #990000, the ends fade out over `f` units (23 on the answers of the game's box) */
static void draw_bar(uint32_t *px, int w, int h, float cx, float cy, float bw, float bh, float S, float f) {
    for (int y = (int)(cy - bh * 0.5f); y < (int)(cy + bh * 0.5f); y++)
        for (int x = (int)(cx - bw * 0.5f); x < (int)(cx + bw * 0.5f); x++) {
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            const float u = ((float)x + 0.5f - (cx - bw * 0.5f)) / S, v = bw / S - u;
            float a = 1.0f;
            if (u < f) a = u / f;
            if (v < f && v / f < a) a = v / f;
            put(px, w, x, y, (float)(DLG_ACCENT >> 16 & 255), (float)(DLG_ACCENT >> 8 & 255), (float)(DLG_ACCENT & 255), a);
        }
}

static void draw_tri(uint32_t *px, int w, int h, float cx, float cy, float r, int dir, unsigned rgb) {
    for (int y = (int)(cy - r); y <= (int)(cy + r); y++)
        for (int x = (int)(cx - r); x <= (int)(cx + r); x++) {
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            const float u = ((float)x + 0.5f - cx) * (float)dir / r, v = fabsf((float)y + 0.5f - cy) / r;
            if (u >= -1.0f && u <= 1.0f) put(px, w, x, y, (float)(rgb >> 16 & 255), (float)(rgb >> 8 & 255), (float)(rgb & 255),
                                             clampf((1.0f - u) * 0.5f - v + 0.5f, 0.0f, 1.0f));
        }
}

static void draw_yesno(uint32_t *px, int w, int h) {
    const float S = scale_of(w), cx = (float)w * 0.5f, cy = (float)h * 0.5f, top = cy - 70.5f * S;
    draw_panel(px, w, h, cx, cy, 224.5f * S, 70.5f * S, S);
    text_c(px, w, h, g_restart == 2 ? "Restart to apply the changes?" : g_restart ? "Restart the game?" : "Quit the game?", METRO_DIALOG_BS, 12.0f, S, cx, top + 48.0f * S, DLG_INK, 1.0f);
    const int sel = atomic_load(&g_sel);
    for (int k = 0; k < 2; k++) {
        const float bx = cx + (k == 0 ? -49.0f : 49.0f) * S, by = top + 111.5f * S;
        if (sel == k) draw_bar(px, w, h, bx, by, 97.0f * S, 25.0f * S, S, 23.0f);
        text_c(px, w, h, g_restart == 2 ? (k == 0 ? "RESTART" : "CANCEL") : k == 0 ? "YES" : "NO", 1, g_restart == 2 ? 14.0f : 18.0f, S, bx, by, sel == k ? DLG_ON : (METRO_DIALOG_BS ? DLG_INK : 0x101010u), 1.0f);
    }
}

static void draw_update(uint32_t *px, int w, int h) {
    const float S = scale_of(w), cx = (float)w * 0.5f, cy = (float)h * 0.5f, top = cy - 70.5f * S;
    const int st = atomic_load(&g_upd), sel = atomic_load(&g_sel), two = st == UPD_AVAILABLE;
    char title[128];
    snprintf(title, sizeof title, tr("Version %s is available"), g_new);
    const char *line = st == UPD_CHECKING ? "Checking for updates..." : st == UPD_LATEST ? "You have the latest version."
                     : st == UPD_FAILED ? "Could not check for updates." : title;
    const char *note = st == UPD_AVAILABLE ? "Downloads it, then recompiles the game (a few minutes)."
                     : st == UPD_FAILED ? "Check the internet connection." : NULL;
    draw_panel(px, w, h, cx, cy, 224.5f * S, 70.5f * S, S);
    text_c(px, w, h, line, METRO_DIALOG_BS, 12.0f, S, cx, top + (note ? 38.0f : 48.0f) * S, DLG_INK, 1.0f);
    if (note) text_c(px, w, h, note, 0, 9.0f, S, cx, top + 62.0f * S, DLG_INK, 1.0f);
    for (int k = 0; k < (two ? 2 : 1); k++) {
        const float bx = cx + (two ? (k == 0 ? -49.0f : 49.0f) : 0.0f) * S, by = top + 111.5f * S;
        const int on = !two || sel == k;
        if (on) draw_bar(px, w, h, bx, by, 97.0f * S, 25.0f * S, S, 23.0f);
        text_c(px, w, h, two ? (k == 0 ? "UPDATE" : "LATER") : st == UPD_CHECKING ? "CANCEL" : "OK", 1, 14.0f, S, bx, by,
               on ? DLG_ON : (METRO_DIALOG_BS ? DLG_INK : 0x101010u), 1.0f);
    }
}

/* the key or the button of action i, as the open list shows it */
static void list_name(int i, char *nm, size_t n) {
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;   /* SDL answers in a shared buffer; the options worker asks too */
    pthread_mutex_lock(&mu);
    if (atomic_load(&g_kb) == 2) psp_window_pad_button_name(psp_window_action_name(i), nm, n);
    else psp_window_key_name(psp_window_action_name(i), nm, n);
    if (atomic_load(&g_kb) != 2 && i == KB_ACTIONS - 1 && strstr(nm, " Shift")) snprintf(nm, n, "Shift");      /* the spin: either one */
    pthread_mutex_unlock(&mu);
}

/* a key's name, short enough for a box of the diagram */
static void box_name(const char *nm, char *out, size_t n) {
    if (!strcmp(nm, "none")) snprintf(out, n, "-");
    else if (!strncmp(nm, "Left ", 5)) snprintf(out, n, "L %s", nm + 5);
    else if (!strncmp(nm, "Right ", 6)) snprintf(out, n, "R %s", nm + 6);
    else if (!strncmp(nm, "Keypad ", 7)) snprintf(out, n, "KP %s", nm + 7);
    else if (!strcmp(nm, "Return")) snprintf(out, n, "Enter");
    else if (!strcmp(nm, "Backspace")) snprintf(out, n, "Bksp");
    else snprintf(out, n, "%s", nm);
    if (out[0] >= 'a' && out[0] <= 'z' && !out[1]) out[0] = (char)(out[0] - 32);
}

static void draw_key_map(uint32_t *px, int w, int h, float left, float top, float S) {
    /* the keys by where their lane is on the screen, as DJMAX RESPECT draws them: Track 1 to 6 left to right */
    static const struct { int act; const char *cap; float x, y, hw; } box[] = {
        { 12, "Disc L", 46, 0, 27 }, { 2, "1", 113, 0, 21 }, { 0, "2", 158, 0, 21 }, { 3, "3", 203, 0, 21 },
        { 6, "4", 249, 0, 21 }, { 7, "5", 294, 0, 21 }, { 5, "6", 339, 0, 21 }, { 13, "Disc R", 406, 0, 27 },
        { 8, "Speed -", 113, 1, 32 }, { 9, "Speed +", 182, 1, 32 }, { 4, "Fever", 270, 1, 32 }, { 10, "Pause", 339, 1, 32 } };
    for (size_t k = 0; k < sizeof box / sizeof box[0]; k++) {
        const float cx = left + box[k].x * S, cy = top + (box[k].y ? 33.0f : 10.0f) * S, hw = box[k].hw * S, hh = 6.5f * S;
        const int on = g_kb_row < KB_SHOWN && k_kb_order[g_kb_row] == box[k].act;      /* the row being set */
        char nm[64], out[64];
        list_name(box[k].act, nm, sizeof nm);
        box_name(nm, out, sizeof out);
        fill_rrect(px, w, h, cx, cy, hw, hh, 2.5f * S, on ? DLG_ACCENT : 0x303030, 1.0f);
        const float room = 2.0f * hw - 3.0f * S, tw = mfont_width(out, 0, 8.0f * S);
        text_c(px, w, h, out, 0, tw > room ? 8.0f * room / tw : 8.0f, S, cx, cy, 0xFFFFFF, 1.0f);
        text_c(px, w, h, box[k].cap, 0, 6.0f, S, cx, cy - 10.5f * S, DLG_INK, 1.0f);
    }
}

static void draw_background(uint32_t *px, int w, int h);

static void draw_keyboard(uint32_t *px, int w, int h) {
    const int pad = atomic_load(&g_kb) == 2;
    const float S = scale_of(w), cx = (float)w * 0.5f, cy = (float)h * 0.5f, pw = 452.0f * S, ph = (pad ? 160.0f : 204.0f) * S;
    const float top = cy - ph * 0.5f, left = cx - pw * 0.5f, row0 = top + (pad ? 36.0f : 80.0f) * S, rh = 16.5f * S, colv = left + 330.0f * S;
    draw_background(px, w, h);
    draw_panel(px, w, h, cx, cy, pw * 0.5f, ph * 0.5f, S);
    text_c(px, w, h, pad ? "Controller" : "Keyboard", 1, 10.0f, S, cx, top + 17.0f * S, DLG_INK, 1.0f);
    if (!pad) draw_key_map(px, w, h, left, top + 31.0f * S, S);
    for (int r = 0; r < OPT_ROWS && g_kb_top + r < KB_ROWS; r++) {
        const int vi = g_kb_top + r, on = vi == g_kb_row;
        const float ry = row0 + ((float)r + 0.5f) * rh;
        if (on) draw_bar(px, w, h, cx, ry, pw - 20.0f * S, rh - 2.0f * S, S, 6.0f);
        const unsigned col = on ? DLG_ON : DLG_INK;
        const char *lab = vi < LIST_ACTIONS ? (pad ? k_kb_act : k_kb_play)[ROW_ACTION(vi)] : pad ? "Restore default buttons" : "Restore default keys";
        text_at(px, w, h, lab, 0, 11.0f, S, left + 18.0f * S, ry + 0.357f * 11.0f * S, col, 1.0f);
        if (vi >= LIST_ACTIONS) continue;
        char nm[64];
        list_name(ROW_ACTION(vi), nm, sizeof nm);
        text_c(px, w, h, on && g_kb_cap ? "..." : nm, 0, 11.0f, S, colv + 55.0f * S, ry, col, 1.0f);
    }
    if (g_kb_top > 0) draw_tri(px, w, h, left + pw - 14.0f * S, row0 - 5.0f * S, 4.0f * S, 1, 0x909090);
    if (g_kb_top + OPT_ROWS < KB_ROWS) draw_tri(px, w, h, left + pw - 14.0f * S, row0 + (float)OPT_ROWS * rh + 5.0f * S, 4.0f * S, -1, 0x909090);
    const char *note = g_kb_msg > 0 ? "That key cannot be used." : g_kb_cap ? (pad ? "Press a button (Esc cancels)." : "Press a key (Esc cancels).") : NULL;
    if (note) text_c(px, w, h, note, 0, 9.0f, S, cx, top + ph - 15.0f * S, DLG_ACCENT, 1.0f);
}

/* ---- the screen ----: an imitation of the game's OPTION, drawn with own shapes: a column of categories, one of rows, one of
 * values; 480x272 units times S. */
#define ROW_CY(i)  (49.0f + 20.0f * (float)(i))
#define SEL_BAR    (METRO_DIALOG_BS ? 0xD00018u : 0x9DBB00u)
#define SEL_PASSED (METRO_DIALOG_BS ? 0x4A0E14u : 0x55621Au)   /* the bar of a column the cursor went past */
#define SCR_VALUE  (METRO_DIALOG_BS ? 0x8CCBEAu : 0xF2F296u)
#define SCR_NOTE   (METRO_DIALOG_BS ? 0xFFC040u : 0xFFE060u)

static void fill_box(uint32_t *px, int w, int h, float x0, float y0, float x1, float y1, unsigned rgb, float a) {
    for (int y = y0 < 0 ? 0 : (int)y0; y < (int)y1 && y < h; y++)
        for (int x = x0 < 0 ? 0 : (int)x0; x < (int)x1 && x < w; x++)
            put(px, w, x, y, (float)(rgb >> 16 & 255), (float)(rgb >> 8 & 255), (float)(rgb & 255), a);
}

/* BS: black, a grey glow and a dot pattern. CE: light grey with wave rings. Both fully opaque: the game is not seen. */
static void draw_background(uint32_t *px, int w, int h) {
    const float S = scale_of(w);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const float ux = ((float)x + 0.5f) / S, uy = ((float)y + 0.5f) / S;
            float v;
            if (METRO_DIALOG_BS) {
                const float dx = (ux - 300.0f) / 260.0f, dy = (uy - 120.0f) / 170.0f, d = 1.0f - (dx * dx + dy * dy);
                v = d > 0 ? 46.0f * d : 0.0f;
                const float gx = fmodf(ux, 16.0f) - 8.0f, gy = fmodf(uy, 16.0f) - 8.0f;
                if (gx * gx + gy * gy < 1.0f) v += 26.0f;
            } else {
                const float r = sqrtf((ux - 390.0f) * (ux - 390.0f) + (uy - 90.0f) * (uy - 90.0f));
                v = 214.0f - 0.12f * uy + 16.0f * clampf(sinf(r * 0.16f) * 3.0f - 2.0f, 0.0f, 1.0f);
            }
            const uint32_t g = (uint32_t)clampf(v, 0.0f, 255.0f);
            px[y * w + x] = 0xFF000000u | g * 0x010101u;
        }
}

/* text shrunk when it does not fit `room` units; (x, cy) its left edge and the middle of its capitals */
static void text_fit(uint32_t *px, int w, int h, const char *s, int bold, float em, float S, float x, float cy, float room, unsigned rgb, float a) {
    const float tw = text_width(s, bold, em * S);
    if (tw > room * S) em *= room * S / tw;
    text_at(px, w, h, s, bold, em, S, x * S, cy * S + 0.357f * em * S, rgb, a);
}

static void help_line(uint32_t *px, int w, int h, const char *s, float base, unsigned rgb, float S) {
    float em = 9.0f;
    const float tw = text_width(s, 0, em * S), room = 448.0f * S;
    if (tw > room) em *= room / tw;
    const float x = 468.0f * S - text_width(s, 0, em * S);
    text_at(px, w, h, s, 0, em, S, x + 0.8f * S, base * S + 0.8f * S, 0x000000, METRO_DIALOG_BS ? 0.0f : 0.55f);
    text_at(px, w, h, s, 0, em, S, x, base * S, rgb, 1.0f);
}

/* the mark on the current value: a diamond (BS) or two rings (CE) */
static void cur_mark(uint32_t *px, int w, int h, float cx, float cy, float S) {
    if (METRO_DIALOG_BS) {
        draw_tri(px, w, h, cx - 1.7f * S, cy, 2.6f * S, -1, 0xFFFFFF);
        draw_tri(px, w, h, cx + 1.7f * S, cy, 2.6f * S, 1, 0xFFFFFF);
    } else {
        ring_rrect(px, w, h, cx, cy, 4.0f * S, 4.0f * S, 4.0f * S, 0.9f * S, 0xFFFFFF);
        fill_rrect(px, w, h, cx, cy, 1.5f * S, 1.5f * S, 1.5f * S, 0xFFFFFF, 1.0f);
    }
}

/* a confirm or cancel button symbol and its word, at the footer; returns the right edge in units */
static float foot_button(uint32_t *px, int w, int h, float x, int confirm, const char *word, float S) {
    int shape = 0;
    const char face = confirm ? metro_buttons_confirm_face(&shape) : metro_buttons_cancel_face(&shape);
    const char letter[2] = { face, 0 };
    const float r = 5.0f * S, cx = x * S + r, cy = 258.0f * S;
    fill_rrect(px, w, h, cx, cy, r, r, r, 0x202020, 1.0f);
    ring_rrect(px, w, h, cx, cy, r, r, r, 0.7f * S, 0xC0C0C0);
    if (shape && face == 'o') ring_rrect(px, w, h, cx, cy, 2.4f * S, 2.4f * S, 2.4f * S, 0.8f * S, 0xFFFFFF);
    else text_c(px, w, h, letter, 1, 6.0f, S, cx, cy, 0xFFFFFF, 1.0f);
    text_at(px, w, h, word, 1, 9.0f, S, x * S + 2.0f * r + 3.0f * S, cy + 3.2f * S, 0xFFFFFF, 1.0f);
    return x + 10.0f + 3.0f + text_width(word, 1, 9.0f * S) / S + 14.0f;
}

/* what a row shows when it has no list of values, or its current one */
static void row_value(uint32_t *px, int w, int h, int o, float x, float cy, float room, unsigned rgb, float a, float S) {
    const opt_def *d = &k_opt[o];
    if (!strcmp(d->key, "calibrate_av")) {
        char avs[32];
        snprintf(avs, sizeof avs, "A:%+d V:%+d ms", metro_audio_offset_ms, metro_video_offset_ms);
        text_fit(px, w, h, avs, 0, 10.0f, S, x, cy, room, rgb, a);
    } else if (!strcmp(d->key, "net_name") || !strcmp(d->key, "net_server")) {
        const char *v = d->key[4] == 'n' ? metro_net_opts()->name : metro_net_opts()->server;
        if (!*v) { text_fit(px, w, h, d->str[0], 0, 11.0f, S, x, cy, room, rgb, a); return; }
        float em = 10.0f;                                   /* never translated */
        if (mfont_width(v, 0, em * S) > room * S) em *= room * S / mfont_width(v, 0, em * S);
        mfont_draw(px, w, h, v, 0, em * S, x * S, cy * S + 0.357f * em * S, rgb, a);
    } else if (*d->str[0]) text_fit(px, w, h, d->str[0], 0, 11.0f, S, x, cy, room, rgb, a);
}

static void draw_options(uint32_t *px, int w, int h) {
    const float S = scale_of(w);
    draw_background(px, w, h);
    /* header: two small squares, the name, a rail */
    for (int k = 0; k < 2; k++)
        fill_box(px, w, h, (6.0f + 7.0f * (float)k) * S, 9.0f * S, (11.0f + 7.0f * (float)k) * S, 14.0f * S, METRO_DIALOG_BS ? 0xE00010 : 0xE8B800, 1.0f);
    fill_box(px, w, h, 4.0f * S, 26.0f * S, (float)w, 29.0f * S, METRO_DIALOG_BS ? 0x501015 : 0x484848, 1.0f);
    text_at(px, w, h, "OPTION", 1, 15.0f, S, 24.0f * S, 21.0f * S, METRO_DIALOG_BS ? 0xFFFFFF : 0x303030, 1.0f);
    /* the columns and the footer */
    const unsigned panel = METRO_DIALOG_BS ? 0x000000 : 0x202020;
    fill_rrect(px, w, h, 62.0f * S, 122.0f * S, 60.0f * S, 89.0f * S, 4.0f * S, panel, METRO_DIALOG_BS ? 0.85f : 0.86f);
    fill_rrect(px, w, h, 217.0f * S, 122.0f * S, 93.0f * S, 89.0f * S, 4.0f * S, panel, METRO_DIALOG_BS ? 0.85f : 0.74f);
    fill_rrect(px, w, h, 395.0f * S, 122.0f * S, 80.0f * S, 89.0f * S, 4.0f * S, panel, METRO_DIALOG_BS ? 0.7f : 0.62f);
    fill_box(px, w, h, 0, 214.0f * S, (float)w, (float)h, METRO_DIALOG_BS ? 0x241A18 : 0x303030, 1.0f);

    for (int c = 0, i = 0; c < NCATS; c++) {
#ifndef METRO_NET_LIST_COUNT
        if (c == CAT_NETWORK) continue;
#endif
        const float cy = ROW_CY(i++);
        if (c == g_cat) fill_box(px, w, h, 4.0f * S, (cy - 8.5f) * S, 120.0f * S, (cy + 8.5f) * S, g_col == 0 ? SEL_BAR : SEL_PASSED, 1.0f);
        const float room = 104.0f, tw = text_width(k_cats[c], 1, 11.0f * S) / S;
        text_fit(px, w, h, k_cats[c], 1, 11.0f, S, 114.0f - (tw < room ? tw : room), cy, room, 0xFFFFFF, g_col == 0 || c == g_cat ? 1.0f : 0.5f);
    }
    for (int r = 0; r < SCREEN_ROWS && g_top + r < g_nvis; r++) {
        const int vi = g_top + r, on = g_col > 0 && vi == g_row;
        const float cy = ROW_CY(r);
        if (on) fill_box(px, w, h, 126.0f * S, (cy - 8.5f) * S, 308.0f * S, (cy + 8.5f) * S, g_col == 1 ? SEL_BAR : SEL_PASSED, 1.0f);
        text_fit(px, w, h, k_opt[g_vis[vi]].label, 0, 11.0f, S, 132.0f, cy, 170.0f, 0xFFFFFF, g_col == 1 || on ? 1.0f : 0.6f);
    }
    if (g_top > 0) draw_tri(px, w, h, 217.0f * S, 36.0f * S, 3.5f * S, 1, 0x909090);
    if (g_top + SCREEN_ROWS < g_nvis) draw_tri(px, w, h, 217.0f * S, 208.0f * S, 3.5f * S, -1, 0x909090);

    const int o = g_cat != CAT_EXIT && g_nvis ? g_vis[g_row] : -1;
    if (!g_col) {}                      /* the third column stays empty while the cursor is on the categories */
    else if (o >= 0 && k_opt[o].n == 1) row_value(px, w, h, o, 332.0f, ROW_CY(0), 138.0f, SCR_VALUE, 1.0f, S);
    else if (o >= 0) for (int v = 0; v < opt_n(o); v++) {
        const float cy = ROW_CY(v), a = g_col == 2 || (g_col == 1 && v == g_val[o]) ? 1.0f : 0.6f;
        if (g_col == 2 && v == g_vsel) fill_box(px, w, h, 318.0f * S, (cy - 8.5f) * S, 472.0f * S, (cy + 8.5f) * S, SEL_BAR, 1.0f);
        const char *t = k_opt[o].str[v];
        const unsigned col = g_col == 2 && v == g_vsel ? 0xFFFFFF : SCR_VALUE;
        if (!strcmp(t, "\xE2\x97\x8B")) ring_rrect(px, w, h, 337.0f * S, cy * S, 3.6f * S, 3.6f * S, 3.6f * S, 0.9f * S, col);   /* no such glyph */
        else text_fit(px, w, h, t, 0, strcmp(t, "\xC3\x97") ? 11.0f : 16.0f, S, 332.0f, cy, 138.0f, col, a);
        if (v == g_val[o]) {
            cur_mark(px, w, h, 325.0f * S, cy * S, S);
            fill_box(px, w, h, 332.0f * S, (cy + 8.0f) * S, 466.0f * S, (cy + 9.0f) * S, METRO_DIALOG_BS ? 0xE00010 : 0xF2F296, a);
        }
    }

    /* help: the category's, the game option's; for the others only what a choice costs */
    const char *help = g_col == 0 ? k_cat_help[g_cat] : o >= 0 ? k_opt[o].help : NULL;
    unsigned help_rgb = 0xE0E0E0;
    if (g_col > 0 && o >= 0) {
        if (k_opt[o].off == 0xB && (g_col == 2 ? g_vsel : g_val[o]) == 0) { help = "Progress will not be saved."; help_rgb = SCR_NOTE; }
        else if (!strcmp(k_opt[o].key, "launcher")) help = "The game closes and the launcher opens it again.";
        else if (!k_opt[o].live && !help) { help = "Takes effect after restarting the game."; help_rgb = SCR_NOTE; }
    }
    if (help) help_line(px, w, h, help, 232.0f, help_rgb, S);
    if (g_col > 0 && o >= 0 && !k_opt[o].live && k_opt[o].help) help_line(px, w, h, "Takes effect after restarting the game.", 244.0f, SCR_NOTE, S);
    foot_button(px, w, h, foot_button(px, w, h, 134.0f, 1, "OK", S), 0, "Back", S);
}

/* METRO_TITLE_TEXT_TOPLEFT (an edition with a dark title, the BS): the version and the hint under it in the top left corner,
 * white on a dark shadow, as in the Portable 3; otherwise the bottom corners with dark text on a white halo (the CE). */
#ifndef METRO_TITLE_TEXT_TOPLEFT
#define METRO_TITLE_TEXT_TOPLEFT 0
#endif
/* the SELECT symbol follows the button style (buttons.c): a pill with the word for PlayStation and the keyboard, the View
 * button (two squares) for Xbox, the minus for Nintendo; own shapes. Draws with the left edge at x, centred on cy; returns its width. */
static float draw_select_symbol(uint32_t *px, int w, int h, float x, float cy, float S) {
    const int st = metro_buttons_effective_style();
    if (st == METRO_BTN_XBOX || st == METRO_BTN_STEAMDECK || st == METRO_BTN_NINTENDO) {
        const float r = 4.6f * S, cx = x + r;
        fill_rrect(px, w, h, cx, cy, r, r, r, 0x303030, 1.0f);
        ring_rrect(px, w, h, cx, cy, r, r, r, 0.6f * S, 0xB0B0B0);
        if (st == METRO_BTN_NINTENDO) fill_rrect(px, w, h, cx, cy, 2.0f * S, 0.45f * S, 0.2f * S, 0xFFFFFF, 1.0f);
        else {
            ring_rrect(px, w, h, cx - 0.9f * S, cy + 0.9f * S, 1.5f * S, 1.5f * S, 0.2f * S, 0.55f * S, 0xFFFFFF);
            ring_rrect(px, w, h, cx + 0.9f * S, cy - 0.9f * S, 1.5f * S, 1.5f * S, 0.2f * S, 0.55f * S, 0xFFFFFF);
        }
        return 2.0f * r;
    }
    const char *word = st == METRO_BTN_KEYBOARD ? "BKSP" : "SELECT";
    const float tw = mfont_width(word, 1, 5.2f * S), pw = tw + 6.0f * S;
    fill_rrect(px, w, h, x + pw * 0.5f, cy, pw * 0.5f, 4.5f * S, 4.5f * S, 0x585858, 1.0f);
    ring_rrect(px, w, h, x + pw * 0.5f, cy, pw * 0.5f, 4.5f * S, 4.5f * S, 0.5f * S, 0xB0B0B0);
    text_c(px, w, h, word, 1, 5.2f, S, x + pw * 0.5f, cy, 0xFFFFFF, 1.0f);
    return pw;
}

static float symbol_width(float S) {
    const int st = metro_buttons_effective_style();
    if (st == METRO_BTN_XBOX || st == METRO_BTN_STEAMDECK || st == METRO_BTN_NINTENDO) return 9.2f * S;
    return mfont_width(st == METRO_BTN_KEYBOARD ? "BKSP" : "SELECT", 1, 5.2f * S) + 6.0f * S;
}

static float pill_width(const char *lab, float S);
static void draw_pill(uint32_t *px, int w, int h, float x, float cy, const char *lab, float S);
static const char *shoulder(int right) {      /* the name on the controller in use */
    const int st = metro_buttons_effective_style();
    if (st == METRO_BTN_PLAYSTATION || st == METRO_BTN_STEAMDECK) return right ? "R1" : "L1";
    if (st == METRO_BTN_XBOX) return right ? "RB" : "LB";
    if (st == METRO_BTN_KEYBOARD) return right ? "R SHIFT" : "L SHIFT";
    return right ? "R" : "L";
}
static void draw_title_extras(uint32_t *px, int w, int h) {
    const float S = scale_of(w), em = 9.0f;
    const int top = METRO_TITLE_TEXT_TOPLEFT;
    const float base = (top ? 26.0f : g_launcher_row ? 244.0f : 265.0f) * S;     /* the launcher line goes right below this one */
    const unsigned ink = top ? 0xFFFFFF : 0x2A2A2A, halo = top ? 0x000000 : 0xFFFFFF;
    const char *pre = "Press", *post = "for options";
    const float x0 = 6.0f * S, gap = 2.5f * S;
    for (int pass = 0; pass < 2; pass++) {          /* 0: the halo, one pixel down-right, 1: the text */
        const float o = pass ? 0.0f : S * 0.6f;
        const unsigned col = pass ? ink : halo;
        const float a = pass ? 1.0f : 0.85f;
        float x = x0 + o;
        text_at(px, w, h, pre, 0, em, S, x, base + o, col, a);
        x += text_width(pre, 0, em * S) + gap;
        const float sw = pass ? draw_select_symbol(px, w, h, x - o, base - 3.2f * S, S) : symbol_width(S);
        x += sw + gap;
        text_at(px, w, h, post, 0, em, S, x, base + o, col, a);
        if (g_launcher_row) {
            const float lb = base + 13.0f * S;
            const char *l = shoulder(0);
            x = x0 + o;
            text_at(px, w, h, pre, 0, em, S, x, lb + o, col, a);
            x += text_width(pre, 0, em * S) + gap;
            if (pass) draw_pill(px, w, h, x, lb - 3.2f * S, l, S);
            text_at(px, w, h, "to go to launcher", 0, em, S, x + pill_width(l, S) + gap, lb + o, col, a);
        }
    }
    char v[32];
    snprintf(v, sizeof v, "%s", EMOTIONALSENSE_METRO_VERSION);
    const float vx = x0, vb = top ? 13.0f * S : base - 11.0f * S;   /* the CE: bottom left, above the SELECT hint */
    for (int pass = 0; pass < 2; pass++) {
        const float o = pass ? 0.0f : S * 0.6f;
        text_at(px, w, h, v, 0, em, S, vx + o, vb + o, pass ? ink : halo, pass ? 1.0f : 0.85f);
    }
}

/* a shoulder button: width, and drawing with the left edge at x, centred on cy */
static float pill_width(const char *lab, float S) { return mfont_width(lab, 1, 5.2f * S) + 6.0f * S; }
static void draw_pill(uint32_t *px, int w, int h, float x, float cy, const char *lab, float S) {
    const float pw = pill_width(lab, S);
    fill_rrect(px, w, h, x + pw * 0.5f, cy, pw * 0.5f, 4.5f * S, 4.5f * S, 0x585858, 1.0f);
    ring_rrect(px, w, h, x + pw * 0.5f, cy, pw * 0.5f, 4.5f * S, 4.5f * S, 0.5f * S, 0xB0B0B0);
    text_c(px, w, h, lab, 1, 5.2f, S, x + pw * 0.5f, cy, 0xFFFFFF, 1.0f);
}

/* "[R] Black Square" in the CE (bottom right), "[R] Clazziquai Edition" in the BS (top right), when the shell can switch; the symbol follows --buttons */
static void draw_switch_hint(uint32_t *px, int w, int h) {
    const float S = scale_of(w), em = 9.0f;
    const int top = METRO_TITLE_TEXT_TOPLEFT, self_ce = !strncmp(METRO_EDITION_KEY, "ce", 2);
    const unsigned ink = top ? 0xFFFFFF : 0x2A2A2A, halo = top ? 0x000000 : 0xFFFFFF;
    const char *name = self_ce ? "Black Square" : "Clazziquai Edition";
    const char *r = shoulder(1);
    const float base = (top ? 13.0f : 265.0f) * S, gap = 2.5f * S;
    const float x0 = (float)w - 6.0f * S - text_width(name, 0, em * S) - gap - pill_width(r, S);
    for (int pass = 0; pass < 2; pass++) {
        const float o = pass ? 0.0f : S * 0.6f, a = pass ? 1.0f : 0.85f;
        const unsigned col = pass ? ink : halo;
        if (pass) draw_pill(px, w, h, x0, base - 3.2f * S, r, S);
        text_at(px, w, h, name, 0, em, S, x0 + pill_width(r, S) + gap + o, base + o, col, a);
    }
}

/* the Link Disc title, reached from a menu entry: how to leave it */
static void draw_back_hint(uint32_t *px, int w, int h) {
    const float S = scale_of(w), em = 9.0f, gap = 2.5f * S, r = 4.6f * S;
    int shape = 0;
    const char face = metro_buttons_cancel_face(&shape);
    const char letter[2] = { face, 0 };
    const float x0 = 6.0f * S, base = 265.0f * S, cy = base - 3.2f * S;
    for (int pass = 0; pass < 2; pass++) {
        const float o = pass ? 0.0f : S * 0.6f;
        const unsigned col = pass ? 0xFFFFFF : 0x000000;
        const float a = pass ? 1.0f : 0.85f;
        float x = x0 + o;
        text_at(px, w, h, "Press", 0, em, S, x, base + o, col, a);
        x += text_width("Press", 0, em * S) + gap;
        if (pass) {
            fill_rrect(px, w, h, x - o + r, cy, r, r, r, 0x303030, 1.0f);
            ring_rrect(px, w, h, x - o + r, cy, r, r, r, 0.6f * S, 0xB0B0B0);
            if (shape && face == 'o') ring_rrect(px, w, h, x - o + r, cy, 2.2f * S, 2.2f * S, 2.2f * S, 0.7f * S, 0xFFFFFF);
            else text_c(px, w, h, letter, 1, 5.6f, S, x - o + r, cy, 0xFFFFFF, 1.0f);
        }
        x += 2.0f * r + gap;
        text_at(px, w, h, "to go back", 0, em, S, x, base + o, col, a);
    }
}

/* from METRO_NOTE_SONGS on: two lines each */
static const char *const k_net_note[][2] = {
    { "This room uses different songs:", "Link Charts" },
    { "This room uses different songs:", METRO_MS_TPA_NAME },
    { "This room uses different songs:", "Link Charts, " METRO_MS_TPA_NAME },
    { "This room uses another version of the game.", "Use the same version on both." },
    { "The match ended because", "you left the game." },
    { "No server is configured.", NULL },
    { "The server did not answer.", "Try again or use the local network." },
    { "The connection to the server was lost.", NULL },
    { "The server is full.", "Try again later." },
    { "The server uses another version.", "Update the game." },
    { "No local network was found.", NULL },
    { "No room has this code.", "Check it with your friend." },
    { "The room is busy.", "Try again later." },
    { "Too many wrong codes.", "Wait a minute and try again." },
    { "This code is for another game.", NULL },
    { "This room is on another server.", NULL },
    { "The options are now in OPTION.", "Confirm on OPTION to open them." },
};

int metro_dialog_net_note(int note) {
    int none = 0;
    return atomic_compare_exchange_strong(&g_note, &none, note);
}

void metro_dialog_net_menu(int state) {
    const int was = atomic_exchange(&g_menu, state);
    if (state == was) return;
    g_menu_ans = METRO_ANSWER_NONE;
    if (!was) { g_menu_armed = 0; atomic_store(&g_menu_sel, 0); memset(&g_entry, 0, sizeof g_entry); }
    static int choice;   /* the line to go back to after the notice, which opens on OK */
    if (state == METRO_MENU_NOTICE) choice = atomic_exchange(&g_menu_sel, 0);
    else if (was == METRO_MENU_NOTICE) atomic_store(&g_menu_sel, choice);
    if (state != METRO_MENU_CODE) code_capture(0);
    if (!state) hold_mask = g_menu_btns;   /* hide the keys still held */
}

int metro_dialog_net_answer(void) {
    const int a = g_menu_ans;
    g_menu_ans = METRO_ANSWER_NONE;
    return a;
}

const char *metro_dialog_net_typed(void) { return g_typed; }

/* the cells, the current one on the red bar; the room code's in two groups of five */
static void draw_entry(uint32_t *px, int w, int h, float S, float cx, float y) {
    const int n = code_cells(&g_entry), room = !g_entry.n;
    const float step = n > 10 ? 20.0f : 30.0f;
    for (int i = 0; i < n; i++) {
        const float x = cx + (room ? (float)(i - 5) * 30.0f + (i < 5 ? 5.0f : 25.0f)   /* 20 units between the groups */
                                   : ((float)i - (float)(n - 1) * 0.5f) * step) * S;
        const int on = g_entry.pos == i;
        const char one[2] = { g_entry.c[i] ? g_entry.c[i] : '_', 0 };
        const char *letter = g_entry.c[i] == ' ' ? "\xC2\xB7" : one;   /* a typed space: a middle dot */
        if (on) draw_bar(px, w, h, x, y, (step - 2.0f) * S, 26.0f * S, S, 4.0f);
        text_c(px, w, h, letter, 1, n > 10 ? 14.0f : 18.0f, S, x, y, on ? DLG_ON : DLG_INK, 1.0f);
    }
}

static void draw_edit(uint32_t *px, int w, int h) {
    const float S = scale_of(w), cx = (float)w * 0.5f, cy = (float)h * 0.5f, top = cy - 70.5f * S;
    const int name = atomic_load(&g_edit) == 1;
    draw_panel(px, w, h, cx, cy, 224.5f * S, 70.5f * S, S);
    text_c(px, w, h, name ? "Player name" : "Own server", METRO_DIALOG_BS, 12.0f, S, cx, top + 30.0f * S, DLG_INK, 1.0f);
    draw_entry(px, w, h, S, cx, top + 75.0f * S);
    const char *note = g_edit_bad ? (name ? "Not a valid name." : "Not a valid address.")
                                  : name ? "Empty: the name of your profile." : "IP:port. Empty: the server list.";
    text_c(px, w, h, note, 0, 9.0f, S, cx, top + 118.0f * S, g_edit_bad ? DLG_ACCENT : DLG_DIM, 1.0f);
}

static void draw_menu(uint32_t *px, int w, int h) {
    const float S = scale_of(w), cx = (float)w * 0.5f, cy = (float)h * 0.5f, top = cy - 70.5f * S;
    draw_panel(px, w, h, cx, cy, 224.5f * S, 70.5f * S, S);
    const int menu = atomic_load(&g_menu);
    if (menu == METRO_MENU_CONNECTING || menu == METRO_MENU_SEARCH) {
        text_c(px, w, h, menu == METRO_MENU_SEARCH ? "Looking for the room..." : "Connecting to the server...", METRO_DIALOG_BS, 12.0f, S, cx, cy, DLG_INK, 1.0f);
        return;
    }
    if (menu == METRO_MENU_CODE) {
        text_c(px, w, h, "Enter the room code", METRO_DIALOG_BS, 12.0f, S, cx, top + 34.0f * S, DLG_INK, 1.0f);
        draw_entry(px, w, h, S, cx, top + 88.0f * S);
        return;
    }
    if (menu == METRO_MENU_NOTICE) {
        const char *dest = metro_net_opts_dest();
        const int own = strcmp(dest, "list") != 0;
        text_c(px, w, h, "Your IP address is visible", METRO_DIALOG_BS, 12.0f, S, cx, top + 24.0f * S, DLG_INK, 1.0f);
        text_c(px, w, h, own ? "to the server." : "to the servers.", METRO_DIALOG_BS, 12.0f, S, cx, top + 41.0f * S, DLG_INK, 1.0f);
        text_c(px, w, h, own ? dest : "Servers from the official list.", 0, 9.0f, S, cx, top + 61.0f * S, DLG_DIM, 1.0f);
        for (int i = 0; i < 2; i++) {
            const float y = top + (87.0f + 29.0f * (float)i) * S;
            const int on = atomic_load(&g_menu_sel) == i;
            if (on) draw_bar(px, w, h, cx, y, 190.0f * S, 25.0f * S, S, 23.0f);
            text_c(px, w, h, i ? "Back" : "OK", 1, 14.0f, S, cx, y, on ? DLG_ON : DLG_INK, 1.0f);
        }
        return;
    }
    const int room = menu == METRO_MENU_ROOM;
    text_c(px, w, h, room ? "Who can join this room?" : "How do you want to play?", METRO_DIALOG_BS, 12.0f, S, cx, top + 34.0f * S, DLG_INK, 1.0f);
    static const char *const lines[2][3] = { { "Online", "Local network", "Enter a code" }, { "Public: anyone", "Private: only with the code" } };
    const char *const *line = lines[room];
    for (int i = 0; i < (room ? 2 : 3); i++) {
        const float y = top + (room ? 76.0f + 33.0f * (float)i : 63.0f + 29.0f * (float)i) * S;
        const int on = atomic_load(&g_menu_sel) == i;
        if (on) draw_bar(px, w, h, cx, y, 190.0f * S, 25.0f * S, S, 23.0f);
        text_c(px, w, h, line[i], 1, 14.0f, S, cx, y, on ? DLG_ON : DLG_INK, 1.0f);
    }
}

void metro_dialog_net_code(const char *code) {
    static int shown;
    char text[sizeof g_code_text] = "";
    if (code && strlen(code) == 10) snprintf(text, sizeof text, "%.5s-%s", code, code + 5);
    else if (code) snprintf(text, sizeof text, "%s", code);
    if (!strcmp(text, atomic_load(&g_code) ? g_code_text : "")) return;
    atomic_store(&g_code, 0);
    memcpy(g_code_text, text, sizeof text);
    if (text[0]) atomic_store(&g_code, ++shown);
}

/* white text with a dark halo on four sides, over whatever the game drew */
static void text_halo(uint32_t *px, int w, int h, const char *s, int bold, float em, float S, float x, float base) {
    for (int pass = 0; pass < 5; pass++) {
        const float o = pass == 4 ? 0.0f : S * 0.7f;
        text_at(px, w, h, s, bold, em, S, x + (pass & 1 ? o : -o), base + (pass & 2 ? o : -o), pass == 4 ? 0xFFFFFF : 0x000000, 1.0f);
    }
}

void metro_dialog_net_disc(int on) { atomic_store(&g_disc_note, on != 0); }

/* at the bottom, where the Clazziquai Edition's room has nothing to read (the Black Square never shows it) */
static void draw_disc_note(uint32_t *px, int w, int h) {
    static const char *const t = "No Link Disc charts: one player has no Black Square.";
    const float S = scale_of(w), em = 9.0f;
    text_halo(px, w, h, t, 0, em, S, (float)w - 6.0f * S - text_width(t, 0, em * S), 29.0f * S);   /* top right, under the response time */
}

void metro_dialog_net_rtt(int ms) { atomic_store(&g_rtt_ms, ms < 0 ? ms : ms > 999 ? 1000 : ms); }

/* the corner the room code uses: it is only there while nobody is in the room, this only with a rival */
static void draw_rtt(uint32_t *px, int w, int h, int ms) {
    const float S = scale_of(w), em = 10.0f;
    char s[16];
    if (ms < 0) snprintf(s, sizeof s, "-- ms");
    else snprintf(s, sizeof s, ms > 999 ? "999+ ms" : "%d ms", ms);
    text_halo(px, w, h, s, 1, em, S, METRO_DIALOG_BS ? 6.0f * S : (float)w - 6.0f * S - text_width(s, 1, em * S),
              METRO_DIALOG_BS ? (float)h - 6.0f * S : 16.0f * S);
}

/* in a corner the waiting screen leaves free: top right, and bottom left in the Black Square */
static void draw_code(uint32_t *px, int w, int h) {
    const float S = scale_of(w), em = 10.0f;
    const float label = text_width("Room code:", METRO_DIALOG_BS, em * S), gap = 4.0f * S;
    const float x0 = METRO_DIALOG_BS ? 6.0f * S : (float)w - 6.0f * S - label - gap - text_width(g_code_text, 1, em * S);
    const float base = METRO_DIALOG_BS ? (float)h - 6.0f * S : 16.0f * S;
    text_halo(px, w, h, "Room code:", METRO_DIALOG_BS, em, S, x0, base);
    text_halo(px, w, h, g_code_text, 1, em, S, x0 + label + gap, base);
}

static void draw_note(uint32_t *px, int w, int h) {
    const float S = scale_of(w), cx = (float)w * 0.5f, cy = (float)h * 0.5f, top = cy - 70.5f * S;
    const unsigned ink = DLG_INK;
    draw_panel(px, w, h, cx, cy, 224.5f * S, 70.5f * S, S);
    const int note = atomic_load(&g_note);
    if (note >= METRO_NOTE_SONGS) {
        const char *const *two = k_net_note[note - METRO_NOTE_SONGS];
        text_c(px, w, h, two[0], METRO_DIALOG_BS, 11.0f, S, cx, top + (two[1] ? 40.0f : 48.0f) * S, ink, 1.0f);
        if (two[1]) text_c(px, w, h, two[1], METRO_DIALOG_BS, 11.0f, S, cx, top + 57.0f * S, ink, 1.0f);
    } else if (note == 2) {
        text_c(px, w, h, "To play Link Disc, open the Black Square", METRO_DIALOG_BS, 11.0f, S, cx, top + 40.0f * S, ink, 1.0f);
        text_c(px, w, h, "and choose Link Disc in its menu.", METRO_DIALOG_BS, 11.0f, S, cx, top + 57.0f * S, ink, 1.0f);
    } else
        text_c(px, w, h, "Link Disc needs both games.", METRO_DIALOG_BS, 12.0f, S, cx, top + 48.0f * S, ink, 1.0f);
    draw_bar(px, w, h, cx, top + 111.5f * S, 97.0f * S, 25.0f * S, S, 23.0f);
    text_c(px, w, h, "OK", 1, 18.0f, S, cx, top + 111.5f * S, DLG_ON, 1.0f);
}

/* ---- the options screen off the present thread -------------------------------------------------------------------
 * Drawing the whole screen takes tens of ms and stalled the presented frames at every key press, so a worker draws it into
 * a back buffer while the present thread keeps copying the previous one. dialog_gen (present thread, before the overlay)
 * asks for the redraw and swaps, so both overlay passes of a frame see the same picture. The first frame, and a caller
 * with no generation function, draw in place. Only the screens that cover the whole frame come here (not the text entry). */
static void draw_screen(uint32_t *px, int w, int h) {
    if (atomic_load(&g_kb)) draw_keyboard(px, w, h);
    else draw_options(px, w, h);
}

static uint32_t *g_front, *g_back;
static uint64_t g_front_hash, g_back_hash, g_opt_hash, g_bg_serial;
static int g_bg_w, g_bg_h, g_front_ok, g_bg_live;      /* present thread only (w, h are read by the worker while it owns the back) */
static atomic_int g_bg_state;                          /* 0 idle, 1 the worker owns the back buffer, 2 it is drawn */
static atomic_int g_bg_quit;
static pthread_t g_bg_th;
static int g_bg_started;
static pthread_mutex_t g_bg_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_bg_cv = PTHREAD_COND_INITIALIZER;

static void *opt_worker(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_bg_mu);
        while (atomic_load(&g_bg_state) != 1 && !atomic_load(&g_bg_quit)) pthread_cond_wait(&g_bg_cv, &g_bg_mu);
        pthread_mutex_unlock(&g_bg_mu);
        if (atomic_load(&g_bg_quit)) return NULL;
        draw_screen(g_back, g_bg_w, g_bg_h);
        atomic_store(&g_bg_state, 2);
    }
}

/* takes a finished picture and asks for the next; returns the number of the one in front */
static uint64_t opt_bg_step(uint64_t hash) {
    g_bg_live = 1;
    g_opt_hash = hash;
    if (atomic_load(&g_bg_state) == 2) {
        uint32_t *t = g_front; g_front = g_back; g_back = t;
        g_front_hash = g_back_hash;
        g_bg_serial++;
        atomic_store(&g_bg_state, 0);
    }
    if (g_front_ok && g_front_hash != hash && atomic_load(&g_bg_state) == 0) {
        if (!g_bg_started) {
            if (pthread_create(&g_bg_th, NULL, opt_worker, NULL) != 0) { g_front_ok = g_bg_live = 0; return g_bg_serial; }
            g_bg_started = 1;
        }
        g_back_hash = hash;
        pthread_mutex_lock(&g_bg_mu);
        atomic_store(&g_bg_state, 1);
        pthread_cond_signal(&g_bg_cv);
        pthread_mutex_unlock(&g_bg_mu);
    }
    return g_bg_serial;
}

static void opt_screen(uint32_t *px, int w, int h) {
    const size_t len = (size_t)w * (size_t)h * 4u;
    if (!g_bg_live || !g_front_ok || w != g_bg_w || h != g_bg_h) {
        if (!g_bg_live || atomic_load(&g_bg_state) == 1) { draw_screen(px, w, h); return; }
        if (w != g_bg_w || h != g_bg_h) {
            free(g_front); free(g_back);
            g_front = malloc(len); g_back = malloc(len);
            g_bg_w = g_bg_h = 0;
            if (!g_front || !g_back) { draw_screen(px, w, h); return; }
            g_bg_w = w; g_bg_h = h;
        }
        draw_screen(g_front, w, h);
        g_front_hash = g_opt_hash; g_front_ok = 1;
        atomic_store(&g_bg_state, 0);                  /* a finished back buffer is older than this */
    }
    memcpy(px, g_front, len);
}

/* Before the shell unloads the game's library: the worker must not outlive its code. The present thread has stopped. */
void metro_dialog_shutdown(void) {
    if (g_bg_started) {
        pthread_mutex_lock(&g_bg_mu);
        atomic_store(&g_bg_quit, 1);
        pthread_cond_signal(&g_bg_cv);
        pthread_mutex_unlock(&g_bg_mu);
        pthread_join(g_bg_th, NULL);
        g_bg_started = 0;
    }
    free(g_front); free(g_back);
    g_front = g_back = NULL;
    g_bg_w = g_bg_h = g_front_ok = g_bg_live = 0;
    atomic_store(&g_bg_quit, 0);
    atomic_store(&g_bg_state, 0);
}

static int dialog_draw(uint32_t *px, int w, int h) {
    if (metro_calibrate_active()) return 0;
    if (metro_skip_active() || metro_linkdisc_driving()) {   /* the opening, and the menus on the way to the Link Disc, are never seen */
        memset(px, 0, (size_t)w * (size_t)h * 4u);
        if (metro_linkdisc_driving()) {
            const float S = scale_of(w);
            text_c(px, w, h, "Linking discs...", 0, 11.0f, S, (float)w * 0.5f, (float)h * 0.5f, 0xFFFFFF, 1.0f);
        }
        return 1;
    }
    if (atomic_load(&g_upd)) { draw_update(px, w, h); return 1; }
    if (atomic_load(&g_opt_open)) { if (atomic_load(&g_edit)) draw_edit(px, w, h); else opt_screen(px, w, h); return 1; }
    if (atomic_load(&g_open)) { draw_yesno(px, w, h); return 1; }
    if (atomic_load(&g_note)) { draw_note(px, w, h); return 1; }
    if (atomic_load(&g_menu)) { draw_menu(px, w, h); return 1; }
    if (atomic_load(&g_on_title)) { draw_title_extras(px, w, h); if (metro_switch_enabled) draw_switch_hint(px, w, h); return 1; }
    if (atomic_load(&g_on_link)) { draw_back_hint(px, w, h); return 1; }
    const int code = atomic_load(&g_code), ms = atomic_load(&g_rtt_ms);
    const int disc = atomic_load(&g_disc_note);
    if (code) draw_code(px, w, h);
    if (ms != METRO_RTT_HIDDEN) draw_rtt(px, w, h, ms);
    if (disc) draw_disc_note(px, w, h);
    return code || ms != METRO_RTT_HIDDEN || disc;
}

static int dialog_overlay(uint32_t *px, int w, int h) {
    if (metro_calibrate_active()) return 0;
    const int st = atomic_load(&g_cover), covered = st != COVER_OFF && st != COVER_STUCK;
    if (covered && (!atomic_load(&g_opt_open) || atomic_load(&g_edit)))   /* the options screen fills the frame by itself */
        for (size_t i = 0, n = (size_t)w * (size_t)h; i < n; i++) px[i] = 0xFF000000u;
    const int drew = dialog_draw(px, w, h) || covered;
    const float a = metro_skip_active() ? 0.0f : fade_alpha();
    if (a <= 0.0f) return drew;
    const uint32_t k = (uint32_t)((1.0f - a) * 256.0f);
    for (size_t i = 0, n = (size_t)w * (size_t)h; i < n; i++) {   /* the whole frame darkened, text included */
        const uint32_t p = px[i];
        px[i] = 0xFF000000u | (((p & 0xFF00FFu) * k >> 8) & 0xFF00FFu) | (((p & 0x00FF00u) * k >> 8) & 0x00FF00u);
    }
    return 1;
}

/* a number that changes with everything the drawing reads (psp_window_set_overlay_gen); 0 while there is nothing to draw */
static uint64_t mix(uint64_t h, uint64_t v) { return (h ^ v) * 1099511628211ull; }
static uint64_t dialog_gen_base(void);
static uint64_t dialog_gen(void) {
    if (metro_calibrate_active()) return 0;
    const float a = metro_skip_active() ? 0.0f : fade_alpha();
    uint64_t g = dialog_gen_base();
    const int st = atomic_load(&g_cover);
    if (st != COVER_OFF && st != COVER_STUCK) g = mix(g ? g : 0x57D7ull, (uint64_t)st) | 1u;
    return a > 0.0f ? mix(g ? g : 0xFADEull, (uint64_t)(a * 255.0f)) | 1u : g;
}
static uint64_t dialog_gen_base(void) {
    if (metro_calibrate_active()) return 0;
    if (metro_skip_active()) return 0x5C1F5C1Full;
    if (metro_linkdisc_driving()) return 0x11FC11FCull;
    const int upd = atomic_load(&g_upd), opt = atomic_load(&g_opt_open);
    if (!opt || atomic_load(&g_edit)) g_front_ok = 0;   /* text entry changes what the hash does not cover (name, server) */
    if (!upd && !opt && atomic_load(&g_note)) return 0x107E0000ull | (uint64_t)atomic_load(&g_note);
    if (!upd && !opt && atomic_load(&g_menu)) {
        uint64_t m = 0x3E700000ull | (uint64_t)atomic_load(&g_menu) << 4 | (uint64_t)atomic_load(&g_menu_sel) << 1;
        for (int i = 0; atomic_load(&g_menu) == METRO_MENU_CODE && i < CODE_CELLS; i++) m = mix(m, (uint64_t)(unsigned char)g_entry.c[i] << 4 | (uint64_t)g_entry.pos);
        return m | 1u;
    }
    if (!upd && !opt && atomic_load(&g_on_link)) return mix(0x11FCull, (uint64_t)(unsigned)metro_buttons_effective_style() << 1 | (uint64_t)metro_buttons_swap_now()) | 1u;
    if (upd) return 0x0DA7E000ull | (uint64_t)atomic_load(&g_upd) << 4 | (uint64_t)atomic_load(&g_sel) << 1 | 1u;
    const int open = atomic_load(&g_open), title = atomic_load(&g_on_title);
    if (!opt && !open && !title) {
        const int code = atomic_load(&g_code), ms = atomic_load(&g_rtt_ms);
        const int disc = atomic_load(&g_disc_note);
        if (ms != METRO_RTT_HIDDEN || disc) return mix(mix(0x277ull, (uint64_t)(unsigned)code << 32 | (uint64_t)(unsigned)(ms + 3)), (uint64_t)disc) | 1u;
        return code ? 0xC0DE0000ull | (uint64_t)code << 1 | 1u : 0;
    }
    uint64_t h = mix(14695981039346656037ull, (uint64_t)opt | (uint64_t)open << 1 | (uint64_t)title << 2);
    if (opt) {
        h = mix(h, (uint64_t)(unsigned)g_row | (uint64_t)(unsigned)g_top << 16 | (uint64_t)(unsigned)g_cat << 32 | (uint64_t)g_launcher_row << 40);
        h = mix(h, (uint64_t)(unsigned)g_col | (uint64_t)(unsigned)g_vsel << 8 | (uint64_t)g_custom << 16);
        h = mix(h, (uint64_t)(unsigned)metro_buttons_effective_style() << 1 | (uint64_t)metro_buttons_swap_now());
        for (int o = 0; o < NOPT; o++) h = mix(h, (uint64_t)(unsigned)g_val[o]);
        if (atomic_load(&g_edit)) {
            h = mix(h, (uint64_t)atomic_load(&g_edit) << 16 | (uint64_t)g_entry.pos << 1 | (uint64_t)(g_edit_bad > 0));
            for (int i = 0; i < code_cells(&g_entry); i++) h = mix(h, (unsigned char)g_entry.c[i]);
        }
        if (atomic_load(&g_kb)) {
            h = mix(h, 1u | (uint64_t)(unsigned)g_kb_row << 1 | (uint64_t)(unsigned)g_kb_top << 9 | (uint64_t)(g_kb_cap > 0) << 17 | (uint64_t)(g_kb_msg > 0) << 18 | (uint64_t)atomic_load(&g_kb) << 19);
            for (int i = 0; i < LIST_ACTIONS; i++) {
                char nm[64];
                list_name(ROW_ACTION(i), nm, sizeof nm);
                for (const char *c = nm; *c; c++) h = mix(h, (unsigned char)*c);
            }
        }
        if (!atomic_load(&g_edit)) return mix(0x0B6ull, opt_bg_step(h)) | 1u;   /* changes when the worker's picture does */
    } else if (open) h = mix(h, (uint64_t)atomic_load(&g_sel) | (uint64_t)g_restart << 1);
    else h = mix(h, (uint64_t)(unsigned)metro_buttons_effective_style());
    return h | 1u;
}

void metro_dialog_init(const char *root) {
    /* A second run in the same library (SHELL_NO_DLCLOSE, Android reuse) must start with a clean dialog. */
    g_skip_done = 0; g_switch_req = 0;
    g_fade_out_vb = g_fade_in_vb = 0; g_fade_target = 0;
    atomic_store(&g_open, 0); atomic_store(&g_sel, 1); atomic_store(&g_opt_open, 0); atomic_store(&g_opt_req, 0); atomic_store(&g_on_title, 0); atomic_store(&g_on_link, 0); atomic_store(&g_note, 0);
    atomic_store(&g_menu, 0); atomic_store(&g_menu_sel, 0); g_menu_ans = g_menu_armed = g_menu_btns = 0;
    g_code_cap = 0; g_typed[0] = 0; memset(&g_entry, 0, sizeof g_entry);
    atomic_store(&g_code, 0); atomic_store(&g_rtt_ms, METRO_RTT_HIDDEN); atomic_store(&g_disc_note, 0);
    atomic_store(&g_edit, 0); g_edit_bad = 0;
    atomic_store(&g_kb, 0); g_kb_row = g_kb_top = g_kb_cap = g_kb_msg = g_kb_wait = 0;
    psp_window_capture(0); psp_window_pad_capture(0);
    atomic_store(&g_cover, COVER_OFF); g_cover_cal = g_goto_open = 0; g_late_mask = 0;
    g_restart = 0; g_enabled = 1; g_col = g_cat = g_row = g_top = g_vsel = g_custom = 0; g_nvis = 0; memset(g_vis, 0, sizeof g_vis);
    g_launcher_row = 0;
    memset(g_val, 0, sizeof g_val); memset(g_run, 0, sizeof g_run); memset(g_seed, 0, sizeof g_seed);
    g_val_init = 0; g_exit_code = 0;
    g_new[0] = 0; atomic_store(&g_upd, UPD_NONE);
    title_reads = 0; prev_cancel = 0; prev_dir = 0; prev_confirm = 0; prev_select = 0; prev_ok = 0; hold_mask = 0; prev_sw = 0; prev_l = 1; g_goto_vb = 0; g_moved_seen = 0;
    snprintf(g_root, sizeof g_root, "%s", root ? root : "");
    g_lang = metro_ui_lang(g_root);
#ifdef __ANDROID__
    {
        char hbuf[64] = "";
        const char *hv = getenv("EMOTIONALSENSE_METRO_TOUCH_HAPTICS");
        if ((!hv || !*hv) && g_root[0] && es_json_get(g_root, "touch_haptics", hbuf, sizeof hbuf)) hv = hbuf;
        int lvl = 2;
        if (hv && !strcmp(hv, "off")) lvl = 0;
        else if (hv && !strcmp(hv, "low")) lvl = 1;
        else if (hv && !strcmp(hv, "high")) lvl = 3;
        atomic_store(&g_touch_haptics, lvl);
        static const char *const k_hnames[4] = { "off", "low", "medium", "high" };
        metro_dialog_seed("touch_haptics", k_hnames[lvl]);
    }
#endif
    const char *e = getenv("EMOTIONALSENSE_METRO_EXIT_DIALOG");
    if (e && !strcmp(e, "0")) g_enabled = 0;
    { const char *b = getenv("EMOTIONALSENSE_LAUNCHER_BACK"); g_launcher_row = b && !strcmp(b, "1"); }
    psp_ctrl_set_filter(cover_filter);
    metro_overlay_add(dialog_overlay, dialog_gen);
    psp_log("dialog: %s, launcher rows %s\n", g_enabled ? "on" : "off", g_launcher_row ? "on" : "off");
}
#else /* edition without the options box (needs the title scene object) */
void metro_dialog_init(const char *root) { (void)root; }
void metro_dialog_shutdown(void) {}
void metro_dialog_seed(const char *key, const char *val) { (void)key; (void)val; }
int metro_dialog_exit_code(void) { return 0; }
int metro_dialog_on_title(void) { return 0; }
int metro_dialog_active(void) { return 0; }
int metro_dialog_touch_haptics(void) { return 2; }
void metro_dialog_request_options(void) {}
int metro_dialog_net_note(int note) { (void)note; return 0; }
void metro_dialog_net_menu(int state) { (void)state; }
void metro_dialog_net_code(const char *code) { (void)code; }
void metro_dialog_net_rtt(int ms) { (void)ms; }
void metro_dialog_net_disc(int on) { (void)on; }
int metro_dialog_net_answer(void) { return METRO_ANSWER_LAN; }   /* no window in this build: the local network */
const char *metro_dialog_net_typed(void) { return ""; }
#endif
