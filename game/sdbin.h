/* The game's own OPTION values: a block of bytes inside SD.BIN, written back in place (the options screen). */
#ifndef ES_SDBIN_H
#define ES_SDBIN_H
#include <stdint.h>
#define ES_SDBIN_N 12

typedef struct {
    long at, size;               /* where the block is in the file; the file's size at open, 0: no file, -1: not the save */
    uint8_t file[ES_SDBIN_N];    /* the block in the file then */
    uint8_t ram[ES_SDBIN_N];     /* the game's block then */
} es_sdbin;

/* A file of another size than `size` is not the edition's save: it is never written. */
void es_sdbin_open(es_sdbin *s, const char *path, long at, long size, const uint8_t ram[ES_SDBIN_N]);
/* Writes the bytes of `now` that differ from the block at open. Returns how many; -1 refused (nothing written) because
 * the file has another size or is not the one read at open. No file: 0. */
int es_sdbin_commit(es_sdbin *s, const char *path, const uint8_t now[ES_SDBIN_N]);
#endif
