/* One voice at a time from a single SN76489-family score. No noise
 * emulation or mixing; use the loudest sounding square-wave channel. */
#define MAX_FILE (512UL * 1024UL)
#define MAX_SAMPLES (600UL * 44100UL)
#define STREAM_LEGACY_PSG
#include "sd-paths.h"
#include "sd-help.h"
#include "stream.inc"

static int latch;
static unsigned tone[3], scale, divisor;
static unsigned char attenuation[3], original_gate, started;
static int voice=-1;

static unsigned char gate(void)
{
    unsigned char a;
    asm volatile("inb $0x61,%0" : "=a"(a));
    return a;
}

static void set_gate(unsigned char a)
{
    asm volatile("outb %0,$0x61" :: "a"(a));
}

static void select_voice(void)
{
    unsigned d, i;
    int best=-1;
    unsigned char best_volume=15;
    if (voice>=0 && tone[voice]) {
        best=voice;
        best_volume=attenuation[voice];
    }
    for (i=0; i<3; ++i)
        if (tone[i] && attenuation[i]<best_volume) {
            best=(int)i;
            best_volume=attenuation[i];
        }
    if (best_volume==15) best=-1;
    voice=best;
    d=best<0 ? 0 : (unsigned)(((unsigned long)tone[best]*scale+32UL)/64UL);
    if (d==divisor) return;
    if (st_on) status_level(0, d ? 15-best_volume : 0, 0);
    divisor=d;
    if (!d) {
        set_gate(gate() & 0xfc);
        return;
    }
    if (!started) {
        original_gate=gate() & 3;
        started=1;
    }
    asm volatile("outb %0,$0x43" :: "a"((unsigned char)0xb6));
    asm volatile("outb %0,$0x42" :: "a"((unsigned char)d));
    asm volatile("outb %0,$0x42" :: "a"((unsigned char)(d>>8)));
    set_gate(gate() | 3);
}

static int chip_command(int cmd, int fd, unsigned long end, int play)
{
    int c, channel;
    unsigned v;
    if (cmd!=0x50 && cmd!=0x4f) return 0;
    GETB(c);
    if (c<0) return -1;
    if (cmd==0x4f) return 1; /* Game Gear panning has no mono equivalent. */
    v=(unsigned)c;
    if (v&0x80) latch=(v>>4)&7;
    else if (latch<0) return -1;
    if (!play || latch>=6) return 1;
    channel=latch>>1;
    if (latch&1) attenuation[channel]=v&15;
    else if (v&0x80) tone[channel]=(tone[channel]&0x3f0)|(v&15);
    else tone[channel]=(tone[channel]&15)|((v&63)<<4);
    return 1;
}

static long chip_next_event(long elapsed)
{
    (void)elapsed;
    select_voice();
    return NO_EVENT;
}

static void chip_loop_state(int restore) { (void)restore; }
static void chip_fade(unsigned char level) { (void)level; }

static const char usage_text[] =
    "Play the loudest square-wave voice of a PSG VGM on the IBM PC speaker.\n"
    "Usage: " SD_SPEAKER_CMD " --speaker FILE.VGM | --check FILE.VGM\n"
    "One pass, without noise or mixing. --check does not touch hardware.\n";

int main(int argc, char **argv)
{
    unsigned hdr, i;
    int fd, check, result;
    unsigned long sn_clock;
    struct vgm g;
    struct utsname os;
    if (sd_show_help(argc, argv, usage_text))
        return 0;
    (void)loops_arg; /* This mode deliberately plays one pass. */
    if (argc!=3 || (strcmp(argv[1],"--speaker") && strcmp(argv[1],"--check")))
        return 2;
    check=!strcmp(argv[1],"--check");
    if (!check && (uname(&os) || strcmp(os.machine,"ibmpc i8086") || !real_mode())) {
        fputs("Requires real-mode IBM PC ELKS; no I/O performed\n",stderr);
        return 1;
    }
    fd=open(argv[2],O_RDONLY);
    if (fd<0) { perror(argv[2]); return 1; }
    if (signal(SIGINT,on_signal)==SIG_ERR || signal(SIGTERM,on_signal)==SIG_ERR ||
        vgm_header(fd,&g,&hdr)) goto invalid;
    sn_clock=le32(0x0c);
    /* Reject dual chips and non-PSG scores. Variant-specific noise
     * parameters don't affect the square-wave pitch or speaker output. */
    if (sn_clock<1000000UL || sn_clock>5000000UL) goto invalid;
    for (i=0x10; i<hdr; ++i)
        if (!(i>=0x14 && i<0x2c) && !(i>=0x34 && i<0x38) && image[i])
            goto invalid;
    latch=-1;
    if (vgm_body(fd,&g)) goto invalid;
    if (check) {
        close(fd);
        puts(loop_ok(&g) ? "Valid PSG; speaker mode plays it once" : "Valid PSG tone stream");
        return 0;
    }
    if ((gate() & 3)==3) {
        close(fd);
        fputs("The PC speaker is already in use; no I/O writes\n",stderr);
        return 1;
    }
    /* 1.193182 MHz PIT versus VGM's clock/32. Precompute a 6-bit
     * fixed-point scale, so updating pitch avoids long division. */
    scale=(unsigned)((1193182UL*8UL*64UL+sn_clock/8UL)/(sn_clock/4UL));
    latch=-1;
    memset(attenuation,15,sizeof attenuation);
    if (clock_start(0)) { close(fd); return 1; }
    status_init();
    result=walk(fd,&g,1);
    close(fd);
    if (started) set_gate((gate()&0xfc)|original_gate);
    if (result) return stopped ? 3 : 1;
    if (!started) {
        fputs("No usable square-wave tones; noise and sample playback are not rendered.\n",stderr);
        return 2;
    }
    puts("Playback complete; speaker restored");
    return 0;
invalid:
    close(fd);
    fputs("Unsupported PSG score; no hardware writes\n",stderr);
    return 2;
}
