/* Local foreground GF1 controls. Keep ISIG and restore the original tty. */
#include <termios.h>
#include <sys/select.h>

static struct termios gfctl_saved;
static int gfctl_enabled,gfctl_changed;
static int gfctl_prepare(void)
{
    struct termios term;
    if(!isatty(0))return 0;
    if(tcgetattr(0,&gfctl_saved))return -1;
    term=gfctl_saved;
    term.c_lflag&=~(ICANON|ECHO);
    term.c_cc[VMIN]=1;
    term.c_cc[VTIME]=0;
    gfctl_changed=1;
    if(tcsetattr(0,TCSANOW,&term))return -1;
    gfctl_enabled=1;
    return 0;
}
static int gfctl_restore(void)
{
    gfctl_enabled=0;
    if(!gfctl_changed)return 0;
    gfctl_changed=0;
    while(tcsetattr(0,TCSANOW,&gfctl_saved))
        if(errno!=EINTR)return -1;
    return 0;
}
static int gfctl_key(void)
{
    fd_set fds;
    struct timeval wait;
    unsigned char c;
    int n;
    if(!gfctl_enabled)return 0;
    FD_ZERO(&fds);FD_SET(0,&fds);
    wait.tv_sec=wait.tv_usec=0;
    n=select(1,&fds,0,0,&wait);
    if(n<0)return errno==EINTR?0:-1;
    if(!n||!FD_ISSET(0,&fds))return 0;
    n=read(0,&c,1);
    if(n!=1)return n<0&&(errno==EINTR||errno==EAGAIN)?0:-1;
    if(c=='=')c='+';
    if(c=='Q'||c==27)c='q';
    return (c=='+'||c=='-'||c=='q')?c:0;
}
