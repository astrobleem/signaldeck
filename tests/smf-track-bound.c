/* Metadata and isolated controller messages only; no sound IO or note data. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../midi/SMF.H"
#define CHECK(c) do { if(!(c)){printf("SMF track-bound check failed line %d: %s\n",__LINE__,#c);exit(1);} } while(0)
static unsigned char fixture[600];
static unsigned size, failat;
static void put16(unsigned off,unsigned v){fixture[off]=(unsigned char)(v>>8);fixture[off+1]=(unsigned char)v;}
static void put32(unsigned off,unsigned long v){fixture[off]=(unsigned char)(v>>24);fixture[off+1]=(unsigned char)(v>>16);fixture[off+2]=(unsigned char)(v>>8);fixture[off+3]=(unsigned char)v;}
static unsigned make_file(unsigned n,unsigned declared,unsigned format){
 unsigned t,p=14;
 memset(fixture,0,sizeof(fixture));
 memcpy(fixture,"MThd",4);put32(4,6);put16(8,format);put16(10,declared);put16(12,480);
 for(t=0;t<n;t++){
  memcpy(fixture+p,"MTrk",4);put32(p+4,7);
  fixture[p+8]=0;fixture[p+9]=0xc0;fixture[p+10]=(unsigned char)t;
  fixture[p+11]=0;fixture[p+12]=0xff;fixture[p+13]=0x2f;fixture[p+14]=0;
  p+=15;
 }
 size=p;return p;
}
static unsigned rd(SMF_ULONG off,unsigned char *dst,unsigned n){
 if(off>size || n>size-off)return 0;
 if(failat && off<=failat && failat-off<n)return 0;
 memcpy(dst,fixture+(unsigned)off,n);return n;
}
static void valid(unsigned n,unsigned format){
 unsigned i,repeat; SMF_EVENT e;
 make_file(n,n,format);failat=0;CHECK(smf_open_stream(rd,size)==1);
 CHECK(smf_track_count()==n && smf_event_count()==n && smf_duration_ms()==0);
 for(repeat=0;repeat<2;repeat++){
  for(i=0;i<n;i++){
   CHECK(smf_next(&e)==1);CHECK(e.track==i && e.status==0xc0 && e.length==2 && e.data1==i && !e.tick && !e.ms);
  }
  CHECK(smf_next(&e)==0);CHECK(smf_rewind());
 }
 smf_close();
}
static void bad(void){
 SMF_EVENT e;CHECK(smf_open_stream(rd,size)==0);CHECK(smf_next(&e)==-1);smf_close();
}
int main(void){
 valid(1,0);valid(16,1);valid(21,1);valid(32,1);
 make_file(33,33,1);bad();
 make_file(32,33,1);bad();
 make_file(32,31,1);bad();
 make_file(31,32,1);bad();
 make_file(0,0,1);bad();
 make_file(2,2,0);bad();
 make_file(32,32,1);--size;bad(); /* truncated final track */
 make_file(32,32,1);fixture[size-2]=0;bad(); /* no final EOT */
 make_file(32,32,1);fixture[size-7]=0x80;fixture[size-6]=0x80;fixture[size-5]=0x80;fixture[size-4]=0x80;bad(); /* VLQ */
 make_file(32,32,1);failat=size-1;bad();failat=0; /* callback short read late in track */
 valid(32,1);valid(1,0); /* resource/state reset after errors */
 puts("SMF_TRACK_BOUND_PASS: 1/16/21/32, stable ties and rewind, 10 malformed/overcap refused, re-open clean");
 return 0;
}
