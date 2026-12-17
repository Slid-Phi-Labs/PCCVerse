/* zrw-heal c IN.i32 OUT [B]   |   zrw-heal d IN OUT.i32
 * Container: magic "ZRWH", u32 n, u32 B, u64 nbits, then the packed bit stream.
 * On decode, missing values are written as 0 and reported on stderr. */
#include "heal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t *slurp(const char *f, size_t *n){ FILE *fp=fopen(f,"rb"); if(!fp) return NULL; fseek(fp,0,SEEK_END); long L=ftell(fp); rewind(fp); uint8_t *p=malloc(L?L:1); if(L && fread(p,1,L,fp)!=(size_t)L){ fclose(fp); free(p); return NULL; } fclose(fp); *n=(size_t)L; return p; }
int main(int argc,char**argv){
  if(argc<4){ fprintf(stderr,"usage: zrw-heal c IN.i32 OUT [B=128] | d IN OUT.i32\n"); return 2; }
  size_t n; uint8_t *in=slurp(argv[2],&n); if(!in){ perror(argv[2]); return 1; }
  FILE *fo=fopen(argv[3],"wb"); if(!fo){ perror(argv[3]); return 1; }
  if(argv[1][0]=='c'){
    size_t m=n/4, B=argc>4?(size_t)atol(argv[4]):128; int64_t *x=malloc((m?m:1)*8); for(size_t i=0;i<m;i++){ int32_t v; memcpy(&v,in+4*i,4); x[i]=v; }
    uint8_t *bits; uint64_t nb; if(zrwh_encode(x,m,B,&bits,&nb)){ fprintf(stderr,"encode failed\n"); return 1; }
    uint32_t h[2]={(uint32_t)m,(uint32_t)B}; fwrite("ZRWH",1,4,fo); fwrite(h,4,2,fo); fwrite(&nb,8,1,fo); fwrite(bits,1,(nb+7)/8,fo);
  } else {
    if(n<20 || memcmp(in,"ZRWH",4)){ fprintf(stderr,"not a ZRWH file\n"); return 1; }
    uint32_t h[2]; uint64_t nb; memcpy(h,in+4,8); memcpy(&nb,in+12,8); if((nb+7)/8 > n-20){ fprintf(stderr,"truncated\n"); return 1; }
    int64_t *x; uint8_t *ok; long rep, lost; if(zrwh_decode(in+20,nb,h[0],h[1],&x,&ok,&rep,&lost)){ fprintf(stderr,"out of memory\n"); return 1; }
    size_t miss=0; for(size_t i=0;i<h[0];i++){ int32_t v=(int32_t)x[i]; if(!ok[i]) miss++; fwrite(&v,4,1,fo); }
    if(rep||lost||miss) fprintf(stderr,"repaired %ld damaged region(s); lost %ld; %zu value(s) missing (written as 0)\n",rep,lost,miss);
  }
  fclose(fo); return 0;
}
