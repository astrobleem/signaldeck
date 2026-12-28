/* Unsigned 8-bit mono PCM WAV playback through ELKS /dev/dsp. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <termios.h>
#include <string.h>
#include <sys/audio.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>
#include "sbpcm.h"

#define PCM_MIN_RATE 4000UL
#define PCM_MAX_RATE 20000UL
#define PCM_MAX_SECONDS 600UL
#define PCM_MAX_HEADER 65536UL
#define PCM_MAX_CHUNKS 128U
#define PCM_BUFFER 4096
static unsigned char pcm[PCM_BUFFER];
static volatile unsigned char interrupted;

struct wave_info {
    unsigned long rate;
    unsigned long offset;
    unsigned long samples;
};

static void stop_playback(int sig)
{
    (void)sig;
    interrupted = 1;
}

static unsigned int le16(const unsigned char *p)
{
    return p[0] | ((unsigned int)p[1] << 8);
}

static unsigned long le32(const unsigned char *p)
{
    return (unsigned long)le16(p) | ((unsigned long)le16(p+2) << 16);
}

static int read_all(int fd, unsigned char *p, unsigned int n)
{
    int got;
    while (n && !interrupted) {
        got = read(fd, p, n);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            return -1;
        n -= got;
        p += got;
    }
    return n ? -1 : 0;
}

static int write_all(int fd, const unsigned char *p, unsigned int n)
{
    int got;
    while (n && !interrupted) {
        got = write(fd, p, n);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            return -1;
        n -= got;
        p += got;
    }
    return n ? -1 : 0;
}

/* The same decoder reads ordinary read-only files or the built-in silent
 * diagnostic. Memory is never routed to /dev/dsp. */
struct wave_source {
    int fd;
    const unsigned char *memory;
    unsigned long length, position;
};

static long source_seek(struct wave_source *src, long offset, int whence)
{
    if (!src->memory)
        return lseek(src->fd, offset, whence);
    if (whence == SEEK_END && offset == 0)
        src->position = src->length;
    else if (whence == SEEK_SET && offset >= 0 && (unsigned long)offset <= src->length)
        src->position = (unsigned long)offset;
    else
        return -1;
    return (long)src->position;
}

static int source_read(struct wave_source *src, unsigned char *p, unsigned int n)
{
    if (!src->memory)
        return read_all(src->fd, p, n);
    if (interrupted || n > src->length - src->position)
        return -1;
    memcpy(p, src->memory + (unsigned int)src->position, n);
    src->position += n;
    return 0;
}

static int parse_wave(struct wave_source *src, struct wave_info *out)
{
    unsigned char b[18];
    unsigned long p, end, size, remaining;
    long actual = source_seek(src, 0L, SEEK_END);
    unsigned int count = 0;
    char have_fmt = 0, have_data = 0;

    if (actual < 12L || (unsigned long)actual >
        PCM_MAX_HEADER + PCM_MAX_RATE * PCM_MAX_SECONDS ||
        source_seek(src, 0L, SEEK_SET) != 0L || source_read(src, b, 12) ||
        memcmp(b, "RIFF", 4) || memcmp(b+8, "WAVE", 4) ||
        le32(b+4) != (unsigned long)actual - 8UL)
        return -1;

    end = (unsigned long)actual;
    for (p = 12; p < end; ) {
        if (++count > PCM_MAX_CHUNKS || end - p < 8 ||
            source_seek(src, (long)p, SEEK_SET) != (long)p || source_read(src, b, 8))
            return -1;
        size = le32(b+4);
        p += 8;
        remaining = end - p;
        if (size > remaining || ((size & 1UL) && size == remaining))
            return -1;
        if (!memcmp(b, "fmt ", 4)) {
            if (have_fmt || (size != 16 && size != 18) ||
                source_read(src, b, (unsigned int)size) ||
                le16(b) != 1 || le16(b+2) != 1 || le16(b+12) != 1 ||
                le16(b+14) != 8 || (size == 18 && le16(b+16)))
                return -1;
            out->rate = le32(b+4);
            if (out->rate < PCM_MIN_RATE || out->rate > PCM_MAX_RATE ||
                le32(b+8) != out->rate)
                return -1;
            have_fmt = 1;
        } else if (!memcmp(b, "data", 4)) {
            if (!have_fmt || have_data || !size ||
                size > out->rate * PCM_MAX_SECONDS)
                return -1;
            out->offset = p;
            out->samples = size;
            have_data = 1;
        }
        p += size + (size & 1UL);
    }
    return have_data && source_seek(src, (long)out->offset, SEEK_SET) ==
                        (long)out->offset ? 0 : -1;
}

const char *sbpcm_result_text(enum sbpcm_result result)
{
    switch (result) {
    case SBPCM_OK: return "Playback complete";
    case SBPCM_CANCELED: return "Playback stopped";
    case SBPCM_FILE: return "Cannot open WAV";
    case SBPCM_FORMAT: return "Expected PCM WAV: 8-bit mono, 4-20 kHz, at most 600 s";
    case SBPCM_DEVICE: return "Cannot open /dev/dsp";
    case SBPCM_CONFIG: return "Sound Blaster PCM setup failed";
    case SBPCM_TTY: return "Live PCM controls require a working terminal";
    default: return "Sound Blaster PCM read/write/drain or cleanup failed";
    }
}

/* Validate and read every declared PCM byte, without opening an audio device. */
static enum sbpcm_result check_wave(struct wave_source *src, struct sbpcm_info *info)
{
    struct wave_info w = {0, 0, 0};
    unsigned long remaining;
    unsigned int n;
    if (parse_wave(src, &w))
        return interrupted ? SBPCM_CANCELED : SBPCM_FORMAT;
    remaining = w.samples;
    while (remaining && !interrupted) {
        n = remaining > PCM_BUFFER ? PCM_BUFFER : (unsigned int)remaining;
        if (source_read(src, pcm, n))
            return interrupted ? SBPCM_CANCELED : SBPCM_IO;
        remaining -= n;
    }
    if (interrupted)
        return SBPCM_CANCELED;
    info->rate = w.rate;
    info->samples = w.samples;
    return SBPCM_OK;
}

enum sbpcm_result sbpcm_check_file(const char *path, struct sbpcm_info *info)
{
    enum sbpcm_result result = SBPCM_FILE;
    struct wave_source src = {-1, 0, 0, 0};
    struct stat st;
    void (*oldint)(int), (*oldterm)(int);
    interrupted = 0;
    oldint = signal(SIGINT, stop_playback);
    if (oldint == SIG_ERR)
        return SBPCM_IO;
    oldterm = signal(SIGTERM, stop_playback);
    if (oldterm == SIG_ERR) {
        signal(SIGINT, oldint);
        return SBPCM_IO;
    }
    /* A preflight accepts a regular file only, never a device or pipe. */
    if (stat(path, &st) || !S_ISREG(st.st_mode))
        goto done;
    src.fd = open(path, O_RDONLY | O_NONBLOCK);
    if (src.fd < 0 || fstat(src.fd, &st) || !S_ISREG(st.st_mode))
        goto done;
    result = check_wave(&src, info);
done:
    if (src.fd >= 0 && close(src.fd) < 0 && result == SBPCM_OK)
        result = SBPCM_IO;
    if (interrupted)
        result = SBPCM_CANCELED;
    signal(SIGTERM, oldterm);
    signal(SIGINT, oldint);
    return result;
}

enum sbpcm_result sbpcm_test(struct sbpcm_info *info)
{
    /* Exact original RIFF/WAVE, unsigned mono silence (32 samples at 8 kHz).
     * This tests the decoder and bounded sample reader, not DSP hardware. */
    static const unsigned char silence[] = {
        'R','I','F','F',68,0,0,0,'W','A','V','E',
        'f','m','t',' ',16,0,0,0,1,0,1,0,0x40,0x1f,0,0,
        0x40,0x1f,0,0,1,0,8,0,'d','a','t','a',32,0,0,0,
        128,128,128,128,128,128,128,128,
        128,128,128,128,128,128,128,128,
        128,128,128,128,128,128,128,128,
        128,128,128,128,128,128,128,128
    };
    struct wave_source src = {-1, silence, sizeof(silence), 0};
    interrupted = 0;
    return check_wave(&src, info);
}

enum sbpcm_result sbpcm_play_file(const char *path)
{
    enum sbpcm_result result = SBPCM_FILE;
    struct wave_info w = {0, 0, 0};
    struct wave_source src = {-1, 0, 0, 0};
    struct audio_errinfo stats;
    unsigned int n, chunk = PCM_BUFFER;
    int in = -1, dsp = -1;
    int32_t v;
    void (*oldint)(int), (*oldterm)(int);

    interrupted = 0;
    oldint = signal(SIGINT, stop_playback);
    if (oldint == SIG_ERR)
        return SBPCM_IO;
    oldterm = signal(SIGTERM, stop_playback);
    if (oldterm == SIG_ERR) {
        signal(SIGINT, oldint);
        return SBPCM_IO;
    }

    in = open(path, O_RDONLY);
    if (in < 0)
        goto done;
    result = SBPCM_FORMAT;
    src.fd = in;
    if (parse_wave(&src, &w) || interrupted)
        goto done;

    result = SBPCM_DEVICE;
    dsp = open("/dev/dsp", O_WRONLY);
    if (dsp < 0)
        goto done;
    result = SBPCM_CONFIG;
    v = DSP_FMT_U8;
    if (ioctl(dsp, SNDCTL_DSP_SETFMT, &v) < 0 || v != DSP_FMT_U8)
        goto done;
    v = 1;
    if (ioctl(dsp, SNDCTL_DSP_CHANNELS, &v) < 0 || v != 1)
        goto done;
    v = (int32_t)w.rate;
    if (ioctl(dsp, SNDCTL_DSP_SPEED, &v) < 0 ||
        (unsigned long)v < PCM_MIN_RATE || (unsigned long)v > PCM_MAX_RATE)
        goto done;
    v = 0;
    if (ioctl(dsp, SNDCTL_DSP_GETBLKSIZE, &v) == 0 && v > 0 && v < PCM_BUFFER)
        chunk = (unsigned int)v;

    result = SBPCM_IO;
    while (w.samples && !interrupted) {
        n = w.samples > chunk ? chunk : (unsigned int)w.samples;
        if (read_all(in, pcm, n) || write_all(dsp, pcm, n))
            goto done;
        w.samples -= n;
    }
    if (interrupted || ioctl(dsp, SNDCTL_DSP_SYNC, 0) < 0)
        goto done;
    if (ioctl(dsp, SNDCTL_DSP_GETERROR, &stats) == 0 && stats.play_underruns)
        goto done;
    result = SBPCM_OK;

done:
    if (interrupted)
        result = SBPCM_CANCELED;
    if (dsp >= 0) {
        if (result != SBPCM_OK && ioctl(dsp, SNDCTL_DSP_RESET, 0) < 0)
            result = SBPCM_IO;
        if (close(dsp) < 0)
            result = SBPCM_IO;
    }
    if (in >= 0)
        close(in);
    signal(SIGTERM, oldterm);
    signal(SIGINT, oldint);
    return result;
}

/* Only the explicit --live entry point touches terminal settings. Keep the
 * existing noninteractive player and its PCM bytes unchanged. */
struct live_state {
    struct termios saved;
    int changed, volume, paused;
};

static int live_prepare(struct live_state *l)
{
    struct termios t;
    if (!isatty(0) || tcgetattr(0, &l->saved))
        return -1;
    t = l->saved;
    t.c_lflag &= ~(ICANON | ECHO);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    l->changed = 1;
    return tcsetattr(0, TCSANOW, &t);
}

static int live_restore(struct live_state *l)
{
    if (!l->changed)
        return 0;
    while (tcsetattr(0, TCSANOW, &l->saved))
        if (errno != EINTR)
            return -1;
    l->changed = 0;
    return 0;
}

/* Foreground keyboard polling uses the existing ELKS tty/select interface:
 * no terminal file flags need to change, and ISIG remains enabled. */
static int live_key(void)
{
    fd_set fds;
    struct timeval now;
    unsigned char c;
    int n;
    FD_ZERO(&fds);
    FD_SET(0, &fds);
    now.tv_sec = now.tv_usec = 0;
    n = select(1, &fds, 0, 0, &now);
    if (n < 0)
        return errno == EINTR ? 0 : -1;
    if (!n || !FD_ISSET(0, &fds))
        return 0;
    n = read(0, &c, 1);
    if (n != 1)
        return n < 0 && (errno == EINTR || errno == EAGAIN) ? 0 : -1;
    return c;
}

/* SYNC drains the driver's accepted queue and then halts. There is no
 * supported hardware sample-pointer/pause ioctl: retain the next unread
 * source sample, not an invented instantaneous DAC position. */
static int live_service(int dsp, struct live_state *l,
                        unsigned long submitted, unsigned long total)
{
    struct audio_errinfo stats;
    unsigned int polls = 0;
    int key;
    do {
        if (interrupted)
            return -1;
        key = live_key();
        if (key < 0)
            return -1;
        if (key == 'q' || key == 'Q' || key == 27) {
            printf("Stop requested; submitted %lu/%lu samples, queued audio may be discarded.\n",
                   submitted, total);
            fflush(stdout);
            interrupted = 1;
            return -1;
        }
        if (key == '+' || key == '=' || key == '-') {
            if (key == '-')
                l->volume = l->volume <= 10 ? 0 : l->volume - 10;
            else
                l->volume = l->volume >= 90 ? 100 : l->volume + 10;
            printf("Volume %d%%; next submitted samples.\n", l->volume);
            fflush(stdout);
        } else if (key == 'p' || key == 'P' || key == ' ') {
            if (!l->paused) {
                if (ioctl(dsp, SNDCTL_DSP_SYNC, 0) < 0 || interrupted ||
                    ioctl(dsp, SNDCTL_DSP_GETERROR, &stats) < 0 ||
                    stats.play_underruns)
                    return -1;
                l->paused = 1;
                printf("Paused after drain at %lu/%lu samples.\n", submitted, total);
            } else {
                l->paused = 0;
                printf("Resumed at %lu/%lu samples.\n", submitted, total);
            }
            fflush(stdout);
        }
        if (l->paused) {
            if (!key)
                usleep(20000UL);
            polls = 0;
        } else if (!key || ++polls >= 16)
            break;
    } while (1);
    return 0;
}

static void live_scale(unsigned char *p, unsigned int n, int volume)
{
    if (volume == 100)
        return;
    while (n--) {
        int centered = (int)*p - 128;
        /* -128..127 times 0..100 fits a signed 16-bit int. */
        *p++ = (unsigned char)(128 + centered * volume / 100);
    }
}

enum sbpcm_result sbpcm_play_live_file(const char *path)
{
    enum sbpcm_result result = SBPCM_FILE;
    struct wave_info w = {0, 0, 0};
    struct wave_source src = {-1, 0, 0, 0};
    struct live_state live;
    struct audio_errinfo stats;
    unsigned long submitted = 0;
    unsigned int n, chunk;
    int in = -1, dsp = -1;
    int32_t v;
    void (*oldint)(int), (*oldterm)(int);

    memset(&live, 0, sizeof(live));
    live.volume = 100;
    interrupted = 0;
    oldint = signal(SIGINT, stop_playback);
    if (oldint == SIG_ERR)
        return SBPCM_IO;
    oldterm = signal(SIGTERM, stop_playback);
    if (oldterm == SIG_ERR) {
        signal(SIGINT, oldint);
        return SBPCM_IO;
    }
    in = open(path, O_RDONLY);
    if (in < 0)
        goto done;
    result = SBPCM_FORMAT;
    src.fd = in;
    if (parse_wave(&src, &w) || interrupted)
        goto done;
    result = SBPCM_TTY;
    if (live_prepare(&live))
        goto done;
    result = SBPCM_DEVICE;
    dsp = open("/dev/dsp", O_WRONLY);
    if (dsp < 0)
        goto done;
    result = SBPCM_CONFIG;
    v = DSP_FMT_U8;
    if (ioctl(dsp, SNDCTL_DSP_SETFMT, &v) < 0 || v != DSP_FMT_U8)
        goto done;
    v = 1;
    if (ioctl(dsp, SNDCTL_DSP_CHANNELS, &v) < 0 || v != 1)
        goto done;
    v = (int32_t)w.rate;
    if (ioctl(dsp, SNDCTL_DSP_SPEED, &v) < 0 ||
        (unsigned long)v < PCM_MIN_RATE || (unsigned long)v > PCM_MAX_RATE)
        goto done;
    v = 0;
    /* Smaller writes are padded to a DMA block by the auto-init driver.
     * Refuse an unknown/oversized block rather than inventing silence. */
    if (ioctl(dsp, SNDCTL_DSP_GETBLKSIZE, &v) < 0 || v <= 0 || v > PCM_BUFFER)
        goto done;
    chunk = (unsigned int)v;
    puts("Live PCM: P/Space pause/resume; +/- volume; Q/Esc stop. Controls between DMA blocks.");
    fflush(stdout);

    result = SBPCM_IO;
    while (submitted < w.samples && !interrupted) {
        if (live_service(dsp, &live, submitted, w.samples))
            goto done;
        n = w.samples - submitted > chunk ? chunk :
            (unsigned int)(w.samples - submitted);
        if (read_all(in, pcm, n))
            goto done;
        live_scale(pcm, n, live.volume);
        if (write_all(dsp, pcm, n))
            goto done;
        submitted += n;
    }
    if (interrupted || ioctl(dsp, SNDCTL_DSP_SYNC, 0) < 0 ||
        ioctl(dsp, SNDCTL_DSP_GETERROR, &stats) < 0 || stats.play_underruns)
        goto done;
    result = SBPCM_OK;
done:
    if (interrupted)
        result = SBPCM_CANCELED;
    if (dsp >= 0) {
        if (result != SBPCM_OK && ioctl(dsp, SNDCTL_DSP_RESET, 0) < 0)
            result = SBPCM_IO;
        if (close(dsp) < 0)
            result = SBPCM_IO;
    }
    if (in >= 0 && close(in) < 0)
        result = SBPCM_IO;
    if (live_restore(&live))
        result = SBPCM_IO;
    signal(SIGTERM, oldterm);
    signal(SIGINT, oldint);
    return result;
}
