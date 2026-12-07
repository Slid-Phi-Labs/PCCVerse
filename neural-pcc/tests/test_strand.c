#include "tnssrc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail(const char *msg) {
    fprintf(stderr, "test_strand: %s\n", msg);
    return 1;
}

int main(void) {
    const char *text =
        "You are the repository agent. Follow the tool schema exactly. "
        "You are the repository agent. Follow the tool schema exactly. "
        "Turn 4: update the parser.";
    size_t n = strlen(text);
    uint8_t *packed = NULL;
    size_t pn = 0;
    if (strand_encode((const uint8_t *)text, n, 1, &packed, &pn) != 0) return fail("encode");
    uint8_t *back = NULL;
    size_t bn = 0;
    if (strand_decode(packed, pn, &back, &bn) != 0) return fail("decode");
    if (bn != n || memcmp(back, text, n) != 0) return fail("mismatch");
    strand_free(back, bn);
    printf("strand direct %zu -> %zu\n", n, pn);

    uint8_t *frame = NULL;
    size_t fn = 0;
    if (tnssrc_encode((const uint8_t *)text, n, &frame, &fn) != 0) return fail("tnssrc encode");
    uint8_t *round = NULL;
    size_t rn = 0;
    if (tnssrc_decode(frame, fn, n, &round, &rn) != 0) return fail("tnssrc decode");
    if (rn != n || memcmp(round, text, n) != 0) return fail("tnssrc mismatch");
    printf("tnssrc mode %u %zu -> %zu\n", frame[0], n, fn);
    free(frame);
    free(round);
    strand_free(packed, pn);
    return 0;
}
