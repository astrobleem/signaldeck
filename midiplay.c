/* Standard MIDI File playback: the existing Tandy Winamp portable SMF and
 * PSG instrument/voice engines, with an ELKS file and timing adapter.
 * No synthesis of missing music: only channel events from the input file.
 * A complete admission pass occurs before any chip access. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include "sd-paths.h"
#include "sd-help.h"
#include "midi/SMF.H"
#include "midi/MIDISYN.H"
#include "midi/MIDISKIP.H"
#ifndef MIDI_HOST
#include <malloc.h>
#include <sys/utsname.h>
#include "status.inc"
#include "ptime.inc"
#endif

#define MAX_MS 600000UL
static int fd;
static volatile unsigned char stopped;
static MSYN synth;
static unsigned long skipped, accepted, writes;
static unsigned char lastvol[4],lastnoise;
static unsigned int lastperiod[3];
static int touched;
static struct timeval start;

static void on_signal(int sig) { (void)sig; stopped=1; }

#ifndef MIDI_HOST
/* Same far-cache implementation as the VGM streamer. It is optional; the
 * bounded track windows still work when no contiguous far block is free. */
static unsigned int cache_seg;
static unsigned char cache_buf[1024];

static void far_copy(int to_far,unsigned long off,unsigned char *buf,unsigned n)
{
    unsigned int seg=cache_seg+(unsigned int)(off>>4);
    unsigned int o=(unsigned int)off&15;
    if(to_far)
        asm volatile ("push %%es\n\tmov %%ax,%%es\n\tcld\n\trep movsb\n\tpop %%es"
                      : "+S" (buf), "+D" (o), "+c" (n) : "a" (seg) : "memory");
    else
        asm volatile ("push %%ds\n\tpush %%es\n\tpush %%ds\n\tpop %%es\n\t"
                      "mov %%ax,%%ds\n\tcld\n\trep movsb\n\tpop %%es\n\tpop %%ds"
                      : "+S" (o), "+D" (buf), "+c" (n) : "a" (seg) : "memory");
}
static void release_cache(void)
{
    if(cache_seg) fmemfree((void __far *)((unsigned long)cache_seg<<16));
    cache_seg=0;
}
#endif
static unsigned file_read(SMF_ULONG off,unsigned char *dst,unsigned n)
{
    unsigned have=0;
    int got;
    if(stopped) return 0;
#ifndef MIDI_HOST
    if(cache_seg){far_copy(0,off,dst,n);return n;}
#endif
    if(lseek(fd,(long)off,SEEK_SET)!=(long)off) return 0;
    while(have<n && !stopped){
        got=read(fd,dst+have,n-have);
        if(got<0 && errno==EINTR) continue;
        if(got<=0) return have;
        have+=(unsigned)got;
    }
    return have;
}

#ifndef MIDI_HOST
static int load_cache(unsigned long size)
{
    unsigned long off=0;
    unsigned int n,got;
    void __far *m;
    /* Limit the far optimization to a reasonable 8088 allocation. */
    if(size>200UL*1024UL) return 1;
    m=fmemalloc(size);
    if(!m) return 1;
    /* file_read must still use the file while filling. */
    while(off<size && !stopped){
        n=size-off>sizeof(cache_buf)?sizeof(cache_buf):(unsigned)(size-off);
        got=file_read(off,cache_buf,n);
        if(got!=n){fmemfree(m);return 0;}
        cache_seg=(unsigned int)((unsigned long)m>>16);
        far_copy(1,off,cache_buf,n);
        cache_seg=0;
        off+=n;
    }
    if(stopped){fmemfree(m);return 0;}
    cache_seg=(unsigned int)((unsigned long)m>>16);
    return 1;
}
static int real_mode(void)
{
    unsigned int f;
    asm volatile ("pushf; popw %0" : "=a" (f));
    if ((f & 0xf000)==0xf000) return 1;
    asm volatile (".byte 0x0f,0x01,0xe0" : "=a" (f));
    return !(f&1);
}
static int tandy_rom(void)
{
    const unsigned char __far *rom=(const unsigned char __far *)0xf0000000UL;
    return rom[0xc000U]==0x21 && rom[0xfffeU]==0xff;
}
#endif
static void chip_write(unsigned char v,int play)
{
    ++writes;
#ifndef MIDI_HOST
    if(play){
        touched=1;
        asm volatile ("outb %0,$0xc0; nop; nop; nop; nop; nop; nop;"
                      "nop; nop; nop; nop; nop; nop" :: "a" (v));
    }
#else
    (void)v;(void)play;
#endif
}
static void mute(int play)
{
    unsigned i;
    for(i=0;i<4;i++){chip_write((unsigned char)(0x9f+(i<<5)),play);lastvol[i]=15;}
    memset(lastperiod,0,sizeof(lastperiod));
    lastnoise=255;
}
static void render(unsigned long ms,int play)
{
    unsigned i,p,v;
    MSRender(&synth,ms);
    for(i=0;i<3;i++){
        p=synth.p[i];v=synth.volume[i];
        if(v!=15 && p && p!=lastperiod[i]){
            chip_write((unsigned char)(0x80+(i<<5)+(p&15)),play);
            chip_write((unsigned char)(p>>4),play);
            lastperiod[i]=p;
        }
    }
    if(synth.volume[3]!=15 && synth.noise!=lastnoise){
        chip_write((unsigned char)(0xe0|synth.noise),play);
        lastnoise=(unsigned char)synth.noise;
    }
    for(i=0;i<4;i++){
        v=synth.volume[i];
        if(v!=lastvol[i]){
            chip_write((unsigned char)(0x90+(i<<5)+v),play);
            lastvol[i]=(unsigned char)v;
        }
#ifndef MIDI_HOST
        if(play)status_level(i,(unsigned char)(15-v),0);
#endif
    }
}
static LTP_U32 msg(const SMF_EVENT *e)
{
    return (LTP_U32)e->status|((LTP_U32)e->data1<<8)|((LTP_U32)e->data2<<16);
}
static int admit(const SMF_EVENT *e)
{
    LTP_U32 m=msg(e);
    return MSSkipMessage(m)||MSValidMessage(m,2);
}
static int event(const SMF_EVENT *e)
{
    LTP_U32 m=msg(e);
    if(MSSkipMessage(m)){++skipped;return 1;}
    if(MSMessageDeferred(&synth,e->ms,m))return 0;
    ++accepted;return 1;
}
static int precise;
static long elapsed_ms(void)
{
    struct timeval now;
    long sec;
#ifndef MIDI_HOST
    if(precise) return ptime_us()/1000L;
#endif
    if(gettimeofday(&now,0))return -1;
    sec=now.tv_sec-start.tv_sec;
    if(sec<0||sec>601L)return -1;
    return sec*1000L+(now.tv_usec-start.tv_usec)/1000L;
}

static int perform(int play,unsigned bank)
{
    SMF_EVENT e;
    int r;
    unsigned long time=0,env=0,duration=smf_duration_ms();
    unsigned long group,deadline,late=0,maxlate=0;
    long now;
    MSReset(&synth);MSSpeakerMode(&synth,2);MSBank(&synth,bank);
    accepted=skipped=writes=0;
    if(!smf_rewind())return 1;
    r=smf_next(&e);
    if(r<0)return 1;
    if(play){
#ifndef MIDI_HOST
        status_init();
        precise=!ptime_init(0);
        if(precise)ptime_start();
        else
#endif
        if(gettimeofday(&start,0))return 1;
    }else precise=0;
    mute(play);
    while(!stopped){
        deadline=env;
        if(r>0 && e.ms<deadline)deadline=e.ms;
        if(duration<deadline)deadline=duration;
        if(play){
            now=elapsed_ms();
            if(now<0)return 1;
            if((unsigned long)now<deadline){
#ifndef MIDI_HOST
                /* Avoid blocking a stream on the dashboard's status pipe. */
                status_due(now*1000L,((unsigned long)now*441UL)/10UL,
                           (duration*441UL)/10UL);
#endif
                usleep((deadline-(unsigned long)now>10?10:deadline-(unsigned long)now)*1000UL);
                continue;
            }
            time=(unsigned long)now;
        }else time=deadline;
        while(r>0 && e.ms<=time && !stopped){
            group=e.ms;
            if(play && time>group){late=time-group;if(late>maxlate)maxlate=late;}
            /* Same-time chords are applied together before chip writes. */
            MSRender(&synth,group);
            do{
                if(!event(&e))return 1;
                r=smf_next(&e);
                if(r<0)return 1;
            }while(r>0 && e.ms==group && !stopped);
            render(group,play);
        }
        if(stopped)break;
        if(time>=env){
            render(time,play);
            env=(time/55UL+1)*55UL;
        }
#ifndef MIDI_HOST
        if(play)status_due((long)(time*1000UL),(time*441UL)/10UL,
                           (duration*441UL)/10UL);
#endif
        if(time>=duration && r==0)break;
    }
    mute(play);
    if(!play)
        printf("Valid MIDI: %u tracks, %u events, %lu ms; %lu mapped, %lu skipped, %lu PSG writes\n",
               smf_track_count(),smf_event_count(),(unsigned long)duration,accepted,skipped,writes);
    else
        printf("%s; PSG muted (%lu mapped, %lu skipped, %lu writes, peak late %lu ms)\n",stopped?"Playback stopped":"Playback complete",accepted,skipped,writes,maxlate);
    return stopped?3:0;
}

static const char usage_text[]=
    "Play Standard MIDI files using the Tandy Winamp PSG instruments.\n"
    "Usage: " SD_MIDI_CMD " --check|--tandy-ex [--chamber] FILE.MID\n"
    "Format 0/1 PPQN, 16 tracks, 1 MiB, 10 minutes. No external instruments.\n"
    "--check validates and models playback without hardware access.\n";
int main(int argc,char **argv)
{
    int check,bank=0,result;
    const char *file;
    struct stat st;
#ifndef MIDI_HOST
    struct utsname os;
#endif
    if(sd_show_help(argc,argv,usage_text))return 0;
    if(argc<3||argc>4){fputs(usage_text,stderr);return 2;}
    check=!strcmp(argv[1],"--check");
    if(!check && strcmp(argv[1],"--tandy-ex")){fputs(usage_text,stderr);return 2;}
    if(argc==4){if(strcmp(argv[2],"--chamber"))return 2;bank=1;}
    file=argv[argc-1];
#ifdef MIDI_HOST
    if(!check){fputs("Host build is validation only\n",stderr);return 2;}
#endif
    if(signal(SIGINT,on_signal)==SIG_ERR||signal(SIGTERM,on_signal)==SIG_ERR)return 1;
    fd=open(file,O_RDONLY);
    if(fd<0){perror(file);return 2;}
    if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size<14||
       (unsigned long)st.st_size>SMF_MAX_FILE){close(fd);return 2;}
#ifndef MIDI_HOST
    if(!load_cache((unsigned long)st.st_size)){close(fd);return stopped?3:2;}
#endif
    result=smf_open_stream_checked(file_read,(SMF_ULONG)st.st_size,admit);
    if(result!=1 || smf_duration_ms()>MAX_MS){
        if(!stopped)fprintf(stderr,"Unsupported MIDI: %s (max 10 min); no hardware writes\n",smf_error());
        result=stopped?3:2;goto done;
    }
#ifndef MIDI_HOST
    if(!check && (uname(&os)||strcmp(os.machine,"ibmpc i8086")||!real_mode()||!tandy_rom())){
        fputs("Requires a real-mode Tandy EX/HX; no I/O performed\n",stderr);
        result=4;goto done;
    }
#endif
    if(stopped){result=3;goto done;}
    if(!check){printf("Playing MIDI through Tandy PSG (%s bank). Ctrl+C stops.\n",bank?"Chamber":"Default");fflush(stdout);}
    result=perform(!check,bank);
    if(result && touched)mute(1);
done:
#ifndef MIDI_HOST
    release_cache();
#endif
    smf_close();close(fd);return result;
}
