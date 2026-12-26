/* Standard MIDI File playback: the existing Tandy Winamp portable SMF and
 * PSG instrument/voice engines and an OPL2 event renderer, with one ELKS
 * file adapter and playback clock.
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
#include "midi/TWINPSG.H"
#include "midi/PSGOUT.H"
#include "midi/MIDISKIP.H"
#include "midi/OPLMIDI.H"
#include "midi/OPNMIDI.H"
#include "midi/pitplay.h"
#ifndef MIDI_HOST
#include <malloc.h>
#include <sys/utsname.h>
#include "status.inc"
#include "ptime.inc"
#include "opl-port.h"
#include "opn-port.h"
#endif

#define MAX_MS 600000UL
static int fd;
static volatile unsigned char stopped;
static MTWIN pair;
#define synth (pair.chip[0])
static unsigned long skipped, accepted, writes;
static PSGOUT chipout[2];
static unsigned long secondary_writes;
static int touched, fm, twin, pc98, speaker;
static unsigned char opn_mixer=0x3f,k26_clean;
static struct timeval start;

static void on_signal(int sig) { (void)sig; stopped=1; }

#ifndef MIDI_HOST
/* Same far-cache implementation as the VGM streamer. It is optional; the
 * bounded track windows still work when no contiguous far block is free. */
static unsigned int cache_seg;
static unsigned char cache_buf[1024];

/* Merged channel messages in optional 8 KiB far blocks. This uses only
 * original file events in original order, not a prerendered sound stream.
 * The parser still validates all source events before any port access. */
#define EVENT_SHIFT 10
#define EVENT_BLOCK (1U << EVENT_SHIFT)
#define EVENT_BYTES 8U
#define EVENT_PAGES 64U
static unsigned int event_seg[EVENT_PAGES],event_pages,event_count,event_pos;
static unsigned char event_cache_ok=1;
static unsigned char event_bytes[EVENT_BYTES];


static void far_at(int to_far,unsigned int base,unsigned long off,unsigned char *buf,unsigned n)
{
    unsigned int seg=base+(unsigned int)(off>>4);
    unsigned int o=(unsigned int)off&15;
    if(to_far)
        asm volatile ("push %%es\n\tmov %%ax,%%es\n\tcld\n\trep movsb\n\tpop %%es"
                      : "+S" (buf), "+D" (o), "+c" (n) : "a" (seg) : "memory");
    else
        asm volatile ("push %%ds\n\tpush %%es\n\tpush %%ds\n\tpop %%es\n\t"
                      "mov %%ax,%%ds\n\tcld\n\trep movsb\n\tpop %%es\n\tpop %%ds"
                      : "+S" (o), "+D" (buf), "+c" (n) : "a" (seg) : "memory");
}
static void far_copy(int to_far,unsigned long off,unsigned char *buf,unsigned n)
{
    far_at(to_far,cache_seg,off,buf,n);
}
static void release_events(void)
{
    unsigned i;
    for(i=0;i<event_pages;i++)
        fmemfree((void __far *)((unsigned long)event_seg[i]<<16));
    event_pages=event_count=event_pos=0;
    event_cache_ok=0;
}
static void cache_event(const SMF_EVENT *e)
{
    unsigned page,offset;
    void __far *m;
    if(!event_cache_ok)return;
    page=event_count>>EVENT_SHIFT;
    offset=(event_count&(EVENT_BLOCK-1))*EVENT_BYTES;
    if(page>=EVENT_PAGES||(speaker&&page>=3)){release_events();return;}
    if(page==event_pages){
        m=fmemalloc(EVENT_BLOCK*EVENT_BYTES);
        event_seg[event_pages]=(unsigned int)((unsigned long)m>>16);
        if(!event_seg[event_pages]||event_seg[event_pages]==0xffffU){release_events();return;}
        ++event_pages;
    }
    put32(event_bytes,(unsigned long)e->ms);
    event_bytes[4]=e->status;event_bytes[5]=e->data1;event_bytes[6]=e->data2;
    event_bytes[7]=e->length;
    far_at(1,event_seg[page],offset,event_bytes,EVENT_BYTES);
    ++event_count;
}
static int cached_next(SMF_EVENT *e)
{
    unsigned page,offset;
    if(event_pos==event_count)return 0;
    page=event_pos>>EVENT_SHIFT;
    offset=(event_pos&(EVENT_BLOCK-1))*EVENT_BYTES;
    far_at(0,event_seg[page],offset,event_bytes,EVENT_BYTES);
    e->ms=(SMF_ULONG)event_bytes[0]|((SMF_ULONG)event_bytes[1]<<8)|
          ((SMF_ULONG)event_bytes[2]<<16)|((SMF_ULONG)event_bytes[3]<<24);
    e->status=event_bytes[4];e->data1=event_bytes[5];e->data2=event_bytes[6];
    e->length=event_bytes[7];e->tick=0;e->track=0;
    ++event_pos;return 1;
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
    /* Track windows already cover tiny files: avoid a needless far alloc
     * and copy. Larger files still get the optional 8088 cache. */
    /* Speaker: at most 8 KiB plus three event pages, or one file cache
     * up to 32 KiB. Larger files use the SMF track windows. */
    if(speaker&&size>8192UL)event_cache_ok=0;
    if(speaker&&size>32768UL)return 1;
    if(size<=sizeof(cache_buf)||size>200UL*1024UL) return 1;
    m=fmemalloc(size);
    if(!((unsigned long)m>>16)||((unsigned long)m>>16)==0xffffUL)return 1;
    /* file_read must still use the file while filling. */
    while(off<size && !stopped){
        n=size-off>sizeof(cache_buf)?sizeof(cache_buf):(unsigned)(size-off);
        got=file_read(off,cache_buf,n);
        if(got!=n){
            /* A cache fill is optional. Discard any partial copy and let
             * the ordinary checked file reader admit or reject the data. */
            fmemfree(m);return stopped?0:1;
        }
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
static void chip_write(LTP_U16 port,LTP_U8 v,int play)
{
    if(port!=PSG_PRIMARY && port!=PSG_SECONDARY)return;
    if(port==PSG_SECONDARY){
        if(!twin)return;
        ++secondary_writes;
    }
    ++writes;
#ifndef MIDI_HOST
    if(play){
        touched=1;
        if(port==PSG_PRIMARY)
            asm volatile ("outb %0,$0xc0; nop; nop; nop; nop; nop; nop;"
                          "nop; nop; nop; nop; nop; nop" :: "a" (v));
        else
            asm volatile ("outb %0,%w1; nop; nop; nop; nop; nop; nop;"
                          "nop; nop; nop; nop; nop; nop" :: "a" (v), "d" (PSG_SECONDARY));
    }
#else
    (void)v;(void)play;
#endif
}
static void fm_write(unsigned char r,unsigned char v,int play)
{
    ++writes;
#ifndef MIDI_HOST
    if(play){touched=1;opl_put(r,v);}
#else
    (void)r;(void)v;(void)play;
#endif
}
static int k26_write(unsigned char r,unsigned char v,int play)
{
    ++writes;
#ifndef MIDI_HOST
    if(play){touched=1;return opn_put(r,v);}
#else
    (void)r;(void)v;(void)play;
#endif
    return 0;
}
static void mute(int play)
{
    if(fm){FMMute(play);return;}
    PSGMute(&chipout[0],PSG_PRIMARY,chip_write,play);
    if(twin)PSGMute(&chipout[1],PSG_SECONDARY,chip_write,play);
}
static void synth_render(unsigned long ms)
{
    if(twin)MTRender(&pair,ms);
    else MSRender(&synth,ms);
}
static int render(unsigned long ms,int play)
{
    unsigned i;
    if(pc98){
        if(K26Render(ms,play))return 1;
#ifndef MIDI_HOST
        if(play)for(i=0;i<6;i++)status_level(i,(unsigned char)K26Level(i),0);
#endif
        return 0;
    }
    if(fm){
        FMRender(ms,play);
#ifndef MIDI_HOST
        if(play)for(i=0;i<3;i++)status_level(i,(unsigned char)FMKeys(i),0);
#else
        (void)i;
#endif
        return 0;
    }
    synth_render(ms);
    PSGFlush(&chipout[0],&synth,PSG_PRIMARY,chip_write,play);
    if(twin)PSGFlush(&chipout[1],&pair.chip[1],PSG_SECONDARY,chip_write,play);
#ifndef MIDI_HOST
    if(play && twin){
        unsigned c,v;
        for(c=0;c<2;c++){
            /* Keep existing 24-byte deck protocol; two independent tone
             * maxima and noise levels describe the programmed chip state. */
            v=15;
            for(i=0;i<3;i++)if(pair.chip[c].volume[i]<v)v=pair.chip[c].volume[i];
            status_level(c*2,(unsigned char)(15-v),0);
            status_level(c*2+1,(unsigned char)(15-pair.chip[c].volume[3]),0);
        }
    }else if(play)for(i=0;i<4;i++)status_level(i,(unsigned char)(15-synth.volume[i]),0);
#endif
    return 0;
}
static LTP_U32 msg(const SMF_EVENT *e)
{
    return (LTP_U32)e->status|((LTP_U32)e->data1<<8)|((LTP_U32)e->data2<<16);
}
static int admit(const SMF_EVENT *e)
{
    LTP_U32 m=msg(e);
    int ok=speaker || pc98 || fm || MSSkipMessage(m)||MSValidMessage(m,2);
#ifndef MIDI_HOST
    if(ok)cache_event(e);
#endif
    return ok;
}
static int event(const SMF_EVENT *e,int play)
{
    LTP_U32 m=msg(e);
    if(pc98){
        int r=K26Event(e,play);
        if(r<0)return 0;
        if(r)++accepted;else ++skipped;
        return 1;
    }
    if(fm){
        int r=FMEvent(e,play);
        if(r<0)return 0;
        if(r)++accepted;else ++skipped;
        return 1;
    }
    if(MSSkipMessage(m)){++skipped;return 1;}
    if(twin?MTMessage(&pair,e->ms,m):MSMessageDeferred(&synth,e->ms,m))return 0;
    ++accepted;return 1;
}
static int precise,focus_mode;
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

static int next_event(SMF_EVENT *e)
{
#ifndef MIDI_HOST
    if(event_cache_ok)return cached_next(e);
#endif
    return smf_next(e);
}
/* A fresh gate starts mode 3. Running changes take effect at a PIT
 * half-cycle boundary. Never reprogram PIT 0 or touch the PSG. */
static unsigned pit_last;
#ifndef MIDI_HOST
static unsigned char pit_saved;
static unsigned char pit_read_gate(void)
{
    unsigned x;
    asm volatile("inb $0x61,%%al":"=a"(x));
    return (unsigned char)x;
}
static void pit_set_gate(unsigned char bits)
{
    unsigned char x=pit_read_gate();
    if((x&3)!=bits){
        x=(unsigned char)((x&0xfc)|bits);
        asm volatile("outb %%al,$0x61"::"a"((unsigned)x));
    }
}
static void pit_put(unsigned d)
{
    touched=1;
    if(!d){pit_set_gate(0);return;}
    if(!pit_last)asm volatile("outb %%al,$0x43"::"a"(0xb6U));
    asm volatile("outb %%al,$0x42"::"a"(d));
    asm volatile("outb %%al,$0x42"::"a"(d>>8));
    if(!pit_last)pit_set_gate(3);
}
#endif

static int perform_pit(int play)
{
    SMF_EVENT e;
    unsigned long ms=0,duration=smf_duration_ms(),maxlate=0;
    unsigned tick=0,d;
    int r,k;
    long now;

    sp_reset(speaker==2);
    pit_last=0;
    accepted=skipped=writes=0;
#ifndef MIDI_HOST
    event_pos=0;
    if(!event_cache_ok)
#endif
    if(!smf_rewind())return 1;
    r=next_event(&e);
    if(r<0)return 1;
    precise=0; /* ELKS tick clock. No PIT 0 access or /dev/kmem. */
    if(play){
#ifndef MIDI_HOST
        status_init();
#endif
        if(gettimeofday(&start,0))return 1;
    }
    for(;;){
        if(stopped)return 3;
        if(play){
            now=elapsed_ms();
            if(now<0)return 1;
            if((unsigned long)now<ms){
                usleep((ms-(unsigned long)now)*1000UL);
                continue;
            }
            if((unsigned long)now-ms>maxlate)maxlate=(unsigned long)now-ms;
            if((unsigned long)now>=duration)ms=duration;
            else if((unsigned long)now>=ms+20UL){
                /* Skip stale frames and fold every event through the
                 * new boundary into a single speaker decision. */
                tick=(unsigned)((unsigned long)now/20UL);
                ms=(unsigned long)tick*20UL;
            }
        }
        sp_begin(tick);
        while(r>0&&e.ms<=ms){
            if(stopped)return 3;
            k=sp_event(e.status,e.data1,e.data2);
            if(k<0)return 1;
            if(k)++accepted;else ++skipped;
            r=next_event(&e);
            if(r<0)return 1;
        }
        if(stopped)return 3;
        d=ms==duration?0:sp_render();
#ifdef PIT_TRACE
        if(!play&&(d!=pit_last||ms==duration))printf("PIT %lu %u\n",ms,d);
#endif
        if(d!=pit_last){
#ifndef MIDI_HOST
            if(play)pit_put(d);
#endif
            pit_last=d;
            ++writes;
        }
        if(ms==duration)break;
#ifndef MIDI_HOST
        if(play&&st_on){
            status_level(0,d?15:0,0);
            if(tick%5==0)
                status_due((long)ms*1000L,ms*441UL/10UL,duration*441UL/10UL);
        }
#endif
        ++tick;
        ms+=20UL;
        if(ms>duration)ms=duration;
    }
    if(!play)
        printf("Valid MIDI: %u tracks, %u events, %lu ms; %lu mapped, %lu skipped, %lu speaker changes\n",
               smf_track_count(),smf_event_count(),duration,accepted,skipped,writes);
    else
        printf("PC speaker muted (%lu mapped, %lu skipped, %lu changes, peak late %lu ms)\n",
               accepted,skipped,writes,maxlate);
    return 0;
}

static int perform(int play,unsigned bank)
{
    SMF_EVENT e;
    int r;
    unsigned long time=0,env=0,duration=smf_duration_ms();
    unsigned long group,deadline,late=0,maxlate=0;
    long now;
    if(twin)MTReset(&pair,bank);
    else {MSReset(&synth);MSSpeakerMode(&synth,2);MSBank(&synth,bank);if(MSFocus(&synth,focus_mode))return 1;}
    accepted=skipped=writes=secondary_writes=0;
#ifndef MIDI_HOST
    event_pos=0;
    if(!event_cache_ok)
#endif
    if(!smf_rewind())return 1;
    r=next_event(&e);
    if(r<0)return 1;
    if(fm)FMReset(fm_write,play);
    if(pc98 && K26Reset(k26_write,opn_mixer,play))return 1;
    if(play){
#ifndef MIDI_HOST
        status_init();
        precise=!ptime_init(pc98);
        if(precise)ptime_start();
        else
#endif
        if(gettimeofday(&start,0))return 1;
    }else precise=0;
    if(!fm&&!pc98)mute(play);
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
            /* PSG renders the whole chord together; FM preserves ordered
             * key-on and key-off edges at the same timestamp. */
            if(pc98){if(K26Render(group,play))return 1;}
            else if(!fm)synth_render(group);
            do{
                if(!event(&e,play))return 1;
                r=next_event(&e);
                if(r<0)return 1;
            }while(r>0 && e.ms==group && !stopped);
            if(render(group,play))return 1;
        }
        if(stopped)break;
        if(time>=env){
            if(render(time,play))return 1;
            env=(time/55UL+1)*55UL;
        }
#ifndef MIDI_HOST
        if(play)status_due((long)(time*1000UL),(time*441UL)/10UL,
                           (duration*441UL)/10UL);
#endif
        if(time>=duration && r==0)break;
    }
    if(pc98){
        if(K26Mute(play)){
            if(play)fputs("26K cleanup could not complete\n",stderr);
            return 1;
        }
        k26_clean=1;
        if(!play)
            printf("Valid MIDI: %u tracks, %u events, %lu ms; %lu mapped, %lu skipped, %lu YM2203 writes; %lu FM, %lu SSG tone, %lu noise attacks, %lu stolen\n",
                   smf_track_count(),smf_event_count(),duration,accepted,skipped,writes,
                   K26Attacks(0),K26Attacks(1),K26Attacks(2),K26Stolen());
        else
            printf("%s; 26K FM/SSG muted (%lu mapped, %lu skipped, %lu writes; %lu FM, %lu SSG tone, %lu noise attacks, %lu stolen, peak late %lu ms)\n",
                   stopped?"Playback stopped":"Playback complete",accepted,skipped,writes,
                   K26Attacks(0),K26Attacks(1),K26Attacks(2),K26Stolen(),maxlate);
    }else mute(play);
    if(pc98){ /* Already reported. */ }
    else if(fm){
        if(!play)
            printf("Valid MIDI: %u tracks, %u events, %lu ms; %lu mapped, %lu skipped, %lu OPL2 writes, %lu stolen\n",
                   smf_track_count(),smf_event_count(),duration,accepted,skipped,writes,FMStolen());
        else
            printf("%s; OPL2 muted (%lu mapped, %lu skipped, %lu writes, %lu stolen, peak late %lu ms)\n",
                   stopped?"Playback stopped":"Playback complete",accepted,skipped,writes,FMStolen(),maxlate);
    }else if(twin){
        if(!play)
            printf("Valid MIDI: %u tracks, %u events, %lu ms; %lu mapped, %lu skipped, %lu C0h writes, %lu 2C0h writes\n",
                   smf_track_count(),smf_event_count(),duration,accepted,skipped,writes-secondary_writes,secondary_writes);
        else
            printf("%s; both PSGs muted (%lu mapped, %lu skipped, %lu C0h writes, %lu 2C0h writes, peak late %lu ms)\n",
                   stopped?"Playback stopped":"Playback complete",accepted,skipped,writes-secondary_writes,secondary_writes,maxlate);
    }else if(!play)
        printf("Valid MIDI: %u tracks, %u events, %lu ms; %lu mapped, %lu skipped, %lu PSG writes\n",
               smf_track_count(),smf_event_count(),(unsigned long)duration,accepted,skipped,writes);
    else
        printf("%s; PSG muted (%lu mapped, %lu skipped, %lu writes, peak late %lu ms)\n",stopped?"Playback stopped":"Playback complete",accepted,skipped,writes,maxlate);
    if(focus_mode)printf("Focus: %u support notes and %u companion drum hits held back.\n",synth.focusToneDrops,synth.focusNoiseDrops);
    return stopped?3:0;
}

static const char usage_text[]=
    "Play Standard MIDI files on PC speaker, Tandy PSG(s), OPL2 FM or PC-98 26/K.\n"
    "Usage: " SD_MIDI_CMD " --tandy-ex [--default|--chamber|--stage|--reference] [--focus] FILE.MID\n"
    "       " SD_MIDI_CMD " --tandy-twin [--default|--chamber|--stage|--reference] FILE.MID (C0h + 2C0h)\n"
    "       " SD_MIDI_CMD " [--check] --speaker FILE.MID\n"
    "       " SD_MIDI_CMD " [--check] --speaker-arp FILE.MID\n"
    "       " SD_MIDI_CMD " --adlib-388 FILE.MID\n"
    "       " SD_MIDI_CMD " --pc98-26k FILE.MID\n"
    "       " SD_MIDI_CMD " --check [--default|--chamber|--stage|--reference] [--focus] FILE.MID\n"
    "       " SD_MIDI_CMD " --check --tandy-twin [bank] FILE.MID | --check --adlib-388 FILE.MID\n"
    "       " SD_MIDI_CMD " --check --pc98-26k FILE.MID\n"
    "26K: idle reset-default YM2203 at 188h; 3 FM + 3 SSG incl shared noise.\n"
    "Twin requires known dual-PSG hardware at these fixed write-only ports.\n"
    "Stage: distinct PSG articulation for General MIDI families.\n"
    "Reference: measured PSG presets plus designed GM and percussion contours.\n"
    "Focus: keep outer keys and strong drum hits; reduce crowded support churn (single PSG).\n"
    "Format 0/1 PPQN, 32 tracks, 1 MiB, 10 minutes. No external samples.\n"
    "Speaker modes require an idle speaker on real-mode IBM PC ELKS.\n"
    "--check validates and models playback without hardware access.\n";
int main(int argc,char **argv)
{
    int check,bank=MS_BANK_DEFAULT,result,i,bank_selected=0;
    const char *file;
    struct stat st;
#ifndef MIDI_HOST
    struct utsname os;
#endif
    if(sd_show_help(argc,argv,usage_text))return 0;
    if(argc<3||argc>5){fputs(usage_text,stderr);return 2;}
    check=!strcmp(argv[1],"--check");
    fm=!strcmp(argv[1],"--adlib-388");
    twin=!strcmp(argv[1],"--tandy-twin");
    pc98=!strcmp(argv[1],"--pc98-26k");
    speaker=!strcmp(argv[1],"--speaker")?1:!strcmp(argv[1],"--speaker-arp")?2:0;
    if(!check && !fm && !twin && !pc98 && !speaker && strcmp(argv[1],"--tandy-ex")){fputs(usage_text,stderr);return 2;}
    for(i=2;i<argc-1;i++){
        if(check&&!speaker&&!pc98&&!fm&&!twin&&!bank_selected&&!focus_mode&&(!strcmp(argv[i],"--speaker")||!strcmp(argv[i],"--speaker-arp"))){speaker=!strcmp(argv[i],"--speaker")?1:2;continue;}
        if(speaker){fprintf(stderr,"Unsupported MIDI option: %s\n",argv[i]);return 2;}
        if(check&&!strcmp(argv[i],"--pc98-26k")&&!pc98&&!fm&&!twin&&!bank_selected&&!focus_mode){pc98=1;continue;}
        if(check&&!strcmp(argv[i],"--adlib-388")&&!pc98&&!fm&&!twin&&!bank_selected&&!focus_mode)fm=1;
        else if(check&&!strcmp(argv[i],"--tandy-twin")&&!twin&&!pc98&&!fm&&!focus_mode)twin=1;
        else if(!pc98&&!fm&&!twin&&!focus_mode&&!strcmp(argv[i],"--focus"))focus_mode=1;
        else if(!pc98&&!fm&&!bank_selected&&!strcmp(argv[i],"--default")){bank=MS_BANK_DEFAULT;bank_selected=1;}
        else if(!pc98&&!fm&&!bank_selected&&!strcmp(argv[i],"--chamber")){bank=MS_BANK_CHAMBER;bank_selected=1;}
        else if(!pc98&&!fm&&!bank_selected&&!strcmp(argv[i],"--stage")){bank=MS_BANK_STAGE;bank_selected=1;}
        else if(!pc98&&!fm&&!bank_selected&&!strcmp(argv[i],"--reference")){bank=MS_BANK_REFERENCE;bank_selected=1;}
        else {fprintf(stderr,"Unsupported MIDI option: %s\n",argv[i]);return 2;}
    }
    file=argv[argc-1];
#ifdef MIDI_HOST
    if(!check){fputs("Host build is validation only\n",stderr);return 2;}
#endif
    if(signal(SIGINT,on_signal)==SIG_ERR||signal(SIGTERM,on_signal)==SIG_ERR){
        perror("MIDI signal setup");return 1;
    }
    fd=open(file,O_RDONLY);
    if(fd<0){perror(file);return 2;}
    if(fstat(fd,&st)){perror(file);close(fd);return 2;}
    if(!S_ISREG(st.st_mode)){fprintf(stderr,"MIDI input is not a regular file: %s\n",file);close(fd);return 2;}
    if(st.st_size<14||(unsigned long)st.st_size>SMF_MAX_FILE){
        fprintf(stderr,"MIDI input has invalid size: %ld bytes (%s)\n",(long)st.st_size,file);
        close(fd);return 2;
    }
#ifndef MIDI_HOST
    if(!load_cache((unsigned long)st.st_size)){close(fd);return stopped?3:2;}
#endif
    result=smf_open_stream_checked(file_read,(SMF_ULONG)st.st_size,admit);
    if(result!=1 || smf_duration_ms()>MAX_MS){
        if(!stopped)fprintf(stderr,"Unsupported MIDI: %s (max 10 min); no hardware writes\n",smf_error());
        result=stopped?3:2;goto done;
    }
#ifndef MIDI_HOST
    if(!check && (uname(&os)||strcmp(os.machine,pc98?"pc-98 i8086":"ibmpc i8086")||!real_mode()||(!pc98&&!fm&&!speaker&&!tandy_rom()))){
        fputs(pc98?"Requires real-mode PC-98 ELKS; no I/O performed\n":
              (fm||speaker)?"Requires real-mode IBM PC ELKS; no I/O performed\n":
                 "Requires a real-mode Tandy EX/HX; no I/O performed\n",stderr);
        result=4;goto done;
    }
    /* As in opl2play: reject a floating port. This is not chip detection;
     * the user's explicit selection asserts an idle, compatible interface. */
    if(!check&&speaker&&!stopped){
        pit_saved=pit_read_gate()&3;
        if(pit_saved==3){
            fputs("PC speaker already in use; no writes\n",stderr);
            result=4;goto done;
        }
    }
    if(!check&&pc98&&!stopped&&(opn_ready()||opn_ssg_read(7,&opn_mixer))){
        fputs("No ready YM2203 at 188h (or SSG mixer unreadable); no sound writes\n",stderr);
        result=4;goto done;
    }
    if(!check&&fm&& !stopped && opl_status()==0xff&&opl_status()==0xff){
        fputs("OPL2 port not responding; no writes\n",stderr);
        result=4;goto done;
    }
#endif
#ifndef MIDI_HOST
    if(event_cache_ok && event_count!=smf_event_count())release_events();
    if(event_cache_ok)release_cache();
#endif
    if(stopped){result=3;goto done;}
#ifndef MIDI_HOST
    if(!check)printf("%s MIDI timeline.\n",event_cache_ok?"Cached merged":"Streaming");
#endif
    if(!check){
        if(pc98)puts("Playing MIDI through PC-98 26K at 188h (3 FM + 3 SSG including noise). Ctrl+C stops.");
        else if(speaker)puts("Playing MIDI on the PC speaker. Ctrl+C stops.");
        else if(fm)puts("Playing MIDI through OPL2 at 388h. Ctrl+C stops.");
        else printf("Playing MIDI through Tandy %s (%s bank). Ctrl+C stops.\n",
                    twin?"twin PSG at C0h + 2C0h":"PSG",bank==MS_BANK_REFERENCE?"Reference":bank==MS_BANK_STAGE?"Stage":bank==MS_BANK_CHAMBER?"Chamber":"Default");
        if(focus_mode)puts("Focus voice policy active.");
        fflush(stdout);
    }
    result=speaker?perform_pit(!check):perform(!check,bank);
    if(speaker){
#ifndef MIDI_HOST
        if(touched)pit_set_gate(pit_saved);
#endif
    }else if(result && touched){
        if(pc98){
            if(!k26_clean&&K26Mute(1)){fputs("26K cleanup failed; idle/reset card before retrying\n",stderr);result=1;}
        }else mute(1);
    }
done:
#ifndef MIDI_HOST
    release_events();release_cache();
#endif
    smf_close();close(fd);return result;
}
