/* Status sender shared by the streaming helpers; see status.h. */
#include <sys/stat.h>
#include "status.h"

static unsigned char st_on, st_known, st_env;
#ifdef TWIN_PSG
static unsigned char st_twin;
#define ST_CHANNELS (st_twin ? TWIN_CHANNELS : STATUS_CHANNELS)
#define ST_MAX TWIN_CHANNELS
#else
#define ST_CHANNELS STATUS_CHANNELS
#define ST_MAX STATUS_CHANNELS
#endif
static unsigned char st_cur[ST_MAX], st_hi[ST_MAX];
static long st_last = -1000000L;

/* Only a pipe on fd 3 counts, so a standalone run never writes there. */
static void status_init(void)
{
    struct stat s;
    int flags;
    if (fstat(STATUS_FD, &s) || !S_ISFIFO(s.st_mode))
        return;
    flags = fcntl(STATUS_FD, F_GETFL);
    if (flags < 0 || fcntl(STATUS_FD, F_SETFL, flags | O_NONBLOCK) < 0)
        return;
    signal(SIGPIPE, SIG_IGN);
    st_on = 1;
}

static void status_level(unsigned int ch, unsigned char level, int env)
{
    st_cur[ch] = level;
    if (level > st_hi[ch])
        st_hi[ch] = level;
    st_known |= 1 << ch;
    if (env)
        st_env |= 1 << ch;
    else
        st_env &= ~(1 << ch);
}

static void put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

/* Returns 1 when a record was due, so the caller rereads the clock. */
static int status_due(long elapsed, unsigned long position, unsigned long total)
{
    unsigned char b[12 + 2*ST_MAX];
    unsigned int n=ST_CHANNELS, size=12+2*n;
    if (!st_on || (elapsed >= st_last && elapsed - st_last < 100000L))
        return 0;
    st_last = elapsed;
    b[0] = 'S';
    b[1] = n == TWIN_CHANNELS ? 'T' : 'D';
    b[2] = st_known;
    b[3] = st_env;
    put32(b + 4, position > total ? total : position);
    put32(b + 8, total);
    memcpy(b + 12, st_cur, n);
    memcpy(b + 12 + n, st_hi, n);
    if (write(STATUS_FD, b, size) == (int)size)
        memcpy(st_hi, st_cur, n);
    return 1;
}
