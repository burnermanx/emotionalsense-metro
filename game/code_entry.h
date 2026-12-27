/* code_entry.h -- the ten cells where a room code is typed (game/dialog.c). Pure, so tests/test_code_entry.c can drive it. */
#ifndef METRO_CODE_ENTRY_H
#define METRO_CODE_ENTRY_H

#include <string.h>

#define CODE_CELLS 10
static const char k_code_abc[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";   /* the server's alphabet: no 0, 1, I, O */

typedef struct { char c[CODE_CELLS]; int pos; } code_entry;   /* 0: empty cell */
enum { CODE_KEY_NONE, CODE_KEY_CONFIRM, CODE_KEY_BACK };

/* up and down: empty is one more letter of the cycle, so the controller can erase */
static inline void code_cycle(code_entry *e, int step) {
    const int n = (int)sizeof k_code_abc;   /* the letters and the empty one */
    int v = e->c[e->pos] ? (int)(strchr(k_code_abc, e->c[e->pos]) - k_code_abc) + 1 : 0;
    v = (v + step + n) % n;
    e->c[e->pos] = v ? k_code_abc[v - 1] : 0;
}

static inline void code_move(code_entry *e, int d) {
    const int p = e->pos + d;
    if (p >= 0 && p < CODE_CELLS) e->pos = p;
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
        if (!strncmp(name, "Keypad ", 7)) name += 7;
        if (strlen(name) != 1) return CODE_KEY_NONE;
        const char ch = *name >= 'a' && *name <= 'z' ? (char)(*name - 'a' + 'A') : *name;
        if (strchr(k_code_abc, ch)) {
            e->c[e->pos] = ch;
            code_move(e, 1);
        }
    }
    return CODE_KEY_NONE;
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
