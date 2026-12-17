/* heal_bench [trials] — same synthetic series and flip test as ../bench_heal.mjs, in C. */
#include "heal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
static unsigned seed=7; static double rnd(void){ seed=(seed*1103515245u+12345u)&0x7fffffffu; return seed/(double)0x7fffffff; }
static double now(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+t.tv_nsec*1e-9; }
int main(int argc,char**argv){
  int N=argc>1?atoi(argv[1]):300; size_t n=5000; int64_t x[5000]; long v=100;
  for(size_t i=0;i<n;i++){ double m=rnd(); if(m<0.3){} else if(m<0.55) v+=1; else if(m<0.7) v-=1; else v+=lround((rnd()-0.5)*20); x[i]=v; }
  printf("| B | flips | bits/value | avg bad values | worst | fully recovered | decode time per damaged stream |\n|---|---|---|---|---|---|---|\n");
  for(int flips=1;flips<=10;flips= flips==1?3:10) { for(size_t B=64;B<=256;B*=2){
    uint8_t *bits; uint64_t nb; zrwh_encode(x,n,B,&bits,&nb);
    long tot=0,worst=0,perfect=0; double tt=0; uint8_t *cp=malloc((nb+7)/8);
    for(int t=0;t<N;t++){ memcpy(cp,bits,(nb+7)/8); for(int f=0;f<flips;f++){ uint64_t p=(uint64_t)(rnd()*nb); if(p>=nb) p=nb-1; cp[p>>3]^=(uint8_t)(1u<<(p&7)); }
      int64_t *o; uint8_t *ok; double t0=now(); zrwh_decode(cp,nb,n,B,&o,&ok,NULL,NULL); tt+=now()-t0;
      long bad=0; for(size_t i=0;i<n;i++) if(!ok[i]||o[i]!=x[i]) bad++; tot+=bad; if(bad>worst) worst=bad; if(!bad) perfect++; free(o); free(ok); }
    printf("| %zu | %d | %.2f | %.1f | %ld | %.0f%% | %.1f ms |\n",B,flips,(double)nb/n,(double)tot/N,worst,100.0*perfect/N,1000*tt/N);
    free(cp); free(bits); }
    if(flips==10) break; }
  return 0; }
