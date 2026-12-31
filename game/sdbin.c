#include "sdbin.h"

#include <stdio.h>
#include <string.h>

static long block(FILE *f, long at, uint8_t out[ES_SDBIN_N]) {      /* the file's size, and the block; 0 when too short */
    if (fseek(f, 0, SEEK_END) != 0) return 0;
    const long size = ftell(f);
    if (size < at + ES_SDBIN_N || fseek(f, at, SEEK_SET) != 0 || fread(out, 1, ES_SDBIN_N, f) != ES_SDBIN_N) return 0;
    return size;
}

void es_sdbin_open(es_sdbin *s, const char *path, long at, long size, const uint8_t ram[ES_SDBIN_N]) {
    memcpy(s->ram, ram, ES_SDBIN_N);
    s->at = at;
    s->size = 0;
    FILE *f = path && path[0] ? fopen(path, "rb") : NULL;
    if (!f) return;
    s->size = block(f, at, s->file) == size ? size : -1;
    fclose(f);
}

int es_sdbin_commit(es_sdbin *s, const char *path, const uint8_t now[ES_SDBIN_N]) {
    if (!s->size || !memcmp(now, s->ram, ES_SDBIN_N)) return 0;
    if (s->size < 0) return -1;
    FILE *f = fopen(path, "r+b");
    if (!f) return -1;
    uint8_t cur[ES_SDBIN_N];
    int n = block(f, s->at, cur) == s->size && !memcmp(cur, s->file, ES_SDBIN_N) ? 0 : -1;
    for (int i = 0; n >= 0 && i < ES_SDBIN_N; i++) {
        if (now[i] == s->ram[i]) continue;
        if (fseek(f, s->at + i, SEEK_SET) != 0 || fputc(now[i], f) == EOF) { n = -1; break; }
        s->file[i] = s->ram[i] = now[i];
        n++;
    }
    if (fclose(f) != 0) n = -1;
    return n;
}
