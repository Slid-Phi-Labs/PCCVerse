#include "blackjack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){ srand(9); long ok=0,rej=0; int64_t base[3000]; base[0]=50; for(int i=1;i<3000;i++){ base[i]=base[i-1]+(rand()%5)-2; if(base[i]<0) base[i]=0; if(i%71==0) base[i]=rand(); }
 uint8_t *g; long gl=bj_compress(base,3000,&g); uint8_t *gf; long gfl=bj_compress_file_v3((const uint8_t*)base,sizeof base,&gf); uint64_t sv[5]={2,30,400,5000,60000}; uint8_t *gs; long gsl=bj_compress_set(sv,5,&gs);
 for(int t=0;t<30000;t++){ int which=t%3; const uint8_t *src=which==0?g:which==1?gf:gs; long sl=which==0?gl:which==1?gfl:gsl; size_t n; uint8_t *buf;
  if(t%2){ n=(size_t)(rand()%200); buf=malloc(n+1); for(size_t i=0;i<n;i++) buf[i]=(uint8_t)rand(); } else { n=(size_t)sl; buf=malloc(n); memcpy(buf,src,n); int f=1+rand()%4; for(int k=0;k<f;k++){ size_t b=(size_t)rand()%(n*8); buf[b>>3]^=(uint8_t)(1u<<(b&7)); } }
  long r; if(which==0){ int64_t *o; r=bj_decompress(buf,n,&o); if(r>=0) free(o); } else if(which==1){ uint8_t *o; r=bj_decompress_file_v3(buf,n,&o); if(r>=0) free(o); } else { uint64_t *o; r=bj_decompress_set(buf,n,&o); if(r>0) free(o); }
  if(r<0) rej++; else ok++; free(buf); }
 free(g); free(gf); free(gs);
 printf("fuzz: %ld decoded, %ld rejected, no crashes\n",ok,rej); return 0; }
