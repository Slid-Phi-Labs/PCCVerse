#ifndef TNSSRC_H
#define TNSSRC_H

#include <stddef.h>
#include <stdint.h>

#define TNSSRC_MODEL_ID "tnssrc-v1"

/* TriNeural Shared Spine Row Compression.
 * Compressor 2. Three heads, one spine per 8-bit row. Online. Bit-exact.
 * Mode 8 of the packed frame is a Strand blob. */
int tnssrc_encode(const uint8_t *in, size_t n, uint8_t **out, size_t *on);
int tnssrc_decode(const uint8_t *in, size_t n, size_t orig, uint8_t **out, size_t *on);

/* Strand encoder. profile 0 stores novel bytes as-is. Any other profile
 * builds the symbol table first. The finish is the TNSSRC spine, not zstd.
 * The buffer from strand_encode and strand_decode is released with strand_free. */
int strand_encode(const uint8_t *in, size_t n, int profile, uint8_t **out, size_t *on);
int strand_decode(const uint8_t *in, size_t n, uint8_t **out, size_t *on);
void strand_free(uint8_t *p, size_t n);

#endif
