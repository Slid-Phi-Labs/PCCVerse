/* Blackjack v4 — C port of blackjack-compression index.js (v1.5.1).
 * Encoder output is byte-identical with the JS library; the decoder follows the JS decoder,
 * including stopping quietly (partial output) where the JS decoder breaks out.
 * GNU GPLv3, Slid Phi Labs. */
#include "blackjack.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* The JS codecs' FIB table, entry for entry (as the doubles JS holds). Entries 75-79 are not
 * true Fibonacci numbers; the JS encoder and decoder both use them, so we do too. */
static const uint64_t FIB[80]={1ull,2ull,3ull,5ull,8ull,13ull,21ull,34ull,55ull,89ull,144ull,233ull,377ull,610ull,987ull,1597ull,2584ull,4181ull,6765ull,10946ull,17711ull,28657ull,46368ull,75025ull,121393ull,196418ull,317811ull,514229ull,832040ull,1346269ull,2178309ull,3524578ull,5702887ull,9227465ull,14930352ull,24157817ull,39088169ull,63245986ull,102334155ull,165580141ull,267914296ull,433494437ull,701408733ull,1134903170ull,1836311903ull,2971215073ull,4807526976ull,7778742049ull,12586269025ull,20365011074ull,32951280099ull,53316291173ull,86267571272ull,139583862445ull,225851433717ull,365435296162ull,591286729879ull,956722026041ull,1548008755920ull,2504730781961ull,4052739537881ull,6557470319842ull,10610209857723ull,17167680177565ull,27777890035288ull,44945570212853ull,72723460248141ull,117669030460994ull,190392490709135ull,308061521170129ull,498454011879264ull,806515533049393ull,1304969544928657ull,2111485077978050ull,3416454622906707ull,5537939700884757ull,8954394323791464ull,14492334024676220ull,23446728348467684ull,37939062373143904ull};
static void init(void){}
#define SAFE_MAX 9007199254740991ull

/* ---------- growable bit vector (LSB-first in bytes, as packBits) ---------- */
typedef struct { uint8_t *p; size_t cap; uint64_t n; int err; } Bits;
static void put(Bits *b, int bit){
  size_t byte=(size_t)(b->n>>3);
  if(byte>=b->cap){ size_t nc=b->cap?b->cap*2:256; while(nc<=byte) nc*=2; uint8_t *q=realloc(b->p,nc); if(!q){ b->err=1; return; } memset(q+b->cap,0,nc-b->cap); b->p=q; b->cap=nc; }
  if(bit) b->p[byte]|=(uint8_t)(1u<<(b->n&7));
  b->n++;
}
static void putv(Bits *b, const int *v, int k){ for(int i=0;i<k;i++) put(b,v[i]); }
static void put_fib(Bits *b, uint64_t e){          /* encodeFibBits: Zeckendorf(e+1) LSB-first + 1 */
  uint64_t t=e+1; int n=0; for(int i=79;i>=0;i--) if(FIB[i]<=t){ n=i; break; }
  int r[80]={0}; for(int i=n;i>=0;){ if(FIB[i]<=t){ r[i]=1; t-=FIB[i]; i-=2; } else i--; }
  for(int i=0;i<=n;i++) put(b,r[i]);
  put(b,1);
}
static void put_omega(Bits *b, int64_t e){         /* encodeOmegaBits (t<1 clamps to 1, as JS) */
  uint64_t t = e+1 < 1 ? 1 : (uint64_t)e+1; int out[512]; int len=1; out[0]=0;
  while(t>1){ int cur[64], cl=0; uint64_t r=t; while(r>0){ cur[cl++]=(int)(r&1); r>>=1; }
    /* prepend cur (MSB first) */
    memmove(out+cl,out,sizeof(int)*len); for(int i=0;i<cl;i++) out[i]=cur[cl-1-i]; len+=cl; t=(uint64_t)cl-1; }
  putv(b,out,len);
}
static int put_int(Bits *b, int64_t e){            /* encodeIntBits */
  if(e>=0 && e<=10000){ put_fib(b,(uint64_t)e); return 0; }
  if(e<0) return -1;                               /* JS silently writes omega(0) here and loses the value */
  static const int pre[7]={1,1,1,1,1,1,0}; putv(b,pre,7); put_omega(b,e); return 0;
}
static void put_rice(Bits *b, uint64_t e, int k){ uint64_t q=e>>k; for(uint64_t i=0;i<q;i++) put(b,0); put(b,1); for(int i=0;i<k;i++) put(b,(int)((e>>i)&1)); }
static uint64_t zz(int64_t e){ return e>=0 ? (uint64_t)e*2 : (uint64_t)(-e)*2-1; }
static int64_t uzz(uint64_t e){ return (e&1) ? (int64_t)(0u-((e>>1)+1)) : (int64_t)(e>>1); }

/* ---------- reading (bits past the packed data read as 0, as JS `undefined>>k`) ---------- */
typedef struct { const uint8_t *p; size_t nbytes; uint64_t n, off; } R;   /* off = bit offset where this view starts */
static inline int bit(const R *r, uint64_t i){ uint64_t j=i+r->off; size_t byte=(size_t)(j>>3); return byte<r->nbytes ? (r->p[byte]>>(j&7))&1 : 0; }
static int read_fib(const R *r, uint64_t t, uint64_t *val, uint64_t *end){
  uint64_t lim = t+80 < r->n ? t+80 : r->n; uint64_t s=0; int prev=0;
  for(uint64_t i=t;i<lim;i++){ int x=bit(r,i);
    if(x && prev){ if(s==0 || s-1>SAFE_MAX) return 0; *val=s-1; *end=i+1; return 1; }
    if(x) s+=FIB[i-t];
    prev=x; }
  return 0;
}
static int read_omega(const R *r, uint64_t t, uint64_t *val, uint64_t *end){
  uint64_t p=t, len=1;
  while(p<r->n && bit(r,p)){ if(p+len+1>r->n) return 0; if(len>62) return 0; uint64_t v=0; for(uint64_t i=0;i<len+1;i++) v=(v<<1)|(uint64_t)bit(r,p+i); p+=len+1; len=v; }
  if(p>=r->n || bit(r,p)) return 0;
  p++; *val=len-1; *end=p; return 1;
}
static int read_int(const R *r, uint64_t t, uint64_t *val, uint64_t *end){   /* decodeIntAt: omega prefix first */
  if(t+7<=r->n){ int ok=1; for(int i=0;i<6;i++) if(!bit(r,t+i)) ok=0; if(ok && !bit(r,t+6) && read_omega(r,t+7,val,end)) return 1; }
  return read_fib(r,t,val,end);
}
static int read_rice(const R *r, uint64_t t, int k, uint64_t *val, uint64_t *end){
  uint64_t p=t, q=0; while(p<r->n && !bit(r,p)){ q++; p++; } if(p>=r->n) return 0; p++;
  uint64_t s=0; for(int i=0;i<k;i++){ if(p>=r->n) return 0; if(bit(r,p++)) s|=1ull<<i; }
  *val=(q<<k)|s; *end=p; return 1;
}

/* ---------- BlackjackBaseV4 ---------- */
enum { OP_REPEAT, OP_INC, OP_DEC, OP_D2, OP_RICE, OP_NORMAL };
/* codes per variant: for each op, (ones, terminated) => `ones` 1-bits then a 0 if terminated. */
typedef struct { int ones, term; } Code;
static void codes_for(char v, Code c[6]){
  int order[6]; /* op order of increasing code length */
  switch(v){
    case 'E': { int o[6]={OP_NORMAL,OP_REPEAT,OP_INC,OP_DEC,OP_D2,OP_RICE}; memcpy(order,o,sizeof o); } break;
    case 'I': { int o[6]={OP_INC,OP_REPEAT,OP_DEC,OP_D2,OP_RICE,OP_NORMAL}; memcpy(order,o,sizeof o); } break;
    case 'G': { int o[6]={OP_D2,OP_REPEAT,OP_INC,OP_DEC,OP_RICE,OP_NORMAL}; memcpy(order,o,sizeof o); } break;
    case 'R': { int o[6]={OP_RICE,OP_REPEAT,OP_INC,OP_DEC,OP_D2,OP_NORMAL}; memcpy(order,o,sizeof o); } break;
    default:  { int o[6]={OP_REPEAT,OP_INC,OP_DEC,OP_D2,OP_RICE,OP_NORMAL}; memcpy(order,o,sizeof o); } break;
  }
  for(int i=0;i<6;i++){ c[order[i]].ones=i; c[order[i]].term = i<5; }   /* last code is five 1s, no 0 */
}
static void put_code(Bits *b, Code c){ for(int i=0;i<c.ones;i++) put(b,1); if(c.term) put(b,0); }
static int base_encode(char v, int k, const int64_t *e, size_t n, Bits *t){
  if(!n) return 0;
  Code C[6]; codes_for(v,C);
  if(put_int(t,e[0])) return -1;
  int64_t r=e[0], o=e[0];
  for(size_t i=1;i<n;i++){
    int64_t s=e[i], c=2*r-o; int op;
    if(s==r) op=OP_REPEAT; else if(s==r+1) op=OP_INC; else if(s==r-1) op=OP_DEC;
    else if(s==c && i>=2) op=OP_D2;
    else { int64_t d=s-c, lim=(int64_t)1<<(k+4); op = (d>-lim && d<lim) ? OP_RICE : OP_NORMAL; }
    put_code(t,C[op]);
    if(op==OP_RICE){ int64_t d=s-(i>=2?2*r-o:r); put_rice(t,zz(d),k); o=r; r=s; }
    else if(op==OP_NORMAL){ if(put_int(t,s)) return -1; o=r; r=s; }
    else if(op==OP_INC){ o=r; r+=1; } else if(op==OP_DEC){ o=r; r-=1; }
    else if(op==OP_D2){ int64_t x=2*r-o; o=r; r=x; } else o=r;
  }
  return t->err ? -1 : 0;
}
/* Wrapping arithmetic for the decoder: damaged streams can drive values past int64. */
static inline int64_t W2(int64_t a,int64_t b){ return (int64_t)((uint64_t)a*2u-(uint64_t)b); }
static inline int64_t WADD(int64_t a,int64_t b){ return (int64_t)((uint64_t)a+(uint64_t)b); }
typedef struct { int64_t *v; size_t n, cap; int err; } Vec;
static void vpush(Vec *a, int64_t x){ if(a->n==a->cap){ size_t nc=a->cap?a->cap*2:256; int64_t *q=realloc(a->v,nc*sizeof *q); if(!q){ a->err=1; return; } a->v=q; a->cap=nc; } a->v[a->n++]=x; }
#define MAXVALS ((size_t)1<<31)
static void base_decode(char v, int k, const R *r, uint64_t start, Vec *out){
  Code C[6]; codes_for(v,C); int op_by_ones[6], last_unterm=-1;
  for(int op=0;op<6;op++){ op_by_ones[C[op].ones]=op; if(!C[op].term) last_unterm=op; }
  uint64_t val,end; if(start>=r->n) return;
  if(!read_int(r,start,&val,&end)) return;
  vpush(out,(int64_t)val); int64_t o=(int64_t)val, s=(int64_t)val; uint64_t p=end;
  while(p<r->n && !out->err && out->n<MAXVALS){
    int ones=0, op=-1;
    while(p<r->n){ int b=bit(r,p); p++;
      if(b){ ones++; if(ones==5){ op=last_unterm; break; } }
      else { op=op_by_ones[ones]; break; } }
    if(op<0) break;
    if(op==OP_REPEAT){ vpush(out,o); s=o; }
    else if(op==OP_INC){ s=o; o=WADD(o,1); vpush(out,o); }
    else if(op==OP_DEC){ s=o; o=WADD(o,-1); vpush(out,o); }
    else if(op==OP_D2){ int64_t x=W2(o,s); s=o; o=x; vpush(out,o); }
    else if(op==OP_RICE){ if(!read_rice(r,p,k,&val,&end)) break; p=end; int64_t x=WADD(out->n>=2?W2(o,s):o, uzz(val)); vpush(out,x); s=o; o=x; }
    else { if(!read_int(r,p,&val,&end)) break; vpush(out,(int64_t)val); s=o; o=(int64_t)val; p=end; }
  }
}
static int optimal_k(const int64_t *e, size_t n){
  if(n<3) return 0;                 /* JS passes [0] when there are no residuals -> mean 0 -> k 0 */
  double t=0; for(size_t i=2;i<n;i++){ int64_t res=e[i]-(2*e[i-1]-e[i-2]); t+=fabs((double)res); }
  double m=t/(double)(n-2); if(m<1) return 0;
  int r=(int)floor(log2(m)); return r<0?0:(r>12?12:r);
}
static long pack(const Bits *b, uint8_t **out){
  size_t nb=(size_t)((b->n+7)/8); uint8_t *p=calloc(nb+4,1); if(!p) return -1;
  uint32_t L=(uint32_t)b->n; memcpy(p,&L,4); if(nb) memcpy(p+4,b->p,nb); *out=p; return (long)(nb+4);
}
long bj_compress(const int64_t *e, size_t n, uint8_t **out){
  init(); Bits all={0};
  if(n){
    int k=optimal_k(e,n); const char V[5]={'C','E','I','G','R'}; Bits best={0}; int bi=-1;
    for(int i=0;i<5;i++){ Bits t={0}; if(base_encode(V[i],k,e,n,&t)){ free(t.p); free(best.p); return -1; }
      if(bi<0 || t.n<best.n){ free(best.p); best=t; bi=i; } else free(t.p); }
    static const int H[5][3]={{0,0,0},{0,0,1},{0,1,0},{0,1,1},{1,0,0}};
    putv(&all,H[bi],3); put_rice(&all,(uint64_t)k,2);
    for(uint64_t i=0;i<best.n;i++) put(&all,(best.p[i>>3]>>(i&7))&1);
    free(best.p);
    if(all.err || all.n>0xFFFFFFFFull){ free(all.p); return -1; }
  }
  long L=pack(&all,out); free(all.p); return L;
}
long bj_decompress(const uint8_t *in, size_t len, int64_t **out){
  init(); *out=NULL; if(len<4) return -1;
  uint32_t L; memcpy(&L,in,4); if((uint64_t)L > (uint64_t)(len-4)*8 + 64) return -1;   /* JS would read zeros; refuse absurd lengths */
  R r={in+4,len-4,L,0}; Vec v={0};
  if(r.n>=3){
    int h=(bit(&r,0)<<2)|(bit(&r,1)<<1)|bit(&r,2);
    char var = h==1?'E':h==2?'I':h==3?'G':h==4?'R':'C';
    uint64_t k,end; if(read_rice(&r,3,2,&k,&end) && k<=60){ base_decode(var,(int)k,&r,end,&v); }
  }
  if(v.err){ free(v.v); return -1; }
  *out=v.v; return (long)v.n;
}
long bj_compress_bytes(const uint8_t *b, size_t n, uint8_t **out){
  if(!n) return bj_compress(NULL,0,out);
  int64_t *t=malloc(n*sizeof *t); if(!t) return -1; t[0]=b[0];
  for(size_t i=1;i<n;i++) t[i]=(int64_t)b[i]-b[i-1]+255;
  long L=bj_compress(t,n,out); free(t); return L;
}
long bj_decompress_bytes(const uint8_t *in, size_t len, uint8_t **out){
  int64_t *t; long n=bj_decompress(in,len,&t); if(n<0) return -1;
  uint8_t *b=malloc(n?n:1); if(!b){ free(t); return -1; }
  if(n){ b[0]=(uint8_t)(t[0]&255); for(long i=1;i<n;i++) b[i]=(uint8_t)(((uint64_t)b[i-1]+(uint64_t)t[i]-255u)&255u); }
  free(t); *out=b; return n;
}

/* ---------- compressFileV3: LZ77 (Map of 3-byte keys, last 64 positions) + 4 streams ---------- */
typedef struct { uint32_t pos[64]; int cnt; } Chain;
/* JS keeps a Map from the 24-bit key to its last 64 positions. Here: a lazily zeroed 2^24 index
 * into a pool of chains, allocated on first use of a key. */
long bj_compress_file_v3(const uint8_t *e, size_t n, uint8_t **out){
  uint32_t *tab=calloc((size_t)1<<24,sizeof(uint32_t)); Chain *pool=NULL; size_t np=0, cp=0;
  if(!tab) return -1;
  Vec types={0}, lits={0}, dists={0}, lens={0}; size_t o=0;
  while(o<n){
    size_t best=0, bd=0;
    if(o+4<=n){
      uint32_t key=((uint32_t)e[o]<<16)|((uint32_t)e[o+1]<<8)|e[o+2];
      Chain *c = tab[key] ? &pool[tab[key]-1] : NULL;
      if(c){ for(int t=c->cnt-1; t>=0 && t>c->cnt-30; t--){
          size_t rpos=c->pos[t], dist=o-rpos; if(dist>32768||dist==0) continue;
          size_t a=0; while(o+a<n && a<258 && e[rpos+a]==e[o+a]) a++;
          if(a>=4 && a>best){ best=a; bd=dist; if(a>=32) break; } } }
      if(!c){ if(np==cp){ size_t nc=cp?cp*2:1024; Chain *q=realloc(pool,nc*sizeof *q); if(!q) goto oom; pool=q; cp=nc; }
              pool[np].cnt=0; tab[key]=(uint32_t)(++np); c=&pool[np-1]; }
      if(c->cnt<64) c->pos[c->cnt++]=(uint32_t)o; else { memmove(c->pos,c->pos+1,63*sizeof(uint32_t)); c->pos[63]=(uint32_t)o; }
    }
    if(best>=4){ vpush(&types,1); vpush(&dists,(int64_t)bd); vpush(&lens,(int64_t)best); o+=best; }
    else { vpush(&types,0); vpush(&lits,e[o]); o++; }
  }
  free(tab); tab=NULL; free(pool); pool=NULL;
  if(types.err||lits.err||dists.err||lens.err) goto oom;
  {
    int64_t zero=0; uint8_t *c=0,*l=0,*d=0,*g=0; long cl,ll,dl,gl;
    cl = types.n ? bj_compress(types.v,types.n,&c) : bj_compress(&zero,1,&c);
    ll = lits.n  ? bj_compress(lits.v,lits.n,&l)   : bj_compress(&zero,1,&l);
    if(dists.n) dl=bj_compress(dists.v,dists.n,&d); else { d=calloc(4,1); dl=4; }
    if(lens.n)  gl=bj_compress(lens.v,lens.n,&g);   else { g=calloc(4,1); gl=4; }
    free(types.v); free(lits.v); free(dists.v); free(lens.v);
    if(cl<0||ll<0||dl<0||gl<0||!d||!g){ free(c); free(l); free(d); free(g); return -1; }
    size_t f=20+(size_t)cl+ll+dl+gl; uint8_t *u=malloc(f); if(!u){ free(c); free(l); free(d); free(g); return -1; }
    uint32_t h[5]={(uint32_t)n,(uint32_t)cl,(uint32_t)ll,(uint32_t)dl,(uint32_t)gl}; memcpy(u,h,20);
    size_t q=20; memcpy(u+q,c,cl); q+=cl; memcpy(u+q,l,ll); q+=ll; memcpy(u+q,d,dl); q+=dl; memcpy(u+q,g,gl);
    free(c); free(l); free(d); free(g); *out=u; return (long)f;
  }
oom:
  free(tab); free(pool);
  free(types.v); free(lits.v); free(dists.v); free(lens.v); return -1;
}
long bj_decompress_file_v3(const uint8_t *e, size_t len, uint8_t **out){
  *out=NULL; if(len<20) return -1;
  uint32_t h[5]; memcpy(h,e,20); size_t n=h[0];
  if((uint64_t)h[1]+h[2]+h[3]+h[4]+20 > len) return -1;
  if(n > ((size_t)1<<31)) return -1;
  const uint8_t *s[4]; size_t q=20; int64_t *v[4]={0}; long c[4]={0};
  for(int i=0;i<4;i++){ s[i]=e+q; q+=h[i+1]; }
  for(int i=0;i<4;i++) if(h[i+1]>4){ c[i]=bj_decompress(s[i],h[i+1],&v[i]); if(c[i]<0){ for(int j=0;j<4;j++) free(v[j]); return -1; } }
  uint8_t *k=calloc(n?n:1,1); if(!k){ for(int j=0;j<4;j++) free(v[j]); return -1; }
  size_t A=0; long m=0,b=0,B=0;
  for(long t=0;t<c[0];t++){
    if(A>=n) break;
    if(v[0][t]==0){ int64_t x = m<c[1] ? v[1][m] : 0; m++; k[A++]=(uint8_t)x; }   /* JS Uint8Array stores x & 255 */
    else { int64_t dist = b<c[2] ? v[2][b] : 1; b++; int64_t L = B<c[3] ? v[3][B] : 4; B++;
      for(int64_t r=0;r<L && A<n;r++){ int64_t src=WADD((int64_t)A,-dist); k[A] = (src>=0 && (size_t)src<n) ? k[src] : 0; A++; } }
  }
  for(int j=0;j<4;j++) free(v[j]);
  *out=k; return (long)n;
}

/* ---------- combinadic sets (BigInt in JS) ---------- */
typedef struct { uint32_t *d; size_t n, cap; } Big;   /* little-endian base 2^32, n = used limbs */
static void big_free(Big *a){ free(a->d); a->d=NULL; a->n=a->cap=0; }
static int big_res(Big *a, size_t n){ if(n<=a->cap) return 0; size_t nc=a->cap?a->cap:4; while(nc<n) nc*=2; uint32_t *q=realloc(a->d,nc*4); if(!q) return -1; a->d=q; a->cap=nc; return 0; }
static void big_trim(Big *a){ while(a->n && !a->d[a->n-1]) a->n--; }
static int big_set(Big *a, uint64_t v){ if(big_res(a,2)) return -1; a->d[0]=(uint32_t)v; a->d[1]=(uint32_t)(v>>32); a->n=2; big_trim(a); return 0; }
static int big_cmp(const Big *a, const Big *b){ if(a->n!=b->n) return a->n<b->n?-1:1; for(size_t i=a->n;i-->0;) if(a->d[i]!=b->d[i]) return a->d[i]<b->d[i]?-1:1; return 0; }
static int big_add(Big *a, const Big *b){ size_t n=(a->n>b->n?a->n:b->n)+1; if(big_res(a,n)) return -1; for(size_t i=a->n;i<n;i++) a->d[i]=0; uint64_t c=0; for(size_t i=0;i<n;i++){ c+=(uint64_t)a->d[i]+(i<b->n?b->d[i]:0); a->d[i]=(uint32_t)c; c>>=32; } a->n=n; big_trim(a); return 0; }
static void big_sub(Big *a, const Big *b){ int64_t br=0; for(size_t i=0;i<a->n;i++){ int64_t x=(int64_t)a->d[i]-(i<b->n?b->d[i]:0)-br; br = x<0; a->d[i]=(uint32_t)(x+(br?((int64_t)1<<32):0)); } big_trim(a); }
static int big_mul(Big *a, uint64_t m){ if(big_res(a,a->n+2)) return -1; unsigned __int128 c=0; for(size_t i=0;i<a->n;i++){ c+=(unsigned __int128)a->d[i]*m; a->d[i]=(uint32_t)c; c>>=32; } while(c){ a->d[a->n++]=(uint32_t)c; c>>=32; } big_trim(a); return 0; }
static void big_div(Big *a, uint64_t m){ unsigned __int128 r=0; for(size_t i=a->n;i-->0;){ r=(r<<32)|a->d[i]; a->d[i]=(uint32_t)(r/m); r%=m; } big_trim(a); }
static int choose(Big *r, uint64_t n, uint64_t k){            /* chooseBig, same step order (exact) */
  if(n<k) return big_set(r,0);
  if(k==0||k==n) return big_set(r,1);
  if(n-k<k) k=n-k;
  if(big_set(r,1)) return -1;
  for(uint64_t i=0;i<k;i++){ if(big_mul(r,n-i)) return -1; big_div(r,i+1); } return 0;
}
static int cmpu(uint64_t a, uint64_t b){ return a<b?-1:a>b; }
static int u64cmp(const void *a, const void *b){ return cmpu(*(const uint64_t*)a,*(const uint64_t*)b); }
long bj_compress_set(const uint64_t *in, size_t n, uint8_t **out){
  init();
  if(!n){ *out=calloc(4,1); return *out?4:-1; }
  uint64_t *t=malloc(n*8); if(!t) return -1; memcpy(t,in,n*8); qsort(t,n,8,u64cmp);
  for(size_t i=1;i<n;i++) if(t[i]<=t[i-1]){ free(t); return -1; }   /* need unique increasing */
  for(size_t i=0;i<n;i++) if(t[i]>SAFE_MAX){ free(t); return -1; }
  if(n>BJ_SET_MAX){ free(t); return -1; }
  Big s={0}, c={0}; if(big_set(&s,0)){ free(t); return -1; }
  for(size_t i=0;i<n;i++){ if(choose(&c,t[i],i+1)||big_add(&s,&c)){ free(t); big_free(&s); big_free(&c); return -1; } }
  Bits o={0}; static const int pre[3]={1,1,0}; putv(&o,pre,3);
  put_fib(&o,n); put_fib(&o,t[n-1]);
  uint64_t nbits = s.n ? (uint64_t)(s.n-1)*32 + (uint64_t)(64-__builtin_clzll((uint64_t)s.d[s.n-1])) : 1;
  put_fib(&o,nbits);
  if(!s.n) put(&o,0); else for(uint64_t i=nbits;i-->0;) put(&o,(s.d[i>>5]>>(i&31))&1);
  free(t); big_free(&s); big_free(&c);
  if(o.err || o.n>0xFFFFFFFFull){ free(o.p); return -1; }
  long L=pack(&o,out); free(o.p); return L;
}
long bj_decompress_set(const uint8_t *in, size_t len, uint64_t **out){
  init(); *out=NULL;
  if(len<4) return 0;                                   /* JS: short buffer reads as count 0 -> [] */
  uint32_t L; memcpy(&L,in,4); if(L==0) return 0;
  if((uint64_t)L > (uint64_t)(len-4)*8 + 64) return -1;
  R r={in+4,len-4,L,0};
  if(r.n<3 || bit(&r,0)!=1 || bit(&r,1)!=1 || bit(&r,2)!=0) return 0;
  uint64_t cnt,mx,nb,end,p=3;
  if(!read_fib(&r,p,&cnt,&end)) return 0;
  p=end;
  if(!read_fib(&r,p,&mx,&end)) return 0;
  p=end;
  if(!read_fib(&r,p,&nb,&end)) return 0;
  p=end;
  /* Sanity limits (a valid stream always satisfies them): the rank's bits are present, the
   * values are distinct and <= max, and the set is not larger than BJ_SET_MAX. */
  if(nb > r.n - p || cnt > mx+1 || cnt > BJ_SET_MAX) return -1;
  Big f={0}; if(big_res(&f,(size_t)(nb/32+2))){ big_free(&f); return -1; }
  memset(f.d,0,f.cap*4); f.n=(size_t)(nb/32+1);
  for(uint64_t i=0;i<nb;i++) if(bit(&r,p+i)){ uint64_t pos=nb-1-i; f.d[pos>>5] |= 1u<<(pos&31); }
  big_trim(&f);
  if(!cnt){ big_free(&f); return 0; }
  uint64_t *res=malloc(cnt*8); if(!res){ big_free(&f); return -1; }
  Big c={0};
  uint64_t lim = mx+1;                                   /* unrankCombinadic(f, cnt, i+1) */
  for(uint64_t e=cnt;e>=1;e--){
    uint64_t lo=e-1, hi = (e-1>lim?e-1:lim);
    for(;;){ if(choose(&c,hi,e)) goto fail; if(big_cmp(&c,&f)>0) break; hi = 2*hi+1 < 1000000000000000ull ? 2*hi+1 : 1000000000000000ull; if(hi>=1000000000000000ull) break; }
    while(lo<hi){ uint64_t mid=lo+(hi-lo+1)/2; if(choose(&c,mid,e)) goto fail; if(big_cmp(&c,&f)<=0) lo=mid; else hi=mid-1; }
    res[e-1]=lo; if(choose(&c,lo,e)) goto fail; big_sub(&f,&c);
  }
  big_free(&f); big_free(&c); *out=res; return (long)cnt;
fail:
  big_free(&f); big_free(&c); free(res); return -1;
}
