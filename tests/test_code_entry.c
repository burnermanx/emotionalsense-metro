/* The room code cells: typing, erasing, the controller's cycle and what may be confirmed. */
#include "code_entry.h"

#include <assert.h>
#include <stdio.h>

static void keys(code_entry *e, const char *s) {
    for (; *s; s++) { const char name[2] = { *s, 0 }; assert(code_key(e, name) == CODE_KEY_NONE); }
}

int main(void) {
    code_entry e = { { 0 }, 0 };
    char t[CODE_CELLS + 1];
    keys(&e, "ab01io#c");   /* lower case goes up; 0 1 i o and others are ignored */
    assert(e.pos == 3 && !code_text(&e, t) && !t[0]);
    keys(&e, "def");
    assert(code_text(&e, t) == 6 && !strcmp(t, "ABCDEF"));
    code_key(&e, "Keypad 2");
    assert(!code_text(&e, t));   /* 7 letters */
    code_key(&e, "Backspace");
    assert(code_text(&e, t) == 6);
    keys(&e, "ghjk");
    assert(code_text(&e, t) == 10 && !strcmp(t, "ABCDEFGHJK") && e.pos == 9);
    code_key(&e, "Backspace");   /* on the last cell: it goes first */
    assert(e.pos == 9 && !e.c[9]);
    e.pos = 1;
    e.c[6] = e.c[7] = e.c[8] = 0;
    code_cycle(&e, 1);
    assert(e.c[1] == 'C');
    e.c[1] = 0;
    assert(!code_text(&e, t));   /* a hole */
    code_cycle(&e, 1);
    assert(e.c[1] == '2');
    code_cycle(&e, -1);
    assert(!e.c[1]);
    code_cycle(&e, -1);
    assert(e.c[1] == 'Z');
    code_cycle(&e, 1);
    assert(!e.c[1]);
    code_move(&e, -5);
    assert(e.pos == 1);
    assert(code_key(&e, "Return") == CODE_KEY_CONFIRM && code_key(&e, "Escape") == CODE_KEY_BACK && code_key(&e, "F1") == CODE_KEY_NONE);
    puts("code_entry OK");
    return 0;
}
