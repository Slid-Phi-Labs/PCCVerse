/* ZRW (Zero Range Wave) v5.1 — C port of index.mjs. Bit-exact streams in both directions.
 * Copyright (c) 2026 Slid Phi Labs, Inc. */
#include "zrw.h"
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <sys/mman.h>
#endif

#define TH 4
#define MATCH_MIN_LEN 8
/* The JS codecs' FIB table, entry for entry (as the doubles JS holds). Entries 75-79 are not
 * true Fibonacci numbers; the JS encoder and decoder both use them, so we do too. */
static const uint64_t FIB[80]={1ull,2ull,3ull,5ull,8ull,13ull,21ull,34ull,55ull,89ull,144ull,233ull,377ull,610ull,987ull,1597ull,2584ull,4181ull,6765ull,10946ull,17711ull,28657ull,46368ull,75025ull,121393ull,196418ull,317811ull,514229ull,832040ull,1346269ull,2178309ull,3524578ull,5702887ull,9227465ull,14930352ull,24157817ull,39088169ull,63245986ull,102334155ull,165580141ull,267914296ull,433494437ull,701408733ull,1134903170ull,1836311903ull,2971215073ull,4807526976ull,7778742049ull,12586269025ull,20365011074ull,32951280099ull,53316291173ull,86267571272ull,139583862445ull,225851433717ull,365435296162ull,591286729879ull,956722026041ull,1548008755920ull,2504730781961ull,4052739537881ull,6557470319842ull,10610209857723ull,17167680177565ull,27777890035288ull,44945570212853ull,72723460248141ull,117669030460994ull,190392490709135ull,308061521170129ull,498454011879264ull,806515533049393ull,1304969544928657ull,2111485077978050ull,3416454622906707ull,5537939700884757ull,8954394323791464ull,14492334024676220ull,23446728348467684ull,37939062373143904ull};
#define LUTN 65536
static uint32_t FLUT_CODE[LUTN]; static uint8_t FLUT_LEN[LUTN];
static int fib_ready = 0;
static int zeck(uint64_t e, uint8_t *r){ uint64_t t=e+1; int n=0; for(int i=79;i>=0;i--) if(FIB[i]<=t){ n=i; break; }
  memset(r,0,80); for(int i=n;i>=0;){ if(FIB[i]<=t){ r[i]=1; t-=FIB[i]; i-=2; } else i--; } return n; }
static void fib_init(void){ if(fib_ready) return;
  uint8_t r[80]; for(uint32_t e=0;e<LUTN;e++){ int n=zeck(e,r); uint32_t v=0; for(int i=0;i<=n;i++) v|=(uint32_t)r[i]<<i; v|=1u<<(n+1); FLUT_CODE[e]=v; FLUT_LEN[e]=(uint8_t)(n+2); }
  fib_ready=1; }

/* ---------- bit writer (LSB-first within bytes, same as packBits) ---------- */
typedef struct { uint8_t *p; size_t cap, len; uint64_t acc; int n; uint64_t nbits; int count_only; } BW;
static int bw_grow(BW *w){ size_t nc = w->cap ? w->cap*2 : 65536; uint8_t *q=realloc(w->p,nc); if(!q) return -1; w->p=q; w->cap=nc; return 0; }
/* append the low `bits` bits of v (bits <= 57) */
static inline void bw_put(BW *w, uint64_t v, int bits){
  w->nbits += (uint64_t)bits; if(w->count_only) return;
  w->acc |= (v & ((bits==64)?~0ull:((1ull<<bits)-1))) << w->n; w->n += bits;
  while(w->n >= 8){ if(w->len==w->cap && bw_grow(w)) { w->n=0; return; } w->p[w->len++]=(uint8_t)w->acc; w->acc >>= 8; w->n -= 8; }
}
static inline void bw_bit(BW *w, int b){ bw_put(w,(uint64_t)(b&1),1); }
static inline void bw_zeros(BW *w, uint64_t q){ while(q>=48){ bw_put(w,0,48); q-=48; } if(q) bw_put(w,0,(int)q); }
static void bw_flush(BW *w){ if(w->count_only) return; while(w->n>0){ if(w->len==w->cap) bw_grow(w); w->p[w->len++]=(uint8_t)w->acc; w->acc>>=8; w->n -= 8; } w->n=0; }
static inline void bw_ones_zero(BW *w, int ones){ bw_put(w,(1ull<<ones)-1,ones+1); }
/* Fibonacci code of e: Zeckendorf(e+1), LSB index first, then a terminating 1. */
static int fib_len(uint64_t e){ if(e<LUTN) return FLUT_LEN[e]; uint64_t t=e+1; int n=0; for(int i=79;i>=0;i--) if(FIB[i]<=t){ n=i; break; } return n+2; }
static void put_fib(BW *w, uint64_t e){
  if(e<LUTN){ bw_put(w,FLUT_CODE[e],FLUT_LEN[e]); return; }
  uint8_t r[80]; int n=zeck(e,r);
  uint64_t v=0; for(int i=0;i<=n;i++) v|=(uint64_t)r[i]<<i;
  if(n+2<=57) bw_put(w, v | (1ull<<(n+1)), n+2); else { for(int i=0;i<=n;i++) bw_bit(w,r[i]); bw_bit(w,1); }
}
static void put_rice(BW *w, uint64_t e, int k){ bw_zeros(w,e>>k); bw_put(w, 1ull | ((e & ((1ull<<k)-1))<<1), k+1); }
static uint64_t zigzag(int64_t e){ return e>=0 ? (uint64_t)e*2 : (uint64_t)(-e)*2-1; }
static int64_t unzigzag(uint64_t e){ return (e&1) ? (int64_t)(0u-((e>>1)+1)) : (int64_t)(e>>1); }
/* Wrapping arithmetic for the decoder: damaged streams can drive values past int64. */
static inline int64_t W2(int64_t a,int64_t b){ return (int64_t)((uint64_t)a*2u-(uint64_t)b); }
static inline int64_t WADD(int64_t a,int64_t b){ return (int64_t)((uint64_t)a+(uint64_t)b); }

/* ---------- hash-chain index (mirrors JS Map<hash, last-4 positions>) ---------- */
typedef struct { uint32_t key; uint8_t gen, cnt; uint32_t pos[4]; } Slot;
typedef struct { Slot *t; size_t mask; uint8_t gen; int direct; int bits; } Idx;
static uint32_t hash4(int64_t a,int64_t b,int64_t c,int64_t d){
  uint32_t h = (uint32_t)(int32_t)a*0x9E3779B1u ^ (uint32_t)(int32_t)b*0x85EBCA6Bu ^ (uint32_t)(int32_t)c*0xC2B2AE35u ^ (uint32_t)(int32_t)d;
  h = (h ^ (h>>16)) * 0x7feb352du; h = (h ^ (h>>15)) * 0x846ca68bu; h ^= h>>16; return h;
}
static Slot *idx_find(Idx *ix, uint32_t key, int create){
  if(ix->direct){ /* fast mode: one bucket per hashed key, newest key wins (bounded, cache-resident) */
    Slot *s=&ix->t[(key*0x9E3779B1u) >> (32-ix->bits)];
    if(s->gen==ix->gen && s->key==key) return s;
    if(!create) return NULL;
    s->gen=ix->gen; s->key=key; s->cnt=0; return s; }
  size_t i = (key*0x9E3779B1u) & ix->mask;
  for(;;){ Slot *s=&ix->t[i]; if(s->gen!=ix->gen){ if(!create) return NULL; s->gen=ix->gen; s->key=key; s->cnt=0; return s; } if(s->key==key) return s; i=(i+1)&ix->mask; }
}
typedef struct { const int64_t *a; size_t n; int k; Idx ix; const uint32_t *h; } Enc;
static void index_pos(Enc *E, size_t j){
  if(j+3 >= E->n) return;
  Slot *s = idx_find(&E->ix, E->h[j], 1);
  if(s->cnt<4) s->pos[s->cnt++]=(uint32_t)j; else { memmove(s->pos,s->pos+1,3*sizeof(uint32_t)); s->pos[3]=(uint32_t)j; }
}
static void index_range(Enc *E, size_t a, size_t b){ for(size_t j=a;j<b;j++) index_pos(E,j); }
static int find_match(Enc *E, size_t i, size_t *dist, size_t *len){
  const int64_t *a=E->a; size_t n=E->n;
  if(i+MATCH_MIN_LEN>n) return 0;
  Slot *s = idx_find(&E->ix, E->h[i], 0);
  if(!s) return 0;
  int found=0;
  for(int c=0;c<s->cnt;c++){
    size_t p=s->pos[c]; if(p>i) continue; size_t d=i-p; if(d<2) continue;
    size_t L=0; while(i+L<n && a[p+L]==a[i+L]) L++;
    if(L>=MATCH_MIN_LEN && (!found || L>*len)){ *dist=d; *len=L; found=1; }
  }
  return found;
}

enum { K_NONE, K_REPEAT, K_INC, K_DEC, K_D2 };
/* Mirrors _encodeRange. Returns 0, or -1 if a literal is negative (unsupported, as in JS). */
static int encode_range(Enc *E, size_t start, size_t end, int64_t *r, int64_t *o, BW *w, int use_match){
  const int64_t *a=E->a; size_t i=start;
  while(i<end){
    int64_t s=a[i], pred=2*(*r)-(*o); int kind=K_NONE; size_t cnt=0;
    if(s==*r){ kind=K_REPEAT; while(i+cnt<end && a[i+cnt]==*r) cnt++; }
    else if(s==*r+1){ kind=K_INC; int64_t cur=*r; while(i+cnt<end && a[i+cnt]==cur+1){ cur++; cnt++; } }
    else if(s==*r-1){ kind=K_DEC; int64_t cur=*r; while(i+cnt<end && a[i+cnt]==cur-1){ cur--; cnt++; } }
    else if(s==pred){ kind=K_D2; int64_t cr=*r, co=*o; while(i+cnt<end){ int64_t p=2*cr-co; if(a[i+cnt]!=p) break; co=cr; cr=p; cnt++; } }

    if(kind!=K_NONE && cnt>=TH){
      size_t j0=i; bw_ones_zero(w,6);
      bw_bit(w, kind==K_DEC||kind==K_D2); bw_bit(w, kind==K_INC||kind==K_D2);
      put_fib(w,cnt);
      for(size_t k=0;k<cnt;k++){
        if(kind==K_INC){ *o=*r; *r+=1; } else if(kind==K_DEC){ *o=*r; *r-=1; }
        else if(kind==K_D2){ int64_t v=2*(*r)-(*o); *o=*r; *r=v; }
      }
      i+=cnt; if(use_match) index_range(E,j0,i); continue;
    }
    int consumed=0;
    if(use_match){
      size_t md=0, ml=0;
      if(find_match(E,i,&md,&ml)){
        BW dry={0}; dry.count_only=1; int64_t r2=*r, o2=*o;
        if(encode_range(E,i,i+ml,&r2,&o2,&dry,0)<0) return -1;
        uint64_t match_cost = 8 + fib_len(md) + fib_len(ml);
        if(match_cost < dry.nbits){
          bw_ones_zero(w,7); put_fib(w,md); put_fib(w,ml);
          *o=a[i+ml-2]; *r=a[i+ml-1];
          index_range(E,i,i+ml); i+=ml; consumed=1;
        }
      }
      if(!consumed) index_pos(E,i);
    }
    if(consumed) continue;
    size_t j0=i;
    if(kind==K_REPEAT){ for(size_t k=0;k<cnt;k++) bw_bit(w,0); i+=cnt; }
    else if(kind==K_INC){ for(size_t k=0;k<cnt;k++){ bw_ones_zero(w,1); *o=*r; *r+=1; } i+=cnt; }
    else if(kind==K_DEC){ for(size_t k=0;k<cnt;k++){ bw_ones_zero(w,2); *o=*r; *r-=1; } i+=cnt; }
    else if(kind==K_D2){ for(size_t k=0;k<cnt;k++){ bw_ones_zero(w,3); int64_t v=2*(*r)-(*o); *o=*r; *r=v; } i+=cnt; }
    else {
      int64_t delta=s-pred; int64_t lim=(int64_t)1<<(E->k+6);
      if(delta>-lim && delta<lim){ bw_ones_zero(w,4); put_rice(w,zigzag(delta),E->k); }
      else { if(s<0) return -1; bw_ones_zero(w,5); put_fib(w,(uint64_t)s); }
      *o=*r; *r=s; i++;
    }
    if(use_match) index_range(E,j0,i);
  }
  return 0;
}
static int encode_bits(const int64_t *x, size_t n, int k, BW *w, Slot *tab, size_t tabsz, int direct, int bits, const uint32_t *h){
  Enc E={x,n,k,{tab,tabsz-1,1,direct,bits},h};
  if(x[0]<0) return -1;
  index_pos(&E,0); put_fib(w,(uint64_t)x[0]);
  int64_t r=x[0], o=x[0]; int rc=encode_range(&E,1,n,&r,&o,w,1); bw_flush(w); return rc;
}
static long pack(const BW *w, int k, uint8_t **out){
  size_t nb=(size_t)((w->nbits+7)/8), hdr = k ? 8 : 4; if(w->len<nb) return -1; uint8_t *p=calloc(nb+hdr,1); if(!p) return -1;
  uint32_t L=(uint32_t)w->nbits;
  if(k){ p[0]=0x5A; p[1]=0x57; p[2]=0x02; p[3]=(uint8_t)k; memcpy(p+4,&L,4); } else memcpy(p,&L,4);
  if(nb) memcpy(p+hdr,w->p,nb);
  *out=p; return (long)(nb+hdr);
}
#include <pthread.h>
typedef struct { const int64_t *x; size_t n; int k; const uint32_t *h; int fast; BW w; int rc; } Job;
#define FAST_BITS 14
static void *run_job(void *arg){
  Job *J=arg; size_t tabsz; int direct=0, bits=0;
  if(J->fast && J->n+J->n/2+16 > ((size_t)1<<FAST_BITS)){ direct=1; bits=FAST_BITS; tabsz=(size_t)1<<FAST_BITS; }
  else { tabsz=1; while(tabsz < J->n+J->n/2+16) tabsz<<=1; }
  Slot *tab=calloc(tabsz,sizeof(Slot)); if(!tab){ J->rc=-1; return NULL; }
#ifdef __linux__
  if(tabsz*sizeof(Slot) >= ((size_t)4<<20)) madvise(tab, tabsz*sizeof(Slot), MADV_HUGEPAGE);
#endif
  J->rc=encode_bits(J->x,J->n,J->k,&J->w,tab,tabsz,direct,bits,J->h);
  free(tab); return NULL;
}
static long encode_impl(const int64_t *x, size_t n, uint8_t **out, int fast){
  fib_init();
  if(!n){ BW e={0}; return pack(&e,0,out); }
  uint32_t *h=malloc((n>=4?n-3:1)*sizeof(uint32_t)); if(!h) return -1;
  for(size_t j=0;j+3<n;j++) h[j]=hash4(x[j],x[j+1],x[j+2],x[j+3]);
  Job J[4]; pthread_t th[4]; int started[4]={0};
  for(int k=0;k<4;k++){ J[k]=(Job){x,n,k,h,fast,{0},0};
    started[k] = n>=65536 && pthread_create(&th[k],NULL,run_job,&J[k])==0;
    if(!started[k]) run_job(&J[k]); }
  for(int k=0;k<4;k++) if(started[k]) pthread_join(th[k],NULL);
  free(h);
  int bk=-1; long rc=0;
  for(int k=0;k<4;k++){ if(J[k].rc<0) rc=-1; else if(bk<0 || J[k].w.nbits<J[bk].w.nbits) bk=k; }
  long L=-1;
  if(rc==0 && bk>=0 && J[bk].w.nbits <= 0xFFFFFFFFu) L=pack(&J[bk].w,bk,out);
  for(int k=0;k<4;k++) free(J[k].w.p);
  return L;
}
long zrw_encode(const int64_t *x, size_t n, uint8_t **out){ return encode_impl(x,n,out,0); }
int zrw_encode_bits(const int64_t *x, size_t n, int k, uint8_t **bits, uint64_t *nbits){
  fib_init(); *bits=NULL; *nbits=0;
  if(!n) return 0;
  if(k<0||k>3) return -1;
  uint32_t *h=malloc((n>=4?n-3:1)*sizeof(uint32_t)); if(!h) return -1;
  for(size_t j=0;j+3<n;j++) h[j]=hash4(x[j],x[j+1],x[j+2],x[j+3]);
  Job J={x,n,k,h,0,{0},0}; run_job(&J); free(h);
  if(J.rc<0){ free(J.w.p); return -1; }
  *bits=J.w.p; *nbits=J.w.nbits; return 0;
}
long zrw_encode_fast(const int64_t *x, size_t n, uint8_t **out){ return encode_impl(x,n,out,1); }

/* ---------- decoder ---------- */
typedef struct { const uint8_t *p; uint64_t n; } Bits;
static inline int bit(const Bits *b, uint64_t i){ return (b->p[i>>3]>>(i&7))&1; }
/* Up to 57 bits starting at i (LSB = bit i), zero past the end; *valid = how many are real. */
static inline uint64_t peek(const Bits *b, uint64_t i, int *valid){
  uint64_t rem = b->n - i; size_t byte=(size_t)(i>>3), nbytes=(size_t)((b->n+7)>>3);
  uint64_t w=0;
  if(byte+8<=nbytes){ memcpy(&w,b->p+byte,8); }
  else { for(size_t k=0;byte+k<nbytes;k++) w|=(uint64_t)b->p[byte+k]<<(8*k); }
  w >>= (i&7); int v = rem<57 ? (int)rem : 57; w &= (v==64)?~0ull:((1ull<<v)-1); *valid=v; return w; }
static int read_fib_slow(const Bits *b, uint64_t *pos, uint64_t *val);
static int read_fib(const Bits *b, uint64_t *pos, uint64_t *val){
  int v; uint64_t w=peek(b,*pos,&v); uint64_t pair=w&(w>>1);
  if(pair){ int t=__builtin_ctzll(pair); /* bits t and t+1 set: terminator at t+1 */
    uint64_t body=w & ((2ull<<t)-1); uint64_t s=0; while(body){ int i=__builtin_ctzll(body); if(i>=80) return 0; s+=FIB[i]; body&=body-1; }
    if(s==0 || s-1 > 9007199254740991ull) return 0;   /* JS: must be a safe integer */
    *val=s-1; *pos += (uint64_t)t+2; return 1; }
  if(v<57) return 0;               /* no terminator before the end of the stream */
  return read_fib_slow(b,pos,val);
}
static int read_fib_slow(const Bits *b, uint64_t *pos, uint64_t *val){
  uint64_t p=*pos, lim = p+80 < b->n ? p+80 : b->n; uint64_t s=0; int prev=0;
  for(uint64_t i=p;i<lim;i++){
    int x=bit(b,i);
    if(x && prev){ if(s==0 || s-1 > 9007199254740991ull) return 0; *val=s-1; *pos=i+1; return 1; }
    if(x){ uint64_t idx=i-p; if(idx>=80) return 0; if(s > UINT64_MAX-FIB[idx]) return 0; s+=FIB[idx]; }
    prev=x;
  }
  return 0;
}
static int read_omega(const Bits *b, uint64_t *pos, uint64_t *val){
  uint64_t p=*pos, len=1;
  while(p<b->n && bit(b,p)){ if(len>62 || p+len+1>b->n) return 0; uint64_t v=0; for(uint64_t i=0;i<len+1;i++) v=(v<<1)|(uint64_t)bit(b,p+i); p+=len+1; len=v; }
  if(p>=b->n || bit(b,p)) return 0;
  p++; *val=len-1; *pos=p; return 1;
}
static int read_int(const Bits *b, uint64_t *pos, uint64_t *val){
  if(read_fib(b,pos,val)) return 1;
  uint64_t p=*pos; if(p+8<=b->n){ for(int i=0;i<7;i++) if(!bit(b,p+i)) return 0; if(bit(b,p+7)) return 0; p+=8; if(read_omega(b,&p,val)){ *pos=p; return 1; } }
  return 0;
}
typedef struct { int64_t *v; size_t n, cap; } Out;
static int push(Out *o, int64_t x){ if(o->n==o->cap){ size_t nc=o->cap?o->cap*2:1024; int64_t *q=realloc(o->v,nc*sizeof *q); if(!q) return -1; o->v=q; o->cap=nc; } o->v[o->n++]=x; return 0; }
#define MAX_OUT ((size_t)1<<32)
long zrw_decode_bits(const uint8_t *bits, uint64_t L, int k, int64_t **out){
  fib_init(); *out=NULL;
  if(k<0||k>3) return -1;
  Bits b={bits,L}; Out o={0,0,0};
  if(!L) return 0;
  uint64_t pos=0, v;
  if(!read_int(&b,&pos,&v)) return -1;
  if(push(&o,(int64_t)v)) goto fail;
  int64_t r=(int64_t)v, ov=r;
  while(pos<b.n){
    int vv; uint64_t win=peek(&b,pos,&vv); int ones=__builtin_ctzll(~win);
    if(ones>=8) goto fail;
    if(ones>=vv) goto fail;           /* ran out inside an op code */
    pos += (uint64_t)ones+1;          /* the ones and the terminating 0 */
    switch(ones){
    case 0: if(push(&o,r)) goto fail; break;
    case 1: ov=r; r=WADD(r,1); if(push(&o,r)) goto fail; break;
    case 2: ov=r; r=WADD(r,-1); if(push(&o,r)) goto fail; break;
    case 3: { int64_t x=W2(r,ov); ov=r; r=x; if(push(&o,r)) goto fail; } break;
    case 4: { uint64_t q=0; for(;;){ int v2; uint64_t w2=peek(&b,pos,&v2); if(!v2) goto fail; if(w2){ int z=__builtin_ctzll(w2); q+=(uint64_t)z; pos+=(uint64_t)z; break; } q+=(uint64_t)v2; pos+=(uint64_t)v2; } pos++;
              uint64_t rem=0; for(int i=0;i<k;i++){ if(pos>=b.n) goto fail; if(bit(&b,pos)) rem|=1ull<<i; pos++; }
              int64_t pred = o.n>=2 ? W2(r,ov) : r; int64_t x=WADD(pred,unzigzag((q<<k)|rem)); if(push(&o,x)) goto fail; ov=r; r=x; } break;
    case 5: { uint64_t x; if(!read_int(&b,&pos,&x)) goto fail; if(push(&o,(int64_t)x)) goto fail; ov=r; r=(int64_t)x; } break;
    case 6: { if(pos+1>=b.n) goto fail; int t=(bit(&b,pos)<<1)|bit(&b,pos+1); pos+=2; uint64_t cnt;
              if(!read_fib(&b,&pos,&cnt)) goto fail;
              if(cnt > MAX_OUT-o.n) goto fail;
              for(uint64_t i=0;i<cnt;i++){
                if(t==1){ ov=r; r=WADD(r,1); } else if(t==2){ ov=r; r=WADD(r,-1); } else if(t==3){ int64_t x=W2(r,ov); ov=r; r=x; }
                if(push(&o,r)) goto fail; } } break;
    case 7: { uint64_t d,l; if(!read_fib(&b,&pos,&d)||!read_fib(&b,&pos,&l)) goto fail;
              if(d<2 || l<MATCH_MIN_LEN || d>o.n || l > MAX_OUT-o.n) goto fail;
              for(uint64_t j=0;j<l;j++) if(push(&o,o.v[o.n-d])) goto fail;
              ov=o.v[o.n-2]; r=o.v[o.n-1]; } break;
    }
  }
  *out=o.v; return (long)o.n;
fail:
  free(o.v); return -1;
}
long zrw_decode(const uint8_t *in, size_t len, int64_t **out){
  *out=NULL;
  if(len<4) return -1;
  int k=0; size_t off=4; uint32_t L;
  if(len>=8 && in[0]==0x5A && in[1]==0x57 && in[2]==0x02){
    uint32_t L2; memcpy(&L2,in+4,4);
    if(in[3]<=3 && 8+((uint64_t)L2+7)/8==len){ k=in[3]; off=8; }
  }
  memcpy(&L, in+(off==8?4:0), 4);
  if(off+((uint64_t)L+7)/8 > len) return -1;
  return zrw_decode_bits(in+off,L,k,out);
}
