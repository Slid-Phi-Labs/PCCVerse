/* zrw c|d IN OUT — compress a file of little-endian int32 values, or decompress back to it. */
#include "zrw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t *slurp(const char *f, size_t *n){ FILE *fp=fopen(f,"rb"); if(!fp) return NULL; fseek(fp,0,SEEK_END); long L=ftell(fp); rewind(fp); uint8_t *p=malloc(L?L:1); if(L && fread(p,1,L,fp)!=(size_t)L){ fclose(fp); free(p); return NULL; } fclose(fp); *n=(size_t)L; return p; }
int main(int argc, char **argv){
  int fast=0; if(argc==5 && !strcmp(argv[1],"-f")){ fast=1; argv++; argc--; }
  if(argc!=4 || (strcmp(argv[1],"c") && strcmp(argv[1],"d"))){ fprintf(stderr,"usage: zrw [-f] c|d IN OUT  (IN for c: little-endian int32 values; -f = fast encoder)\n"); return 2; }
  size_t n; uint8_t *in=slurp(argv[2],&n); if(!in){ perror(argv[2]); return 1; }
  FILE *fo=fopen(argv[3],"wb"); if(!fo){ perror(argv[3]); return 1; }
  if(argv[1][0]=='c'){
    if(n%4){ fprintf(stderr,"input size is not a multiple of 4\n"); return 1; }
    size_t m=n/4; int64_t *x=malloc((m?m:1)*sizeof *x); for(size_t i=0;i<m;i++){ int32_t v; memcpy(&v,in+4*i,4); x[i]=v; }
    uint8_t *o; long L=fast?zrw_encode_fast(x,m,&o):zrw_encode(x,m,&o); if(L<0){ fprintf(stderr,"encode failed (negative literal)\n"); return 1; }
    fwrite(o,1,(size_t)L,fo);
  } else {
    int64_t *x; long m=zrw_decode(in,n,&x); if(m<0){ fprintf(stderr,"corrupt stream\n"); return 1; }
    for(long i=0;i<m;i++){ if(x[i]<INT32_MIN||x[i]>INT32_MAX){ fprintf(stderr,"value out of int32 range\n"); return 1; } int32_t v=(int32_t)x[i]; fwrite(&v,4,1,fo); }
  }
  fclose(fo); return 0;
}
