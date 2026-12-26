/* This separate executable has no hardware output, even when compiled for
 * native ELKS. It drives the exact helper's pause/clock/scheduler functions
 * with a generic isolated test-event file and observes register states. */
#define MIDI_HOST
#define MIDI_PAUSE_INERT
#define main midi_check_main
#include "../midiplay.c"
#undef main
typedef struct {
    unsigned p[3],vol[4],noise,latch;
} CHIP;
static CHIP state[2],before[2];
static unsigned failures,pauses,resumes,phase,active_seen;
static unsigned long trace_writes,paused_writes,before_writes,anchor,accepted_before;
static void require(int ok,const char *why)
{
    if(!ok){++failures;printf("INERT_FAIL %s\n",why);fflush(stdout);}
}
static int silent(void)
{
    unsigned i,j;for(i=0;i<(twin?2:1);i++)for(j=0;j<4;j++)if(state[i].vol[j]!=15)return 0;
    return 1;
}
static void pause_trace_write(LTP_U16 port,LTP_U8 v)
{
    CHIP *c=&state[port==PSG_SECONDARY?1:0];unsigned reg;
    ++trace_writes;
    if(v&128){
        reg=c->latch=(v>>4)&7;
        if(reg&1)c->vol[reg/2]=v&15;
        else if(reg==6)c->noise=v&7;
        else c->p[reg/2]=(c->p[reg/2]&0x3f0U)|(v&15);
    }else{
        reg=c->latch;
        require(!(reg&1)&&reg<6&&v<64,"invalid inert register");
        if(!(reg&1)&&reg<6)c->p[reg/2]=(c->p[reg/2]&15)|((unsigned)v<<4);
    }
    if(phase==2)require(silent(),"voice changed while paused");
    if(!active_seen && !silent()){
        active_seen=1;puts("INERT_ACTIVE");fflush(stdout);
    }
}
static void pause_trace_state(const char *what,unsigned long ms)
{
    unsigned i,j;
    if(!strcmp(what,"before")){
        require(phase==0,"nested pause");
        require(!silent(),"pause witness must contain a held voice");
        memcpy(before,state,sizeof(before));
        anchor=ms;accepted_before=accepted;before_writes=trace_writes;phase=1;
    }else if(!strcmp(what,"paused")){
        require(phase==1&&silent(),"not all voices muted");
        require(trace_writes-before_writes==(unsigned long)(twin?8:4),"pause mute writes");
        phase=2;paused_writes=trace_writes;++pauses;
        printf("INERT_PAUSED %lu accepted %lu\n",ms,accepted);fflush(stdout);
    }else if(!strcmp(what,"resume-before")){
        require(phase==2&&silent()&&trace_writes==paused_writes,"write during paused interval");
        require(ms==anchor&&accepted==accepted_before,"pause advanced score/event cursor");
        phase=3;
    }else if(!strcmp(what,"resumed")){
        require(phase==3&&ms==anchor&&accepted==accepted_before,"resume changed position/events");
        for(i=0;i<(twin?2:1);i++){
            for(j=0;j<4;j++)require(state[i].vol[j]==before[i].vol[j],"resume attenuation mismatch");
            for(j=0;j<3;j++)if(before[i].vol[j]!=15)
                require(state[i].p[j]==before[i].p[j],"resume tone mismatch");
            if(before[i].vol[3]!=15)require(state[i].noise==before[i].noise,"resume noise mismatch");
        }
        ++resumes;phase=0;
        printf("INERT_RESUMED %lu accepted %lu\n",ms,accepted);fflush(stdout);
    }
}
int main(int argc,char **argv)
{
    struct stat st;int r,wantstop;unsigned i,j;
    if(argc!=4|| (strcmp(argv[1],"single")&&strcmp(argv[1],"twin")) ||
       (strcmp(argv[2],"complete")&&strcmp(argv[2],"stop")))return 2;
    twin=!strcmp(argv[1],"twin");focus_mode=!twin;wantstop=!strcmp(argv[2],"stop");
    for(i=0;i<2;i++)for(j=0;j<4;j++)state[i].vol[j]=15;
    if(signal(SIGINT,on_signal)==SIG_ERR||signal(SIGTERM,on_signal)==SIG_ERR)return 1;
    fd=open(argv[3],O_RDONLY);
    if(fd<0 || fstat(fd,&st) || !S_ISREG(st.st_mode) ||
       smf_open_stream_checked(file_read,(SMF_ULONG)st.st_size,admit)!=1){
        if(fd>=0)close(fd);return 2;
    }
    if(pause_prepare() || !pause_enabled){pause_restore();smf_close();close(fd);return 2;}
    puts("INERT_BEGIN");fflush(stdout);
    r=perform(1,MS_BANK_REFERENCE);
    if(r&&touched)mute(1);
    if(pause_restore())++failures;
    smf_close();close(fd);
    require(silent(),"final mute");
    if(wantstop){
        require(r==3&&pauses==1&&resumes==0&&phase==2&&accepted==accepted_before,"ordinary stop while paused");
    }else{
        require(!r&&pauses>=1&&pauses==resumes&&phase==0&&accepted==14&&skipped==0,"complete exact event count");
    }
    printf("INERT_FINAL status %d pauses %u resumes %u accepted %lu failures %u\n",
           r,pauses,resumes,accepted,failures);
    return failures?1:0;
}
