/* trustream c|d IN OUT */
#include "trustream.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc,char**argv){
  if(argc!=4){ fprintf(stderr,"usage: trustream c|d IN OUT\n"); return 2; }
  FILE*f=fopen(argv[2],"rb"); if(!f){ perror(argv[2]); return 1; } fseek(f,0,SEEK_END); long n=ftell(f); rewind(f);
  uint8_t*in=malloc(n?n:1); if(n && fread(in,1,n,f)!=(size_t)n) return 1; fclose(f);
  FILE*o=fopen(argv[3],"wb"); if(!o){ perror(argv[3]); return 1; }
  if(argv[1][0]=='c'){ uint8_t*b=malloc(ts_bound(n)+1); size_t L=ts_encode(in,n,b); fwrite(b,1,L,o); }
  else { uint8_t*b; long L=ts_decode(in,n,&b); if(L<0){ fprintf(stderr,L==-2?"PHRASE tile (reserved)\n":"corrupt stream\n"); return 1; } fwrite(b,1,L,o); }
  fclose(o); return 0;
}
