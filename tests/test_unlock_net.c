/* The Network's temporary unlock: what it opens it locks again, records written meanwhile and states the game changed stay. */
#include "unlock_net.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define N 20u
#define XOR 0x67u

static uint8_t tab[N * 10], map[(N + 7) / 8];

static void set(unsigned i, unsigned state, unsigned rec) { tab[i * 10] = (uint8_t)(((rec << 2) | state) ^ XOR); }
static unsigned state(unsigned i) { return (tab[i * 10] ^ XOR) & 3u; }
static unsigned rec(unsigned i) { return (uint8_t)(tab[i * 10] ^ XOR) >> 2; }
static uint32_t force(void) { return unlock_net_force(tab, N, 10, XOR, map); }
static uint32_t restore(void) { return unlock_net_restore(tab, N, 10, XOR, map); }

int main(void) {
    for (unsigned i = 0; i < N; i++) set(i, i < 3 ? 2 : i == 3 ? 1 : 0, i);
    uint8_t before[sizeof tab];
    memcpy(before, tab, sizeof tab);

    assert(force() == N - 4);
    for (unsigned i = 0; i < N; i++) assert(state(i) && rec(i) == i);
    assert(force() == 0);
    assert(restore() == N - 4);
    assert(!memcmp(tab, before, sizeof tab));
    assert(restore() == 0);

    force();
    set(5, 2, 33);             /* a record written in the middle */
    tab[5 * 10 + 4] = 0x5A;
    set(6, 1, 6);              /* the game changed the state */
    assert(restore() == N - 5);
    assert(state(5) == 0 && rec(5) == 33 && tab[5 * 10 + 4] == 0x5A);
    assert(state(6) == 1);

    /* a save in the middle: restore, write, force again -- what is written is locked */
    memcpy(tab, before, sizeof tab);
    force();
    restore();
    uint8_t saved[sizeof tab];
    memcpy(saved, tab, sizeof tab);
    assert(force() == N - 4 && !memcmp(saved, before, sizeof tab));
    restore();

    for (unsigned i = 0; i < N; i++) set(i, 2, i);   /* unlock_all on: nothing to undo */
    assert(force() == 0 && restore() == 0);

    puts("unlock_net: ok");
    return 0;
}
