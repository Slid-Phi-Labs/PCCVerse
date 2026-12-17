/* TRUSTREAM — C port of trustream.py (reference tile pipeline). Same frame format:
 * [tag:1][tile_len:u16 LE][payload], 4 KiB tiles, ZERO -> MATH -> (PHRASE reserved) -> STORE.
 * AGPL-3.0-or-later or a written commercial grant, as the Python reference. */
#ifndef TRUSTREAM_H
#define TRUSTREAM_H
#include <stddef.h>
#include <stdint.h>
#define TS_TILE 4096
enum { TS_ZERO=0x00, TS_MATH=0x01, TS_PHRASE=0x02, TS_STORE=0x03 };
/* Worst case output size for n input bytes. */
size_t ts_bound(size_t n);
/* Encode into out (at least ts_bound(n) bytes). Returns bytes written. */
size_t ts_encode(const uint8_t *in, size_t n, uint8_t *out);
/* Decode. Returns bytes written to *out (malloc'd), or a negative error:
 * -1 truncated/corrupt, -2 PHRASE tile (reserved, as the Python reference raises). */
long ts_decode(const uint8_t *in, size_t n, uint8_t **out);
#endif
