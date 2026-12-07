/* Strand on TNSSRC. One raw buffer is one file event.
 * Novel bytes can take a symbol code. The payload is finished with the
 * TNSSRC spine (mode 0 bitstream). zstd is not used.
 */
#include "tnssrc.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define STRAND_MAX_BODY (256u * 1024u * 1024u)
#define STRAND_MAX_PLAIN (512u * 1024u * 1024u)
#define STRAND_SAMPLE (48u * 1024u)
#define STRAND_ESCAPE 255u
#define STRAND_NONE 0xFFFFFFFFu
#define STRAND_TRIE 2048u
#define STRAND_CODEC 3u

extern int tnssrc_spine_pack(const uint8_t *in, size_t n, uint8_t **out, size_t *on);
extern int tnssrc_spine_unpack(const uint8_t *in, size_t n, uint8_t *dst, size_t orig);

typedef struct {
    uint8_t *p;
    size_t n, cap;
} Buf;

typedef struct {
    const uint8_t *p;
    size_t n, i;
} Rd;

typedef struct {
    uint8_t nsym;
    uint8_t len[255];
    uint8_t pat[255][8];
} Syms;

typedef struct {
    uint32_t nnodes;
    uint32_t *next;
    uint8_t *term;
} Trie;

static int bpush(Buf *b, uint8_t x) {
    if (b->n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 256;
        uint8_t *np = realloc(b->p, cap);
        if (!np) return -1;
        b->p = np;
        b->cap = cap;
    }
    b->p[b->n++] = x;
    return 0;
}

static int bbytes(Buf *b, const uint8_t *s, size_t n) {
    if (b->n + n < b->n) return -1;
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->n + n) {
            if (cap > (SIZE_MAX / 2)) return -1;
            cap *= 2;
        }
        uint8_t *np = realloc(b->p, cap ? cap : 1);
        if (!np) return -1;
        b->p = np;
        b->cap = cap;
    }
    if (n) memcpy(b->p + b->n, s, n);
    b->n += n;
    return 0;
}

static int put_u32(Buf *b, uint32_t v) {
    uint8_t d[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    return bbytes(b, d, 4);
}

static int put_varint(Buf *b, uint64_t v) {
    for (;;) {
        uint8_t byte = (uint8_t)(v & 0x7f);
        v >>= 7;
        if (v) byte |= 0x80;
        if (bpush(b, byte)) return -1;
        if ((byte & 0x80) == 0) return 0;
    }
}

static int get_u8(Rd *r) {
    if (r->i >= r->n) return -1;
    return r->p[r->i++];
}

static int get_u32(Rd *r, uint32_t *o) {
    if (r->i + 4 > r->n) return -1;
    const uint8_t *p = r->p + r->i;
    *o = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    r->i += 4;
    return 0;
}

static int get_bytes(Rd *r, size_t n, const uint8_t **o) {
    if (n > r->n || r->i > r->n - n) return -1;
    *o = r->p + r->i;
    r->i += n;
    return 0;
}

static int get_varint(Rd *r, uint64_t *o) {
    uint64_t value = 0;
    unsigned shift = 0;
    for (;;) {
        int b = get_u8(r);
        if (b < 0 || shift >= 64) return -1;
        value |= (uint64_t)(b & 0x7f) << shift;
        if ((b & 0x80) == 0) {
            *o = value;
            return 0;
        }
        shift += 7;
    }
}

static int high_entropy(const uint8_t *data, size_t n) {
    uint32_t counts[256];
    size_t step, i;
    uint32_t seen = 0;
    double ent = 0.0;
    int c;
    if (n <= 256) return 0;
    memset(counts, 0, sizeof counts);
    step = n / 1024;
    if (step < 1) step = 1;
    for (i = 0; i < n; i += step) {
        counts[data[i]]++;
        seen++;
    }
    for (c = 0; c < 256; c++) {
        double p;
        if (!counts[c]) continue;
        p = (double)counts[c] / (double)seen;
        ent -= p * log2(p);
    }
    return ent > 7.2;
}

static int train_syms(const uint8_t *data, size_t n, Syms *out) {
    size_t take, slen, j;
    uint32_t *seq;
    uint8_t plen[511];
    uint8_t pdat[511][8];
    uint32_t ntok;
    memset(out, 0, sizeof *out);
    if (n < 32) return 0;
    take = n < STRAND_SAMPLE ? n : STRAND_SAMPLE;
    seq = malloc(take * sizeof(uint32_t));
    if (!seq) return -1;
    for (j = 0; j < take; j++) seq[j] = data[j];
    slen = take;
    for (ntok = 0; ntok < 256; ntok++) {
        plen[ntok] = 1;
        pdat[ntok][0] = (uint8_t)ntok;
    }
    while (out->nsym < 255) {
        enum { HSZ = 1 << 18 };
        typedef struct {
            uint32_t a, b, count;
        } Slot;
        Slot *tab = malloc(HSZ * sizeof(Slot));
        uint32_t besta = 0, bestb = 0, bestc = 0;
        size_t i;
        uint32_t clen, id;
        uint32_t *ns;
        size_t w;
        if (!tab) {
            free(seq);
            return -1;
        }
        for (i = 0; i < HSZ; i++) {
            tab[i].a = STRAND_NONE;
            tab[i].count = 0;
        }
        for (i = 0; i + 1 < slen; i++) {
            uint32_t a = seq[i], b = seq[i + 1];
            uint32_t h, la, lb;
            if (a >= ntok || b >= ntok) continue;
            la = plen[a];
            lb = plen[b];
            if (la + lb > 8) continue;
            h = (a * 0x9E3779B1u) ^ (b * 0x85EBCA6Bu);
            h &= HSZ - 1;
            for (;;) {
                if (tab[h].a == STRAND_NONE) {
                    tab[h].a = a;
                    tab[h].b = b;
                    tab[h].count = 1;
                    break;
                }
                if (tab[h].a == a && tab[h].b == b) {
                    tab[h].count++;
                    break;
                }
                h = (h + 1) & (HSZ - 1);
            }
            if (tab[h].count > bestc ||
                (tab[h].count == bestc && (a < besta || (a == besta && b < bestb)))) {
                besta = a;
                bestb = b;
                bestc = tab[h].count;
            }
        }
        free(tab);
        if (bestc < 4) break;
        clen = (uint32_t)plen[besta] + plen[bestb];
        if ((clen - 1) * bestc < 16) break;
        memcpy(out->pat[out->nsym], pdat[besta], plen[besta]);
        memcpy(out->pat[out->nsym] + plen[besta], pdat[bestb], plen[bestb]);
        out->len[out->nsym] = (uint8_t)clen;
        memcpy(pdat[ntok], out->pat[out->nsym], clen);
        plen[ntok] = (uint8_t)clen;
        id = ntok++;
        out->nsym++;
        ns = malloc(slen * sizeof(uint32_t));
        if (!ns) {
            free(seq);
            return -1;
        }
        w = 0;
        j = 0;
        while (j < slen) {
            if (j + 1 < slen && seq[j] == besta && seq[j + 1] == bestb) {
                ns[w++] = id;
                j += 2;
            } else {
                ns[w++] = seq[j++];
            }
        }
        free(seq);
        seq = ns;
        slen = w;
    }
    free(seq);
    return 0;
}

static void trie_free(Trie *t) {
    free(t->next);
    free(t->term);
    t->next = NULL;
    t->term = NULL;
    t->nnodes = 0;
}

static int trie_build(const Syms *s, Trie *t) {
    uint8_t code;
    memset(t, 0, sizeof *t);
    t->next = malloc((size_t)STRAND_TRIE * 256u * sizeof(uint32_t));
    t->term = malloc(STRAND_TRIE);
    if (!t->next || !t->term) {
        trie_free(t);
        return -1;
    }
    for (size_t i = 0; i < (size_t)STRAND_TRIE * 256u; i++) t->next[i] = STRAND_NONE;
    memset(t->term, 0xFF, STRAND_TRIE);
    t->nnodes = 1;
    for (code = 0; code < s->nsym; code++) {
        uint32_t node = 0;
        uint8_t k;
        if (s->len[code] < 2 || s->len[code] > 8) {
            trie_free(t);
            return -1;
        }
        for (k = 0; k < s->len[code]; k++) {
            uint32_t child = t->next[(size_t)node * 256u + s->pat[code][k]];
            if (child == STRAND_NONE) {
                if (t->nnodes >= STRAND_TRIE) {
                    trie_free(t);
                    return -1;
                }
                child = t->nnodes++;
                t->next[(size_t)node * 256u + s->pat[code][k]] = child;
            }
            node = child;
        }
        t->term[node] = code;
    }
    return 0;
}

static int encode_greedy(const uint8_t *data, size_t n, const Trie *t, Buf *out) {
    size_t i = 0;
    while (i < n) {
        uint32_t node = 0;
        size_t depth = 0, best_depth = 0;
        uint8_t best = STRAND_ESCAPE;
        while (i + depth < n && depth < 8) {
            uint32_t child = t->next[node * 256u + data[i + depth]];
            if (child == STRAND_NONE) break;
            node = child;
            depth++;
            if (t->term[node] != 0xFF) {
                best_depth = depth;
                best = t->term[node];
            }
        }
        if (best_depth == 0) {
            if (bpush(out, STRAND_ESCAPE) || bpush(out, data[i])) return -1;
            i++;
        } else {
            if (bpush(out, best)) return -1;
            i += best_depth;
        }
    }
    return 0;
}

static int encode_dp(const uint8_t *data, size_t n, const Trie *t, Buf *out) {
    uint32_t *cost = malloc((n + 1) * sizeof(uint32_t));
    uint8_t *cc = malloc(n ? n : 1);
    uint8_t *cl = malloc(n ? n : 1);
    size_t i;
    if (!cost || !cc || !cl) {
        free(cost);
        free(cc);
        free(cl);
        return -1;
    }
    for (i = 0; i < n; i++) cost[i] = 0xFFFFFFFFu / 4u;
    cost[n] = 0;
    i = n;
    while (i-- > 0) {
        uint32_t best = cost[i + 1] + 2;
        uint32_t node = 0;
        size_t depth = 0;
        uint8_t bcode = STRAND_ESCAPE, blen = 1;
        while (i + depth < n && depth < 8) {
            uint32_t child = t->next[node * 256u + data[i + depth]];
            uint32_t cand;
            if (child == STRAND_NONE) break;
            node = child;
            depth++;
            if (t->term[node] == 0xFF) continue;
            cand = cost[i + depth] + 1;
            if (cand < best) {
                best = cand;
                bcode = t->term[node];
                blen = (uint8_t)depth;
            }
        }
        cost[i] = best;
        cc[i] = bcode;
        cl[i] = blen;
    }
    i = 0;
    while (i < n) {
        if (cc[i] == STRAND_ESCAPE) {
            if (bpush(out, STRAND_ESCAPE) || bpush(out, data[i])) {
                free(cost);
                free(cc);
                free(cl);
                return -1;
            }
            i++;
        } else {
            if (bpush(out, cc[i])) {
                free(cost);
                free(cc);
                free(cl);
                return -1;
            }
            i += cl[i];
        }
    }
    free(cost);
    free(cc);
    free(cl);
    return 0;
}

static int encode_sym(const uint8_t *data, size_t n, const Trie *t, Buf *out) {
    if (n > 1000000u) return encode_greedy(data, n, t, out);
    return encode_dp(data, n, t, out);
}

static int decode_sym(const uint8_t *codes, size_t n, const Syms *s, Buf *out) {
    size_t i = 0;
    while (i < n) {
        uint8_t c = codes[i++];
        if (c == STRAND_ESCAPE) {
            if (i >= n || bpush(out, codes[i++])) return -1;
        } else {
            if (c >= s->nsym) return -1;
            if (out->n + s->len[c] > STRAND_MAX_BODY) return -1;
            if (bbytes(out, s->pat[c], s->len[c])) return -1;
        }
    }
    return 0;
}

static int write_segment(Buf *pay, Buf *side, const uint8_t *data, size_t n, const Syms *sym, const Trie *trie) {
    Buf coded = {0};
    int rc;
    if (n == 0) {
        if (bpush(pay, 1)) return -1;
        return put_varint(pay, 0);
    }
    if (high_entropy(data, n)) {
        if (bpush(pay, 0) || put_varint(pay, n) || bbytes(side, data, n)) return -1;
        return 0;
    }
    if (sym && sym->nsym && trie && trie->next) {
        if (encode_sym(data, n, trie, &coded)) {
            free(coded.p);
            return -1;
        }
        if (coded.n < n) {
            rc = bpush(pay, 2) || put_varint(pay, (uint64_t)coded.n) || bbytes(pay, coded.p, coded.n);
            free(coded.p);
            return rc ? -1 : 0;
        }
        free(coded.p);
    }
    if (bpush(pay, 1) || put_varint(pay, (uint64_t)n) || bbytes(pay, data, n)) return -1;
    return 0;
}

static int read_segment(Rd *pay, Rd *side, const Syms *sym, Buf *out) {
    int tag = get_u8(pay);
    uint64_t len;
    const uint8_t *bytes;
    if (tag < 0 || get_varint(pay, &len)) return -1;
    if (len > STRAND_MAX_BODY) return -1;
    if (tag == 0) {
        if (get_bytes(side, (size_t)len, &bytes) || bbytes(out, bytes, (size_t)len)) return -1;
        return 0;
    }
    if (tag == 1) {
        if (get_bytes(pay, (size_t)len, &bytes) || bbytes(out, bytes, (size_t)len)) return -1;
        return 0;
    }
    if (tag == 2) {
        if (get_bytes(pay, (size_t)len, &bytes)) return -1;
        return decode_sym(bytes, (size_t)len, sym, out);
    }
    return -1;
}

void strand_free(uint8_t *p, size_t n) {
    (void)n;
    free(p);
}

int strand_encode(const uint8_t *in, size_t n, int profile, uint8_t **out, size_t *on) {
    Syms sym;
    Trie trie;
    Buf pay = {0}, side = {0};
    uint8_t *spine = NULL, *frame = NULL;
    size_t sn = 0, total, comp_len;
    uint8_t i;
    memset(&sym, 0, sizeof sym);
    memset(&trie, 0, sizeof trie);
    if (!out || !on || (!in && n) || n > STRAND_MAX_BODY) return -1;
    if (profile != 0 && !high_entropy(in, n)) {
        if (train_syms(in, n, &sym)) return -1;
        if (sym.nsym && trie_build(&sym, &trie)) goto fail;
    }
    if (put_u32(&pay, 1) || put_u32(&pay, 0)) goto fail;
    if (bpush(&pay, sym.nsym)) goto fail;
    for (i = 0; i < sym.nsym; i++) {
        if (bpush(&pay, sym.len[i]) || bbytes(&pay, sym.pat[i], sym.len[i])) goto fail;
    }
    if (put_u32(&pay, 1) || bpush(&pay, 5) || bpush(&pay, 0) || bpush(&pay, 0) || bpush(&pay, 3)) goto fail;
    if (write_segment(&pay, &side, in, n, &sym, &trie)) goto fail;
    if (pay.n > STRAND_MAX_PLAIN || side.n > STRAND_MAX_PLAIN) goto fail;
    if (tnssrc_spine_pack(pay.p ? pay.p : (const uint8_t *)"", pay.n, &spine, &sn)) goto fail;
    if (sn > 0xFFFFFFFFu - 4u || pay.n > 0xFFFFFFFFu) goto fail;
    comp_len = 4 + sn;
    total = 10 + comp_len + 4 + side.n;
    frame = malloc(total ? total : 1);
    if (!frame) goto fail;
    memcpy(frame, "STRD", 4);
    frame[4] = 1;
    frame[5] = STRAND_CODEC;
    frame[6] = (uint8_t)comp_len;
    frame[7] = (uint8_t)(comp_len >> 8);
    frame[8] = (uint8_t)(comp_len >> 16);
    frame[9] = (uint8_t)(comp_len >> 24);
    frame[10] = (uint8_t)pay.n;
    frame[11] = (uint8_t)(pay.n >> 8);
    frame[12] = (uint8_t)(pay.n >> 16);
    frame[13] = (uint8_t)(pay.n >> 24);
    if (sn) memcpy(frame + 14, spine, sn);
    {
        size_t at = 14 + sn;
        uint32_t sl = (uint32_t)side.n;
        frame[at] = (uint8_t)sl;
        frame[at + 1] = (uint8_t)(sl >> 8);
        frame[at + 2] = (uint8_t)(sl >> 16);
        frame[at + 3] = (uint8_t)(sl >> 24);
        if (side.n) memcpy(frame + at + 4, side.p, side.n);
    }
    free(pay.p);
    free(side.p);
    free(spine);
    trie_free(&trie);
    *out = frame;
    *on = total;
    return 0;
fail:
    free(pay.p);
    free(side.p);
    free(spine);
    free(frame);
    trie_free(&trie);
    return -1;
}

int strand_decode(const uint8_t *in, size_t n, uint8_t **out, size_t *on) {
    uint32_t comp_len, raw_len, side_len, name_count, event_count;
    size_t raw_at, name_k;
    const uint8_t *spine;
    uint8_t *plain = NULL;
    Rd pay, side;
    Syms sym;
    Buf body = {0};
    uint64_t id, zz;
    int kind, tag;
    int64_t dod;
    if (!out || !on || !in || n < 14) return -1;
    if (memcmp(in, "STRD", 4) != 0 || in[4] != 1 || in[5] != STRAND_CODEC) return -1;
    comp_len = (uint32_t)in[6] | ((uint32_t)in[7] << 8) | ((uint32_t)in[8] << 16) | ((uint32_t)in[9] << 24);
    if (comp_len < 4 || (size_t)comp_len > STRAND_MAX_PLAIN || n < 10u + comp_len + 4u) return -1;
    raw_len = (uint32_t)in[10] | ((uint32_t)in[11] << 8) | ((uint32_t)in[12] << 16) | ((uint32_t)in[13] << 24);
    if (raw_len > STRAND_MAX_PLAIN) return -1;
    spine = in + 14;
    raw_at = 10u + comp_len;
    side_len = (uint32_t)in[raw_at] | ((uint32_t)in[raw_at + 1] << 8) | ((uint32_t)in[raw_at + 2] << 16) |
               ((uint32_t)in[raw_at + 3] << 24);
    if (side_len > STRAND_MAX_PLAIN || raw_at + 4u + side_len != n) return -1;
    plain = malloc(raw_len ? raw_len : 1);
    if (!plain) return -1;
    if (tnssrc_spine_unpack(spine, comp_len - 4u, plain, raw_len)) {
        free(plain);
        return -1;
    }
    pay.p = plain;
    pay.n = raw_len;
    pay.i = 0;
    side.p = in + raw_at + 4;
    side.n = side_len;
    side.i = 0;
    memset(&sym, 0, sizeof sym);
    if (get_u32(&pay, &name_count)) goto bad;
    for (name_k = 0; name_k < name_count; name_k++) {
        uint32_t ln;
        const uint8_t *skip;
        if (get_u32(&pay, &ln) || ln > STRAND_MAX_BODY) goto bad;
        if (get_bytes(&pay, ln, &skip)) goto bad;
    }
    {
        int ns = get_u8(&pay);
        uint8_t s;
        if (ns < 0) goto bad;
        sym.nsym = (uint8_t)ns;
        for (s = 0; s < sym.nsym; s++) {
            int ln = get_u8(&pay);
            const uint8_t *pat;
            if (ln < 2 || ln > 8) goto bad;
            sym.len[s] = (uint8_t)ln;
            if (get_bytes(&pay, (size_t)ln, &pat)) goto bad;
            memcpy(sym.pat[s], pat, (size_t)ln);
        }
    }
    if (get_u32(&pay, &event_count) || event_count != 1) goto bad;
    kind = get_u8(&pay);
    if (kind < 0 || kind > 6) goto bad;
    if (get_varint(&pay, &id) || id >= name_count) goto bad;
    if (get_varint(&pay, &zz)) goto bad;
    dod = (int64_t)(zz >> 1) ^ -((int64_t)(zz & 1));
    if (dod < 0) goto bad;
    tag = get_u8(&pay);
    if (tag != 3) goto bad;
    if (read_segment(&pay, &side, &sym, &body)) goto bad;
    if (pay.i != pay.n || side.i != side.n) goto bad;
    if (!body.p) {
        body.p = malloc(1);
        if (!body.p) goto bad;
    }
    free(plain);
    *out = body.p;
    *on = body.n;
    return 0;
bad:
    free(plain);
    free(body.p);
    return -1;
}
