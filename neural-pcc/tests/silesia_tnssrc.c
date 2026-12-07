#include "tnssrc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

static double now_s(void) {
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
#endif
}

static int read_all(const char *path, uint8_t **out, size_t *n) {
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *p;
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END)) {
        fclose(f);
        return -1;
    }
    sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return -1;
    }
    rewind(f);
    p = malloc(sz ? (size_t)sz : 1);
    if (!p) {
        fclose(f);
        return -1;
    }
    if (sz && fread(p, 1, (size_t)sz, f) != (size_t)sz) {
        free(p);
        fclose(f);
        return -1;
    }
    fclose(f);
    *out = p;
    *n = (size_t)sz;
    return 0;
}

static const char *base(const char *path) {
    const char *s = strrchr(path, '\\');
    const char *s2 = strrchr(path, '/');
    if (s2 && (!s || s2 > s)) s = s2;
    return s ? s + 1 : path;
}

static int roundtrip(const char *path) {
    uint8_t *in = NULL, *sp = NULL, *sb = NULL, *tp = NULL, *tb = NULL;
    size_t n = 0, sn = 0, sbn = 0, tn = 0, tbn = 0;
    double t0, se, sd, te, td;
    int sok, tok;
    unsigned mode = 0;
    if (read_all(path, &in, &n)) {
        printf("%s READ_FAIL\n", base(path));
        return 1;
    }
    t0 = now_s();
    sok = strand_encode(in, n, 1, &sp, &sn) == 0;
    se = now_s() - t0;
    if (sok) {
        t0 = now_s();
        sok = strand_decode(sp, sn, &sb, &sbn) == 0 && sbn == n && memcmp(sb, in, n) == 0;
        sd = now_s() - t0;
    } else {
        sd = 0;
    }
    printf("%s strand raw=%zu packed=%zu enc=%.3fs dec=%.3fs ok=%s\n", base(path), n, sok ? sn : 0, se, sd,
           sok ? "true" : "false");
    fflush(stdout);
    t0 = now_s();
    tok = tnssrc_encode(in, n, &tp, &tn) == 0;
    te = now_s() - t0;
    if (tok) {
        mode = tp[0];
        t0 = now_s();
        tok = tnssrc_decode(tp, tn, n, &tb, &tbn) == 0 && tbn == n && memcmp(tb, in, n) == 0;
        td = now_s() - t0;
    } else {
        td = 0;
    }
    printf("%s tnssrc raw=%zu packed=%zu mode=%u enc=%.3fs dec=%.3fs ok=%s\n", base(path), n, tok ? tn : 0, mode,
           te, td, tok ? "true" : "false");
    fflush(stdout);
    strand_free(sp, sn);
    strand_free(sb, sbn);
    free(tp);
    free(tb);
    free(in);
    return (sok && tok) ? 0 : 1;
}

int main(int argc, char **argv) {
    int i, bad = 0;
    if (argc < 2) {
        fprintf(stderr, "usage: silesia_tnssrc FILE...\n");
        return 2;
    }
    for (i = 1; i < argc; i++) bad |= roundtrip(argv[i]);
    return bad ? 1 : 0;
}
