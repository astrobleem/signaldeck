/* Interactive Tandy helper only. No control of another process and no
 * device I/O here. Keep ISIG and restore the original terminal on exit.
 * From sdtandy, the waiting parent does not read the child's tty. */
#define CONTROL_PAUSE ' '
#define CONTROL_LOUDER '+'
#define CONTROL_QUIETER '-'
#if defined(MIDI_PAUSE_INERT) && !defined(MIDI_HOST)
#error Inert pause instrumentation is permitted only in a no-hardware build
#endif
#if !defined(MIDI_HOST) || defined(MIDI_PAUSE_INERT)
#include <termios.h>
#include <sys/select.h>
static struct termios pause_old;
static int pause_enabled,pause_saved;
static int pause_prepare(void)
{
    struct termios term;
    if(!isatty(0))return 0;
    if(tcgetattr(0,&pause_old))return -1;
    term=pause_old;
    term.c_lflag&=~(ICANON|ECHO);
    term.c_cc[VMIN]=1;
    term.c_cc[VTIME]=0;
    pause_saved=1;
    if(tcsetattr(0,TCSANOW,&term))return -1;
    pause_enabled=1;
    return 0;
}
static int pause_restore(void)
{
    pause_enabled=0;
    if(!pause_saved)return 0;
    pause_saved=0;
    while(tcsetattr(0,TCSANOW,&pause_old))
        if(errno!=EINTR)return -1;
    return 0;
}
static int pause_key(void)
{
    fd_set fds;
    struct timeval t;
    char c;
    int n;
    if(!pause_enabled)return 0;
    FD_ZERO(&fds);FD_SET(0,&fds);
    t.tv_sec=t.tv_usec=0;
    n=select(1,&fds,0,0,&t);
    if(n<0)return errno==EINTR?0:-1;
    if(!n || !FD_ISSET(0,&fds))return 0;
    n=read(0,&c,1);
    if(n<0)return errno==EINTR||errno==EAGAIN?0:-1;
    if(n!=1)return -1;
    return (c==CONTROL_PAUSE||c==CONTROL_LOUDER||c==CONTROL_QUIETER)?c:0;
}
#else
static int pause_enabled;
static int pause_prepare(void){return 0;}
static int pause_restore(void){return 0;}
static int pause_key(void){return 0;}
#endif
/* At most one tty poll in a 10ms media interval while playing. */
static int pause_poll(unsigned long ms,unsigned long *next)
{
    if(!pause_enabled||ms<*next)return 0;
    *next=ms+10UL;
    return pause_key();
}
