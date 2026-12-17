#include "zrw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){ srand(7); long ok=0, rej=0;
  /* random garbage + mutated valid streams must never crash */
  int64_t base[5000]; base[0]=100; for(int i=1;i<5000;i++){ base[i]=base[i-1]+(rand()%7)-3; if(base[i]<0) base[i]=0; if(i%97==0) base[i]=rand()%100000; }
  uint8_t *good; long gl=zrw_encode(base,5000,&good);
  for(int t=0;t<20000;t++){
    size_t n; uint8_t *buf;
    if(t%2){ n=(size_t)(rand()%300); buf=malloc(n+1); for(size_t i=0;i<n;i++) buf[i]=(uint8_t)rand(); }
    else { n=(size_t)gl; buf=malloc(n); memcpy(buf,good,n); int f=1+rand()%4; for(int k=0;k<f;k++){ size_t b=(size_t)rand()%(n*8); buf[b>>3]^=(uint8_t)(1u<<(b&7)); } }
    int64_t *o; long m=zrw_decode(buf,n,&o); if(m<0) rej++; else { ok++; free(o); } free(buf);
  }
  printf("fuzz: %ld decoded, %ld rejected, no crashes\n",ok,rej); free(good); return 0; }
