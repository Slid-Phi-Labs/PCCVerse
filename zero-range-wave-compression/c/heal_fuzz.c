#include "heal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){ srand(5); int64_t x[2000]; x[0]=10; for(int i=1;i<2000;i++){ x[i]=x[i-1]+(rand()%5)-2; if(x[i]<0) x[i]=0; }
  uint8_t *bits; uint64_t nb; zrwh_encode(x,2000,64,&bits,&nb); long full=0;
  for(int t=0;t<3000;t++){ uint8_t *b; uint64_t n;
    if(t%3==0){ n=(uint64_t)(rand()%2000); b=malloc(n/8+1); for(uint64_t i=0;i<n/8+1;i++) b[i]=(uint8_t)rand(); }
    else { n=nb; b=malloc((nb+7)/8); memcpy(b,bits,(nb+7)/8); int f=1+rand()%6; for(int k=0;k<f;k++){ uint64_t p=(uint64_t)rand()%nb; b[p>>3]^=(uint8_t)(1u<<(p&7)); } }
    int64_t *o; uint8_t *ok; if(zrwh_decode(b,n,2000,64,&o,&ok,NULL,NULL)==0){ long g=0; for(int i=0;i<2000;i++) if(ok[i] && o[i]!=x[i]) { printf("WRONG VALUE at %d\n",i); return 1; } else g+=ok[i]; full+=g==2000; free(o); free(ok); } free(b); }
  free(bits); printf("heal fuzz: 3000 damaged/garbage streams, no crashes, no wrong values returned (%ld fully recovered)\n",full); return 0; }
