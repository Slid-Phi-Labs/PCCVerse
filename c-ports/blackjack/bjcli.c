/* bj MODE c|d IN OUT   MODE: ints (little-endian int32) | bytes | file | set (little-endian uint64) */
#include "blackjack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t *slurp(const char *f, size_t *n){ FILE *fp=fopen(f,"rb"); if(!fp) return NULL; fseek(fp,0,SEEK_END); long L=ftell(fp); rewind(fp); uint8_t *p=malloc(L?L:1); if(L && fread(p,1,L,fp)!=(size_t)L){ fclose(fp); free(p); return NULL; } fclose(fp); *n=(size_t)L; return p; }
int main(int argc,char**argv){
  if(argc!=5){ fprintf(stderr,"usage: bj ints|bytes|file|set c|d IN OUT\n"); return 2; }
  const char *m=argv[1]; int enc=argv[2][0]=='c'; size_t n; uint8_t *in=slurp(argv[3],&n); if(!in){ perror(argv[3]); return 1; }
  FILE *fo=fopen(argv[4],"wb"); if(!fo){ perror(argv[4]); return 1; }
  uint8_t *o=NULL; long L=-1;
  if(!strcmp(m,"ints")){
    if(enc){ size_t k=n/4; int64_t *x=malloc((k?k:1)*8); for(size_t i=0;i<k;i++){ int32_t v; memcpy(&v,in+4*i,4); x[i]=v; } L=bj_compress(x,k,&o); if(L>=0) fwrite(o,1,L,fo); }
    else { int64_t *x; long k=bj_decompress(in,n,&x); if(k>=0){ for(long i=0;i<k;i++){ int32_t v=(int32_t)x[i]; fwrite(&v,4,1,fo); } L=k; } }
  } else if(!strcmp(m,"bytes")){
    if(enc) L=bj_compress_bytes(in,n,&o); else L=bj_decompress_bytes(in,n,&o); if(L>=0) fwrite(o,1,L,fo);
  } else if(!strcmp(m,"file")){
    if(enc) L=bj_compress_file_v3(in,n,&o); else L=bj_decompress_file_v3(in,n,&o); if(L>=0) fwrite(o,1,L,fo);
  } else if(!strcmp(m,"set")){
    if(enc){ L=bj_compress_set((const uint64_t*)in,n/8,&o); if(L>=0) fwrite(o,1,L,fo); }
    else { uint64_t *v; long k=bj_decompress_set(in,n,&v); if(k>=0){ fwrite(v,8,k,fo); L=k; } }
  }
  fclose(fo); if(L<0){ fprintf(stderr,"failed\n"); return 1; } return 0;
}
