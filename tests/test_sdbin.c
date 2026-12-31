/* The write-back of the OPTION bytes into SD.BIN: only the changed bytes, and nothing when the file is not the one read. */
#include "sdbin.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define P "test_sdbin.tmp"
#define AT 16
static void put(const uint8_t *d, size_t n) { FILE *f = fopen(P, "wb"); assert(f); assert(fwrite(d, 1, n, f) == n); fclose(f); }
static void get(uint8_t *d, size_t n) { FILE *f = fopen(P, "rb"); assert(f); assert(fread(d, 1, n, f) == n); assert(fgetc(f) == EOF); fclose(f); }

int main(void) {
    uint8_t file[48], out[48], ram[ES_SDBIN_N], now[ES_SDBIN_N];
    for (int i = 0; i < 48; i++) file[i] = (uint8_t)(i + 1);
    es_sdbin s;
    put(file, 48);
    memcpy(ram, file + AT, sizeof ram); ram[6] = 99;     /* the game's RAM differs from the file in a byte nobody changes */
    es_sdbin_open(&s, P, AT, 48, ram);
    memcpy(now, ram, sizeof now);
    assert(es_sdbin_commit(&s, P, now) == 0);
    now[1] = 0; now[11] = 2;
    assert(es_sdbin_commit(&s, P, now) == 2);
    get(out, 48);
    file[AT + 1] = 0; file[AT + 11] = 2;
    assert(!memcmp(out, file, 48));                      /* byte 6 kept the file's value */
    now[1] = 1;                                          /* a second commit in the same opening */
    assert(es_sdbin_commit(&s, P, now) == 1);
    file[AT + 1] = 1;
    file[AT + 2] = 77; put(file, 48);                    /* someone else wrote the file */
    now[1] = 2;
    assert(es_sdbin_commit(&s, P, now) == -1);
    get(out, 48); assert(!memcmp(out, file, 48));
    es_sdbin_open(&s, P, AT, 48, ram);
    put(file, 47);                                       /* another size since the opening */
    assert(es_sdbin_commit(&s, P, now) == -1);
    get(out, 47); assert(!memcmp(out, file, 47));
    es_sdbin_open(&s, P, AT, 48, ram);                   /* not the expected size: never written */
    assert(es_sdbin_commit(&s, P, now) == -1);
    get(out, 47); assert(!memcmp(out, file, 47));
    remove(P);
    es_sdbin_open(&s, P, AT, 48, ram);                   /* no file: nothing is created */
    assert(es_sdbin_commit(&s, P, now) == 0);
    assert(!fopen(P, "rb"));
    puts("sdbin: ok");
    return 0;
}
