/* Blackjack v4 — C port of blackjack-compression index.js (v1.5.1). Same stream formats.
 * GNU GPLv3, Slid Phi Labs (same license as the JS library). */
#ifndef BLACKJACK_H
#define BLACKJACK_H
#include <stddef.h>
#include <stdint.h>
/* Integer series. Literal values (first value and large jumps) must be >= 0.
 * Returns length of malloc'd *out, or -1 on error. */
long bj_compress(const int64_t *x, size_t n, uint8_t **out);
/* Returns number of values in malloc'd *out (may be partial on a damaged stream, as in JS), or -1. */
long bj_decompress(const uint8_t *in, size_t len, int64_t **out);
/* Bytes via +255 deltas. */
long bj_compress_bytes(const uint8_t *b, size_t n, uint8_t **out);
long bj_decompress_bytes(const uint8_t *in, size_t len, uint8_t **out);
/* Files: LZ77 + four Blackjack streams (compressFileV3). */
long bj_compress_file_v3(const uint8_t *b, size_t n, uint8_t **out);
long bj_decompress_file_v3(const uint8_t *in, size_t len, uint8_t **out);
/* Sets of unique non-negative integers via the combinadic rank (compressSet). Decoding costs
 * roughly cubic time in the set size, as in JS, so sets are limited to BJ_SET_MAX values. */
#ifndef BJ_SET_MAX
#define BJ_SET_MAX 1024   /* decoding 1,024 values takes ~15 s; 512 takes ~2 s */
#endif
long bj_compress_set(const uint64_t *v, size_t n, uint8_t **out);
long bj_decompress_set(const uint8_t *in, size_t len, uint64_t **out);
#endif
