#include "trustream.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){ srand(3); long ok=0,rej=0; uint8_t src[30000]; for(int i=0;i<30000;i++) src[i]= i<8000?0: i<16000?(uint8_t)(i*3): (uint8_t)rand();
  uint8_t *g=malloc(ts_bound(30000)); size_t gl=ts_encode(src,30000,g);
  for(int t=0;t<30000;t++){ size_t n; uint8_t *b;
    if(t%2){ n=(size_t)(rand()%300); b=malloc(n+1); for(size_t i=0;i<n;i++) b[i]=(uint8_t)rand(); }
    else { n=gl; b=malloc(n); memcpy(b,g,n); for(int k=0;k<1+rand()%4;k++){ size_t x=(size_t)rand()%(n*8); b[x>>3]^=(uint8_t)(1u<<(x&7)); } }
    uint8_t *o; long r=ts_decode(b,n,&o); if(r<0) rej++; else { ok++; free(o); } free(b); }
  free(g); printf("fuzz: %ld decoded, %ld rejected, no crashes\n",ok,rej); return 0; }
