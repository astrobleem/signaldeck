/* Signal Deck: native ELKS console player.
 * PC-9801-26/K and Tandy EX streams validated before hardware I/O.
 * Optional 26/K SSG writes audio registers only, with mixer readback
 * and unrelated voices/GPIO directions preserved. No IRQ, timer,
 * prescaler, envelope, data blocks, or loop replay. */

#include "sd-paths.h"
#include "sd-help.h"
#include "sd-pick.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <termios.h>

#define FM_ADDR 0x188
#define FM_DATA 0x18a
#define MAX_FILE 8192U
#define MAX_SAMPLES (120UL * 44100UL)

static unsigned char image[MAX_FILE + 1];
static volatile unsigned char stopped, signal_stop;
static unsigned char touched, psg, pcm, opl, ssg, pcstream, tstream, twin_vgm;
static unsigned char unified, module, speaker, midi, chamber, stage_bank, fm_midi, gus_midi, twin_midi, midi26, reference_bank, focus_midi;
static unsigned char advance;      /* 0 once, 1 next track, 2 repeat all */
#define STREAMING (pcstream || tstream || speaker || midi)
#define DELEGATED (pcm || opl || module || STREAMING)
static unsigned char stream_ready_next;
static char *cue_files[99];
static unsigned char ssg_claim, ssg_touched, noise_claim;
static unsigned char mixer_start, mixer_state, mixer_mask, mixer_ok;
static unsigned char noise_start, noise_changed;
static unsigned char ssg_volume[3];
static const char *reject;
static int open_failure;
static struct timeval start;
static unsigned int loop_pos, first, end;

#include "ui.inc"
#include "ptime.inc"
#define FADE_PSG
#define FADE_OPN
#include "fade.inc"

/* Direct-player loop and fade: in the deck's advance modes a looping
 * score plays loops_n passes of its loop body and fades over the end of
 * the last one (5 s, or the loop body if shorter). */
#define FADE_SAMPLES (5UL * 44100UL)
static unsigned int loops_n = 2, d_loops, d_passes;
static unsigned long d_loop_samples, d_time_base;
static unsigned long d_fade_from = 0xffffffffUL, d_fade_len;
static unsigned char d_fade_now, d_loop_ok;
static int d_loop_latch = -1, d_end_latch = -1;
static unsigned char d_loop_pending, d_loop_data_first;

static int put(unsigned char r, unsigned char v);
static void psg_write(unsigned char v);

static void d_fade_arm(unsigned long tb)
{
    unsigned long body = total - d_loop_samples;
    d_fade_len = body < FADE_SAMPLES ? body : FADE_SAMPLES;
    if (!d_fade_len)
        d_fade_len = 1;
    d_fade_from = tb + total - d_fade_len;
}

static void d_fade_to(unsigned char level)
{
    if (psg)
        psgf_apply(level, psg_write);
    else {
        fade_level = level;
        opnf_refresh(-1, put);
    }
}
#include "status.h"

static void on_signal(int sig)
{
    (void)sig;
    signal_stop = stopped = 1;
}

static unsigned long le32(unsigned int p)
{
    return (unsigned long)image[p] |
           ((unsigned long)image[p+1] << 8) |
           ((unsigned long)image[p+2] << 16) |
           ((unsigned long)image[p+3] << 24);
}

static int ready(void)
{
    unsigned char s;
    unsigned int i = 4096;
    do {
        asm volatile ("inb %w1,%0" : "=a" (s) : "d" (FM_ADDR));
        if (s == 0xff)
            return -1;
        if (!(s & 0x80))
            return 0;
    } while (--i);
    return -1;
}

static int put(unsigned char r, unsigned char v)
{
    if (ready())
        return -1;
    asm volatile ("outb %0,%w1" :: "a" (r), "d" (FM_ADDR));
    if (ready())
        return -1;
    asm volatile ("outb %0,%w1" :: "a" (v), "d" (FM_DATA));
    return 0;
}

static int real_mode(void)
{
    unsigned int f;
    asm volatile ("pushf; popw %0" : "=a" (f));
    if ((f & 0xf000) == 0xf000)
        return 1;                 /* 8086/186 flags, no SMSW instruction */
    asm volatile (".byte 0x0f,0x01,0xe0" : "=a" (f)); /* SMSW AX on 286+ */
    return !(f & 1);
}

static int tandy_rom(void)
{
    const unsigned char __far *rom = (const unsigned char __far *)0xf0000000UL;
    /* Family fingerprint; the explicit switch still requires a known EX. */
    return rom[0xc000U] == 0x21 && rom[0xfffeU] == 0xff;
}

static void psg_write(unsigned char v)
{
    /* SN76496 boards need time between back-to-back OUTs. */
    asm volatile ("outb %0,$0xc0; nop; nop; nop; nop; nop; nop;"
                  "nop; nop; nop; nop; nop; nop" :: "a" (v));
}

static int ssg_read(unsigned char r, unsigned char *v)
{
    if (ready())
        return -1;
    asm volatile ("outb %0,%w1" :: "a" (r), "d" (FM_ADDR));
    if (ready())
        return -1;
    asm volatile ("inb %w1,%0" : "=a" (*v) : "d" (FM_DATA));
    return 0;
}

static int ssg_probe(void)
{
    unsigned char v, a, b, op, ch;
    if (ssg_read(7, &mixer_start) || ssg_read(7, &v) || v != mixer_start)
        return -1;
    mixer_state = mixer_start;
    mixer_mask = ssg_claim | (ssg_claim << 3);
    if (noise_claim) {
        /* Preserve shared noise for any unrelated enabled voice. */
        if (((mixer_start >> 3) & ~ssg_claim & 7) != (~ssg_claim & 7) ||
            ssg_read(6, &noise_start) || noise_start > 31)
            return -1;
    }
    for (ch = 0; ch < 3; ++ch)
        if (ssg_claim & (1 << ch)) {
            if (ssg_read(8 + ch, &v) || v > 31)
                return -1;
            ssg_touched |= 1 << ch;
            if (put(8 + ch, 0) || ssg_read(8 + ch, &v) || v)
                return -1;
        }
    for (ch = 0; !(ssg_claim & (1 << ch)); ++ch)
        ;
    op = ch << 1;
    /* Toggle and restore a harmless tone period while claimed voices
     * are silent, refusing a constant/floating or misrouted data bus. */
    if (ssg_read(op, &a) || put(op, a ^ 0x55))
        return -1;
    if (ssg_read(op, &b) || b != (a ^ 0x55)) {
        put(op, a);
        return -1;
    }
    if (put(op, a) || ssg_read(op, &b) || b != a ||
        ssg_read(7, &v) || v != mixer_state)
        return -1;
    mixer_ok = 1;
    return 0;
}

static int mixer_put(unsigned char bits)
{
    unsigned char old, now;
    if (!mixer_ok || ssg_read(7, &old) || old != mixer_state)
        goto bad;
    now = (old & ~mixer_mask) | (bits & mixer_mask);
    if (old != now && (put(7, now) || ssg_read(7, &old) || old != now))
        goto bad;
    mixer_state = now;
    return 0;
bad:
    mixer_ok = 0;
    return -1;
}

static int ssg_reg(unsigned char r, unsigned char v, int *ch)
{
    *ch = -1;
    if (r < 6) {
        *ch = r >> 1;
        return !(r & 1) || v < 16;
    }
    if (r == 6)
        return v < 32;
    if (r == 7)
        return 1; /* GPIO bits in the file are ignored, never applied. */
    if (r >= 8 && r <= 10) {
        *ch = r - 8;
        return v < 16; /* fixed volume; no shared envelope generator */
    }
    return 0;
}

static void ssg_meter(void)
{
    unsigned char ch;
    if (!ui)
        return;
    for (ch = 0; ch < 3; ++ch) {
        if (ssg_touched & (1 << ch))
            meter_known |= 1 << (ch + 3);
        meter_level(ch + 3, (!(mixer_state & (1 << ch)) ||
                             !(mixer_state & (8 << ch))) ? ssg_volume[ch] : 0);
    }
}

static int fm_reg(unsigned char r, unsigned char v)
{
    if (r == 0x28)
        return !(v & 0x0c) && (v & 3) != 3;
    if ((r & 3) == 3)
        return 0;
    return (r >= 0x30 && r <= 0x9e) ||
           (r >= 0xa0 && r <= 0xa6) ||
           (r >= 0xb0 && r <= 0xb2);
}

static unsigned char precise;

/* Microseconds since start: the sub-tick PIT clock when /dev/kmem allows
 * it, else gettimeofday at ELKS tick resolution. */
static long clock_now(void)
{
    struct timeval now;
    long secs;
    if (precise)
        return ptime_us();
    if (gettimeofday(&now, 0))
        return -1;
    secs = now.tv_sec - start.tv_sec;
    if (secs < 0 || secs > 2000)
        return -1;
    return secs * 1000000L + now.tv_usec - start.tv_usec;
}

/* Absolute schedule. With the PIT clock, sleep to within one tick of the
 * deadline and spin the rest; otherwise round to the first ELKS tick.
 * Chunking also keeps surplus-sleep and signal response bounded.
 */
static int until(unsigned long samples)
{
    long elapsed, deadline, pause;
    unsigned long pos;
    int pumped = 0;
    samples += d_time_base;
    deadline = (long)((samples / 441) * 10000UL +
                      ((samples % 441) * 10000UL + 440UL) / 441);
    while (!stopped) {
        elapsed = clock_now();
        if (elapsed < 0 || elapsed / 1000000L > 122L * (d_loops ? d_loops : 1) + 10L)
            return -1;
        if (d_fade_from != 0xffffffffUL) {
            unsigned long at = ((unsigned long)elapsed / 1000UL * 441UL) / 10UL;
            unsigned char level = 0;
            if (at >= d_fade_from)
                level = at - d_fade_from >= d_fade_len ? FADE_STEPS :
                        (unsigned char)(1 + (at - d_fade_from) * (FADE_STEPS - 1) / d_fade_len);
            if (level != d_fade_now) {
                d_fade_now = level;
                d_fade_to(level);
            }
        }
        if (elapsed >= deadline)
            return 0;          /* a due write always goes before the display */
        pause = deadline - elapsed;
        /* Keys and meters only use slack of at least one ELKS tick, once
         * per sleep, then the clock is read again before sleeping. */
        if (ui && !pumped && pause >= 10000L) {
            pumped = 1;
            pos = ((unsigned long)elapsed / 1000UL * 441UL) / 10UL;
            pos = pos > d_time_base ? pos - d_time_base : 0;   /* within the pass */
            if (deck_pump(pos))
                return -1;
            continue;
        }
        if (precise) {
            if (pause < 15000L)
                continue;          /* spin the last stretch on the PIT */
            pause -= 10000L;       /* a sleep can end up to a tick late */
        }
        if (pause > (ui ? 20000L : 100000L))
            pause = ui ? 20000L : 100000L;
        usleep(pause);
        pumped = 0;
    }
    return -1;
}

static int walk(unsigned int p, unsigned int end, int play)
{
    unsigned long samples = 0;
    unsigned int wait;
    unsigned char cmd, r, v;
    int writes = 0, latched = -1, ssg_mix = 0;
    int loop_seen = !loop_pos;

    reject = "Malformed VGM stream";

    while (p < end && !stopped) {
        if (p == loop_pos) {
            loop_seen = 1;
            if (!play) {
                d_loop_samples = samples;
                d_loop_latch = latched;
                d_loop_pending = 1;
            }
        }
        cmd = image[p++];
        if (cmd == 0x66) {
            if (!play) {
                total = samples;
                d_end_latch = latched;
            }
            if ((ssg_mix || noise_claim) && !ssg_claim) {
                reject = "SSG mixer/noise needs a voice";
                return -1;
            }
            if (p != end || !writes || !samples || !loop_seen)
                return -1;
            if (play && d_loops && d_loop_ok && ++d_passes < d_loops) {
                /* Replay the loop body on the same absolute schedule. */
                d_time_base += total - d_loop_samples;
                if (d_passes == d_loops - 1)
                    d_fade_arm(d_time_base);
                p = loop_pos;
                samples = d_loop_samples;
                latched = d_loop_latch;
                continue;
            }
            return 0;
        }
        if (cmd == 0x50 && psg) {
            if (p >= end)
                return -1;
            v = image[p++];
            if (d_loop_pending && !play) {
                d_loop_pending = 0;
                d_loop_data_first = !(v & 0x80);
            }
            if (v & 0x80)
                latched = (v >> 4) & 7;
            else if ((v & 0x40) || latched < 0 ||
                     (latched & 1) || latched == 6)
                return -1;
            ++writes;
            if (play) {
                if (until(samples))
                    return -1;
                touched = 1;
                psg_write(psgf_byte(v));
                if (ui && (latched & 1)) {
                    meter_level(latched >> 1, 15 - (v & 15));
                    meter_known |= 1 << (latched >> 1);
                }
            }
            continue;
        }
        if (cmd == 0x55 && !psg) {
            if (end - p < 2)
                return -1;
            r = image[p++];
            v = image[p++];
            if (ssg && r < 0x10) {
                int ch;
                if (!ssg_reg(r, v, &ch)) {
                    reject = "Unsafe SSG register or value";
                    return -1;
                }
                ++writes;
                if (!play) {
                    if (r == 7)
                        ssg_mix = 1;
                    if (ch >= 0)
                        ssg_claim |= 1 << ch;
                    if (r == 6)
                        noise_claim = 1;
                } else {
                    if (until(samples))
                        return -1;
                    if (ch >= 0)
                        ssg_touched |= 1 << ch;
                    if (r == 6)
                        noise_changed = 1;
                    {
                        int more;
                        unsigned char out = opnf_write(r, v, &more);
                        if (r == 7 ? mixer_put(v) : put(r, out))
                            return -1;
                    }
                    if (r >= 8)
                        ssg_volume[ch] = v;
                    ssg_meter();
                }
                continue;
            }
            if (!fm_reg(r, v)) {
                reject = "Unsupported FM register";
                return -1;
            }
            ++writes;
            if (play) {
                touched |= 1 << (r == 0x28 ? (v & 3) : (r & 3));
                if (until(samples))
                    return -1;
                {
                    int more;
                    unsigned char out = opnf_write(r, v, &more);
                    if (put(r, out) || (more && opnf_refresh(r - 0xb0, put)))
                        return -1;
                }
                if (ui && r == 0x28) {
                    unsigned char keys = v >> 4;
                    meter_level(v & 3, (keys & 1) + ((keys >> 1) & 1) +
                                       ((keys >> 2) & 1) + (keys >> 3));
                    meter_known |= 1 << (v & 3);
                }
            }
            continue;
        }
        if (cmd == 0x61) {
            if (end - p < 2)
                return -1;
            wait = image[p] | ((unsigned int)image[p+1] << 8);
            p += 2;
        } else if (cmd == 0x62)
            wait = 735;
        else if (cmd == 0x63)
            wait = 882;
        else if (cmd >= 0x70 && cmd <= 0x7f)
            wait = (cmd & 15) + 1;
        else {
            reject = "Unsupported VGM command";
            return -1;
        }
        if (wait > MAX_SAMPLES - samples) {
            reject = "Track exceeds 120 seconds";
            return -1;
        }
        samples += wait;
        if (play && until(samples))
            return -1;
    }
    return -1;
}

static int cleanup(void)
{
    unsigned int ch, op;
    int error = 0;
    if (psg) {
        if (touched)
            for (ch = 0; ch < 4; ++ch)
                psg_write(0x9f + (ch << 5));
        return 0;
    }
    for (ch = 0; ch < 3; ++ch)
        if (ssg_touched & (1 << ch)) {
            if (put(8 + ch, 0))
                error = 1;
            ssg_volume[ch] = 0;
        }
    if (noise_changed && put(6, noise_start))
        error = 1;
    if (mixer_ok && mixer_put(mixer_start))
        error = 1;
    ssg_meter();
    for (ch = 0; ch < 3; ++ch)
        if (touched & (1 << ch)) {
            if (put(0x28, ch))
                error = 1;
            for (op = 0; op < 4; ++op)
                if (put(0x40 + 4 * op + ch, 0x7f))
                    error = 1;
        }
    return error;
}

static const char *load_vgm(const char *path)
{
    unsigned int n = 0, i, j;
    unsigned long version, offset, gd3, loop;
    int fd, got;
    struct stat st;

    total = 0;
    open_failure = 0;
    reject = "Invalid VGM header";
    title[0] = 0;
    loop_pos = 0;
    d_loop_pending = d_loop_data_first = 0;
    d_loop_latch = d_end_latch = -1;
    ssg_claim = noise_claim = 0;
    fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        open_failure = 1;
        return "Cannot open track";
    }
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        close(fd);
        return "Track is not a regular file";
    }
    do {
        got = read(fd, image + n, sizeof(image) - n);
        if (got > 0)
            n += got;
    } while (got > 0 && n <= MAX_FILE);
    close(fd);
    if (n > MAX_FILE)
        return "Track exceeds 8 KiB";
    if (n >= 2 && image[0] == 0x1f && image[1] == 0x8b)
        return "VGZ unsupported; unzip first";
    if (got || n < (psg ? 0x41 : 0x49) || memcmp(image, "Vgm ", 4) || le32(4) != n - 4)
        goto invalid;
    version = le32(8);
    offset = le32(0x34);
    gd3 = le32(0x14);
    loop = le32(0x1c);
    if (version < (psg ? 0x150 : 0x151) || version > 0x171 ||
        offset < (psg ? 0x0c : 0x14) || offset >= n - 0x34)
        goto invalid;
    if (psg) {
        if (le32(0x0c) != 3579545UL || image[0x28] != 6 ||
            image[0x29] || image[0x2a] != 15 || image[0x2b])
            return "Not Tandy PSG VGM at 3.58 MHz";
    } else if (le32(0x44) != 3993600UL)
        return "Not 26K FM VGM at 3.99 MHz";
    first = (unsigned int)offset + 0x34;
    if (ssg)
        for (i = 0x0c; i < first; ++i)
            if ((i < 0x14 || i >= 0x28) &&
                (i < 0x34 || i >= 0x38) &&
                (i < 0x44 || i >= 0x48) && image[i])
                return "Extra chip/header not allowed";
    end = n;
    if (gd3) {
        if (gd3 < first - 0x14 || gd3 > n - 0x20)
            goto invalid;
        end = (unsigned int)gd3 + 0x14;
        if (memcmp(image + end, "Gd3 ", 4) || le32(end + 8) != n - end - 12)
            goto invalid;
    }
    if (loop) {
        if (loop < first - 0x1c || loop >= end - 0x1c)
            goto invalid;
        loop_pos = (unsigned int)loop + 0x1c;
    }
    if (walk(first, end, 0))
        goto invalid;

    if (gd3 && ui) {
        /* English GD3 title only; display ASCII or fall back to filename. */
        for (i = end + 12, j = 0; i + 1 < n && j < sizeof(title)-1; i += 2) {
            if (!image[i+1] && !image[i])
                break;
            if (image[i+1] || image[i] < 32 || image[i] > 126) {
                j = 0;
                break;
            }
            title[j++] = image[i];
        }
        title[j] = 0;
    }
    return 0;
invalid:
    total = 0;
    return reject;
}

static const char *vgm_hardware(void)
{
    struct utsname os;
    if (uname(&os) ||
        strcmp(os.machine, psg ? "ibmpc i8086" : "pc-98 i8086") ||
        !real_mode())
        return "Wrong machine or not real mode";
    if (psg && !tandy_rom())
        return "Tandy BIOS signature missing";
    if (!psg && ready())
        return "No 26/K at 188h; no writes";
    return 0;
}

static const char *play_vgm(void)
{
    const char *err = vgm_hardware();
    int result;
    if (err)
        return err;
    touched = ssg_touched = mixer_ok = noise_changed = 0;
    memset(ssg_volume, 0, sizeof(ssg_volume));
    if (stopped)
        return "Playback canceled";
    if (ssg_claim && ssg_probe())
        return cleanup() ? "YM2203 cleanup incomplete" :
                           "SSG readback/noise refused";
    ssg_meter();
    fade_reset();
    d_time_base = 0;
    d_passes = 0;
    d_fade_from = 0xffffffffUL;
    d_fade_now = 0;
    /* A loop whose first PSG byte is a data byte replays only when the
     * chip's end-of-song latch is the one that byte was checked against. */
    d_loop_ok = loop_pos && (!psg || !d_loop_data_first || d_end_latch == d_loop_latch);
    if (d_loops == 1 && d_loop_ok)
        d_fade_arm(0);
    precise = !ptime_init(!psg);
    if (precise)
        ptime_start();
    if (stopped || (!precise && gettimeofday(&start, 0)))
        return cleanup() ? "YM2203 cleanup incomplete" : "Playback start failed";
    result = walk(first, end, 1);
    if (cleanup())
        return "YM2203 cleanup incomplete";
    return result ? "Interrupted; channels muted" : 0;
}

static unsigned long rd32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

/* Drain helper status records; paint at most once per 10 Hz tick. */
static void stream_status(int fd)
{
    static unsigned char rec[TWIN_STATUS_SIZE];
    static unsigned int have;
    static unsigned char dirty, slice, clock_force;
    unsigned char b[TWIN_STATUS_SIZE * 3];
    unsigned long tick;
    unsigned int i, ch;
    int got, fresh = 0, clock_total = 0;
    if (fd < 0) {                   /* new helper: forget partial state */
        have = 0;
        dirty = clock_force = 0;
        return;
    }
    while ((got = read(fd, b, sizeof(b))) > 0) {
        for (i = 0; i < (unsigned int)got; ++i) {
            if ((have == 0 && b[i] != 'S') || (have == 1 && b[i] != (twin_vgm ? 'T' : 'D'))) {
                have = b[i] == 'S';   /* resynchronise on the magic */
                continue;
            }
            rec[have++] = b[i];
            if (have < (twin_vgm ? TWIN_STATUS_SIZE : STATUS_SIZE))
                continue;
            have = 0;
            if (rd32(rec + 8) != total) {
                total = rd32(rec + 8);
                clock_total = 1;
            }
            shown = rd32(rec + 4);
            if (twin_vgm) {
                /* Compress eight independent levels to the existing four
                 * A tones/noise, B tones/noise group meters. */
                unsigned int j, group;
                meter_known = meter_env = 0;
                memset(meters, 0, sizeof(meters));
                for (j = 0; j < TWIN_STATUS_CHANNELS; ++j) {
                    group = (j >= 4 ? 2 : 0) + ((j & 3) == 3);
                    if (rec[2] & (1 << j)) {
                        meter_known |= 1 << group;
                        if (rec[12+j] > meters[group])
                            meters[group] = rec[12+j];
                        if (rec[20+j] > meter_hi[group])
                            meter_hi[group] = rec[20+j];
                    }
                }
            } else {
                meter_known = rec[2];
                meter_env = rec[3];
                for (ch = 0; ch < STATUS_CHANNELS; ++ch) {
                    meters[ch] = rec[12 + ch];
                    if (rec[18 + ch] > meter_hi[ch])
                        meter_hi[ch] = rec[18 + ch];   /* peaks from every record */
                }
            }
            fresh = 1;
        }
    }
    /* Paint one slice per poll, round robin: clock, rows 0-2, rows 3-5.
     * A slow poll never starves the later slices. */
    if (fresh) {
        tick = shown / 4410UL;
        if (clock_total || tick != last_tick) {
            last_tick = tick;
            meter_tick();
            dirty = 7;
            clock_force |= clock_total;
        }
    }
    for (i = 0; i < 3 && dirty; ++i) {
        ch = slice;
        slice = slice == 2 ? 0 : slice + 1;
        if (!(dirty & (1 << ch)))
            continue;
        dirty &= ~(1 << ch);
        if (ch == 0) {
            update_clock(shown, clock_force);
            clock_force = 0;
        } else
            update_meter_rows(0, ch == 1 ? 0 : 3, ch == 1 ? 3 : 6);
        fflush(stdout);
        break;
    }
}

/* Dispatch to the dual helper only on a genuine dual PSG header.
 * The helper then validates every command before accessing sound. */
static int twin_score(const char *path)
{
    unsigned char h[16];
    int fd=open(path,O_RDONLY);
    int n;
    if(fd<0)return 0;
    n=read(fd,h,sizeof(h));close(fd);
    return n==sizeof(h) && !memcmp(h,"Vgm ",4) &&
        rd32(h+8)>=0x151UL && rd32(h+12)==(0x40000000UL|3579545UL);
}

static const char *delegate_track(const char *path)
{
    pid_t child, got;
    int status, signaled = 0, pipefd[2] = {-1, -1};

    char bank[96];
    struct stat bst;
    if(gus_midi&&(!sd_gus_bank(path,bank,sizeof(bank))||stat(bank,&bst)||!S_ISREG(bst.st_mode)||access(bank,R_OK)))
        return "Matching GF1 bank missing";
    stream_ready_next = 0;
    if (twin_vgm && !twin_score(path))
        return "Not a dual Tandy PSG VGM";
    if (STREAMING && !pipe(pipefd) &&
        fcntl(pipefd[0], F_SETFL, fcntl(pipefd[0], F_GETFL) | O_NONBLOCK) < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        pipefd[0] = pipefd[1] = -1;
    }
    child = fork();
    if (child == (pid_t)-1) {
        if (pipefd[0] >= 0) {
            close(pipefd[0]);
            close(pipefd[1]);
        }
        return "Cannot start audio helper";
    }
    if (!child) {
        char *args[9], loops[4];
        int n = 2;
        signal(SIGTERM, SIG_DFL);
        if (stopped)
            exit(125);
        if (module) {
            int fd = open("/dev/null", O_RDWR);
            if (fd < 0 || dup2(fd, 0) < 0 || dup2(fd, 1) < 0 ||
                dup2(fd, 2) < 0) _exit(127);
            if (fd > 2) close(fd);
        } else {
            close(0);
            close(1);
            close(2);
        }
        if (pipefd[1] >= 0) {
            close(pipefd[0]);
            if (pipefd[1] != STATUS_FD) {
                dup2(pipefd[1], STATUS_FD);
                close(pipefd[1]);
            }
        }
        if(gus_midi){execl(SD_BIN SD_GUS_CMD,SD_BIN SD_GUS_CMD,path,bank,(char *)0);_exit(127);}
        args[0] = pcm ? SD_BIN SD_PCM_CMD : module ? SD_BIN SD_MODULE_CMD :
                  midi ? SD_BIN SD_MIDI_CMD : speaker ? SD_BIN SD_SPEAKER_CMD : pcstream ? SD_BIN SD_PC98_CMD :
                  twin_vgm ? SD_BIN SD_TWIN_CMD : tstream ? SD_BIN SD_TANDY_CMD : SD_BIN SD_OPL_CMD;
        args[1] = pcm ? (char *)path : module ? "--sb" : midi ? (speaker==2?"--speaker-arp":speaker?"--speaker":midi26?"--pc98-26k":fm_midi?"--adlib-388":twin_midi?"--tandy-twin":"--tandy-ex") : speaker ? "--speaker" :
                  pcstream ? "--pc98-26k" : tstream ? "--tandy-ex" : "--adlib-388";
        if (STREAMING && !speaker && !midi && advance) {
            /* In the advance modes a looping score ends after loops_n
             * passes with a fade, so the next track can start. */
            loops[0] = (char)('0' + loops_n / 10);
            loops[1] = (char)('0' + loops_n % 10);
            loops[2] = 0;
            args[n++] = "--loops";
            args[n++] = loops_n < 10 ? loops + 1 : loops;
        }
        if (twin_vgm) { args[n++]="--psg2"; args[n++]="2c0"; }
        if (midi && reference_bank) args[n++]="--reference";
        else if (midi && stage_bank) args[n++]="--stage";
        else if (midi && chamber) args[n++]="--chamber";
        if (midi && focus_midi) args[n++]="--focus";
        if (pcm)
            n = 2;
        else
            args[n++] = (char *)path;
        if (pcstream && cue_files[selected])
            args[n++] = cue_files[selected];
        args[n] = 0;
        execv(args[0], args);
        exit(127);
    }
    if (pipefd[1] >= 0)
        close(pipefd[1]);
    stream_status(-1);
    for (;;) {
        got = waitpid(child, &status, WNOHANG);
        if (got == child)
            break;
        stream_status(pipefd[0]);
        if (got == (pid_t)-1 && errno != EINTR)
            return "Audio helper wait failed";
        if (!stopped)
            input();
        if (stopped && !signaled) {
            kill(child, SIGTERM);
            signaled = 1;
        }
        usleep(20000);
    }
    if (pipefd[0] >= 0)
        close(pipefd[0]);
    if (!WIFEXITED(status))
        return signaled ? "Stopped" : "Audio helper aborted";
    status = WEXITSTATUS(status);
    if (status == 127)
        return "Missing helper in /bin";
    if (status == 0) {
        stream_ready_next = 1;
        return 0;
    }
    if (STREAMING) {
        if(gus_midi){if(status==130&&signaled){stream_ready_next=1;return "Stopped; GF1 voices muted";}return "Gravis GF1 / bank unavailable";}
        if (midi && status == 4) return speaker?"PC speaker busy or unavailable":midi26?"PC-98 26K port unavailable":fm_midi?"OPL2 port not available":"Tandy hardware not detected";
        if (midi && status == 2) return "Unsupported MIDI file";
        if (status == 2)
            return speaker ? "Unsupported speaker VGM" :
                   pcstream ? "Unsupported VGM or cue" : "Unsupported Tandy PSG VGM";
        if (status == 3 && signaled) {
            stream_ready_next = 1;
            return "Stopped; channels muted";
        }
        if (status == 4)
            return "No 26/K at 188h (see README)";
        return midi ? "MIDI helper playback failed" : speaker ? "PC speaker playback failed" :
               pcstream ? "26K helper playback failed" : "PSG helper playback failed";
    }
    if (module)
        return signaled ? "Stopped; mixer exited" : "MOD/Sound Blaster failed";
    if (pcm) {
        if (status == 1)
            return "Stopped; PCM reset";
        if (status == 2)
            return "Cannot open WAV";
        if (status == 3)
            return "Need 8-bit mono PCM WAV";
        if (status == 4)
            return "Cannot open /dev/dsp";
        return "PCM I/O or halt failed";
    }
    if (status == 2)
        return "Unsupported OPL2 VGM";
    return signaled ? "Stopped; helper exited" : "OPL2 hardware/playback failed";
}

/* A modest in-memory mixed queue; no new binaries or persistent state. */
#define LIB_QUEUE 32
static struct sd_pick queue[LIB_QUEUE];
static char *queue_paths[LIB_QUEUE];

static void library_mode(void)
{
    psg=ssg=pcm=opl=module=pcstream=tstream=twin_vgm=speaker=midi=chamber=stage_bank=fm_midi=gus_midi=twin_midi=midi26=reference_bank=focus_midi=0;
    meters_clear();
    shown=total=0;
    title[0]=0;
    if (!count) { chip="LIBRARY / NO TRACK"; return; }
    switch (queue[selected].mode) {
    case 'b': speaker=midi=1; chip="PC SPEAKER / MIDI"; break;
    case 'a': speaker=2; midi=1; chip="PC SPEAKER / MIDI ARP"; break;
    case 'j': focus_midi=reference_bank=midi=1; chip="TANDY MIDI / FOCUS"; break;
    case 'r': reference_bank=midi=1; chip="TANDY / REFERENCE"; break;
    case 'u': reference_bank=twin_midi=midi=1; chip="TWIN PSG / REFERENCE"; break;
    case 'n': midi26=midi=1; chip="PC-98 / 26K MIDI"; break;
    case 'g': gus_midi=midi=1; chip="GRAVIS / GF1 MIDI"; break;
    case 'o': fm_midi=midi=1; chip="SOUND BLASTER / MIDI"; break;
    case 'y': stage_bank=1; midi=twin_midi=1; chip="TWIN PSG / STAGE"; break;
    case 'h': chamber=1; /* fall through */
    case 'x': midi=twin_midi=1; chip=chamber?"TWIN PSG / CHAMBER":"TANDY / TWIN PSG"; break;
    case 'e': stage_bank=midi=1; chip="TANDY MIDI / STAGE"; break;
    case 'c': chamber=1; /* fall through */
    case 'i': midi=1; chip=chamber?"TANDY MIDI / CHAMBER":"TANDY MIDI / DEFAULT"; break;
    case 'm': module=1; chip="SOUND BLASTER / MOD"; break;
    case 's': speaker=1; chip="PC SPEAKER / MONO"; break;
    case 't': tstream=1; chip="TANDY / PSG STREAM"; break;
    case 'v': tstream=twin_vgm=1; chip="TANDY / TWIN PSG STREAM"; break;
    case 'p': pcstream=1; chip="PC-98 / 26K STREAM"; break;
    case 'f': opl=1; chip="ADLIB / YM3812 FM"; break;
    case 'w': pcm=1; chip="SOUND BLASTER / PCM"; break;
    }
}

static int add_pick(const struct sd_pick *r)
{
    unsigned i, n;
    struct stat st;
    const char *ext;
    if (r->name[sizeof(r->name)-1] || !sd_track_name(r->name) ||
        stat(r->name,&st) || !S_ISREG(st.st_mode)) return 0;
    ext=r->name+strlen(r->name)-4;
    if (r->mode=='m') { if (strcasecmp(ext,".mod")) return 0; }
    else if (r->mode&&strchr("abijrcogxheynu",r->mode)) { if (strcasecmp(ext,".mid")) return 0; }
    else if (r->mode=='w') { if (strcasecmp(ext,".wav")) return 0; }
    else if (!strchr("stpfv",r->mode) || !r->mode || strcasecmp(ext,".vgm")) return 0;
    if(r->mode&&strchr("abjru",r->mode)){struct utsname os;if(uname(&os)||strcmp(os.machine,"ibmpc i8086"))return 0;}
    if(r->mode=='v' && !twin_score(r->name)) return 0;
    if(r->mode=='n'){struct utsname os;if(uname(&os)||strcmp(os.machine,"pc-98 i8086"))return 0;}
    if(r->mode=='g'){char bank[13];if(!sd_gus_bank(r->name,bank,sizeof(bank))||stat(bank,&st)||!S_ISREG(st.st_mode)||access(bank,R_OK))return 0;}
    for (i=0;i<(unsigned)count;++i)
        if (queue[i].mode==r->mode && !strcasecmp(queue[i].name,r->name)) {
            selected=i;
            return 1;
        }
    if (count>=LIB_QUEUE) return -1;
    n=count++;
    queue[n]=*r;
    queue_paths[n]=queue[n].name;
    selected=n;
    return 1;
}

/* Browser runs only after active hardware has stopped and tty is restored.
 * A fixed-size pipe reply is far smaller than one pipe buffer. No filename
 * is interpreted by a shell, and no on-disk IPC is required. */
static int library_pick(int browse)
{
    struct sd_pick rec;
    int fds[2], status, got, nr=0;
    pid_t child, waited;
    int added=0, failed=1;
    if (access(SD_BIN SD_BROWSER_CMD,X_OK) || pipe(fds)) {
        note="Browser helper unavailable";
        return 0;
    }
    term_off();
    child=fork();
    if (!child) {
        close(fds[0]);
        if (fds[1]!=SD_PICK_FD) {
            if (dup2(fds[1],SD_PICK_FD)<0) _exit(127);
            close(fds[1]);
        }
        signal(SIGINT,SIG_DFL);
        signal(SIGTERM,SIG_DFL);
        signal(SIGHUP,SIG_DFL);
        execl(SD_BIN SD_BROWSER_CMD,SD_BROWSER_CMD,browse?"--pick":"--pick-saved",(char *)0);
        _exit(127);
    }
    close(fds[1]);
    if (child!=(pid_t)-1) {
        do {
            if (signal_stop) kill(child,SIGTERM);
            waited=waitpid(child,&status,0);
        } while (waited==(pid_t)-1 && errno==EINTR);
        if (waited==child && WIFEXITED(status) && !WEXITSTATUS(status)) {
            failed=0;
            do {
                got=read(fds[0],(char *)&rec+nr,sizeof(rec)-nr);
                if (got>0) nr+=got;
            } while (got>0 && nr<(int)sizeof(rec));
            if (nr==(int)sizeof(rec)) added=add_pick(&rec);
        }
    }
    close(fds[0]);
    if (signal_stop) return -1;
    if (term_on()) return -1;
    note=added<0?"Queue full (32 tracks)":added>0?"Ready; press Enter":
         failed?"Track picker failed":"Returned to deck";
    return added>0 ? 1 : 0;
}

static int run_deck(void)
{
    const char *loaded, *result;
    int reload = 1, autoplay = 0, picked_track;
    if (term_on()) {
        fputs("Signal Deck needs an ANSI ELKS console.\n", stderr);
        return 1;
    }
    for (;;) {
        if (signal_stop || (stopped && !action))
            break;
        if (reload) {
            shown = 0;
            if (unified) library_mode();
            if (STREAMING)
                total = 0;          /* the helper reports it during play */
            loaded = !count ? "Use B Browse or L Saved" :
                     DELEGATED ? 0 : load_vgm(files[selected]);
            note = loaded ? loaded : "Ready";
            reload = 0;
            dashboard();
        }
        if (!autoplay && !action)
            input();
        if (signal_stop || action == 'q' || (stopped && !action))
            break;
        if (unified && (action == 'b' || action == 'l')) {
            int browse=action=='b';
            action=0;
            stopped=0;
            autoplay=0;
            picked_track=library_pick(browse);
            if (picked_track<0 || signal_stop) break;
            if (picked_track) reload=1;
            else dashboard();
            continue;
        }
        if (action == 'p' || action == 'n') {
            if (count) selected = (selected + count + (action == 'p' ? -1 : 1)) % count;
            action = 0;
            stopped = 0;
            reload = 1;
            continue;
        }
        if (action == 's') {
            action = 0;
            stopped = 0;
            note = "Stopped";
            dashboard();
        }
        if (action == ' ' || autoplay) {
            autoplay = 0;
            action = 0;
            if (count && !loaded) {
                active = 1;
                shown = 0;
                last_tick = 0;
                if (STREAMING)
                    total = 0;      /* the helper reports it */
                next_key_poll = 0;
                note = pcm || module ? "Streaming to /dev/dsp" :
                       speaker ? "PC speaker / one voice" :
                       opl ? "Direct to OPL2 at 388h" : pcstream ? "Streaming to YM2203" :
                       midi ? (midi26?"MIDI / 26K at 188h":gus_midi?"MIDI / GF1 at 240h":fm_midi?"MIDI / OPL2 at 388h":twin_midi?"MIDI / C0h + 2C0h":"MIDI / Tandy PSG") : twin_vgm ? "Streaming to C0h + 2C0h" : tstream ? "Streaming to PSG" : "Direct to sound chip";
                dashboard();
                d_loops = advance ? loops_n : 0;
                result = DELEGATED ? delegate_track(files[selected]) : play_vgm();
                active = 0;
                meters_clear();
                if (signal_stop || action == 'q' || (stopped && !action))
                    break;
                if (unified && (action == 'b' || action == 'l')) continue;
                if (action == 'p' || action == 'n') {
                    if (!STREAMING || stream_ready_next) {
                        autoplay = 1;
                        continue;
                    }
                    action = 0;
                    stopped = 0;
                    note = result ? result : "Next canceled (helper status)";
                    dashboard();
                    continue;
                }
                if (action == 's') {
                    action = 0;
                    stopped = 0;
                    note = result ? result : "Stopped";
                } else {
                    note = result ? result : pcm || module ? "Playback complete" :
                           speaker ? "Complete; speaker restored" : "Complete; channels muted";
                    if (!result)
                        shown = total;
                    /* Advance modes: on to the next track, wrapping in
                     * repeat-all, stopping after the last otherwise. */
                    if (!result && advance && (advance == 2 || selected + 1 < count)) {
                        selected = (selected + 1) % count;
                        reload = 1;
                        autoplay = 1;
                        continue;
                    }
                }
                dashboard();
            }
        }
        usleep(30000);
    }
    term_off();
    return 0;
}

static const char usage_text[] =
    "Play VGM game music directly or run the keyboard-controlled deck.\n"
    "Usage: " SD_VGM_CMD " [--deck [--loops N]] MODE FILE [more with --deck]\n"
    "  --pc98-26k, --pc98-26ks: PC-98 26/K FM, or FM and SSG (VGM).\n"
    "  --tandy-ex: Tandy 1000 EX PSG (VGM).\n"
    "Deck-only modes: --sb-pcm (WAV), --adlib-388 (VGM),\n"
    "  --pc98-stream (VGM [--percussion FILE.CUE]), --tandy-stream (VGM).\n"
    "  --tandy-stream --psg2 2c0 (dual PSG VGM; explicit opt-in).\n"
    "Select the mode matching your sound hardware.\n"
    "Use --library for the mixed queue, Modland browse and saved-track deck.\n";

int main(int argc, char **argv)
{
    const char *err;
    int arg = 1, i;

    if (sd_show_help(argc, argv, usage_text))
        return 0;
    if (argc == 2 && !strcmp(argv[1],"--library")) {
        if (signal(SIGINT,on_signal)==SIG_ERR || signal(SIGTERM,on_signal)==SIG_ERR ||
            signal(SIGHUP,on_signal)==SIG_ERR) return 1;
        unified=ui=1;
        files=queue_paths;
        return run_deck();
    }
    if (argc > 1 && !strcmp(argv[1], "--deck")) {
        ui = 1;
        ++arg;
        if (argc > arg + 1 && !strcmp(argv[arg], "--loops")) {
            char *e;
            long n = strtol(argv[arg + 1], &e, 10);
            if (*e || n < 1 || n > 99)
                goto usage;
            loops_n = (unsigned int)n;
            arg += 2;
        }
    }
    if (argc - arg < 2 || (!ui && argc - arg != 2))
        goto usage;
    if (!strcmp(argv[arg], "--tandy-ex")) {
        psg = 1;
        chip = "TANDY / SN76489";
    } else if (!strcmp(argv[arg], "--pc98-26k"))
        chip = "PC-98 / YM2203 FM";
    else if (!strcmp(argv[arg], "--pc98-26ks")) {
        ssg = 1;
        chip = "PC-98 / 26K FM+SSG";
    } else if (ui && !strcmp(argv[arg], "--tandy-stream")) {
        tstream = 1;
        chip = "TANDY / PSG STREAM";
        if (argc > arg+1 && !strcmp(argv[arg+1],"--psg2")) {
            if (argc <= arg+3 || strcmp(argv[arg+2],"2c0"))
                goto usage;
            twin_vgm=1;
            chip="TANDY / TWIN PSG STREAM";
            arg+=2;
        }
    } else if (ui && !strcmp(argv[arg], "--pc98-stream")) {
        pcstream = 1;
        chip = "PC-98 / 26K STREAM";
    } else if (ui && !strcmp(argv[arg], "--sb-pcm")) {
        pcm = 1;
        chip = "SOUND BLASTER / PCM";
    } else if (ui && !strcmp(argv[arg], "--adlib-388")) {
        opl = 1;
        chip = "ADLIB / YM3812 FM";
    } else
        goto usage;

    if (signal(SIGINT, on_signal) == SIG_ERR ||
        signal(SIGTERM, on_signal) == SIG_ERR ||
        signal(SIGHUP, on_signal) == SIG_ERR)
        return 1;
    if (ui) {
        files = argv + arg + 1;
        if (pcstream) {
            /* The explicit cue belongs only to its immediately preceding track. */
            for (i = arg + 1; i < argc; ++i) {
                if (count == 99 || !*argv[i] || !strncmp(argv[i], "--", 2))
                    goto usage;
                files[count] = argv[i];
                if (i + 1 < argc && !strcmp(argv[i+1], "--percussion")) {
                    i += 2;
                    if (i >= argc || !*argv[i] || !strncmp(argv[i], "--", 2))
                        goto usage;
                    cue_files[count] = argv[i];
                }
                ++count;
            }
        } else {
            count = argc - arg - 1;
            if (count > 99)
                goto usage;
        }
        return run_deck();
    }
    err = load_vgm(argv[arg+1]);
    if (err) {
        fprintf(stderr, "%s\n", err);
        return open_failure ? 1 : 2;
    }
    err = play_vgm();
    if (err) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    puts("Playback complete; channels muted");
    return 0;
usage:
    fputs(usage_text, stderr);
    return 2;
}
