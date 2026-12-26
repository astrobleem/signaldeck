/* Pure register-state checks against existing input files; no sound I/O. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "midi/SMF.H"
#include "midi/OPNMIDI.H"
#define CHECK(c) do { if(!(c)){fprintf(stderr,"26K check line %d\n",__LINE__);exit(1);} } while(0)
#define SAVED 0xa5
static FILE *in;
static unsigned char reg[256],keyed[3];
static unsigned last, latch, fail_at;
static unsigned long writes,attempts,hash,attacks,notes,events,mapped,skipped;
static unsigned peakfm,peakssg,peaknoise;
static void reset(void){
    memset(reg,0,sizeof(reg));memset(keyed,0,sizeof(keyed));
    last=0xff;latch=fail_at=0;reg[7]=SAVED;attempts=writes=hash=attacks=0;
    peakfm=peakssg=peaknoise=0;
}
static int wr(unsigned char r,unsigned char val,int play){
    unsigned ch=r&3;
    CHECK(!play);
    ++attempts;
    if(fail_at && attempts==fail_at)return 1;
    hash=(hash*33UL+r*256UL+val)&0xffffffffUL;++writes;
    if(r<=10){
        if(r==7) CHECK((val&0xc0)==(SAVED&0xc0));
        if(r==1||r==3||r==5||r>=8)CHECK(val<=15);
        if(r==6)CHECK(val>=1&&val<=31);
    }else if(r==0x28){
        ch=val&3;
        CHECK(ch<3&&(val==ch||val==(ch|0xf0)));
        if(val&0xf0){CHECK(!keyed[ch]);keyed[ch]=4;++attacks;}
        else keyed[ch]=0;
    }else if(r>=0x30&&r<=0x9e){
        CHECK(ch<3);
        if(r>=0x40&&r<=0x4e)CHECK(val<=127);
        if(r>=0x30&&r<=0x3e)CHECK(val<=127); /* DT1 + MUL */
        if(r>=0x50&&r<=0x7e)CHECK(val<=31);
        if(r>=0x90)CHECK(!val);
    }else if(r>=0xa4&&r<=0xa6){
        CHECK(val<=63);latch=val;
    }else if(r>=0xa0&&r<=0xa2){
        CHECK(last==(unsigned)r+4);
        CHECK((((latch&7)<<8)|val)>0);
    }else if(r>=0xb0&&r<=0xb2){
        CHECK((val&7)==4&&val<=63);
    }else CHECK(0);
    reg[r]=val;last=r;return 0;
}
static void state(void){
    unsigned i,f=0,s=0,n=0,ssg=0;
    for(i=0;i<3;i++){
        CHECK(K26Level(i)==keyed[i]);if(keyed[i])++f;
        CHECK(K26Level(i+3)==reg[i+8]);
        if(reg[i+8]){
            unsigned tone=!(reg[7]&(1<<i)),noise=!(reg[7]&(8<<i));
            CHECK(tone||noise);
            if(tone)CHECK((reg[i*2]|((unsigned)reg[i*2+1]<<8))>0);
        }
        if(!(reg[7]&(1<<i)))++s;
        if(!(reg[7]&(8<<i)))++n;
        if(!(reg[7]&(1<<i))||!(reg[7]&(8<<i)))++ssg;
    }
    CHECK(ssg<=3&&n<=1&&f<=3);
    if(f>peakfm)peakfm=f;
    if(s>peakssg)peakssg=s;
    if(n>peaknoise)peaknoise=n;
}
static void muted(int restored){
    unsigned i,k;
    CHECK(reg[7]==(restored?SAVED:((SAVED&0xc0)|0x3f)));
    for(i=0;i<3;i++){
        CHECK(!keyed[i]&&!reg[i+8]&&!K26Level(i)&&!K26Level(i+3));
        for(k=0;k<4;k++)CHECK(reg[0x40+k*4+i]==127);
    }
}
static unsigned rd(SMF_ULONG off,unsigned char *p,unsigned n){
    return fseek(in,off,SEEK_SET)?0:(unsigned)fread(p,1,n,in);
}
static unsigned long run(const char *path){
    struct stat st;SMF_EVENT e;int r,m;
    SMF_ULONG tick=0;
    in=fopen(path,"rb");CHECK(in&&!stat(path,&st));
    CHECK(smf_open_stream(rd,(SMF_ULONG)st.st_size));
    reset();CHECK(!K26Reset(wr,SAVED,0));muted(0);
    notes=events=mapped=skipped=0;
    while((r=smf_next(&e))>0){
        ++events;
        while(tick<e.ms){CHECK(!K26Render(tick,0));state();tick+=55;}
        m=K26Event(&e,0);CHECK(m>=0);state();
        if(m)++mapped;else ++skipped;
        if((e.status&0xf0)==0x90&&e.data2&&((e.status&15)!=9||(e.data1>=35&&e.data1<=81)))++notes;
    }
    CHECK(!r&&events==smf_event_count());
    while(tick<smf_duration_ms()){CHECK(!K26Render(tick,0));state();tick+=55;}
    CHECK(!K26Render(smf_duration_ms(),0));state();
    CHECK(notes==K26Attacks(0)+K26Attacks(1)+K26Attacks(2)&&attacks==K26Attacks(0));
    CHECK(!K26Mute(0));muted(1);
    printf("%s: %lu events, %lu mapped/%lu skipped, %lu incoming attacks exactly (%lu FM/%lu SSG/%lu noise); peak %u/%u/%u, %lu writes, full mute\n",path,events,mapped,skipped,notes,K26Attacks(0),K26Attacks(1),K26Attacks(2),peakfm,peakssg,peaknoise,writes);
    fclose(in);smf_close();return hash;
}
static int evt(unsigned s,unsigned a,unsigned b){
    SMF_EVENT e;memset(&e,0,sizeof(e));e.status=s;e.data1=a;e.data2=b;
    return K26Event(&e,0);
}
static void isolated(void){
    unsigned p;
    /* Each separate program selects an isolated key, never a sequence. */
    for(p=0;p<128;p++){
        reset();CHECK(!K26Reset(wr,SAVED,0));
        CHECK(evt(0xc0,p,0)==1&&evt(0x90,69,127)==1);state();
        CHECK(K26Attacks(0)+K26Attacks(1)==1);
        if(K26Attacks(0)){
            unsigned f=reg[0xa0]|((unsigned)(reg[0xa4]&7)<<8);
            unsigned b=reg[0xa4]>>3;
            double hz=3993600.0/72.0*f*(1U<<b)/2097152.0;
            CHECK(hz>439&&hz<441);
        }else{
            unsigned period=reg[0]|((unsigned)reg[1]<<8);
            double hz=3993600.0/32.0/period;
            CHECK(hz>438&&hz<442);
        }
        CHECK(evt(0xb0,64,127)==1&&evt(0x80,69,0)==1);
        CHECK(evt(0xb0,64,0)==1);state();
        CHECK(evt(0xb0,120,0)==1);
        CHECK(!K26Mute(0));muted(1);
    }
    /* Port failure: abort normal dispatch, attempt whole cleanup.
     * If a mute write fails, leave mixer disable bits, not saved bits. */
    reset();CHECK(!K26Reset(wr,SAVED,0));
    fail_at=attempts+2;CHECK(evt(0x90,69,100)==-1);
    {unsigned long n=attempts;CHECK(evt(0xb0,7,80)==-1);CHECK(attempts==n);}
    fail_at=attempts+3;{unsigned long n=attempts;CHECK(K26Mute(0)==-1);CHECK(attempts-n==19);}
    CHECK(reg[7]==((SAVED&0xc0)|0x3f));
    fail_at=0;CHECK(!K26Mute(0));muted(1);
    puts("128 isolated GM program/controller/pitch checks and failed-write quarantine/cleanup passed");
}
int main(int argc,char **argv){
    unsigned long a,b;int i;CHECK(argc>=2);isolated();
    for(i=1;i<argc;i++){a=run(argv[i]);b=run(argv[i]);CHECK(a==b);}
    puts("26K register replay deterministic; no physical audio or I/O");
    return 0;
}
