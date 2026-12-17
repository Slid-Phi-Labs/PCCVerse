/* ZRW-Heal — C port of ../heal.mjs: independent ZRW blocks of B values, each behind a stuffed
 * sync marker, with a 4-bit block number and a CRC-16 seeded by block position. The decoder
 * repairs any single flipped bit per damaged region and returns unrepairable blocks as missing.
 * Bit streams are packed LSB-first, as the JS bit arrays read in order. */
#ifndef ZRW_HEAL_H
#define ZRW_HEAL_H
#include <stddef.h>
#include <stdint.h>
/* Returns 0 and a malloc'd packed bit stream, or -1. */
int zrwh_encode(const int64_t *x, size_t n, size_t B, uint8_t **bits, uint64_t *nbits);
/* Decode n values with block size B. out[i] is valid when ok[i] is 1. Both arrays are malloc'd.
 * repaired/lost (optional) count damaged regions fixed / given up. Returns 0, or -1 on OOM. */
int zrwh_decode(const uint8_t *bits, uint64_t nbits, size_t n, size_t B,
                int64_t **out, uint8_t **ok, long *repaired, long *lost);
#endif
