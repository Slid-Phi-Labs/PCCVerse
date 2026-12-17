/* bench FILE.i32 [reps] [fast] — in-process encode/decode timing of the C port. */
#include "zrw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static double now(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+t.tv_nsec*1e-9; }
int main(int argc,char**argv){
  if(argc<2){ fprintf(stderr,"usage: bench FILE.i32 [reps] [fast]\n"); return 2; }
  FILE*f=fopen(argv[1],"rb"); if(!f){ perror(argv[1]); return 1; }
  fseek(f,0,2); long nb=ftell(f); rewind(f); int32_t*r=malloc(nb); if(fread(r,1,nb,f)!=(size_t)nb) return 1; fclose(f);
  size_t n=nb/4; int64_t*x=malloc(n*8); for(size_t i=0;i<n;i++) x[i]=r[i];
  int reps=argc>2?atoi(argv[2]):5, fast=argc>3&&atoi(argv[3]);
  uint8_t*o=0; long L=0; double t=now(); for(int k=0;k<reps;k++){ free(o); L=fast?zrw_encode_fast(x,n,&o):zrw_encode(x,n,&o); } double te=(now()-t)/reps;
  int64_t*y=0; long m=0; t=now(); for(int k=0;k<reps;k++){ free(y); m=zrw_decode(o,L,&y); } double td=(now()-t)/reps;
  int ok=m==(long)n && !memcmp(x,y,n*8);
  const char *name=strrchr(argv[1],'/'); name=name?name+1:argv[1];
  printf("%s %-22s %8zu vals %7.2fx  enc %7.1f MB/s  dec %7.1f MB/s  ok=%d\n",fast?"fast ":"exact",name,n,(double)nb/L,nb/1e6/te,nb/1e6/td,ok);
  return !ok;
}
