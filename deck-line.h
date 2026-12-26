#ifndef SD_DECK_LINE_H
#define SD_DECK_LINE_H

#include <errno.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

static int sd_read_input(char *buf, unsigned count)
{
    int got;
    do { got=(int)read(STDIN_FILENO,buf,count); } while (got<0 && errno==EINTR);
    return got;
}

static int sd_read_line(char *buf, unsigned cap)
{
    struct termios mode;
    char c;
    int got, pos;
    unsigned used=0, overflow=0;
    int valid=1, saw=0;

    if (!cap) return 0;
    buf[0]=0;
#ifndef SD_LINE_UNBUFFERED
    fflush(stdout);
#endif

    /* ELKS canonical erase only works inside the same read() call.
     * Read one whole terminal line; let the driver echo BS and DEL.
     * On pipes do not read ahead: the child needs its own next answer. */
    if (tcgetattr(STDIN_FILENO,&mode)==0 && (mode.c_lflag&ICANON)) {
        got=sd_read_input(buf,cap);
        if (got<=0) return 0;
        for (pos=0; pos<got; ++pos) {
            c=buf[pos];
            if (c=='\n') break;
            if (c=='\b' || c=='\177') {
                if (used) --used;
            } else if (!c) valid=0;
            else if (c!='\r' && used+1<cap) buf[used++]=c;
        }
        if (pos==got && (unsigned)got==cap) {
            /* Reject a full read without a terminator, including its tail. */
            while (sd_read_input(&c,1)>0 && c!='\n') ;
            valid=0;
        }
        buf[valid?used:0]=0;
        return 1;
    }

    while (sd_read_input(&c,1)>0) {
        saw=1;
        if (c=='\n') break;
        if (c=='\b' || c=='\177') {
            if (overflow) --overflow;
            else if (used) --used;
        } else if (!c) valid=0;
        else if (c!='\r') {
            if (used+1<cap) buf[used++]=c;
            else if (overflow!=(unsigned)-1) ++overflow;
        }
    }
    buf[valid && !overflow ? used : 0]=0;
    return saw;
}

#endif
