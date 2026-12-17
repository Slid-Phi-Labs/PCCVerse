#include "trustream.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static double now(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+t.tv_nsec*1e-9; }
int main(int c,char**v){ if(c<2) return 2; FILE*f=fopen(v[1],"rb"); if(!f) return 1; fseek(f,0,2); long n=ftell(f); rewind(f); uint8_t*b=malloc(n); if(fread(b,1,n,f)!=(size_t)n) return 1; fclose(f);
  uint8_t*o=malloc(ts_bound(n)); double t=now(); size_t L=0; for(int r=0;r<10;r++) L=ts_encode(b,n,o); double te=(now()-t)/10;
  uint8_t*d=NULL; long m=0; t=now(); for(int r=0;r<10;r++){ free(d); m=ts_decode(o,L,&d); } double td=(now()-t)/10;
  printf("C: %.1f MB -> %.2f MB, enc %.0f MB/s, dec %.0f MB/s, ok=%d\n",n/1e6,L/1e6,n/1e6/te,n/1e6/td,m==n&&!memcmp(b,d,n)); return 0; }
