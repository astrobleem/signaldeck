/* Inert voice arbitration and aggregate playback checks. No sound output,
 * no musical files written. Optional file is existing authorized MIDI. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../midi/MIDISYN.H"
#include "../midi/SMF.H"
#include "../midi/MIDISKIP.H"
#include "../midi/PSGOUT.H"
#define CHECK(c) do{if(!(c)){fprintf(stderr,"Focus check failed line %d: %s\n",__LINE__,#c);exit(1);}}while(0)
#define MSG(s,a,b) ((LTP_U32)(s)|((LTP_U32)(a)<<8)|((LTP_U32)(b)<<16))
static unsigned key(const MSYN *s,unsigned i)
{return s->key[i]?s->key[i]-1U:s->note[i];}
static unsigned find(const MSYN *s,unsigned ch,unsigned k)
{unsigned i;for(i=0;i<3;i++)if(s->note[i]&&s->channel[i]==ch&&key(s,i)==k)return i;return 3;}
static int has(const MSYN *s,unsigned k)
{unsigned i;for(i=0;i<3;i++)if(s->note[i]&&key(s,i)==k)return 1;return 0;}
static void put(MSYN *s,LTP_U32 ms,LTP_U32 m)
{CHECK(!MSMessageDeferred(s,ms,m));}
static void start(MSYN *s,unsigned bank,unsigned focus)
{MSReset(s);MSSpeakerMode(s,2);CHECK(!MSBank(s,bank));CHECK(!MSFocus(s,focus));}
static void rules(void)
{
 MSYN a,b;unsigned i;
 MSReset(&a);CHECK(MSFocus(&a,1));MSSpeakerMode(&a,2);
 CHECK(MSFocus(&a,2)&&!a.focus);CHECK(!MSFocus(&a,1)&&a.focus);
 MSSpeakerMode(&a,1);CHECK(!a.focus&&MSFocus(&a,1));
 start(&a,MS_BANK_REFERENCE,1);start(&b,MS_BANK_REFERENCE,0);
 /* A held top key arrives first, making legacy age-only stealing visible.
    Use isolated generic note events solely to check the allocator. */
 for(i=0;i<3;i++){put(&a,0,MSG(0xc0+i,16,0));put(&b,0,MSG(0xc0+i,16,0));}
 put(&a,0,MSG(0x90,84,100));put(&b,0,MSG(0x90,84,100));
 put(&a,0,MSG(0x91,36,100));put(&b,0,MSG(0x91,36,100));
 put(&a,0,MSG(0x92,60,100));put(&b,0,MSG(0x92,60,100));
 MSRender(&a,0);MSRender(&b,0);
 put(&a,0,MSG(0x92,62,60));put(&b,0,MSG(0x92,62,60));
 CHECK(has(&a,84)&&has(&a,36)&&has(&a,60)&&!has(&a,62)&&a.focusToneDrops==1);
 CHECK(!has(&b,84)&&has(&b,36)&&has(&b,62));
 /* Stronger support and new extreme are allowed; folded bass uses raw
    key identity, and note-offs for a held-back support do not cut others. */
 put(&a,0,MSG(0x92,62,127));CHECK(has(&a,62)&&!has(&a,60)&&has(&a,84));
 put(&a,0,MSG(0x90,96,70));CHECK(has(&a,96)&&has(&a,36));
 put(&a,0,MSG(0x91,24,70));CHECK(has(&a,24)&&has(&a,96));
 put(&a,0,MSG(0x82,60,0));CHECK(has(&a,24)&&has(&a,96));
 /* Reclaim a pedal-released tone even within its first quantum. */
 put(&a,0,MSG(0xb0,64,127));i=find(&a,0,96);CHECK(i<3);
 put(&a,0,MSG(0x80,96,0));CHECK(a.released[i]);
 put(&a,0,MSG(0x90,70,50));CHECK(find(&a,0,70)==i&&!a.released[i]);
 put(&a,0,MSG(0xb0,64,0));CHECK(has(&a,70));
 /* Protect a strong noise attack from lower-priority companions only
    during the current quantum, allowing retriggers/stronger drum hits. */
 put(&a,0,MSG(0x99,36,127));put(&a,0,MSG(0x99,42,127));
 CHECK(a.noiseNote==36&&a.focusNoiseDrops==1);
 put(&a,0,MSG(0x89,42,0));CHECK(a.noiseNote==36);
 put(&a,0,MSG(0x99,38,127));CHECK(a.noiseNote==38);
 put(&a,0,MSG(0x99,38,100));CHECK(a.noiseNote==38);
 MSRender(&a,55);put(&a,55,MSG(0x99,42,100));CHECK(a.noiseNote==42);
 for(i=0;i<16;i++)put(&a,55,MSG(0xb0+i,120,0));
 CHECK(!a.note[0]&&!a.note[1]&&!a.note[2]&&!a.noiseNote);
 /* A weak support contender is no longer held after the first quantum.
    Muted/released voices can be reclaimed rather than protecting silence. */
 start(&a,MS_BANK_REFERENCE,1);
 for(i=0;i<3;i++)put(&a,0,MSG(0xc0+i,16,0));
 put(&a,0,MSG(0x90,84,100));put(&a,0,MSG(0x91,36,100));put(&a,0,MSG(0x92,60,100));
 MSRender(&a,55);put(&a,55,MSG(0x92,62,50));CHECK(has(&a,84)&&has(&a,36)&&has(&a,62));
 put(&a,55,MSG(0xb0,7,0));MSRender(&a,55);
 put(&a,55,MSG(0x93,64,50));CHECK(has(&a,64)&&!has(&a,84)&&has(&a,36));
 MSReset(&a);CHECK(!a.focus&&!a.focusToneDrops&&!a.focusNoiseDrops);
 puts("Focus allocation, fold, sustain, note-off, drum priority, clear and reset PASS");
}
typedef struct {unsigned long writes,pressure,lo,hi;unsigned latch,p[3],vol[4],noise;} COUNTS;
static COUNTS count[2];static unsigned lane;
static void wr(LTP_U16 port,LTP_U8 v,int play)
{
 COUNTS *c=&count[lane];unsigned reg;
 CHECK(port==PSG_PRIMARY&&!play);++c->writes;
 if(v&128){reg=c->latch=(v>>4)&7;
  if(reg&1)c->vol[reg/2]=v&15;
  else if(reg==6){CHECK(!(v&8));c->noise=v&7;}
  else c->p[reg/2]=(c->p[reg/2]&0x3f0U)|(v&15);
 }else{reg=c->latch;CHECK(!(reg&1)&&reg<6&&v<64);c->p[reg/2]=(c->p[reg/2]&15)|((unsigned)v<<4);}
}
static void flushout(MSYN *s,PSGOUT *o,unsigned n,LTP_U32 ms)
{
 unsigned i;COUNTS *c=&count[n];
 lane=n;MSRender(s,ms);PSGFlush(o,s,PSG_PRIMARY,wr,0);
 for(i=0;i<4;i++)CHECK(s->volume[i]<=15&&c->vol[i]==s->volume[i]);
 for(i=0;i<3;i++)if(s->note[i]){
  CHECK(s->key[i]>=1&&s->key[i]<=128&&s->note[i]>=45&&s->note[i]<=127);
  CHECK(s->p[i]>=1&&s->p[i]<=1023);
  CHECK((s->note[i]+1-s->key[i])%12==0);
  if(s->volume[i]!=15)CHECK(c->p[i]==s->p[i]);
 }
 if(s->noiseNote){CHECK(s->noiseNote>=35&&s->noiseNote<=81&&s->noise<=7);
  if(s->volume[3]!=15)CHECK(c->noise==s->noise);}
}
static void measure(MSYN *s,unsigned n,LTP_U32 ms,SMF_EVENT *e)
{
 unsigned i,lo=e->data1,hi=e->data1,pressure=1,ch=e->status&15;
 LTP_U32 m=MSG(e->status,e->data1,e->data2);
 if((e->status&240)!=0x90||!e->data2||ch==9||find(s,ch,e->data1)<3)pressure=0;
 if(pressure)for(i=0;i<3;i++){
  unsigned k=key(s,i);
  if(!s->note[i]||s->released[i]||s->volume[i]==15||s->gain[s->channel[i]]==15)pressure=0;
  if(k<lo)lo=k;if(k>hi)hi=k;
 }
 put(s,ms,m);
 if(pressure){++count[n].pressure;count[n].lo+=has(s,lo);count[n].hi+=has(s,hi);
  if(n)CHECK(has(s,lo)&&has(s,hi));}
}
static FILE *fp;
static unsigned readfile(SMF_ULONG off,unsigned char *out,unsigned n)
{return fseek(fp,off,SEEK_SET)?0:(unsigned)fread(out,1,n,fp);}
#ifdef FOCUS_LEGACY
void OldMSReset(MSYN *);
void OldMSSpeakerMode(MSYN *,LTP_U16);
LTP_U16 OldMSBank(MSYN *,LTP_U16);
LTP_U16 OldMSMessageDeferred(MSYN *,LTP_U32,LTP_U32);
void OldMSRender(MSYN *,LTP_U32);
#endif
static void replay(const char *path,unsigned bank)
{
 MSYN s[2];PSGOUT o[2];SMF_EVENT e;long bytes;
 LTP_U32 env=0,at,group,duration;
 unsigned long accepted=0,skipped=0,steps=0;unsigned n,i;int rc;
#ifdef FOCUS_LEGACY
 MSYN old;
 OldMSReset(&old);OldMSSpeakerMode(&old,2);CHECK(!OldMSBank(&old,bank));
#endif
 memset(count,0,sizeof(count));fp=fopen(path,"rb");CHECK(fp&&fseek(fp,0,SEEK_END)==0&&(bytes=ftell(fp))>0);
 CHECK(smf_open_stream(readfile,(SMF_ULONG)bytes)==1);duration=smf_duration_ms();
 for(n=0;n<2;n++){start(&s[n],bank,n);lane=n;PSGMute(&o[n],PSG_PRIMARY,wr,0);}
 rc=smf_next(&e);CHECK(rc>=0);
 for(;;){
  at=env;if(rc&&e.ms<at)at=e.ms;if(duration<at)at=duration;
  while(rc&&e.ms<=at){
   group=e.ms;for(n=0;n<2;n++)MSRender(&s[n],group);
#ifdef FOCUS_LEGACY
   OldMSRender(&old,group);CHECK(!memcmp(&old,&s[0],sizeof(old)));
#endif
   do{
    LTP_U32 m=MSG(e.status,e.data1,e.data2);
    if(MSSkipMessage(m))++skipped;
    else{
     ++accepted;
     for(n=0;n<2;n++)measure(&s[n],n,group,&e);
#ifdef FOCUS_LEGACY
     CHECK(!OldMSMessageDeferred(&old,group,m));CHECK(!memcmp(&old,&s[0],sizeof(old)));
#endif
    }
    rc=smf_next(&e);CHECK(rc>=0);
   }while(rc&&e.ms==group);
   for(n=0;n<2;n++)flushout(&s[n],&o[n],n,group);
#ifdef FOCUS_LEGACY
   OldMSRender(&old,group);CHECK(!memcmp(&old,&s[0],sizeof(old)));
#endif
   ++steps;
  }
  if(at>=env){
   for(n=0;n<2;n++)flushout(&s[n],&o[n],n,at);
#ifdef FOCUS_LEGACY
   OldMSRender(&old,at);CHECK(!memcmp(&old,&s[0],sizeof(old)));
#endif
   ++steps;env=(at/55U+1U)*55U;
  }
  if(at>=duration&&!rc)break;
 }
 CHECK(accepted+skipped==smf_event_count());
 for(n=0;n<2;n++){lane=n;PSGMute(&o[n],PSG_PRIMARY,wr,0);for(i=0;i<4;i++)CHECK(count[n].vol[i]==15);}
 printf("bank=%u tracks=%u events=%u duration=%lu modelsteps=%lu mapped=%lu skipped=%lu\n",
        bank,smf_track_count(),smf_event_count(),(unsigned long)duration,steps,accepted,skipped);
 for(n=0;n<2;n++)printf("policy=%u writes=%lu pressure=%lu low-retained=%lu high-retained=%lu support-held=%u drum-held=%u final-muted=4\n",
        n,count[n].writes,count[n].pressure,count[n].lo,count[n].hi,s[n].focusToneDrops,s[n].focusNoiseDrops);
 smf_close();fclose(fp);
}
int main(int argc,char **argv)
{
 unsigned b;rules();if(argc==2)for(b=0;b<=MS_BANK_REFERENCE;b++)replay(argv[1],b);
 return 0;
}
