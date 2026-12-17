/* ZRW-Heal — C port of ../heal.mjs. Same bit stream; same repair search. */
#include "heal.h"
#include "zrw.h"
#include <stdlib.h>
#include <string.h>

static const uint8_t MARK[10]={0,1,1,1,1,1,1,1,1,0};
#define MARKLEN 10
#define RUN 7
#define IDXB 4
#define CK 16

typedef struct { uint8_t *b; size_t n, cap; int err; } BV;      /* one byte per bit */
static void bv_push(BV *v, uint8_t x){ if(v->n==v->cap){ size_t nc=v->cap?v->cap*2:1024; uint8_t *q=realloc(v->b,nc); if(!q){ v->err=1; return; } v->b=q; v->cap=nc; } v->b[v->n++]=x; }

static uint16_t crc16(const uint8_t *bits, size_t n, size_t k){
  uint32_t h = (0xFFFFu ^ (uint32_t)((uint64_t)k*40503u)) & 0xFFFFu;
  for(size_t i=0;i<n;i++){ uint32_t top=(h>>15)&1; h=(h<<1)&0xFFFF; if(top ^ bits[i]) h^=0x1021; }
  return (uint16_t)h;
}
static void stuff_into(BV *o, const uint8_t *bits, size_t n){
  int c=0; for(size_t i=0;i<n;i++){ bv_push(o,bits[i]); if(bits[i]){ if(++c==RUN){ bv_push(o,0); c=0; } } else c=0; }
}
static size_t unstuff(const uint8_t *in, size_t n, uint8_t *out){   /* out has room for n */
  size_t o=0; int c=0;
  for(size_t i=0;i<n;i++){ uint8_t b=in[i]; out[o++]=b; if(b){ if(++c==RUN){ i++; c=0; } } else c=0; }
  return o;
}
static void unpack(const uint8_t *p, uint64_t n, uint8_t *bits){ for(uint64_t i=0;i<n;i++) bits[i]=(p[i>>3]>>(i&7))&1; }
static uint8_t *pack(const uint8_t *bits, size_t n){ uint8_t *p=calloc((n+7)/8+1,1); if(!p) return NULL; for(size_t i=0;i<n;i++) if(bits[i]) p[i>>3]|=(uint8_t)(1u<<(i&7)); return p; }

int zrwh_encode(const int64_t *x, size_t n, size_t B, uint8_t **bits, uint64_t *nbits){
  *bits=NULL; *nbits=0; if(!B) return -1;
  BV out={0};
  for(size_t s=0,k=0; s<n; s+=B,k++){
    size_t m = n-s<B ? n-s : B; uint8_t *pp; uint64_t pl;
    if(zrw_encode_bits(x+s,m,0,&pp,&pl)){ free(out.b); return -1; }
    uint8_t *pay=malloc(pl+IDXB+CK+1); if(!pay){ free(pp); free(out.b); return -1; }
    unpack(pp,pl,pay+IDXB+CK); free(pp);
    uint16_t h=crc16(pay+IDXB+CK,(size_t)pl,k);
    for(int i=0;i<IDXB;i++) pay[i]=(uint8_t)(((k&15)>>(IDXB-1-i))&1);
    for(int i=0;i<CK;i++) pay[IDXB+i]=(uint8_t)((h>>(CK-1-i))&1);
    for(int i=0;i<MARKLEN;i++) bv_push(&out,MARK[i]);
    stuff_into(&out,pay,(size_t)pl+IDXB+CK); free(pay);
  }
  if(out.err){ free(out.b); return -1; }
  *bits=pack(out.b,out.n); *nbits=out.n; free(out.b);
  return *bits||!out.n ? 0 : -1;
}

/* ---------- decoder ---------- */
typedef struct { const uint8_t *bits; size_t nb, n, B; uint8_t *tmp; } Ctx;
typedef struct { long k; int64_t *vals; } Blk;
static size_t find_marks(const uint8_t *b, size_t a, size_t e, size_t *st, size_t cap){
  size_t c=0;
  for(size_t i=a;i+MARKLEN<=e;i++){ int m=1; for(int j=0;j<MARKLEN;j++) if(b[i+j]!=MARK[j]){ m=0; break; }
    if(m){ if(c<cap) st[c]=i; c++; i+=MARKLEN-1; } }
  return c;
}
static size_t block_len(const Ctx *C, size_t k){ size_t s=k*C->B; return C->n-s < C->B ? C->n-s : C->B; }
/* parseChunk: returns 1 and fills *out on success. */
static int parse_chunk(Ctx *C, const uint8_t *chunk, size_t len, long near, Blk *out){
  size_t pn=unstuff(chunk,len,C->tmp); if(pn<IDXB+CK) return 0;
  int idx=0; for(int i=0;i<IDXB;i++) idx=(idx<<1)|C->tmp[i];
  int h=0; for(int i=0;i<CK;i++) h=(h<<1)|C->tmp[IDXB+i];
  const uint8_t *pay=C->tmp+IDXB+CK; size_t pl=pn-IDXB-CK;
  long lo = near-3>0 ? near-3 : 0, hi = (long)C->nb < near+40 ? (long)C->nb : near+40;
  uint8_t *packed=NULL;
  for(long k=lo;k<hi;k++){
    if((k&15)!=idx || crc16(pay,pl,(size_t)k)!=h) continue;
    if(!packed){ packed=pack(pay,pl); if(!packed) return 0; }
    int64_t *v; long m=zrw_decode_bits(packed,pl,0,&v);
    if(m<0) continue;
    if((size_t)m==block_len(C,(size_t)k)){ out->k=k; out->vals=v; free(packed); return 1; }
    free(v);
  }
  free(packed); return 0;
}
/* parseSpan over w[a,e): every chunk must verify. Results appended to res (count in *nr). */
static int parse_span(Ctx *C, const uint8_t *w, size_t a, size_t e, long near, Blk *res, size_t *nr, size_t *st, size_t stcap){
  size_t cnt=find_marks(w,a,e,st,stcap); if(!cnt || cnt>stcap || st[0]!=a) return 0;
  size_t got=0; long nrk=near;
  for(size_t q=0;q<cnt;q++){ size_t s=st[q]+MARKLEN, t= q+1<cnt ? st[q+1] : e; Blk r;
    if(!parse_chunk(C,w+s,t-s,nrk,&r)){ for(size_t i=0;i<got;i++) free(res[i].vals); return 0; }
    res[got++]=r; nrk=r.k+1; }
  *nr=got; return 1;
}
int zrwh_decode(const uint8_t *packed, uint64_t nbits, size_t n, size_t B, int64_t **outv, uint8_t **okv, long *repaired, long *lost){
  *outv=NULL; *okv=NULL; if(repaired) *repaired=0; if(lost) *lost=0;
  if(!B) return -1;
  size_t nb=(n+B-1)/B, L=(size_t)nbits;
  uint8_t *bits=malloc(L+1), *w=malloc(L+1); Ctx C={bits,nb,n,B,malloc(L+1)};
  size_t stcap=L/MARKLEN+2; size_t *st=malloc(stcap*sizeof *st), *st2=malloc(stcap*sizeof *st2);
  Blk *parsed=calloc(stcap,sizeof *parsed), *extra=NULL, *tmpres=malloc(stcap*sizeof *tmpres); size_t nextra=0, cextra=0;
  int64_t **blocks=calloc(nb?nb:1,sizeof *blocks);
  int rc=-1;
  if(!bits||!w||!C.tmp||!st||!st2||!parsed||!tmpres||!blocks) goto done;
  unpack(packed,nbits,bits);
  size_t ns=find_marks(bits,0,L,st,stcap);
  long near=0;
  for(size_t q=0;q<ns;q++){ size_t s=st[q]+MARKLEN, e= q+1<ns ? st[q+1] : L;
    if(parse_chunk(&C,bits+s,e-s,near,&parsed[q])) near=parsed[q].k+1; else parsed[q].vals=NULL; }
  /* damaged regions */
  size_t (*reg)[3]=malloc((ns+2)*sizeof *reg); size_t nreg=0; if(!reg) goto done;
  if(!ns){ reg[nreg][0]=0; reg[nreg][1]=L; reg[nreg][2]=0; nreg++; }
  else if(st[0]>0){ reg[nreg][0]=0; reg[nreg][1]=st[0]; reg[nreg][2]=0; nreg++; }
  for(size_t q=0;q<ns;){
    if(parsed[q].vals){ q++; continue; }
    size_t r=q; while(r<ns && !parsed[r].vals) r++;
    size_t prevK = (q>0 && parsed[q-1].vals) ? (size_t)parsed[q-1].k+1 : 0;
    reg[nreg][0]=st[q]; reg[nreg][1]= r<ns ? st[r] : L; reg[nreg][2]=prevK; nreg++; q=r;
  }
  memcpy(w,bits,L);
  for(size_t g=0;g<nreg;g++){
    size_t a=reg[g][0], e=reg[g][1]; long nr=(long)reg[g][2];
    size_t A = a>MARKLEN ? a-MARKLEN : 0; int fixed=0; size_t got=0;
    for(size_t p=A;p<e && !fixed;p++){
      w[p]^=1;
      size_t c=find_marks(w,A,e,st2,stcap);
      if(c && c<=stcap && parse_span(&C,w,st2[0],e,nr,tmpres,&got,st2,stcap)) fixed=1;
      w[p]^=1;
    }
    if(fixed){ if(repaired) (*repaired)++;
      for(size_t i=0;i<got;i++){ if(nextra==cextra){ size_t nc=cextra?cextra*2:16; Blk *q=realloc(extra,nc*sizeof *q); if(!q) goto done_reg; extra=q; cextra=nc; } extra[nextra++]=tmpres[i]; } }
    else if(lost) (*lost)++;
  }
  /* first verified block per slot wins: original parses first, then repairs (JS order) */
  for(size_t q=0;q<ns;q++) if(parsed[q].vals && (size_t)parsed[q].k<nb && !blocks[parsed[q].k]) blocks[parsed[q].k]=parsed[q].vals;
  for(size_t i=0;i<nextra;i++) if((size_t)extra[i].k<nb && !blocks[extra[i].k]) blocks[extra[i].k]=extra[i].vals;
  int64_t *out=malloc((n?n:1)*sizeof *out); uint8_t *ok=calloc(n?n:1,1);
  if(!out||!ok){ free(out); free(ok); goto done_reg; }
  for(size_t k=0;k<nb;k++){ size_t s=k*B, m=block_len(&C,k); if(blocks[k]){ memcpy(out+s,blocks[k],m*sizeof *out); memset(ok+s,1,m); } else memset(out+s,0,m*sizeof *out); }
  *outv=out; *okv=ok; rc=0;
done_reg:
  free(reg);
done:
  if(parsed) for(size_t q=0;q<stcap;q++) free(parsed[q].vals);
  for(size_t i=0;i<nextra;i++) free(extra[i].vals);
  free(parsed); free(extra); free(tmpres); free(blocks); free(bits); free(w); free(C.tmp); free(st); free(st2);
  return rc;
}
