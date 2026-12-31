/* dialog.h -- the host's dialogs on the title screen (Round 23, docs/options-dialog.md): cancel / Esc asks "Quit the game?",
 * OPTION in the title's carousel opens the options screen. Drawn by the host over the frame; texts are Noto Sans. */
#ifndef METRO_DIALOG_H
#define METRO_DIALOG_H

#include <stdint.h>

/* registers the pad filter and the overlay; `root` is the data folder (launcher.json lives there) */
void metro_dialog_init(const char *root);
void metro_dialog_shutdown(void);   /* library mode, after the runtime stopped: ends the options worker */
const char *metro_dialog_root(void);   /* the folder of launcher.json; "" without one */
/* launcher.json's keyboard and controller maps, given to the window (after it opens: a key's name is read with the player's layout) */
void metro_inputmap_load(const char *root);
/* what the host started with for an option of the dialog ("speed", "buttons", ...): the first thing the dialog shows */
void metro_dialog_seed(const char *key, const char *val);
/* the process exit code the host leaves with: 0, or the launcher's "open me" / "restart" codes (75 / 76) */
int metro_dialog_exit_code(void);
/* 1 when on the title screen proper (with no host dialog open); request opening the options dialog from UI/touch */
int metro_dialog_on_title(void);
int metro_dialog_active(void);
int metro_dialog_touch_haptics(void);
void metro_dialog_request_options(void);

/* The box with one OK button, for the Network mode. 1 when shown; 0 when another one is already open. */
enum { METRO_NOTE_SONGS = 3, METRO_NOTE_VERSION = 6, METRO_NOTE_LEFT,
       METRO_NOTE_NO_SERVER, METRO_NOTE_NO_ANSWER, METRO_NOTE_LOST, METRO_NOTE_FULL, METRO_NOTE_SERVER_VERSION, METRO_NOTE_NO_LAN,
       METRO_NOTE_CODE_ABSENT, METRO_NOTE_CODE_BUSY, METRO_NOTE_CODE_TRIES, METRO_NOTE_CODE_EDITION, METRO_NOTE_CODE_ELSEWHERE, METRO_NOTE_OPTIONS };   /* SONGS + NET_RULE_* that differ - 1 */
int metro_dialog_net_note(int note);
/* the connection window of the network mode (net_adhoc.c): the state to show, and what the player pressed since the last call */
enum { METRO_MENU_CLOSED, METRO_MENU_CHOICE, METRO_MENU_CONNECTING, METRO_MENU_ROOM,
       METRO_MENU_CODE, METRO_MENU_SEARCH, METRO_MENU_NOTICE };
/* ROOM: who can join ours; CODE: typing a room's code; SEARCH: looking for it; NOTICE: who will see your IP address */
enum { METRO_ANSWER_NONE, METRO_ANSWER_LAN, METRO_ANSWER_ONLINE, METRO_ANSWER_CANCEL, METRO_ANSWER_PUBLIC, METRO_ANSWER_PRIVATE,
       METRO_ANSWER_TYPE, METRO_ANSWER_CODE, METRO_ANSWER_ACCEPT };
/* TYPE: "Enter a code" was chosen; CODE: one was typed; ACCEPT: of the notice */
void metro_dialog_net_menu(int state);
int metro_dialog_net_answer(void);
/* what was typed, after METRO_ANSWER_CODE */
const char *metro_dialog_net_typed(void);
/* the banner of a private room with nobody in it; NULL or "": none */
void metro_dialog_net_code(const char *code);
/* "NN ms" in a corner: the response time to the rival; -1: "-- ms" */
#define METRO_RTT_HIDDEN (-2)
void metro_dialog_net_rtt(int ms);
/* the line that says the room has no Link Disc charts */
void metro_dialog_net_disc(int on);

/* The shell (shell/, round 37): on the title screen L asks for the Clazziquai Edition and R for the Black Square, when the shell turned it on
 * (both editions prepared, both saves there). metro_switch_request() is 0 (none), or the METRO_SWITCH_* asked; the host loop then returns. */
extern int metro_switch_enabled;
#define METRO_SWITCH_CE 1
#define METRO_SWITCH_BS 2
#define METRO_SWITCH_LINK 4      /* L held and R: the Link Disc */
extern int metro_link_from;      /* shell_api.link_from of this run */
#define METRO_SWITCH_RESTART 3   /* "Restart the game" inside the shell: the shell loads this edition again (same window) */
extern int metro_shell_mode;   /* 1: running as a library under the shell */
int metro_switch_request(void);
/* The shell asks for the opening to be skipped: START is pulsed until the title scene shows, with a deadline (about 15 s of vblanks). */
extern int metro_skip_opening;
int metro_skip_active(void);   /* skipping and the title not yet shown: the frame is black and the movie sound off */
extern unsigned long long metro_mpeg_frames;

#define METRO_EXIT_OPEN_LAUNCHER 75     /* = launcher/metro_config.py GAME_EXIT_OPEN_LAUNCHER */
#define METRO_EXIT_RESTART       76     /* = launcher/metro_config.py GAME_EXIT_RESTART */
#define METRO_EXIT_UPDATE        77     /* = launcher/metro_config.py GAME_EXIT_UPDATE */

#endif
