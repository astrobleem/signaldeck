/* Register-state tests only; no I/O to sound hardware, no audio generation. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "../midi/TWINPSG.H"
#include "../midi/PSGOUT.H"
#include "../midi/SMF.H"
#include "../midi/MIDISKIP.H"
#define CHECK(c) do { if(!(c)){printf("Twin PSG check failed at line %d\n",__LINE__);exit(1);} } while(0)
#define MSG(s,a,b) ((LTP_U32)(s)|((LTP_U32)(a)<<8)|((LTP_U32)(b)<<16))
static MTWIN twin;
static PSGOUT out[2];
typedef struct {
    unsigned period[3],vol[4],noise,latch;
    unsigned long writes,hash;
} REG;
static REG regs[2];
static unsigned max_tones,max_noise,max_a,max_b;
static unsigned long accepted,skipped;
static int fd;
/* Independent per-chip latch, tone period, attenuation and noise register. */
static void register_write(LTP_U16 port,LTP_U8 val,int play)
{
    REG *r;
    unsigned lane,reg;
    CHECK(!play);CHECK(port==PSG_PRIMARY||port==PSG_SECONDARY);
    lane=port==PSG_PRIMARY?0:1;r=&regs[lane];
    r->hash=(r->hash*33UL+(unsigned long)val)&0xffffffffUL;
    ++r->writes;
    if(val&128){
        reg=r->latch=(val>>4)&7;
        if(reg&1)r->vol[reg>>1]=val&15;
        else if(reg==6){CHECK((val&8)==0);r->noise=val&7;}
        else r->period[reg>>1]=(r->period[reg>>1]&0x3f0U)|(val&15);
    }else{
        reg=r->latch;
        CHECK(!(reg&1)&&reg<6 && val<64);
        r->period[reg>>1]=(r->period[reg>>1]&15)|((unsigned)val<<4);
    }
}
static void reset(unsigned bank)
{
    MTReset(&twin,bank);memset(regs,0,sizeof(regs));
    PSGMute(&out[0],PSG_PRIMARY,register_write,0);
    PSGMute(&out[1],PSG_SECONDARY,register_write,0);
    max_tones=max_noise=max_a=max_b=0;accepted=skipped=0;
}
static void flush(LTP_U32 ms)
{
    unsigned c,i,n=0,d=0,active[2]={0,0};
    MTRender(&twin,ms);
    for(c=0;c<2;c++){
        const MSYN *s=&twin.chip[c];REG *r=&regs[c];
        PSGFlush(&out[c],s,c?PSG_SECONDARY:PSG_PRIMARY,register_write,0);
        for(i=0;i<4;i++){
            CHECK(r->vol[i]==s->volume[i]);
            if(i<3 && s->note[i]){
                ++n;++active[c];
                if(s->volume[i]!=15)CHECK(r->period[i]==s->p[i]);
            }
        }
        if(s->noiseNote){
            ++d;if(s->volume[3]!=15)CHECK(r->noise==s->noise);
        }
    }
    if(n>max_tones)max_tones=n;
    if(d>max_noise)max_noise=d;
    if(active[0]>max_a)max_a=active[0];
    if(active[1]>max_b)max_b=active[1];
}
static void mute(void)
{
    unsigned c,i;
    PSGMute(&out[0],PSG_PRIMARY,register_write,0);
    PSGMute(&out[1],PSG_SECONDARY,register_write,0);
    for(c=0;c<2;c++)for(i=0;i<4;i++)CHECK(regs[c].vol[i]==15);
}
static unsigned findkey(unsigned ch,unsigned k)
{
    unsigned c,i,n=0;
    for(c=0;c<2;c++)for(i=0;i<3;i++)
        if(twin.chip[c].note[i]&&twin.chip[c].channel[i]==ch&&twin.chip[c].key[i]==k+1)++n;
    return n;
}
static void event(LTP_U32 ms,LTP_U32 m)
{
    if(MSSkipMessage(m)){++skipped;return;}
    CHECK(!MTMessage(&twin,ms,m));++accepted;
}
static void statecheck(void)
{
    /* Isolated state operations, no timed audio output. */
    unsigned i,c,slot;
    reset(0);
    for(i=0;i<6;i++)event(0,MSG(0x90+i,45+i,127));
    event(0,MSG(0x99,36,127));event(0,MSG(0x99,42,127));
    flush(0);
    CHECK(max_tones==6 && max_noise==2 && max_a==3 && max_b==3);
    CHECK(twin.chip[0].noiseNote==36 && twin.chip[1].noiseNote==42);
    CHECK(regs[0].noise!=regs[1].noise);
    for(i=0;i<6;i++)CHECK(findkey(i,45+i)==1);
    /* Retrigger stays on this voice/chip, not a duplicate. */
    event(0,MSG(0x92,47,120));CHECK(findkey(2,47)==1);
    /* One noise off never gates the other. */
    event(0,MSG(0x89,36,0));flush(0);
    CHECK(!twin.chip[0].noiseNote && twin.chip[1].noiseNote==42);
    CHECK(regs[0].vol[3]==15 && regs[1].vol[3]<15);
    /* Reuse pedal-released voice across either chip before held notes. */
    event(0,MSG(0xb3,64,127));event(0,MSG(0x83,48,0));CHECK(findkey(3,48)==1);
    event(0,MSG(0x96,65,127));flush(0);
    CHECK(findkey(3,48)==0 && findkey(6,65)==1 && findkey(0,45)==1);
    /* Both chips keep channel controller state; note-on inherits it wherever routed. */
    event(0,MSG(0xb7,1,100));event(0,MSG(0x97,67,127));
    CHECK(findkey(7,67)==1 && findkey(0,45)==1);
    for(c=0;c<2;c++)for(slot=0;slot<3;slot++)if(twin.chip[c].note[slot]&&twin.chip[c].channel[slot]==7)
        CHECK(twin.chip[c].voice[slot].modulation==100);
    event(0,MSG(0xb7,121,0));CHECK(twin.chip[0].modulation[7]==0&&twin.chip[1].modulation[7]==0);
    for(i=0;i<16;i++)event(0,MSG(0xb0+i,120,0));
    flush(0);
    for(c=0;c<2;c++)for(i=0;i<4;i++)CHECK(regs[c].vol[i]==15);
    mute();printf("TWIN_STATE_PASS (six tone slots, two noise slots, independent latches, sustain/reuse, all-sound-off)\n");
}
static unsigned readfile(SMF_ULONG off,unsigned char *dst,unsigned n)
{
    int got;
    if(lseek(fd,(long)off,SEEK_SET)!=(long)off)return 0;
    got=read(fd,dst,n);return got<0?0:(unsigned)got;
}
static unsigned long expected_hash[2],expected_writes[2];
static void trace(unsigned bank,int interrupted)
{
    SMF_EVENT e;
    LTP_U32 env=0,duration=smf_duration_ms(),ms,group,m;
    int r;
    unsigned i;
    reset(bank);CHECK(smf_rewind());
    r=smf_next(&e);
    while(r>=0){
        ms=env;if(r>0&&e.ms<ms)ms=e.ms;if(duration<ms)ms=duration;
        while(r>0&&e.ms<=ms){
            group=e.ms;MTRender(&twin,group);
            do{
                m=MSG(e.status,e.data1,e.data2);event(e.ms,m);
                r=smf_next(&e); CHECK(r>=0);
            }while(r>0&&e.ms==group);
            flush(group);
        }
        if(ms>=env){flush(ms);env=((ms/55UL)+1)*55UL;}
        if(interrupted && (accepted+skipped)>100){mute();printf("TWIN_STOP_PASS: both ports muted during playback\n");return;}
        if(ms>=duration&&r==0)break;
    }
    CHECK(r==0 && accepted+skipped==smf_event_count());
    CHECK(max_a>0 && max_b>0 && regs[0].writes>8 && regs[1].writes>8);
    mute();
    printf("TWIN_TRACK: %u events %lu mapped, %lu skipped, max tones %u (A=%u B=%u), max noise %u, writes %lu/%lu\n",
           smf_event_count(),accepted,skipped,max_tones,max_a,max_b,max_noise,regs[0].writes,regs[1].writes);
    for(i=0;i<2;i++)if(expected_writes[i]){
        CHECK(regs[i].hash==expected_hash[i]&&regs[i].writes==expected_writes[i]);
    }else{expected_hash[i]=regs[i].hash;expected_writes[i]=regs[i].writes;}
}
int main(int argc,char **argv)
{
    struct stat st;
    unsigned repeat=1,bank=0;
    statecheck();
    if(argc==1)return 0;
    CHECK(argc<=4);
    fd=open(argv[1],O_RDONLY);CHECK(fd>=0 && !fstat(fd,&st));
    CHECK(smf_open_stream(readfile,(SMF_ULONG)st.st_size)==1);
    if(argc>2)repeat=(unsigned)atoi(argv[2]);
    if(argc>3)bank=(unsigned)atoi(argv[3]);
    CHECK(repeat==1||repeat==2);
    trace(bank,1);
    trace(bank,0);
    if(repeat==2){trace(bank,0);puts("TWIN_REPLAY_PASS");}
    smf_close();close(fd);
    puts("TWIN_TRACK_PASS");
    return 0;
}
