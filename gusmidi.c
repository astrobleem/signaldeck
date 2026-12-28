#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <unistd.h>
#include "midi/SMF.H"
#include "status.inc"
#include "gfctl.inc"
#define NW 64
#define NZ 256
#ifndef GF1_VOICES
#define GF1_VOICES 20
#endif
#if GF1_VOICES < 14 || GF1_VOICES > 32
#error Unsupported GF1 voice count
#endif
#define NV GF1_VOICES
#define RAMLIMIT 131072UL
#define BASE 0x240
struct wave { unsigned long offset,len,l0,l1; unsigned rate; unsigned char root; signed char correction; };
struct zone { unsigned char bank,program,key,vlo,vhi,mode,exclusive,pan;
 unsigned w,fc,gain,delay,attack,hold,decay,sustain,release; unsigned char root; short tune; unsigned scale; };
static struct wave wave[NW];
static struct zone zone[NZ];
static unsigned nw,nz;
static unsigned long dram_bytes,payload_at;
static int bfd=-1,mfd=-1,owned,testing,live_controls;
static unsigned master_volume=100;
/* Original isolated note, four seconds held and four seconds silent,
 * used only by the no-device diagnostic. */
static const unsigned char test_midi[]={
 'M','T','h','d',0,0,0,6,0,0,0,1,0,96,
 'M','T','r','k',0,0,0,14,0,0x90,60,64,0x86,0,0x80,60,0,0x86,0,0xff,0x2f,0
};
static volatile unsigned char canceled;
static unsigned char buf[512];
static unsigned long written, verified, started_voices, stolen_voices, skipped;
static unsigned long stolen_release,stolen_held,stolen_sustained;
static unsigned long motion_witnesses,running_readbacks; static unsigned quiet_voices;
static void sigstop(int s){(void)s;canceled=1;}
static unsigned rd16(const unsigned char *p){return (unsigned)p[0]|((unsigned)p[1]<<8);}
static unsigned long rd32(const unsigned char *p){return (unsigned long)rd16(p)|((unsigned long)rd16(p+2)<<16);}
static int exact(int fd,void *p,unsigned n){unsigned got=0;int r;while(got<n&&!canceled){r=read(fd,(char*)p+got,n-got);if(r<0&&errno==EINTR)continue;if(r<=0)return 0;got+=(unsigned)r;}return got==n;}
static int seekto(int fd,unsigned long off){return lseek(fd,(long)off,SEEK_SET)==(long)off;}
static int openbank(const char *name){struct stat st; unsigned i,n; unsigned long off=0,remaining;
 bfd=open(name,O_RDONLY);if(bfd<0||fstat(bfd,&st)||!S_ISREG(st.st_mode)||!exact(bfd,buf,12)||memcmp(buf,"GFB1",4))return 0;
 nw=rd16(buf+4);nz=rd16(buf+6);dram_bytes=rd32(buf+8);
 if(!nw||nw>NW||!nz||nz>NZ||!dram_bytes||dram_bytes>RAMLIMIT||(dram_bytes&31UL))return 0;
 payload_at=12UL+20UL*nw+32UL*nz;
 if((unsigned long)st.st_size!=payload_at+dram_bytes)return 0;
 for(i=0;i<nw;i++){struct wave *w=wave+i;if(!exact(bfd,buf,20))return 0;
  w->offset=rd32(buf);w->len=rd32(buf+4);w->l0=rd32(buf+8);w->l1=rd32(buf+12);w->rate=rd16(buf+16);w->root=buf[18];w->correction=(signed char)buf[19];
  if(w->offset!=off||off>dram_bytes||!w->len||w->len>dram_bytes-off||dram_bytes-off-w->len<2||!w->rate||w->l0>w->l1||w->l1>w->len)return 0;
  off=(off+w->len+2UL+31UL)&~31UL;if(off>dram_bytes)return 0;
 }
 if(off!=dram_bytes)return 0;
 for(i=0;i<nz;i++){struct zone *z=zone+i;if(!exact(bfd,buf,32))return 0;
  z->bank=buf[0];z->program=buf[1];z->key=buf[2];z->vlo=buf[3];z->vhi=buf[4];z->mode=buf[5];z->exclusive=buf[6];z->pan=buf[7];
  z->w=rd16(buf+8);z->fc=rd16(buf+10);z->gain=rd16(buf+12);z->delay=rd16(buf+14);z->attack=rd16(buf+16);z->hold=rd16(buf+18);z->decay=rd16(buf+20);z->sustain=rd16(buf+22);z->release=rd16(buf+24);z->root=buf[26];z->tune=(short)rd16(buf+28);z->scale=rd16(buf+30);
  if((z->bank!=0&&z->bank!=128)||z->program>127||z->key>127||z->vlo>z->vhi||z->vhi>127||(z->mode!=0&&z->mode!=1&&z->mode!=3)||z->exclusive>127||z->pan>127||z->w>=nw||z->fc<2||(z->fc&1)||z->gain>256||z->sustain>256||z->root>127||buf[27]||z->scale>1200)return 0;
  if(z->mode&&wave[z->w].l0>=wave[z->w].l1)return 0;
 }
 /* Pre-read data before any I/O; no malformed or unreadable bank starts the card. */
 remaining=dram_bytes;while(remaining&&!canceled){n=remaining>sizeof(buf)?sizeof(buf):(unsigned)remaining;if(!exact(bfd,buf,n))return 0;remaining-=n;}
 return !canceled;
}
static void out8(unsigned p,unsigned v){asm volatile("outb %%al,%%dx"::"a"(v),"d"(p));}
static unsigned in8(unsigned p){unsigned r;asm volatile("inb %%dx,%%al":"=a"(r):"d"(p));return r&255;}
static void voice(unsigned v){out8(BASE+0x102,v);}
static void reg8(unsigned r,unsigned v){out8(BASE+0x103,r);out8(BASE+0x105,v);}
static void reg16(unsigned r,unsigned v){out8(BASE+0x103,r);out8(BASE+0x104,v&255);out8(BASE+0x105,v>>8);}
static unsigned read8(unsigned r){out8(BASE+0x103,r);return in8(BASE+0x105);}
static unsigned read16(unsigned r){unsigned lo,hi;out8(BASE+0x103,r);lo=in8(BASE+0x104);hi=in8(BASE+0x105);return lo|(hi<<8);}
static void settle(void){unsigned i;for(i=0;i<16;i++)(void)in8(BASE+0x107);}
static void addr(unsigned long a){reg16(0x43,(unsigned)a);reg8(0x44,(unsigned)(a>>16)&15);}
static unsigned peek(unsigned long a){addr(a);return in8(BASE+0x107);}
static void poke(unsigned long a,unsigned v){addr(a);out8(BASE+0x107,v);}
static int probe_pair(unsigned long a,unsigned long b){unsigned sa=peek(a),sb=peek(b);int ok;
 poke(a,0x5a);poke(b,0xa5);ok=peek(a)==0x5a&&peek(b)==0xa5;
 poke(a,0xa5);poke(b,0x5a);ok=ok&&peek(a)==0xa5&&peek(b)==0x5a;
 poke(b,sb);poke(a,sa);return ok&&peek(a)==sa&&peek(b)==sb;
}
static int probe(void){/* No reset/mixer until known old reversible witness succeeds. */
 if(canceled||!probe_pair(0,8193))return 0;
 if(dram_bytes>65536UL&&!probe_pair(0,65536UL))return 0;
 return !canceled&&probe_pair(0,dram_bytes-1);
}
static void hw_stop(unsigned v){voice(v);reg8(0x0d,3);reg8(0,3);settle();reg8(0,3);reg16(9,0);}
static void initialize(void){unsigned i;reg8(0x4c,0);settle();reg8(0x4c,1);settle();owned=1;reg8(0x44,0);reg8(0x0e,0xc0|(NV-1));for(i=0;i<32;i++)hw_stop(i);out8(BASE,0x09);}
static void cleanup(void){unsigned i;if(owned){for(i=0;i<NV;i++){hw_stop(i);voice(i);if(read8(0x80)&1)quiet_voices++;}reg8(0x4c,1);owned=0;printf("GF1 voice stop readback: %u/%u\n",quiet_voices,NV);}if(bfd>=0)close(bfd);if(mfd>=0)close(mfd);}
static int upload(void){unsigned pass,i,n;unsigned long a;
 for(pass=0;pass<2;pass++){if(!seekto(bfd,payload_at))return 0;a=0;
  while(a<dram_bytes&&!canceled){n=dram_bytes-a>sizeof(buf)?sizeof(buf):(unsigned)(dram_bytes-a);if(!exact(bfd,buf,n))return 0;
   for(i=0;i<n&&!canceled;i++){if(!pass){poke(a+i,buf[i]);written++;}else{if(peek(a+i)!=buf[i])return 0;verified++;}}a+=i;
  }
 }return !canceled&&verified==dram_bytes&&written==dram_bytes;
}
static int real_mode(void){unsigned f;asm volatile("pushf; popw %0":"=a"(f));if((f&0xf000)==0xf000)return 1;asm volatile(".byte 0x0f,0x01,0xe0":"=a"(f));return !(f&1);}
struct channel {unsigned char program,bmsb,blsb,vol,expr,pan,sustain,rpn_m,rpn_l,semi,cent;unsigned bend;};
struct playing {unsigned char active,hw,held,releasing,ch,key,vel,loop,moved;unsigned zi,lastvol,lastfc,lastpan,relfrom,lastbend;unsigned char lastsemi,lastcent;unsigned long group,born,released;};
static struct channel chan[16];static struct playing playing[NV];static unsigned long groups;
static void reset_channels(void){unsigned i;memset(chan,0,sizeof(chan));for(i=0;i<16;i++){chan[i].vol=100;chan[i].expr=127;chan[i].pan=64;chan[i].bend=8192;chan[i].semi=2;chan[i].rpn_m=chan[i].rpn_l=127;}}
static unsigned bankof(unsigned c){return c==9?128U:((unsigned)chan[c].bmsb<<7)|chan[c].blsb;}
static int match(unsigned i,unsigned c,unsigned key,unsigned vel){struct zone *z=zone+i;return z->bank==bankof(c)&&z->program==chan[c].program&&z->key==key&&vel>=z->vlo&&vel<=z->vhi;}
static unsigned matches(unsigned c,unsigned key,unsigned vel){unsigned i,n=0;for(i=0;i<nz;i++)if(match(i,c,key,vel))n++;return n;}
static int control_state(unsigned c,unsigned k,unsigned v){struct channel *a=chan+c;switch(k){
 case 0:a->bmsb=v;break;case 32:a->blsb=v;break;case 7:a->vol=v;break;case 10:a->pan=v;break;case 11:a->expr=v;break;case 64:a->sustain=v>=64;break;
 case 100:a->rpn_l=v;break;case 101:a->rpn_m=v;break;
 case 6:if(a->rpn_m==0&&a->rpn_l==0){if(v>24)return 0;a->semi=v;if(v==24)a->cent=0;}break;
 case 38:if(a->rpn_m==0&&a->rpn_l==0){if(v>99||(a->semi==24&&v))return 0;a->cent=v;}break;
 case 121:a->expr=127;a->pan=64;a->bend=8192;a->sustain=0;a->rpn_m=a->rpn_l=127;a->semi=2;a->cent=0;break;
 }return 1;
}
static int admit(const SMF_EVENT *e){unsigned s=e->status&240,c=e->status&15,a=e->data1,b=e->data2,n;
 if(a>127||b>127)return 0;
 if(s==0xc0)chan[c].program=a;else if(s==0xb0){if(!control_state(c,a,b))return 0;}
 else if(s==0x90&&b){n=matches(c,a,b);if(!n||n>NV)return 0;}
 return s>=0x80&&s<=0xe0;
}
static const unsigned rq[49]={1024,1085,1149,1218,1290,1367,1448,1534,1625,1722,1825,1933,2048,2170,2299,2435,2580,2734,2896,3069,3251,3444,3649,3866,4096,4340,4598,4871,5161,5468,5793,6137,6502,6889,7298,7732,8192,8679,9195,9742,10321,10935,11585,12274,13004,13777,14596,15464,16384};
static unsigned pitch(const struct playing *v){const struct channel *c=chan+v->ch;long cents=((long)c->bend-8192L)*(100L*c->semi+c->cent)/8192L;unsigned i,f,r;unsigned long n;
 if(cents<-2400)cents=-2400;if(cents>2400)cents=2400;cents+=2400;i=(unsigned)cents/100;f=(unsigned)cents%100;
 r=rq[i];if(i<48)r+=(unsigned)((unsigned long)(rq[i+1]-r)*f/100UL);
 n=(unsigned long)zone[v->zi].fc*r;
 n=(n/114688UL)*NV+((n%114688UL)*NV+57344UL)/114688UL;
 if(n<1)n=1;if(n>32767UL)n=32767UL;return (unsigned)(n*2UL);
}
static unsigned panof(const struct playing *v){int p=(int)zone[v->zi].pan+(int)chan[v->ch].pan-64;if(p<0)p=0;if(p>127)p=127;return (unsigned)p*15U/127U;}
static unsigned env(const struct playing *v,unsigned long now){const struct zone *z=zone+v->zi;unsigned long t=now-v->born;
 if(v->releasing){t=now-v->released;if(!z->release||t>=z->release)return 0;return (unsigned)((unsigned long)v->relfrom*(z->release-t)/z->release);}
 if(t<z->delay)return 0;t-=z->delay;
 if(z->attack&&t<z->attack)return (unsigned)(256UL*t/z->attack);if(z->attack)t-=z->attack;
 if(t<z->hold)return 256;t-=z->hold;
 if(z->decay&&t<z->decay)return 256U-(unsigned)((256UL-z->sustain)*t/z->decay);
 return z->sustain;
}
static unsigned logvol(unsigned amplitude){unsigned e=0;unsigned long v,p=1,m;if(!amplitude)return 0;
 /* 13-bit peak per voice leaves headroom for layers; GF1 volume is exponent/mantissa. */
 v=(unsigned long)amplitude*8192UL/127UL;if(!v)return 0;
 while((p<<1)<=v&&e<15){p<<=1;e++;}
 m=(v-p)*256UL/p;return (e<<12)|((unsigned)m<<4);
}
static unsigned volof(const struct playing *v,unsigned long now){const struct channel *c=chan+v->ch;const struct zone *z=zone+v->zi;unsigned long x=v->vel; x=x*c->vol/127UL;x=x*c->expr/127UL;x=x*z->gain/256UL;x=x*env(v,now)/256UL;
 /* 100% is exactly the existing calculation; volume is separate from MIDI CC. */
 if(master_volume!=100)x=x*master_volume/100UL;return logvol((unsigned)x);}
static void address_regs(unsigned r,unsigned long a){reg16(r,(unsigned)(a>>7));reg16(r+1,(unsigned)(a<<9));}
static void shut(unsigned i){if(playing[i].hw&&!testing)hw_stop(i);memset(playing+i,0,sizeof(playing[i]));}
static void play_hw(unsigned i,unsigned long now){struct playing *v=playing+i;const struct zone *z=zone+v->zi;const struct wave *w=wave+z->w;
 if(!testing){hw_stop(i);voice(i);address_regs(2,w->offset+(z->mode?w->l0:0));address_regs(4,w->offset+(z->mode?w->l1:w->len));address_regs(0x0a,w->offset);}
 v->lastfc=pitch(v);v->lastbend=chan[v->ch].bend;v->lastsemi=chan[v->ch].semi;v->lastcent=chan[v->ch].cent;v->lastpan=panof(v);v->lastvol=volof(v,now);
 v->loop=z->mode!=0;
 if(!testing){reg16(1,v->lastfc);reg8(0xc,v->lastpan);reg16(9,v->lastvol);reg8(0,v->loop?8:0);settle();reg8(0,v->loop?8:0);}
 v->hw=1;started_voices++;
}
static void release_voice(unsigned i,unsigned long now){struct playing *v=playing+i;const struct zone *z=zone+v->zi;const struct wave *w=wave+z->w;
 if(!v->active||v->releasing)return;v->held=0;
 if(v->ch==9&&!z->mode)return; /* unlooped percussion rings naturally */
 if(!v->hw){shut(i);return;}
 v->relfrom=env(v,now);v->released=now;v->releasing=1;
 if(!z->release||!v->relfrom){shut(i);return;}
 if(z->mode==3&&v->loop){if(!testing){voice(i);address_regs(4,w->offset+w->len);reg8(0,0);settle();reg8(0,0);}v->loop=0;}
}
static unsigned alloc_voice(unsigned long group){unsigned i,pick=NV;for(i=0;i<NV;i++)if(!playing[i].active)return i;
 for(i=0;i<NV;i++)if(playing[i].group!=group&&(pick==NV|| (playing[i].releasing&&!playing[pick].releasing) || (playing[i].releasing==playing[pick].releasing&&playing[i].group<playing[pick].group)))pick=i;
 if(pick<NV){if(playing[pick].releasing)stolen_release++;else if(playing[pick].held)stolen_held++;else stolen_sustained++;shut(pick);stolen_voices++;}return pick;
}
static int note_on(unsigned c,unsigned key,unsigned vel,unsigned long born,unsigned long now){unsigned j,i,k;unsigned long g=++groups;struct zone *z;struct playing *v;
 for(j=0;j<nz;j++)if(match(j,c,key,vel)){
  z=zone+j;if(z->exclusive)for(k=0;k<NV;k++)if(playing[k].active&&playing[k].group!=g&&playing[k].ch==c&&zone[playing[k].zi].exclusive==z->exclusive)shut(k);
  i=alloc_voice(g);if(i==NV)return 0;v=playing+i;memset(v,0,sizeof(*v));v->active=1;v->held=1;v->ch=c;v->key=key;v->vel=vel;v->zi=j;v->group=g;v->born=born;
  if(now-born>=z->delay)play_hw(i,now);
 }
 return 1;
}
static void note_off(unsigned c,unsigned key,unsigned long now){unsigned i;unsigned long g=0;
 for(i=0;i<NV;i++)if(playing[i].active&&playing[i].held&&playing[i].ch==c&&playing[i].key==key&&(!g||playing[i].group<g))g=playing[i].group;
 if(g)for(i=0;i<NV;i++)if(playing[i].active&&playing[i].group==g){playing[i].held=0;if(!chan[c].sustain)release_voice(i,now);}
}
static void release_sustained(unsigned c,unsigned long now){unsigned i;for(i=0;i<NV;i++)if(playing[i].active&&playing[i].ch==c&&!playing[i].held&&!playing[i].releasing)release_voice(i,now);}
static int midi_event(const SMF_EVENT *e,unsigned long now){unsigned s=e->status&240,c=e->status&15,a=e->data1,b=e->data2,i,old;
 switch(s){case 0x80:note_off(c,a,now);break;case 0x90:if(b){if(!note_on(c,a,b,e->ms,now))return 0;}else note_off(c,a,now);break;
 case 0xc0:chan[c].program=a;break;case 0xe0:chan[c].bend=a|(b<<7);break;
 case 0xb0:
  old=chan[c].sustain;if(!control_state(c,a,b))return 0;
  if((a==64||a==121)&&old&&!chan[c].sustain)release_sustained(c,now);
  if(a==120){for(i=0;i<NV;i++)if(playing[i].active&&playing[i].ch==c)shut(i);}
  else if(a==123){for(i=0;i<NV;i++)if(playing[i].active&&playing[i].ch==c){playing[i].held=0;if(!chan[c].sustain)release_voice(i,now);}}
  else if(a!=0&&a!=32&&a!=7&&a!=10&&a!=11&&a!=64&&a!=100&&a!=101&&a!=6&&a!=38&&a!=121)skipped++;
  break;
 default:skipped++;break;
 }return 1;
}
static unsigned update_voices(unsigned long now){unsigned i,p,f,vol,running=0;struct playing *v;const struct zone *z;
 for(i=0;i<NV;i++)if((v=playing+i)->active){z=zone+v->zi;
  if(v->releasing&&now-v->released>=z->release){shut(i);continue;}
  if(!v->hw){if(now-v->born>=z->delay)play_hw(i,now);else continue;}
  if(!testing){voice(i);if(read8(0x80)&1){memset(v,0,sizeof(*v));continue;}
   running_readbacks++;if(!v->moved){unsigned long a=((unsigned long)(read16(0x8a)&0x1fffU)<<7)|(read16(0x8b)>>9);const struct wave *w=wave+z->w;if(a>w->offset&&a<=w->offset+w->len){v->moved=1;motion_witnesses++;}}}
  running++;
  p=panof(v);f=v->lastfc;vol=volof(v,now);
  if(v->lastbend!=chan[v->ch].bend||v->lastsemi!=chan[v->ch].semi||v->lastcent!=chan[v->ch].cent){f=pitch(v);v->lastbend=chan[v->ch].bend;v->lastsemi=chan[v->ch].semi;v->lastcent=chan[v->ch].cent;}
  if(p!=v->lastpan){if(!testing)reg8(0xc,p);v->lastpan=p;}
  if(f!=v->lastfc){if(!testing)reg16(1,f);v->lastfc=f;}
  if(vol!=v->lastvol){if(!testing)reg16(9,vol);v->lastvol=vol;}
 }
 return running;
}
static unsigned readmidi(SMF_ULONG off,unsigned char *dest,unsigned n){
 if(testing){if(off>sizeof(test_midi)||n>sizeof(test_midi)-off)return 0;memcpy(dest,test_midi+(unsigned)off,n);return n;}
 return seekto(mfd,(unsigned long)off)&&exact(mfd,dest,n)?n:0;
}
static void test_bank(void){
 /* Logical silent looping zone; not a real GF1 bank upload. */
 nw=nz=1;dram_bytes=32;
 wave[0].len=16;wave[0].l1=16;wave[0].rate=11025;wave[0].root=60;
 zone[0].key=60;zone[0].vhi=127;zone[0].mode=1;zone[0].fc=512;
 zone[0].pan=64;zone[0].gain=256;zone[0].sustain=256;zone[0].root=60;zone[0].scale=100;zone[0].release=100;
}
static void report_volume(void){
 unsigned i,peak=0;
 printf("Master volume: %u%%",master_volume);
 if(testing){
  for(i=0;i<NV;i++)if(playing[i].active&&playing[i].hw&&playing[i].lastvol>peak)peak=playing[i].lastvol;
  printf(" (silent model level %u)",peak);
 }
 puts("");fflush(stdout);
}
static long elapsed(const struct timeval *start){struct timeval now;long s;if(gettimeofday(&now,0))return -1;s=now.tv_sec-start->tv_sec;if(s<0||s>601L)return -1;return s*1000L+(now.tv_usec-start->tv_usec)/1000L;}
static int perform(void){SMF_EVENT e;int r,key,changed,quit=0;struct timeval start;long t,last=0;unsigned long now,dur=smf_duration_ms(),due,next=0,next_key=0,late=0,processed=0;
 reset_channels();memset(playing,0,sizeof(playing));groups=0;
 if(!smf_rewind()||(testing&&gfctl_prepare())||gettimeofday(&start,0))return 0;r=smf_next(&e);if(r<0)return 0;
 if(gfctl_enabled){puts("+/- volume; Q/Esc/Ctrl+C stop.");fflush(stdout);}
 while(!canceled){t=elapsed(&start);if(t<last||t<0)return 0;last=t;now=(unsigned long)t;changed=0;
  while(r>0&&e.ms<=now&&!canceled){if(now-e.ms>late)late=now-e.ms;if(!midi_event(&e,now))return 0;processed++;r=smf_next(&e);if(r<0)return 0;}
  if((testing||live_controls)&&now>=next_key){next_key=now+10UL;key=gfctl_key();if(key<0)return 0;
   if(key=='q'){quit=1;break;}
   if(key=='+'){master_volume=master_volume>=90?100:master_volume+10;changed=1;}
   if(key=='-'){master_volume=master_volume<=10?0:master_volume-10;changed=1;}
  }
  if(now>=next||changed){status_level(0,(unsigned char)update_voices(now),0);status_due((long)now*1000L,(now*441UL)/10UL,(dur*441UL)/10UL);next=now+10UL;}
  if(changed)report_volume();
  if(r==0&&now>=dur)break;
  due=next;if(r>0&&e.ms<due)due=e.ms;if(dur<due)due=dur;
  if(due>now)usleep((due-now)*1000UL);
 }
 if(testing){
  printf("Silent GF1 diagnostic %s: %lu/%u events, %lu ms. No device access.\n",(canceled||quit)?"stopped":"complete",processed,smf_event_count(),(unsigned long)last);
 }else{
  if(canceled||quit)puts("Playback stopped.");
  printf("GF1: %lu/%u events, %lu voice starts, %lu stolen, %lu skipped, worst lateness %lu ms\n",processed,smf_event_count(),started_voices,stolen_voices,skipped,late);
  printf("GF1 voices moving: %lu; running readbacks: %lu\n",motion_witnesses,running_readbacks);
  printf("GF1 %u voices: steals release %lu held %lu sustained %lu\n",NV,stolen_release,stolen_held,stolen_sustained);
 }
 return !canceled&&(quit||(r==0&&processed==(unsigned long)smf_event_count()));
}
int main(int argc,char **argv){struct stat st;struct utsname os;int check=0,ok=0;const char *mid=0,*bank=0;SMF_ULONG input_size;
 if(argc==2&&!strcmp(argv[1],"--help")){
  puts("Play MIDI on Gravis GF1 with a local prepared sample bank.\n"
       "Usage: playgus [--check|--live] FILE.MID FILE.GFB | playgus --test\n"
       "--live enables +/- volume (0-100%) and Q/Esc stop on a terminal.\n"
       "GF1 live controls do not offer cursor-preserving pause/resume.\n"
       "--check validates both files and mappings without hardware access.\n"
       "--test runs a built-in silent timed note/volume diagnostic, no hardware.\n"
       "Silent tester: +/- adjust model volume; Q/Esc/Ctrl+C stop.\n"
       "Use IBM PC real-mode ELKS, idle GF1 at 240h, 128 KiB bank max.\n"
       "Do not play if another device overlaps 342h-347h. Ctrl+C stops.\n"
       "In the deck, use L and choose a local song.mid alongside song.gfb.");return 0;}
 if(argc==2&&!strcmp(argv[1],"--test"))testing=1;
 else if(argc==4&&!strcmp(argv[1],"--check")){check=1;mid=argv[2];bank=argv[3];}
 else if(argc==4&&!strcmp(argv[1],"--live")&&argv[2][0]!='-'&&argv[3][0]!='-'){live_controls=1;mid=argv[2];bank=argv[3];}
 /* Reserved diagnostic/help options cannot fall through to the device
  * playback path when an argument is missing or extra. */
 else if(argc==3&&strcmp(argv[1],"--test")&&strcmp(argv[1],"--check")&&strcmp(argv[1],"--help")&&strcmp(argv[1],"--live")){mid=argv[1];bank=argv[2];}
 else{fputs("Usage: playgus [--check|--live] song.mid song.gfb | playgus --test\nGravis GF1 mode, base 240h, real-mode ELKS. Ctrl+C stops.\n",stderr);return 2;}
 signal(SIGINT,sigstop);signal(SIGTERM,sigstop);signal(SIGHUP,sigstop);if(!check&&!testing)status_init();
 if(testing){test_bank();input_size=sizeof(test_midi);puts("GF1 diagnostic: isolated note, then silence; no device access.");}
 else{
 if(!openbank(bank)){fputs("Invalid or missing GF1 bank; no I/O performed\n",stderr);goto done;}
 mfd=open(mid,O_RDONLY);if(mfd<0||fstat(mfd,&st)||!S_ISREG(st.st_mode)||st.st_size<=0||(unsigned long)st.st_size>SMF_MAX_FILE){fputs("Cannot open bounded MIDI file; no I/O performed\n",stderr);goto done;}
 input_size=(SMF_ULONG)st.st_size;
 }
 reset_channels();if(smf_open_stream_checked(readmidi,input_size,admit)!=1||smf_duration_ms()>600000UL){fprintf(stderr,"Invalid/unmapped MIDI: %s; no I/O performed\n",smf_error());goto done;}
 if(!testing)printf("GF1 preflight: %u waves, %u zones, %lu DRAM bytes, %u events, %lu ms\n",nw,nz,dram_bytes,smf_event_count(),smf_duration_ms());
 if(check){ok=1;goto done;}
 if(testing){ok=perform();goto done;}
 if(canceled||uname(&os)||strcmp(os.machine,"ibmpc i8086")||!real_mode()){fputs("GF1 requires IBM PC real-mode ELKS; no I/O performed\n",stderr);goto done;}
 if(live_controls&&(!isatty(0)||gfctl_prepare())){fputs("GF1 live controls require a working terminal; no I/O performed\n",stderr);goto done;}
 if(!probe()){fputs("Configured GF1 at 240h absent or insufficient DRAM; no reset/DAC enabled\n",stderr);goto done;}
 puts("GF1 identity and required DRAM range verified");initialize();
 if(!upload()){fprintf(stderr,"GF1 DRAM upload/readback incomplete: %lu/%lu\n",written,verified);goto done;}
 printf("GF1 DRAM verified: %lu bytes\n",verified);reg8(0x4c,3);ok=perform();
 done:if((testing||live_controls)&&gfctl_restore()){fputs("Could not restore terminal settings.\n",stderr);ok=0;}smf_close();cleanup();if(written&&quiet_voices!=NV)ok=0;return canceled?130:(ok?0:1);
}
