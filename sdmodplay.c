/* Four-channel ProTracker mixer for ELKS. Streams sample windows from the MOD
 * and generates unsigned mono PCM in real time; no intermediate audio file. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include "sd-paths.h"
#include "sd-limits.h"
#include "sd-help.h"
#ifndef SD_MOD_HOST_TEST
#include <sys/audio.h>
#include <sys/ioctl.h>
#ifndef SD_MOD_FULL_ONLY
#include <stdlib.h>
#endif
#ifdef SD_MOD_FULL_ONLY
#include <sys/stat.h>
#include "sd-ems.h"
#endif
#endif

#define RATE 11025
#define CACHE 1024
#define BLOCK 4096
#define MIX_RUN 256
#define PERIOD_MIN 108
#define PERIOD_MAX 907
#define TIME_MAX 600UL

struct sample {
    long offset;
    unsigned length, start, end;
    int tune, volume;
};

struct voice {
    unsigned pos, base, target, step, fraction;
    unsigned cache_start, cache_count;
    int sample, playing, volume, effect, arg, porta, vib, phase;
    int pending, delayed, delay;
    unsigned looprow, loopcount;
    signed char cache[CACHE];
};

static struct sample samples[32];
static struct voice voices[4];
static unsigned char header[1084], pattern[1024], out[BLOCK];
static unsigned char orderlist[128];
static int mixbuf[MIX_RUN];
static unsigned songlen, order, row, speed=6, tempo=125, rate=RATE;
static unsigned jump, nextrow, pattern_delay;
static int loaded=-1, fd, failed;
static volatile unsigned char stopped;
#ifdef SD_MOD_FULL_ONLY
/* An opt-in owned byte store, never a page-frame mapping. */
static int ems_fd=-1, ems_ready;
static unsigned short ems_handle, ems_pages, ems_free_before;
static unsigned long ems_len, ems_reads, ems_bytes;
#endif

static unsigned word(const unsigned char *p)
{
    return ((unsigned)p[0]<<8) | p[1];
}

#ifdef SD_MOD_FULL_ONLY
static int file_at(long where, void *dest, unsigned bytes)
#else
static int at(long where, void *dest, unsigned bytes)
#endif
{
    unsigned char *p=dest;
    int n;
    if (lseek(fd,where,SEEK_SET)!=where) return 0;
    while (bytes && !stopped) {
        n=read(fd,p,bytes);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return 0;
        p+=n;
        bytes-=(unsigned)n;
    }
    return !bytes;
}

#ifdef SD_MOD_FULL_ONLY
static int ems_copy(unsigned op,unsigned long where,void *dest,unsigned bytes)
{
    struct ems_xfer x;
    if(stopped || ems_fd<0 || !ems_handle || where>ems_len ||
       (unsigned long)bytes>ems_len-where) return 0;
    if(!bytes) return 1;
    x.handle=ems_handle;
    x.offset=where;
    x.count=bytes;
    x.buf=(char *)dest;
    return ioctl(ems_fd,op,&x)==0;
}

static int at(long where, void *dest, unsigned bytes)
{
    if(ems_ready) {
        if(where<0 || !ems_copy(EMS_READ,(unsigned long)where,dest,bytes)) {
            failed=1;
            return 0;
        }
        ++ems_reads;
        ems_bytes+=bytes;
        return 1;
    }
    return file_at(where,dest,bytes);
}
#endif

static int instrument(const unsigned char *p)
{
    return (p[0]&0xf0) | (p[2]>>4);
}

static unsigned period(const unsigned char *p)
{
    return ((p[0]&15)<<8)|p[1];
}

static int song(void)
{
    unsigned i,j,n=0,w,p;
    unsigned long pos,total,length,start,end;
#ifdef SD_MOD_FULL_ONLY
    long size=ems_ready?(long)ems_len:lseek(fd,0L,SEEK_END);
#else
    long size=lseek(fd,0L,SEEK_END);
#endif
    if(size<2108L || (unsigned long)size>SD_MOD_MAX || !at(0L,header,sizeof(header)))
        return 0;
    if(memcmp(header+1080,"M.K.",4) && memcmp(header+1080,"M!K!",4) &&
       memcmp(header+1080,"4CHN",4) && memcmp(header+1080,"FLT4",4))
        return 0;
    songlen=header[950];
    if(!songlen || songlen>128) return 0;
    for(i=0;i<songlen;++i) {
        orderlist[i]=header[952+i];
        if(orderlist[i]>=128) return 0;
        if(orderlist[i]>=n) n=orderlist[i]+1;
    }
    pos=1084UL+1024UL*n;
    total=(unsigned long)size;
    if(pos>total) return 0;
    for(i=1;i<32;++i) {
        const unsigned char *s=header+20+(i-1)*30;
        length=(unsigned long)word(s+22)*2;
        start=(unsigned long)word(s+26)*2;
        w=word(s+28);
        end=start+(unsigned long)w*2;
        if(length>65534UL || length>total-pos || (s[24]&0xf0) || s[25]>64) return 0;
        if(w>1 && (start>=length || end>length)) return 0;
        samples[i].offset=(long)pos;
        samples[i].length=(unsigned)length;
        samples[i].start=(w>1)?(unsigned)start:0;
        samples[i].end=(w>1)?(unsigned)end:0;
        samples[i].tune=s[24]<8?s[24]:(int)s[24]-16;
        samples[i].volume=s[25];
        pos+=length;
    }
    /* Validate pattern data before opening a device. Length, note, and
     * control flow are bounded even when a downloaded score is malformed. */
    for(i=0;i<n;++i) {
        if(!at(1084L+1024L*i,pattern,sizeof(pattern))) return 0;
        for(j=0;j<1024;j+=4) {
            const unsigned char *event=pattern+j;
            p=period(event);
            if(instrument(event)>31 || (p && (p<PERIOD_MIN || p>PERIOD_MAX))) return 0;
            if((event[2]&15)==13 && ((event[3]&15)>9 || event[3]>>4>6 ||
                (event[3]>>4)*10+(event[3]&15)>=64)) return 0;
        }
    }
    return pos==total;
}

static int between(int n,int lo,int hi)
{
    return n<lo?lo:n>hi?hi:n;
}

static void note(struct voice *v,int p,unsigned offset)
{
    if (!p) return;
    v->base=v->target=(unsigned)p;
    v->playing=v->sample;
    v->pos=offset;
    v->phase=v->fraction=0;
    v->cache_count=0;
}

/* Frequency numerator is the PAL clock / 2. Calculate increments once per
 * tracker tick. Mixing on the 16-bit build then needs no long divide. */
static void pitch(struct voice *v,int p)
{
    static const unsigned short tune[16]={
        3867,3895,3923,3952,3980,4008,4037,4067,
        4096,4126,4156,4186,4216,4247,4277,4308
    };
    unsigned long n;
    int j=v->playing?samples[v->playing].tune:0;
    p=between(p,PERIOD_MIN,PERIOD_MAX);
    n=(3546895UL*256UL/rate)/(unsigned)p;
    v->step=(unsigned)(n*tune[j+8]/4096UL);
}

static void volume_slide(struct voice *v)
{
    int a=v->arg>>4;
    v->volume=between(v->volume+(a?a:-(v->arg&15)),0,64);
}

static void first(void)
{
    unsigned i, n=orderlist[order];
    jump=order;
    nextrow=row+1;
    pattern_delay=0;
    if(nextrow==64){jump=order+1;nextrow=0;}
    if(loaded!=(int)n) {
        if(!at(1084L+1024L*n,pattern,sizeof(pattern))) {failed=1;return;}
        loaded=(int)n;
    }
    for(i=0;i<4;++i) {
        const unsigned char *p=pattern+row*16+i*4;
        struct voice *v=&voices[i];
        int inst=instrument(p), per=(int)period(p), arg=p[3], lo=arg&15;
        int fx=p[2]&15, ext=fx==14?arg>>4:-1;
        if(inst) {v->sample=inst;v->volume=samples[inst].volume;}
        v->effect=fx;v->arg=arg;v->delay=0;
        if(fx==3 && arg) v->porta=arg;
        if(fx==4) {
            if(arg&0xf0) v->vib=(v->vib&15)|(arg&0xf0);
            if(lo) v->vib=(v->vib&0xf0)|lo;
        }
        if(per) {
            if((fx==3 || fx==5) && v->playing) v->target=(unsigned)per;
            else if(ext==13 && lo) {v->delay=lo;v->delayed=per;}
            else {
                if(fx==9 && arg) v->pending=arg;
                note(v,per,fx==9?(unsigned)v->pending<<8:0);
            }
        }
        if(fx==11) {jump=(unsigned)arg;nextrow=0;}
        if(fx==12) v->volume=between(arg,0,64);
        if(fx==13) {if(jump==order) jump=order+1;nextrow=(unsigned)((arg>>4)*10+lo);}
        if(fx==15 && arg) {
            if(arg<32) speed=(unsigned)arg; else tempo=(unsigned)arg;
        }
        if(ext==1 && v->base) v->base=(unsigned)between((int)v->base-lo,PERIOD_MIN,PERIOD_MAX);
        if(ext==2 && v->base) v->base=(unsigned)between((int)v->base+lo,PERIOD_MIN,PERIOD_MAX);
        if(ext==6) {
            if(!lo) v->looprow=row;
            else {
                if(!v->loopcount) v->loopcount=(unsigned)lo+1;
                if(--v->loopcount) {jump=order;nextrow=v->looprow;}
            }
        }
        if(ext==10) v->volume=between(v->volume+lo,0,64);
        if(ext==11) v->volume=between(v->volume-lo,0,64);
        if(ext==12 && !lo) v->volume=0;
        if(ext==14) pattern_delay=(unsigned)lo;
    }
}

static void effects(unsigned tick)
{
    static const signed char sine[32]={
        0,25,49,71,90,106,117,125,127,125,117,106,90,71,49,25,
        0,-25,-49,-71,-90,-106,-117,-125,-127,-125,-117,-106,-90,-71,-49,-25
    };
    static const unsigned char chord[16]={
        128,121,114,108,102,96,91,85,81,76,72,68,64,60,57,54
    };
    unsigned i;
    for(i=0;i<4;++i) {
        struct voice *v=&voices[i];
        int fx=v->effect, a=v->arg, p;
        if(v->delay && tick==(unsigned)v->delay) note(v,v->delayed,0);
        p=(int)v->base;
        if(!p) continue;
        if(tick) {
            if(fx==1) v->base=(unsigned)between(p-a,PERIOD_MIN,PERIOD_MAX);
            if(fx==2) v->base=(unsigned)between(p+a,PERIOD_MIN,PERIOD_MAX);
            if((fx==3 || fx==5) && p!=(int)v->target) {
                int target=(int)v->target;
                v->base=(unsigned)(p<target?between(p+v->porta,p,target):
                                  between(p-v->porta,target,p));
            }
            if(fx==5 || fx==6 || fx==10) volume_slide(v);
            if(fx==14 && a>>4==12 && tick==(unsigned)(a&15)) v->volume=0;
            if(fx==14 && a>>4==9 && (a&15) && !(tick%(unsigned)(a&15)))
                note(v,(int)v->base,0);
        }
        p=(int)v->base;
        if(!fx && a && tick%3)
            p=(int)((unsigned long)p*chord[tick%3==1?a>>4:a&15]>>7);
        if(fx==4 || fx==6) {
            p+=sine[v->phase]*(v->vib&15)/64;
            if(tick) v->phase=(v->phase+(v->vib>>4))&31;
        }
        pitch(v,p);
    }
}

static int refill(struct voice *v,const struct sample *s)
{
    unsigned n;
    v->cache_start=v->pos&~(CACHE-1);
    n=s->length-v->cache_start;
    if(n>CACHE) n=CACHE;
    if(!at(s->offset+v->cache_start,v->cache,n)) {failed=1;return 0;}
    v->cache_count=n;
    return 1;
}

/* Samples at or beyond a loop/cache end belong to the next run.
 * Include the frame which advances across the boundary, not the next frame. */
static unsigned run_frames(unsigned count,unsigned room,unsigned fraction,unsigned step)
{
    if (step && (((unsigned long)(count-1)*step+fraction)>>8)>=room) {
        unsigned long reach=((unsigned long)room<<8)-fraction;
        return (unsigned)((reach+step-1)/step);
    }
    return count;
}

/* Mix one bounded run from each voice. Bounds/refills stay outside the
 * per-output loop; the same eight fraction bits and signed sum are kept. */
static void mix_voice(struct voice *v,int *out,unsigned count)
{
    unsigned at=0;
    while(at<count && v->playing && !stopped) {
        const struct sample *s=&samples[v->playing];
        unsigned pos=v->pos, limit=s->end?s->end:s->length, room,n,advance;
        unsigned fraction=v->fraction, step=v->step;
        if(pos>=limit) {v->playing=0;break;}
        room=limit-pos;
        if(v->volume) {
            unsigned off=pos-v->cache_start;
            unsigned next=0;
            int *dst=out+at, *end;
            const signed char *src;
            int volume=v->volume;
            if(off>=v->cache_count) {
                if(!refill(v,s)) return;
                off=pos-v->cache_start;
            }
            if(v->cache_count-off<room) room=v->cache_count-off;
            n=run_frames(count-at,room,fraction,step);
            src=v->cache+off;
            end=dst+n;
            do {
                unsigned f=fraction+step;
                *dst+++=src[next]*volume;
                fraction=f&255;
                next+=f>>8;
            } while(dst<end);
            advance=next;
        } else {
            unsigned long f;
            n=run_frames(count-at,room,fraction,step);
            f=(unsigned long)n*step+fraction;
            advance=(unsigned)(f>>8);
            fraction=(unsigned)f&255;
        }
        if(advance>=limit-pos) {
            if(!s->end) {
                /* Match the former final active frame's state. */
                v->pos=pos+(unsigned)(((unsigned long)(n-1)*step+v->fraction)>>8);
                v->fraction=fraction;
                v->playing=0;
                break;
            }
            v->pos=s->start+(advance-(limit-pos))%(s->end-s->start);
        } else v->pos=pos+advance;
        v->fraction=fraction;
        at+=n;
    }
}

static void mix(unsigned char *out,unsigned n)
{
    unsigned i;
    memset(mixbuf,0,n*sizeof(mixbuf[0]));
    for(i=0;i<4 && !failed && !stopped;++i)
        mix_voice(&voices[i],mixbuf,n);
    for(i=0;i<n;++i)
        out[i]=(unsigned char)(128+(mixbuf[i]>>8));
}

#ifndef SD_MOD_FULL_ONLY
static int stream(int dst,unsigned block)
{
    unsigned tick,d,used=0,remain;
    unsigned long count=0, frac=0, us;
    int n;
    while(order<songlen && !stopped && !failed && count<(unsigned long)rate*TIME_MAX) {
        first();
        for(d=0;d<=pattern_delay && !stopped && !failed;++d)
            for(tick=0;tick<speed && !stopped && !failed;++tick) {
                effects(tick);
                us=((unsigned long)rate*5*256)/(2U*tempo)+frac;
                remain=(unsigned)(us>>8);frac=us&255;
                while(remain && !stopped && !failed) {
                    unsigned chunk=block-used;
                    if(chunk>remain) chunk=remain;
                    if(chunk>MIX_RUN) chunk=MIX_RUN;
                    mix(out+used,chunk);
                    if(stopped || failed) return 0;
                    used+=chunk;
                    remain-=chunk;
                    count+=chunk;
                    if(used==block) {
                        n=write(dst,out,used);
                        if(n!=(int)used) return 0;
                        used=0;
                    }
                }
            }
        if(jump!=order) {
            unsigned i;
            for(i=0;i<4;++i) voices[i].loopcount=voices[i].looprow=0;
        }
        order=jump;row=nextrow;
    }
    if (stopped || failed) return 0;
    if (used) {
        memset(out+used,128,block-used);
        if(write(dst,out,block)!=(int)block) return 0;
    }
    return 1;
}

static void stop(int sig)
{
    (void)sig;
    stopped=1;
}

int main(int argc,char **argv)
{
    unsigned block=BLOCK;
    int dst=1, ok, check=argc==3 && !strcmp(argv[1],"--check");
#ifndef SD_MOD_HOST_TEST
    int32_t mode;
    struct audio_errinfo stats;
    /* Keep the ordinary player small: replace it with the opt-in helper
     * only on an explicit request. Never fall back to disk after selection. */
    if(argc==3 && (!strcmp(argv[1],"--sb") || !strcmp(argv[1],"--sbems"))) {
        const char *select=getenv("SD_MOD_EMS");
        int want=!strcmp(argv[1],"--sbems");
        if(!want && select && *select) {
            if(!strcmp(select,"1")) want=1;
            else if(strcmp(select,"0")) {
                fputs("SD_MOD_EMS must be 0 or 1; audio never opened.\n",stderr);
                return 1;
            }
        }
        if(want) {
            execl(SD_BIN "modems","modems","--sbems",argv[2],(char *)0);
            perror("Cannot start EMS MOD helper; audio never opened");
            return 1;
        }
    }
#endif
    if (sd_show_help(argc, argv,
        "Play or validate a four-channel ProTracker MOD (31 samples, each below 64 KiB).\n"
        "Usage: " SD_MODULE_CMD " --sb FILE.MOD | --sbems FILE.MOD | --check FILE.MOD\n"
        "--sb mixes live through the ELKS Sound Blaster PCM driver (/dev/dsp).\n"
#ifndef SD_MOD_HOST_TEST
        "--sbems stages the source in EMS; unavailable EMS refuses before audio.\n"
        "Set SD_MOD_EMS=1 to select EMS for ordinary SignalDeck MOD playback.\n"
#endif
        "--check validates the track without touching sound hardware.\n"))
        return 0;
    if(argc!=3 || (!check && strcmp(argv[1],"--sb"))) return 2;
    fd=open(argv[2],O_RDONLY);
    if(fd<0 || !song()) {
        fprintf(stderr,"Not a supported four-channel ProTracker MOD (invalid or too large).\n");
        if(fd>=0) close(fd);
        return 1;
    }
    if(check) {close(fd);return 0;}
    signal(SIGINT,stop);signal(SIGTERM,stop);
#ifndef SD_MOD_HOST_TEST
    dst=open("/dev/dsp",O_WRONLY);
    if(dst<0) {close(fd);perror("Cannot open Sound Blaster /dev/dsp");return 1;}
    mode=DSP_FMT_U8;
    if(ioctl(dst,SNDCTL_DSP_SETFMT,&mode)<0 || mode!=DSP_FMT_U8) goto bad;
    mode=1;
    if(ioctl(dst,SNDCTL_DSP_CHANNELS,&mode)<0 || mode!=1) goto bad;
    mode=RATE;
    if(ioctl(dst,SNDCTL_DSP_SPEED,&mode)<0 || mode<10000 || mode>12000) goto bad;
    rate=(unsigned)mode;
    /* ELKS pads short writes on auto-init DMA. A full hardware block
     * preserves tempo and avoids silent gaps between generated buffers. */
    mode=0;
    if(ioctl(dst,SNDCTL_DSP_GETBLKSIZE,&mode)<0 || mode<1 || mode>BLOCK) goto bad;
    block=(unsigned)mode;
    printf("Playing four-channel MOD through Sound Blaster (%u Hz mono). Ctrl+C stops.\n",rate);
    fflush(stdout);
#endif
    ok=stream(dst,block);
#ifndef SD_MOD_HOST_TEST
    if(ok) ok=ioctl(dst,SNDCTL_DSP_SYNC,0)>=0;
    if(ok && ioctl(dst,SNDCTL_DSP_GETERROR,&stats)==0 && stats.play_underruns) {
        fprintf(stderr,"Sound Blaster ran out of audio while mixing.\n");
        ok=0;
    }
    if(!ok) ioctl(dst,SNDCTL_DSP_RESET,0);
    close(dst);
#endif
    close(fd);
    if(!ok && !stopped) fputs("MOD playback did not complete.\n",stderr);
    return (!ok && !stopped);
#ifndef SD_MOD_HOST_TEST
bad:
    fprintf(stderr,"Sound Blaster PCM setup failed.\n");
    close(dst);close(fd);return 1;
#endif
}
#else
/* Optional private guarded-playback entry. The ordinary public player and
 * mixer remain unchanged; the bounded helper never accepts --sb. */
#define FULL_LIMIT 270U
#define FULL_FAIL 1
#define FULL_CAP 3
#define FULL_STOP 130
static volatile unsigned char expired;
static unsigned long sent, generated, rows, underruns;
static unsigned blocks;
static int own_error, cap;

static void guarded_stop(int sig)
{
    if(sig==SIGALRM) expired=1;
    stopped=1;
}

/* Release only the process-owned handle and file descriptors. The ordinary
 * last-close contract also releases allocations if an explicit free fails. */
static int ems_release(void)
{
    int ok=1;
    struct ems_info info;
    if(fd>=0) {
        if(close(fd)<0) ok=0;
        fd=-1;
    }
    if(ems_fd>=0) {
        if(ems_handle) {
            if(ioctl(ems_fd,EMS_FREE,ems_handle)<0) ok=0;
            else if(ioctl(ems_fd,EMS_GETINFO,&info)<0 ||
                    info.free!=ems_free_before) ok=0;
            else printf("EMS RELEASE pages=%u free=%u\n",ems_pages,info.free);
            ems_handle=0;
        }
        if(close(ems_fd)<0) ok=0;
        ems_fd=-1;
    }
    ems_ready=0;
    return ok;
}

/* Store the original source bytes, not rendered PCM. Validate the entire
 * completed copy in a second pass before closing the disk file. Use existing
 * mixer scratch buffers only during preflight. No fall back to disk. */
static int ems_stage(void)
{
    struct ems_info info;
    struct stat st;
    long size;
    unsigned short request;
    unsigned long where;
    unsigned n;
    if(fstat(fd,&st)<0 || !S_ISREG(st.st_mode)) {
        puts("EMS PREFLIGHT requires a regular file");
        return 0;
    }
    size=lseek(fd,0L,SEEK_END);
    if(size<2108L || (unsigned long)size>SD_MOD_MAX ||
       size!=st.st_size) {
        puts("EMS PREFLIGHT invalid source size");
        return 0;
    }
    ems_len=(unsigned long)size;
    ems_pages=(unsigned short)((ems_len+EMS_PAGE_SIZE-1UL)/EMS_PAGE_SIZE);
    if(!ems_pages || ems_pages>EMS_MAX_PAGES) return 0;
    ems_fd=open("/dev/ems",O_RDWR);
    if(ems_fd<0) {
        printf("EMS unavailable (errno=%d)\n",errno);
        return 0;
    }
    if(ioctl(ems_fd,EMS_GETINFO,&info)<0 || !info.pages ||
       info.pages>EMS_MAX_PAGES || info.free>info.pages ||
       info.free<ems_pages) {
        puts("EMS PREFLIGHT insufficient or invalid capacity");
        return 0;
    }
    ems_free_before=info.free;
    request=ems_pages;
    if(ioctl(ems_fd,EMS_ALLOC,&request)<0) {
        perror("EMS contiguous allocation");
        return 0;
    }
    /* The returned word is a handle, not an address or a page index. */
    if(!request || request>EMS_MAX_HANDLES) {
        puts("EMS PREFLIGHT invalid handle");
        return 0;
    }
    ems_handle=request;
    printf("EMS STAGE bytes=%lu pages=%u\n",ems_len,ems_pages);
    fflush(stdout);
    for(where=0;where<ems_len;where+=n) {
        n=(ems_len-where>CACHE)?CACHE:(unsigned)(ems_len-where);
        if(!file_at((long)where,out,n) || !ems_copy(EMS_WRITE,where,out,n)) {
            puts("EMS PREFLIGHT stage failed");
            return 0;
        }
    }
    for(where=0;where<ems_len;where+=n) {
        n=(ems_len-where>CACHE)?CACHE:(unsigned)(ems_len-where);
        if(!file_at((long)where,out,n) || !ems_copy(EMS_READ,where,pattern,n) ||
           memcmp(out,pattern,n)) {
            puts("EMS PREFLIGHT verify failed");
            return 0;
        }
    }
    if(stopped || lseek(fd,0L,SEEK_END)!=size) return 0;
    if(close(fd)<0) {
        fd=-1;
        puts("EMS PREFLIGHT source close failed");
        return 0;
    }
    fd=-1;
    ems_ready=1;
    printf("EMS VERIFIED bytes=%lu; disk source closed\n",ems_len);
    fflush(stdout);
    return 1;
}

/* The kernel owns the DSP exclusively and supplies the typed error counter.
 * Do not retry failed or partial writes: they might already have been accepted.
 * GETERROR clears its counter, so accumulate every observed count. */
static int guarded_stats(int dst)
{
    struct audio_errinfo stats;
    if(ioctl(dst,SNDCTL_DSP_GETERROR,&stats)<0) {
        own_error=1;
        return 0;
    }
    if(stats.play_underruns<0) {
        own_error=1;
        return 0;
    }
    underruns+=(unsigned long)stats.play_underruns;
    return !underruns && !stopped;
}

static int guarded_write(int dst,unsigned bytes)
{
    int n;
    if(stopped || !bytes) return 0;
    n=write(dst,out,bytes);
    if(n>0 && n<=(int)bytes) sent+=(unsigned)n;
    if(n!=(int)bytes) {
        if(!stopped) own_error=1;
        return 0;
    }
    ++blocks;
    return guarded_stats(dst);
}

static int guarded_stream(int dst,unsigned block)
{
    const unsigned long limit=(unsigned long)rate*FULL_LIMIT;
    unsigned tick,d,used=0,remain;
    unsigned long frac=0,us;
    while(order<songlen && !stopped && !failed) {
        first();
        for(d=0;d<=pattern_delay && !stopped && !failed;++d)
            for(tick=0;tick<speed && !stopped && !failed;++tick) {
                effects(tick);
                us=((unsigned long)rate*5*256)/(2U*tempo)+frac;
                remain=(unsigned)(us>>8);frac=us&255;
                while(remain && !stopped && !failed) {
                    unsigned chunk=block-used;
                    if(chunk>remain) chunk=remain;
                    if(chunk>MIX_RUN) chunk=MIX_RUN;
                    if(generated>=limit || chunk>limit-generated) {
                        cap=1;
                        return 0;
                    }
                    mix(out+used,chunk);
                    if(stopped || failed) return 0;
                    used+=chunk;
                    remain-=chunk;
                    generated+=chunk;
                    if(generated>=limit) {
                        cap=1;
                        return 0;
                    }
                    if(used==block) {
                        if(!guarded_write(dst,used)) return 0;
                        used=0;
                    }
                }
            }
        if(stopped || failed) return 0;
        ++rows;
        if(jump!=order) {
            unsigned i;
            for(i=0;i<4;++i) voices[i].loopcount=voices[i].looprow=0;
        }
        order=jump;row=nextrow;
    }
    if(stopped || failed || order!=songlen) return 0;
    /* A short final write is part of the documented DSP ABI.  The count is
     * the authored frames only, irrespective of any device-internal padding. */
    if(used && !guarded_write(dst,used)) return 0;
    return sent==generated;
}

int main(int argc,char **argv)
{
    int dst,ok=0,reset_rc=0,sync_rc=-1,close_rc=0,stats_ok=0;
    int32_t mode;
    unsigned block;
    const int check=argc==3 && !strcmp(argv[1],"--check");
    const int ems=argc==3 && !strcmp(argv[1],"--sbems");
    if(sd_show_help(argc,argv,
        "Play a complete four-channel ProTracker MOD within a 270s safety limit.\n"
        "Usage: modems --sbfull|--sbems|--check FILE.MOD\n"
        "--sbems first verifies the complete source in owned EMS pages.\n"
        "Without EMS it refuses before opening audio, never falls back to disk.\n"
        "Requires idle Sound Blaster /dev/dsp; Ctrl+C stops.\n"
        "Limit or underrun is a failure, not a completed song.\n"))
        return 0;
    if(argc!=3 || (!check && !ems && strcmp(argv[1],"--sbfull"))) return 2;
    fd=open(argv[2],O_RDONLY);
    if(ems) {
        if(fd<0 || signal(SIGINT,guarded_stop)==SIG_ERR ||
           signal(SIGTERM,guarded_stop)==SIG_ERR ||
           signal(SIGALRM,guarded_stop)==SIG_ERR) {
            ems_release();
            puts("EMS PREFLIGHT REFUSED; AUDIO NEVER OPENED");
            return FULL_FAIL;
        }
        /* A separate bounded preflight, before the unchanged audio deadline. */
        alarm(FULL_LIMIT);
        if(!ems_stage() || !song() || stopped) {
            alarm(0);
            if(!ems_release()) puts("EMS RELEASE FAIL");
            puts("EMS PREFLIGHT REFUSED; AUDIO NEVER OPENED");
            return expired?FULL_CAP:stopped?FULL_STOP:FULL_FAIL;
        }
        alarm(0);
        /* Count only subsequent reads for the live mixer. */
        ems_reads=ems_bytes=0;
        puts("EMS PREFLIGHT OK; mixer uses EMS only");
        fflush(stdout);
    } else {
        if(fd<0 || !song()) {
            fputs("Not a supported four-channel ProTracker MOD.\n",stderr);
            if(fd>=0) close(fd);
            return FULL_FAIL;
        }
        if(check) {close(fd);return 0;}
        if(signal(SIGINT,guarded_stop)==SIG_ERR ||
           signal(SIGTERM,guarded_stop)==SIG_ERR ||
           signal(SIGALRM,guarded_stop)==SIG_ERR) {
            close(fd);return FULL_FAIL;
        }
    }
    /* One deadline around the entire device lifecycle. Kernel writes and
     * sync are interruptible; no retry or re-arming can postpone this limit. */
    alarm(FULL_LIMIT);
    if(ems) {puts("EMS AUDIO OPEN BEGIN");fflush(stdout);}
    dst=open("/dev/dsp",O_WRONLY);
    if(dst<0) {
        own_error=1;
        alarm(0);
        perror("Cannot open Sound Blaster /dev/dsp");
        if(ems) {
            if(!ems_release()) puts("EMS RELEASE FAIL");
        } else close(fd);
        return expired?FULL_CAP:stopped?FULL_STOP:FULL_FAIL;
    }
    mode=DSP_FMT_U8;
    if(stopped || ioctl(dst,SNDCTL_DSP_SETFMT,&mode)<0 || mode!=DSP_FMT_U8) goto cleanup;
    mode=1;
    if(stopped || ioctl(dst,SNDCTL_DSP_CHANNELS,&mode)<0 || mode!=1) goto cleanup;
    mode=RATE;
    if(stopped || ioctl(dst,SNDCTL_DSP_SPEED,&mode)<0 || mode<10000 || mode>12000) goto cleanup;
    rate=(unsigned)mode;
    mode=0;
    if(stopped || ioctl(dst,SNDCTL_DSP_GETBLKSIZE,&mode)<0 || mode<1 || mode>BLOCK) goto cleanup;
    block=(unsigned)mode;
    if(!guarded_stats(dst)) goto cleanup;
    printf("Guarded MOD: %u Hz mono, 270s maximum. Ctrl+C stops.\n",rate);
    fflush(stdout);
    if(guarded_stream(dst,block) && !stopped) {
        sync_rc=ioctl(dst,SNDCTL_DSP_SYNC,0);
        if(sync_rc<0 && !stopped) own_error=1;
        stats_ok=guarded_stats(dst);
        ok=sync_rc==0 && stats_ok && !own_error && !failed && !stopped && !cap && !underruns;
    }
cleanup:
    if(!ok || stopped) reset_rc=ioctl(dst,SNDCTL_DSP_RESET,0);
    /* Observe unread errors after draining or stopping. */
    stats_ok=guarded_stats(dst);
    close_rc=close(dst);
    alarm(0);
    if(ems) {
        printf("EMS MIX reads=%lu bytes=%lu; disk source remained closed\n",
               ems_reads,ems_bytes);
        if(!ems_release()) {puts("EMS RELEASE FAIL");own_error=1;}
    } else close(fd);
    printf("STATS:%lu underruns, %u blocks, %lu frames, %lu rows, order %u/%u\n",
        underruns,blocks,sent,rows,order,songlen);
    printf("SYNC:%d RESET:%d CLOSE:%d\n",sync_rc,reset_rc,close_rc);
    if(reset_rc || close_rc || own_error || failed || underruns) {
        puts("GUARD FAIL: playback or cleanup error");
        return FULL_FAIL;
    }
    if(expired || cap) {puts("GUARD LIMIT: not complete");return FULL_CAP;}
    if(stopped) {puts("GUARD STOP: not complete");return FULL_STOP;}
    if(!ok || !stats_ok) {puts("GUARD FAIL: not complete");return FULL_FAIL;}
    puts("GUARD PASS: natural end");
    return 0;
}
#endif
