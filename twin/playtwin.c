/* Signal Deck twin helper for real-mode Tandy 1000 EX ELKS.
 * Native PSG C0h, PicoMEM PSG 2C0h. The second PSG requires an explicit
 * selection and a validated VGM with both PSG command streams.
 * This build has no PC speaker, DAC, PCM or alternate ISA routing. */
#define MAX_FILE (512UL * 1024UL)
#define MAX_SAMPLES (600UL * 44100UL)
#define TWIN_PSG
#include "stream.inc"
#define FADE_PSG
#include "fade.inc"

static unsigned char touched;
static signed char latched[2] = {-1, -1};
static unsigned char dual; /* Effective only if both the user and score request it. */
static struct psg_shadow psg2f;
static unsigned char validated_chips;

static void psg_write(unsigned char v)
{
    /* SN76496 boards need time between back-to-back OUTs. */
    asm volatile ("outb %0,%w1; nop; nop; nop; nop; nop; nop;"
                  "nop; nop; nop; nop; nop; nop" :: "a" (v), "d" ((unsigned int)0xc0));
}

static void psg2_write(unsigned char v)
{
    asm volatile ("outb %0,%w1; nop; nop; nop; nop; nop; nop;"
                  "nop; nop; nop; nop; nop; nop" :: "a" (v), "d" ((unsigned int)0x2c0));
}

#include "play.inc"

static int tandy_rom(void)
{
    const unsigned char __far *rom = (const unsigned char __far *)0xf0000000UL;
    /* Family fingerprint, the same one the direct player uses. */
    return rom[0xc000U] == 0x21 && rom[0xfffeU] == 0xff;
}

static long chip_next_event(long elapsed)
{
    (void)elapsed;
    return NO_EVENT;
}

/* The chip keeps its latch across the loop seam. If the first PSG byte
 * after the loop point is a data byte, its target is the latch at the end
 * of the song, so the loop replays only when that matches the latch the
 * data byte was checked against. */
static signed char loop_latch[2] = {-1, -1};
static unsigned char loop_first_pending, loop_data_first;

static void chip_fade(unsigned char level)
{
    unsigned int i;
    if (level == fade_level) return;
    fade_level = level;
    if (touched & 1) psgf_refresh(&psgf, psg_write);
    if (touched & 2) psgf_refresh(&psg2f, psg2_write);
    if (st_on) for (i = 0; i < 4; ++i) {
        if (psgf.seen & (1 << i)) status_level(i,15-psgf_scaled(psgf.att[i]),0);
        if (psg2f.seen & (1 << i)) status_level(i+4,15-psgf_scaled(psg2f.att[i]),0);
    }
}

static void chip_loop_state(int restore)
{
    if (restore) {
        memcpy(latched, loop_latch, sizeof(latched));
    } else {
        memcpy(loop_latch, latched, sizeof(latched));
        loop_first_pending = 3;
    }
}

/* 0x50 targets the native chip, 0x30 the declared second chip. A data byte must follow a tone-frequency latch; the
 * noise and volume registers take their value in the latch byte. */
static int chip_command(int cmd, int fd, unsigned long end, int play)
{
    int v;
    unsigned int chip = cmd == 0x30, mask = 1U << chip;
    if (cmd != 0x50 && !(chip && dual))
        return 0;
    GETB(v);
    if (v < 0)
        return -1;
    if ((loop_first_pending & mask) && !play) {
        loop_first_pending &= ~mask;
        if (!(v & 0x80)) loop_data_first |= mask;
    }
    if (v & 0x80)
        latched[chip] = (v >> 4) & 7;
    else if ((v & 0x40) || latched[chip] < 0 || (latched[chip] & 1) || latched[chip] == 6)
        return -1;
    if (!play) {
        validated_chips |= mask;
        if (caching) cache_psg(chip, v);
    }
    if (play) {
        touched |= mask;
        if (chip) psg2_write(psgf_filter(&psg2f, (unsigned char)v));
        else psg_write(psgf_filter(&psgf, (unsigned char)v));
        if ((v & 0x80) && (latched[chip] & 1) && st_on)
            status_level(4 * chip + (latched[chip] >> 1),
                         15 - psgf_scaled(v & 15), 0);
    }
    return 1;
}

static void cleanup(void)
{
    unsigned int ch;
    for (ch = 0; ch < 4; ++ch) {
        if (touched & 1) psg_write(0x9f + (ch << 5));
        if (touched & 2) psg2_write(0x9f + (ch << 5));
    }
}

int main(int argc, char **argv)
{
    struct utsname os;
    struct vgm g;
    unsigned int i, hdr;
    int fd, result, check, a, n;
    const char *path;
    const char *usage =
        "Signal Deck for Tandy 1000 EX and PicoMEM PSG.\n"
        "Usage: playtwin --check|--tandy-ex [--loops N] --psg2 2c0 FILE.VGM\n"
        "  --check validates both PSG streams without hardware access.\n"
        "  --tandy-ex plays on ports C0h and 2C0h. Ctrl+C stops and mutes.\n";
    if (argc == 2 && !strcmp(argv[1], "--help")) {
        fputs(usage, stdout);
        return 0;
    }
    check = argc > 1 && !strcmp(argv[1], "--check");
    n = loops_arg(argc, argv, 2);
    a = 2 + (n > 0 ? n : 0);
    if (n < 0 || argc != a+3 || (!check && strcmp(argv[1], "--tandy-ex")) ||
        strcmp(argv[a],"--psg2") || strcmp(argv[a+1],"2c0")) {
        fputs(usage,stderr);
        return 2;
    }
    path = argv[a+2];
    if (!check && (uname(&os) || strcmp(os.machine, "ibmpc i8086") || !real_mode())) {
        fputs("Requires real-mode IBM PC ELKS; no I/O performed\n", stderr);
        return 1;
    }
    if (!check && !tandy_rom()) {
        fputs("Tandy BIOS signature missing; no I/O performed\n", stderr);
        return 1;
    }
    fd = open(path, O_RDONLY);
    if (fd < 0) { perror(path); return 1; }
    want_far = !check;    /* playback keeps a far copy when it can */
    if (signal(SIGINT, on_signal) == SIG_ERR || signal(SIGTERM, on_signal) == SIG_ERR ||
        signal(SIGHUP, on_signal) == SIG_ERR || vgm_header(fd, &g, &hdr))
        goto invalid;
    /* Two SN76489-family chips at 3.579545 MHz with the accepted noise
     * shape (feedback 0x0006, 15-bit register, no flags). Besides the
     * chip fields, only the GD3/length/loop fields, the frame-rate hint
     * and the data offset may be set. */
    dual = le32(0x0c) == (0x40000000UL | 3579545UL);
    if (!dual || g.version < 0x151 || image[0x28] != 6 || image[0x29] ||
        image[0x2a] != 15 || image[0x2b])
        goto invalid;
    for (i = 0x10; i < hdr; ++i)
        if (!((i >= 0x14 && i < 0x28) || (i >= 0x28 && i < 0x2c) ||
              (i >= 0x34 && i < 0x38)) && image[i])
            goto invalid;
    if (vgm_body(fd, &g) || validated_chips != 3)
        goto invalid;
    looping = loop_ok(&g);
    for (i = 0; i < 2; ++i)
        if ((loop_data_first & (1 << i)) && latched[i] != loop_latch[i])
            looping = 0;
    if (check) {
        close(fd);
        puts(looping ? "Valid twin Tandy PSG VGM; loops" : "Valid twin Tandy PSG VGM");
        return 0;
    }
    if (stopped) { close(fd); return 3; }
    st_twin = dual;
    status_init();
    latched[0] = latched[1] = -1;
    psgf_clear(&psg2f);
    fade_reset();
    if (clock_start(0)) { close(fd); return 1; }
    result = caching ? play_cache() : walk(fd, &g, 1);
    cache_release();
    close(fd);
    far_release();
    cleanup();
    if (result) {
        fputs(stopped ? "Playback stopped; muted\n" : "Playback failed; muted\n", stderr);
        return stopped ? 3 : 1;
    }
    puts("Playback complete; PSG muted");
    return 0;
invalid:
    close(fd);
    if (stopped) return 3;
    fputs("Unsupported or truncated twin Tandy PSG VGM; no hardware writes\n", stderr);
    return 2;
}
