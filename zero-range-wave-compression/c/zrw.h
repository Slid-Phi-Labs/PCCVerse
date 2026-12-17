/* ZRW (Zero Range Wave) v5.1 — C port. Bit-exact with index.mjs (v2 stream: adaptive Rice k + MATCH).
 * Copyright (c) 2026 Slid Phi Labs, Inc. */
#ifndef ZRW_H
#define ZRW_H
#include <stddef.h>
#include <stdint.h>
/* Encode n values. Values that are emitted as literals (the first value, and any value whose
 * prediction error is too large for the Rice path) must be >= 0, as in the JS codec.
 * Returns a malloc'd buffer in *out and its length, or -1 on error. */
long zrw_encode(const int64_t *x, size_t n, uint8_t **out);
/* Same stream format, decoded by the same zrw_decode, but uses a bounded cache-sized match
 * index on large inputs. Much faster; bytes may differ from the JS encoder on inputs larger
 * than ~10,900 values (smaller inputs are identical). */
long zrw_encode_fast(const int64_t *x, size_t n, uint8_t **out);
/* Decode a v1 or v2 stream. Returns a malloc'd array in *out and the number of values,
 * or -1 if the stream is corrupt. */
long zrw_decode(const uint8_t *in, size_t len, int64_t **out);
/* Bit-level layer (no stream header), as the JS encodeBits/decodeBits: one Rice k (0-3),
 * exact mode. Bits are packed LSB-first; *bits is malloc'd (NULL when n == 0). */
int zrw_encode_bits(const int64_t *x, size_t n, int k, uint8_t **bits, uint64_t *nbits);
long zrw_decode_bits(const uint8_t *bits, uint64_t nbits, int k, int64_t **out);
#endif
