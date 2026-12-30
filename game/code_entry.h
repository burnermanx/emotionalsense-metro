/* code_entry.h -- the cells where a room code, a player name or a server is typed (game/dialog.c). Pure, so tests/test_code_entry.c
 * can drive it. A zeroed entry is the room code's: CODE_CELLS cells of its alphabet. */
#ifndef METRO_CODE_ENTRY_H
#define METRO_CODE_ENTRY_H

#include <string.h>

#define CODE_CELLS 10
#define ENTRY_MAX 21   /* "255.255.255.255:65535" */
static const char k_code_abc[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";   /* the server's alphabet: no 0, 1, I, O */
#define NAME_ABC "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_."
#define SERVER_ABC "0123456789.:"

typedef struct { char c[ENTRY_MAX]; int pos; const char *abc; int n; } code_entry;   /* 0: empty cell; abc NULL, n 0: the room code's */

static inline const char *code_abc(const code_entry *e) { return e->abc ? e->abc : k_code_abc; }
static inline int code_cells(const code_entry *e) { return e->n ? e->n : CODE_CELLS; }
enum { CODE_KEY_NONE, CODE_KEY_CONFIRM, CODE_KEY_BACK };

/* up and down: empty is one more letter of the cycle, so the controller can erase */
static inline void code_cycle(code_entry *e, int step) {
    const char *abc = code_abc(e);
    const int n = (int)strlen(abc) + 1;   /* the letters and the empty one */
    int v = e->c[e->pos] ? (int)(strchr(abc, e->c[e->pos]) - abc) + 1 : 0;
    v = (v + step + n) % n;
    e->c[e->pos] = v ? abc[v - 1] : 0;
}

static inline void code_move(code_entry *e, int d) {
    const int p = e->pos + d;
    if (p >= 0 && p < code_cells(e)) e->pos = p;
}

/* a key by its SDL name; what is not in the alphabet is ignored */
static inline int code_key(code_entry *e, const char *name) {
    if (!strcmp(name, "Return") || !strcmp(name, "Keypad Enter")) return CODE_KEY_CONFIRM;
    if (!strcmp(name, "Escape")) return CODE_KEY_BACK;
    if (!strcmp(name, "Left")) code_move(e, -1);
    else if (!strcmp(name, "Right")) code_move(e, 1);
    else if (!strcmp(name, "Up")) code_cycle(e, 1);
    else if (!strcmp(name, "Down")) code_cycle(e, -1);
    else if (!strcmp(name, "Backspace")) {
        if (!e->c[e->pos]) code_move(e, -1);
        e->c[e->pos] = 0;
    } else {
        const char *abc = code_abc(e);
        if (!strncmp(name, "Keypad ", 7)) name += 7;
        if (!strcmp(name, "Space")) name = " ";
        if (strlen(name) != 1) return CODE_KEY_NONE;
        char ch = *name;
        if (ch == ';' && strchr(abc, ':')) ch = ':';
        if (ch >= 'a' && ch <= 'z' && !strchr(abc, ch)) ch = (char)(ch - 'a' + 'A');
        if (strchr(abc, ch)) {
            e->c[e->pos] = ch;
            code_move(e, 1);
        }
    }
    return CODE_KEY_NONE;
}

/* the cells filled with a text; what is not in the alphabet or does not fit is left out */
static inline void code_set(code_entry *e, const char *s) {
    int i = 0;
    memset(e->c, 0, sizeof e->c);
    for (; *s && i < code_cells(e); s++)
        if (strchr(code_abc(e), *s)) e->c[i++] = *s;
    e->pos = i < code_cells(e) ? i : i - 1;
}

/* a free text: up to the last filled cell, holes are spaces, no spaces at the end */
static inline void code_string(const code_entry *e, char out[ENTRY_MAX + 1]) {
    int n = 0;
    for (int i = 0; i < code_cells(e); i++) {
        out[i] = e->c[i] ? e->c[i] : ' ';
        if (out[i] != ' ') n = i + 1;
    }
    out[n] = 0;
}

/* 6 or 10 letters in a row from the first cell, nothing after: their number and the text; anything else: 0 */
static inline int code_text(const code_entry *e, char out[CODE_CELLS + 1]) {
    int n = 0;
    while (n < CODE_CELLS && e->c[n]) n++;
    for (int i = n; i < CODE_CELLS; i++)
        if (e->c[i]) n = 0;
    if (n != 6 && n != CODE_CELLS) n = 0;
    memcpy(out, e->c, (size_t)n);
    out[n] = 0;
    return n;
}

#endif
