/* TRUSTREAM — C port of trustream.py. Byte-identical streams. */
#include "trustream.h"
#include <stdlib.h>
#include <string.h>

size_t ts_bound(size_t n){ return n + 3*((n+TS_TILE-1)/TS_TILE); }

static int is_zero(const uint8_t *t, size_t n){ for(size_t i=0;i<n;i++) if(t[i]) return 0; return 1; }
/* Exact u8 arithmetic ramp: t[i] == (start + step*i) mod 256, step taken in -128..127. */
static int is_ramp(const uint8_t *t, size_t n, int *start, int *step){
  if(n<2) return 0;
  int s=t[0], d=(t[1]-t[0]+256)%256; if(d>127) d-=256;
  for(size_t i=2;i<n;i++) if((uint8_t)(s + d*(long)i) != t[i]) return 0;
  *start=s; *step=d; return 1;
}
size_t ts_encode(const uint8_t *in, size_t n, uint8_t *out){
  size_t o=0;
  for(size_t off=0; off<n; off+=TS_TILE){
    size_t L = n-off < TS_TILE ? n-off : TS_TILE; const uint8_t *t=in+off; int s,d;
    if(is_zero(t,L)){ out[o++]=TS_ZERO; out[o++]=(uint8_t)L; out[o++]=(uint8_t)(L>>8); }
    else if(is_ramp(t,L,&s,&d)){ out[o++]=TS_MATH; out[o++]=(uint8_t)L; out[o++]=(uint8_t)(L>>8); out[o++]=(uint8_t)(int8_t)d; out[o++]=(uint8_t)s; }
    else { out[o++]=TS_STORE; out[o++]=(uint8_t)L; out[o++]=(uint8_t)(L>>8); memcpy(out+o,t,L); o+=L; }
  }
  return o;
}
long ts_decode(const uint8_t *in, size_t n, uint8_t **out){
  size_t cap = n*64 + 16, o=0, pos=0; uint8_t *b=malloc(cap); if(!b) return -1;   /* ZERO frames: 3 -> up to 65535 bytes */
  while(pos<n){
    if(pos+3>n) goto bad;
    int tag=in[pos]; size_t L = in[pos+1] | ((size_t)in[pos+2]<<8); pos+=3;
    if(o+L>cap){ size_t nc=cap*2+L; uint8_t *q=realloc(b,nc); if(!q){ free(b); return -1; } b=q; cap=nc; }
    if(tag==TS_ZERO){ memset(b+o,0,L); }
    else if(tag==TS_MATH){ if(pos+2>n) goto bad; int d=(int8_t)in[pos], s=in[pos+1]; pos+=2;
      for(size_t i=0;i<L;i++) b[o+i]=(uint8_t)(s + d*(long)i); }
    else if(tag==TS_STORE){ if(pos+L>n) goto bad; memcpy(b+o,in+pos,L); pos+=L; }
    else if(tag==TS_PHRASE){ free(b); return -2; }
    else goto bad;
    o+=L;
  }
  *out=b; return (long)o;
bad:
  free(b); return -1;
}
