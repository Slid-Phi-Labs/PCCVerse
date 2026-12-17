/* bench ints FILE.i32 | file FILE — in-process timing of the C port. */
#include "blackjack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static double now(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+t.tv_nsec*1e-9; }
int main(int argc,char**argv){
  if(argc<3) return 2;
  FILE*f=fopen(argv[2],"rb"); if(!f) return 1; fseek(f,0,2); long nb=ftell(f); rewind(f); uint8_t*b=malloc(nb); if(fread(b,1,nb,f)!=(size_t)nb) return 1; fclose(f);
  uint8_t*o; long L; double t, te, td; int ok;
  if(!strcmp(argv[1],"ints")){ size_t n=nb/4; int64_t*x=malloc(n*8); for(size_t i=0;i<n;i++){ int32_t v; memcpy(&v,b+4*i,4); x[i]=v; }
    t=now(); L=bj_compress(x,n,&o); te=now()-t; int64_t*y; t=now(); long m=bj_decompress(o,L,&y); td=now()-t; ok=m==(long)n&&!memcmp(x,y,n*8); }
  else { t=now(); L=bj_compress_file_v3(b,nb,&o); te=now()-t; uint8_t*y; t=now(); long m=bj_decompress_file_v3(o,L,&y); td=now()-t; ok=m==nb&&!memcmp(b,y,nb); }
  printf("C   %-5s %8.2f MB  %6.2fx  enc %7.1f MB/s  dec %7.1f MB/s  ok=%d\n",argv[1],nb/1e6,(double)nb/L,nb/1e6/te,nb/1e6/td,ok); return !ok; }
