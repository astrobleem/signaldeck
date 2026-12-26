/* Independent register-state witness; no hardware or audio output.
 * The scheduler uses the original isolated test-event fixture. */
#define MIDI_HOST
#define MIDI_PAUSE_INERT
#define main midi_check_main
#include "../midiplay.c"
#undef main
typedef struct {
    unsigned p[3],vol[4],noise,latch;
} CHIP;
static CHIP state[2];
static MTWIN saved,paused_image;
static unsigned failures,phase,pauses,resumes,seen,adjustments,old_gain;
static unsigned long trace_writes,secondary,anchor,paused_events,paused_writes;
static unsigned long old_writes,old_events,old_ms;
static void require(int ok,const char *why)
{
    if(!ok){++failures;printf("VOLUME_FAIL %s\n",why);fflush(stdout);}
}
static int silent(void)
{
    unsigned i,j;
    for(i=0;i<(twin?2U:1U);i++)for(j=0;j<4;j++)if(state[i].vol[j]!=15)return 0;
    return 1;
}
static void pause_trace_write(LTP_U16 port,LTP_U8 v)
{
    CHIP *c;
    unsigned reg;
    require(port==PSG_PRIMARY||(twin&&port==PSG_SECONDARY),"selected PSG only");
    c=&state[port==PSG_SECONDARY?1:0];
    if(port==PSG_SECONDARY)++secondary;
    ++trace_writes;
    if(v&128){
        reg=c->latch=(v>>4)&7;
        if(reg&1)c->vol[reg/2]=v&15;
        else if(reg==6)c->noise=v&7;
        else c->p[reg/2]=(c->p[reg/2]&0x3f0U)|(v&15);
    }else{
        reg=c->latch;
        require(!(reg&1)&&reg<6&&v<64,"valid PSG continuation");
        if(!(reg&1)&&reg<6)c->p[reg/2]=(c->p[reg/2]&15)|((unsigned)v<<4);
    }
    if(phase==2)require(silent(),"voice changed while paused");
    if(!seen && !silent()){seen=1;puts("VOLUME_ACTIVE");fflush(stdout);}
}
static void image(void)
{
    unsigned c,j,wanted;
    const MSYN *s;
    for(c=0;c<(twin?2U:1U);c++){
        s=&pair.chip[c];
        for(j=0;j<4;j++){
            wanted=s->volume[j]+master_attenuation;
            if(wanted>15)wanted=15;
            require(state[c].vol[j]==wanted&&chipout[c].vol[j]==wanted,"output attenuation");
            if(wanted<15){
                if(j<3)require(state[c].p[j]==s->p[j],"audible tone unchanged");
                else require(state[c].noise==s->noise,"audible noise unchanged");
            }
        }
    }
}
static void pause_trace_state(const char *what,unsigned long ms)
{
    if(!strcmp(what,"volume-before")){
        old_gain=master_attenuation;old_writes=trace_writes;
        old_events=accepted;old_ms=ms;memcpy(&saved,&pair,sizeof(pair));
    }else if(!strcmp(what,"volume-after")){
        ++adjustments;
        require(ms==old_ms&&accepted==old_events&&!memcmp(&saved,&pair,sizeof(pair)),"gain changed score or synthesis");
        require(master_attenuation<=15,"gain bounds");
        if(phase==2)
            require(ms==anchor&&silent()&&trace_writes==paused_writes,"paused gain emitted registers");
        else{
            require(!phase,"active gain during transition");
            image();
            if(old_gain==master_attenuation)require(trace_writes==old_writes,"clamped gain emitted registers");
        }
        printf("GAIN %u phase %u\n",master_attenuation,phase);fflush(stdout);
    }else if(!strcmp(what,"before")){
        require(!phase,"nested pause");
        image();
        anchor=ms;paused_events=accepted;
        memcpy(&paused_image,&pair,sizeof(pair));
        old_writes=trace_writes;phase=1;
    }else if(!strcmp(what,"paused")){
        require(phase==1&&silent()&&trace_writes-old_writes==(twin?8UL:4UL),"full pause mute");
        phase=2;paused_writes=trace_writes;++pauses;
        printf("VOL_PAUSED %lu %lu\n",ms,accepted);fflush(stdout);
    }else if(!strcmp(what,"resume-before")){
        require(phase==2&&silent()&&trace_writes==paused_writes,"pause emitted registers");
        require(ms==anchor&&accepted==paused_events&&!memcmp(&paused_image,&pair,sizeof(pair)),"pause advanced");
        phase=3;
    }else if(!strcmp(what,"resumed")){
        require(phase==3&&ms==anchor&&accepted==paused_events&&!memcmp(&paused_image,&pair,sizeof(pair)),"resume changed position");
        image();++resumes;phase=0;
        printf("VOL_RESUMED %lu %lu\n",ms,accepted);fflush(stdout);
    }
}
/* Cover every authored/channel attenuation against every master setting,
 * including changing held tone/noise configuration while fully muted.
 * No musical sequence; values are isolated register test patterns. */
static int sweep(void)
{
    unsigned c,i,v,a,checks=0;
    unsigned long n;
    twin=1;
    mute(1);
    for(v=0;v<16;v++)for(a=0;a<16;a++){
        master_attenuation=a;
        for(c=0;c<2;c++){
            for(i=0;i<4;i++)pair.chip[c].volume[i]=(v+i*4+c*3)&15;
            for(i=0;i<3;i++)pair.chip[c].p[i]=1U+((v*29+a*7+i*83+c*123)&1022);
            pair.chip[c].noise=(v+a+c)&7;
        }
        memcpy(&saved,&pair,sizeof(pair));
        flush_psg(1);image();
        require(!memcmp(&saved,&pair,sizeof(pair)),"emitter modified synthesis");
        n=trace_writes;flush_psg(1);
        require(n==trace_writes,"unchanged image emitted registers");
        if(a==15)require(silent(),"full attenuation not mute");
        ++checks;
    }
    master_attenuation=0;flush_psg(1);image();
    mute(1);require(silent(),"sweep cleanup");
    printf("VOL_SWEEP %u images %lu writes %lu secondary failures %u\n",checks,trace_writes,secondary,failures);
    return failures?1:0;
}
int main(int argc,char **argv)
{
    struct stat st;int r,wantstop;unsigned i,j;
    for(i=0;i<2;i++)for(j=0;j<4;j++)state[i].vol[j]=15;
    if(argc==2&&!strcmp(argv[1],"sweep"))return sweep();
    if(argc!=4||(strcmp(argv[1],"single")&&strcmp(argv[1],"twin"))||
       (strcmp(argv[2],"complete")&&strcmp(argv[2],"stop")))return 2;
    twin=!strcmp(argv[1],"twin");focus_mode=!twin;wantstop=!strcmp(argv[2],"stop");
    if(signal(SIGINT,on_signal)==SIG_ERR||signal(SIGTERM,on_signal)==SIG_ERR)return 1;
    fd=open(argv[3],O_RDONLY);
    if(fd<0||fstat(fd,&st)||!S_ISREG(st.st_mode)||
       smf_open_stream_checked(file_read,(SMF_ULONG)st.st_size,admit)!=1){
        if(fd>=0)close(fd);return 2;
    }
    if(pause_prepare()||!pause_enabled){pause_restore();smf_close();close(fd);return 2;}
    r=perform(1,MS_BANK_REFERENCE);
    if(r&&touched)mute(1);
    if(pause_restore())++failures;
    smf_close();close(fd);
    require(silent(),"final mute");
    require(twin?secondary!=0:secondary==0,"secondary chip selection");
    if(wantstop)
        require(r==3&&pauses==1&&resumes==0&&phase==2&&accepted==paused_events,"stopped while paused");
    else
        require(!r&&pauses==2&&resumes==2&&!phase&&accepted==14&&skipped==0&&master_attenuation==0,"complete exact position/event count");
    require(adjustments>0,"no volume input");
    printf("VOL_FINAL %d %u %u %lu %u %u\n",r,pauses,resumes,accepted,adjustments,failures);
    return failures?1:0;
}
