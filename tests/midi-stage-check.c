/* Instrument definitions and scheduler regression; no sound, note stream,
 * or media is produced. Command line files are existing, authorized SMFs. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../midi/SMF.H"
#include "../midi/MIDISYN.H"
#include "../midi/MIDISKIP.H"
#ifdef LEGACY_COMPARE
void LegacyMSReset(MSYN *);
void LegacyMSSpeakerMode(MSYN *,LTP_U16);
LTP_U16 LegacyMSBank(MSYN *,LTP_U16);
LTP_U16 LegacyMSMessageDeferred(MSYN *,LTP_U32,LTP_U32);
void LegacyMSRender(MSYN *,LTP_U32);
#endif
#define MSG(s,a,b) ((LTP_U32)(s)|((LTP_U32)(a)<<8)|((LTP_U32)(b)<<16))
#define CHECK(c) do {if(!(c)){fprintf(stderr,"line %d: %s\n",__LINE__,#c);exit(1);}}while(0)
#ifdef LEGACY_COMPARE
#define LEGACY(...) do { if(legacy){__VA_ARGS__; CHECK(!memcmp(&old,&s,sizeof(s)));} } while(0)
#else
#define LEGACY(...) do {} while(0)
#endif
static FILE *fp;
static unsigned rd(SMF_ULONG o,unsigned char *d,unsigned n){return fseek(fp,o,SEEK_SET)?0:(unsigned)fread(d,1,n,fp);}
static unsigned voice(MSYN *s,unsigned ch,unsigned key){
 unsigned k;
 for(k=0;k<3;k++)if(s->note[k]&&s->channel[k]==ch&&s->key[k]==key+1)return k;
 return 3;
}
static void bounds(MSYN *s){
 unsigned k;
 for(k=0;k<4;k++)CHECK(s->volume[k]<=15);
 for(k=0;k<3;k++)if(s->note[k]){
  CHECK(s->key[k]&&s->key[k]<=128&&s->note[k]>=45&&s->note[k]<=127);
  CHECK(s->p[k]>=1&&s->p[k]<=1023);
  CHECK((s->note[k]+1-s->key[k])%12==0);
 }
 if(s->noiseNote)CHECK(s->noiseNote>=35&&s->noiseNote<=81&&s->noise<=7);
}
static void stage(MSYN *s){MSReset(s);MSSpeakerMode(s,2);CHECK(!MSBank(s,MS_BANK_STAGE));}
static void focus(void){
 static const unsigned pg[]={38,39,53,80,81,87,89};
 static const unsigned dr[]={36,38,39,40,42,46,49};
 unsigned p,k,i,j,t;MSYN s;
 for(p=0;p<128;p++){
  stage(&s);
  CHECK(!MSMessageDeferred(&s,0,MSG(0xc0,p,0)));
  CHECK(!MSMessageDeferred(&s,0,MSG(0x90,45,100)));
  MSRender(&s,0);k=voice(&s,0,45);CHECK(k<3);
  CHECK(s.voice[k].preset==InstStagePreset(p)&&s.voice[k].bank==MS_BANK_STAGE);
  for(t=0;t<20;t++){MSRender(&s,t*55U);bounds(&s);if(s.note[k])CHECK(s.p[k]==s.voice[k].period);}
  CHECK(!MSMessageDeferred(&s,1100,MSG(0x80,45,0)));
  CHECK(voice(&s,0,45)==3);
 }
 for(i=0;i<sizeof(pg)/sizeof(*pg);i++)for(j=0;j<i;j++)CHECK(InstStagePreset(pg[i])!=InstStagePreset(pg[j]));
 for(i=0;i<sizeof(dr)/sizeof(*dr);i++)for(j=0;j<i;j++)CHECK((InstStageDrum(dr[i])>>3)!=(InstStageDrum(dr[j])>>3));
 for(p=35;p<=81;p++){
  stage(&s);CHECK(!MSMessageDeferred(&s,0,MSG(0x99,p,100)));
  MSRender(&s,0);CHECK(s.noise==(InstStageDrum(p)&7));
  CHECK((s.noise&3)!=3);CHECK(s.voice[3].preset==InstStageDrum(p)>>3);
  CHECK(s.voice[3].bank==MS_BANK_STAGE);
  for(t=0;t<20;t++){MSRender(&s,t*55U);bounds(&s);}
  CHECK(!s.noiseNote&&s.volume[3]==15);
 }
 /* Isolated envelope checks. Existing raw attenuation adds velocity:
  * open hi-hat remains audible beyond the closed hi-hat's stop. */
 {
  TVOICE v;LTP_U16 per,vol;
  memset(&v,0,sizeof(v));
  InstStart(&v,InstStageDrum(42)>>3,0,1,0);v.bank=MS_BANK_STAGE;
  CHECK(!InstRead(&v,2,3,&per,&vol)&&vol==15);
  InstStart(&v,InstStageDrum(46)>>3,0,1,0);v.bank=MS_BANK_STAGE;
  CHECK(InstRead(&v,2,3,&per,&vol)&&vol<15);
  /* Same input pitch, different class envelopes. */
  for(i=0;i<sizeof(pg)/sizeof(*pg);i++)for(j=0;j<i;j++){
   unsigned changed=0;TVOICE a,b;LTP_U16 pa,pb,va,vb;
   memset(&a,0,sizeof(a));memset(&b,0,sizeof(b));
   InstStart(&a,InstStagePreset(pg[i]),0,700,0);a.bank=MS_BANK_STAGE;
   InstStart(&b,InstStagePreset(pg[j]),0,700,0);b.bank=MS_BANK_STAGE;
   for(t=0;t<16;t++){
    InstRead(&a,t,3,&pa,&va);InstRead(&b,t,3,&pb,&vb);
    CHECK(pa==700&&pb==700);changed|=va!=vb;
   }
   CHECK(changed);
  }
 }
 /* Bank latched at attack, reset restores legacy, invalid bank refused. */
 stage(&s);
 CHECK(MSBank(&s,MS_BANK_REFERENCE+1)&&s.bank==MS_BANK_STAGE);
 CHECK(!MSMessageDeferred(&s,0,MSG(0xc0,80,0)));
 CHECK(!MSMessageDeferred(&s,0,MSG(0x90,45,100)));
 k=voice(&s,0,45);CHECK(k<3&&s.voice[k].bank==MS_BANK_STAGE);
 CHECK(!MSMessageDeferred(&s,0,MSG(0xb0,1,127)));
 MSRender(&s,495);CHECK(s.p[k]!=s.voice[k].period); /* explicit modulation */
 CHECK(!MSMessageDeferred(&s,495,MSG(0xb0,121,0)));
 MSRender(&s,495);CHECK(s.p[k]==s.voice[k].period);
 CHECK(!MSBank(&s,MS_BANK_CHAMBER)&&s.voice[k].bank==MS_BANK_STAGE);
 CHECK(!MSMessageDeferred(&s,600,MSG(0x90,46,100)));k=voice(&s,0,46);
 CHECK(k<3&&s.voice[k].bank==MS_BANK_CHAMBER);
 CHECK(!MSMessageDeferred(&s,650,MSG(0x99,46,100)));CHECK(s.voice[3].bank==0);
 MSReset(&s);CHECK(s.bank==0);
 puts("128 GM programs, 47 accepted percussion keys, target articulation, bank latch and explicit modulation pass");
}
#include "../midi/gm168.h"
static unsigned gmLevel(unsigned row,unsigned n){
 unsigned b;CHECK(row<168 && n<16);
 b=gm168curve[row][n/2];return n%2?b%16:b/16;
}
static void reference(void){
 static const LTP_U8 strings[16]={0,0,1,1,3,3,2,2,2,2,2,2,3,3,2,2};
 static const LTP_U8 pad[16]={4,4,3,2,1,0,0,0,0,0,0,0,0,0,0,0};
 static const LTP_U8 picked[16]={0,1,2,2,2,2,3,3,4,4,5,5,5,5,5,5};
 static const LTP_U8 hat[16]={0,6,15,15,15,15,15,15,15,15,15,15,15,15,15,15};
 unsigned p,age,vel,mod,want,pick,row=0,idx,val,active;
 LTP_U16 pa,pb,va,vb;TVOICE a,b;MSYN syn;
 for(p=0;p<128;p++){
  pick=(p==25||p==27||p==30||p==33);
  idx=gm168prog[p];CHECK(idx==((p==50||p==89||pick)?255:row++));
  CHECK(InstReferencePreset(p)!=InstStagePreset(p)&&InstReferencePreset(p)<256);
  for(vel=0;vel<15;vel++)for(age=0;age<16;age++){
   memset(&a,0,sizeof(a));memset(&b,0,sizeof(b));
   InstStart(&a,InstStagePreset(p),vel,700,0);a.bank=MS_BANK_STAGE;
   InstStart(&b,InstReferencePreset(p),vel,700,0);b.bank=MS_BANK_REFERENCE;
   mod=(p!=50&&p!=89&&!pick)?127:0;a.modulation=b.modulation=(LTP_U8)mod;
   InstRead(&a,age,3,&pa,&va);active=InstRead(&b,age,3,&pb,&vb);
   val=idx==255?(pick?picked[age]:p==50?strings[age]:pad[age]):gmLevel(idx,age);
   want=val+vel;
   CHECK(active==(val!=15)&&vb==(want>15?15:want));
   if(active)CHECK(pa==pb);
  }
 }
 CHECK(row==122);
 for(p=35;p<=81;p++){
  idx=gm168drum[p-35];CHECK(idx==(p==46?255:row++));
  CHECK(InstReferenceDrum(p)!=InstStageDrum(p));
  MSReset(&syn);MSSpeakerMode(&syn,2);CHECK(!MSBank(&syn,MS_BANK_REFERENCE));
  CHECK(!MSMessageDeferred(&syn,0,MSG(0x99,p,127)));MSRender(&syn,0);
  CHECK(syn.noise==(p==46?4:gm168noise[p-35])&&syn.voice[3].preset==(InstReferenceDrum(p)>>3));
  for(age=0;age<16;age++){
   MSRender(&syn,age*55);
   val=p==46?hat[age]:gmLevel(idx,age);
   CHECK(syn.volume[3]==val&&syn.noiseNote==(val==15?0:p));
  }
 }
 CHECK(row==168);MSReset(&syn);CHECK(syn.bank==0);
 puts("Reference profiles, all 128 GM programs and 47 percussion keys pass");
}
static void replay(const char *fn,unsigned bank){
 MSYN s;SMF_EVENT e;LTP_U32 env=0,at,duration,group;
#ifdef LEGACY_COMPARE
 MSYN old;
 const int legacy=bank<=MS_BANK_CHAMBER;
#else
 const int legacy=0;
#endif
 unsigned mapped=0,skipped=0,steps=0,drum=0,melodic=0;int rc;
 long n;
 fp=fopen(fn,"rb");CHECK(fp);
 CHECK(!fseek(fp,0,SEEK_END)&&(n=ftell(fp))>0);
 CHECK(smf_open_stream(rd,(SMF_ULONG)n));
 duration=smf_duration_ms();
 MSReset(&s);MSSpeakerMode(&s,2);CHECK(!MSBank(&s,bank));
 LEGACY(LegacyMSReset(&old);LegacyMSSpeakerMode(&old,2);CHECK(!LegacyMSBank(&old,bank)));
 rc=smf_next(&e);CHECK(rc>=0);
 for(;;){
  at=env;if(rc&&e.ms<at)at=e.ms;if(duration<at)at=duration;
  while(rc&&e.ms<=at){
   group=e.ms;
   MSRender(&s,group);LEGACY(LegacyMSRender(&old,group));
   do{
    LTP_U32 m=MSG(e.status,e.data1,e.data2);
    if(MSSkipMessage(m))++skipped;
    else{
     unsigned status=e.status&240,ch=e.status&15;
     CHECK(!MSMessageDeferred(&s,group,m));++mapped;
     LEGACY(CHECK(!LegacyMSMessageDeferred(&old,group,m)));
     if(status==0x90&&e.data2){
      if(ch==9){CHECK(s.noiseNote==e.data1);++drum;}
      else {
       unsigned slot=voice(&s,ch,e.data1);CHECK(slot<3);
       if(bank==MS_BANK_STAGE)CHECK(s.voice[slot].preset==InstStagePreset(s.program[ch]));
       if(bank==MS_BANK_REFERENCE)CHECK(s.voice[slot].preset==InstReferencePreset(s.program[ch]));
       ++melodic;
      }
     }
    }
    rc=smf_next(&e);CHECK(rc>=0);
   }while(rc&&e.ms==group);
   MSRender(&s,group);bounds(&s);++steps;
   LEGACY(LegacyMSRender(&old,group));
  }
  if(at>=env){
   MSRender(&s,at);bounds(&s);++steps;env=(at/55U+1U)*55U;
   LEGACY(LegacyMSRender(&old,at));
  }
  if(at>=duration&&!rc)break;
 }
 CHECK(mapped+skipped==smf_event_count());
 printf("%s: bank=%u mapped=%u skipped=%u melodic=%u percussion=%u checked render steps=%u%s\n",
  fn,bank,mapped,skipped,melodic,drum,steps,legacy?" legacy state byte-exact":"");
 smf_close();fclose(fp);
}
int main(int argc,char **argv){
 int i;unsigned b;
 focus();reference();for(i=1;i<argc;i++)for(b=0;b<=MS_BANK_REFERENCE;b++)replay(argv[i],b);
 return 0;
}
