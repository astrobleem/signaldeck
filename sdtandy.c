/* SignalDeck opt-in compact Tandy-only saved MIDI queue for small systems.
 * The chooser exits before the actual MIDI validator is started. Nothing
 * enters the queue until the selected production renderer accepts it.
 * No music data, network access, shell commands, or direct device I/O. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#include "sd-paths.h"
#include "sd-pick.h"
#define SD_LINE_UNBUFFERED
#include "deck-line.h"

#define FOCUS_CMD SD_BIN "focusmid"
#define COUNT 32U
#define PAGE 14U
static struct sd_pick queue[COUNT];
static unsigned count,selected;
static volatile unsigned char interrupted;
static void signal_stop(int sig){interrupted=sig;}
static void out(const char *s){size_t n=strlen(s);int r;while(n){r=write(1,s,n);if(r<0&&errno==EINTR)continue;if(r<=0)return;s+=r;n-=r;}}
static void number(unsigned n){char b[6];unsigned i=sizeof(b)-1;b[i]=0;do{b[--i]='0'+n%10;n/=10;}while(n&&i);out(b+i);}
static int regular(const char *p){struct stat st;return !stat(p,&st)&&S_ISREG(st.st_mode);}
static int midi_name(const char *p){unsigned n=strlen(p);return n>=5&&sd_track_name(p)&&!strcasecmp(p+n-4,".mid")&&regular(p);}
static int ibmpc(void){struct utsname u;return !uname(&u)&&!strcmp(u.machine,"ibmpc i8086");}
static const char *mode_name(char m){switch(m){case 'j':return "Focus+Reference";case 'r':return "Reference";case 'i':return "Default";case 'c':return "Chamber";case 'e':return "Stage";case 'x':return "Twin Default";case 'u':return "Twin Reference";case 'h':return "Twin Chamber";case 'y':return "Twin Stage";default:return "Invalid";}}
static int valid(const struct sd_pick *r)
{
    return r->mode&&strchr("jricexuhy",r->mode)&&!r->name[12]&&midi_name(r->name)&&ibmpc()&&!access(FOCUS_CMD,X_OK);
}
static char mode_choice(const char *file)
{
    char line[8],m;(void)file;
    if(!ibmpc()||access(FOCUS_CMD,X_OK)){out("Tandy Focus helper unavailable.\n");return 0;}
    out("T Focus+Reference (preferred single PSG)\nR Reference   D Default   C Chamber   E Stage\nX Twin Default   U Twin Reference   H Twin Chamber   Y Twin Stage\nTwin modes require verified C0h and 2C0h PSGs.\nChoice (Enter cancels): ");
    if(!sd_read_line(line,sizeof(line))||strlen(line)!=1)return 0;
    m=tolower((unsigned char)line[0]);
    switch(m){case 't':return 'j';case 'd':return 'i';default:return m&&strchr("rcexuhy",m)?m:0;}
}
/* Forked chooser shares code, owns only the bounded page and a single
 * record. It cannot admit or play anything; parent validates after exit. */
static int choose(void)
{
    char names[PAGE][13],line[8],*end;unsigned page=0,n,i,more;unsigned long seen;long sel;DIR *d;struct dirent *ent;struct sd_pick r;
    for(;;){
        d=opendir(".");if(!d){out("Cannot open saved tracks.\n");return 1;}
        n=more=0;seen=0;out("\nSAVED MIDI / current directory\n");
        while((ent=readdir(d))!=0){if(!midi_name(ent->d_name))continue;if(seen++<(unsigned long)page*PAGE)continue;if(n==PAGE){more=1;break;}strcpy(names[n++],ent->d_name);}
        closedir(d);
        for(i=0;i<n;++i){number(i+1);out(" ");out(names[i]);out("\n");}
        if(!n)out("No saved MIDI files.\n");
        out("Number, Q return");if(more)out(", N next");if(page)out(", P prev");out(": ");
        if(!sd_read_line(line,sizeof(line))||!*line||!strcasecmp(line,"q"))return 0;
        if(more&&page<65534U&&!strcasecmp(line,"n")){++page;continue;}
        if(page&&!strcasecmp(line,"p")){--page;continue;}
        sel=strtol(line,&end,10);if(*end||sel<1||sel>(long)n)continue;
        memset(&r,0,sizeof(r));strcpy(r.name,names[sel-1]);r.mode=mode_choice(r.name);
        if(!r.mode)return 0;
        if(!valid(&r))return 1;
        return write(SD_PICK_FD,&r,sizeof(r))==(int)sizeof(r)?0:1;
    }
}
static int wait_child(pid_t child)
{
    int st;pid_t got;unsigned sent=0;
    for(;;){
        if(interrupted&&!sent){kill(child,SIGTERM);sent=1;}
        /* Poll like the ordinary deck: a restarted blocking wait must
         * not delay a pending signal/cancellation or orphan the child. */
        got=waitpid(child,&st,WNOHANG);
        if(!got){usleep(20000);continue;}
        if(got==(pid_t)-1&&errno==EINTR)continue;
        break;
    }
    if(got!=child||!WIFEXITED(st)||interrupted)return 1;
    return WEXITSTATUS(st);
}
static void child_signals(void){signal(SIGINT,SIG_DFL);signal(SIGTERM,SIG_DFL);signal(SIGHUP,SIG_DFL);}
/* Same backend/bank arguments as the normal deck and its admission pass. */
static int run(const struct sd_pick *r,int check)
{
    char *a[7];unsigned n=0;pid_t child;char m=r->mode;int rc;
    if(!valid(r))return 2;
    a[n++]=FOCUS_CMD;if(check)a[n++]="--check";
    if(strchr("xuhy",m))a[n++]="--tandy-twin";
    else if(!check)a[n++]="--tandy-ex";
    if(m=='j'||m=='r'||m=='u')a[n++]="--reference";
    else if(m=='c'||m=='h')a[n++]="--chamber";
    else if(m=='e'||m=='y')a[n++]="--stage";
    if(m=='j')a[n++]="--focus";
    a[n++]=(char *)r->name;
    a[n]=0;
    child=fork();
    if(child==(pid_t)-1){rc=errno;out("Cannot allocate Focus helper (errno ");number(rc);out(").\n");return 1;}
    if(!child){child_signals();execv(a[0],a);_exit(errno==ENOMEM?126:127);}
    rc=wait_child(child);
    if(rc==126)out("Cannot execute Focus helper (ENOMEM).\n");
    else if(rc==127)out("Cannot execute Focus helper.\n");
    return rc;
}
static void add(void)
{
    struct sd_pick r;char extra;int fd[2],got,n=0,rc;pid_t child;unsigned i;
    if(pipe(fd)){out("Cannot open chooser pipe.\n");return;}
    child=fork();
    if(!child){close(fd[0]);if(fd[1]!=SD_PICK_FD){if(dup2(fd[1],SD_PICK_FD)<0)_exit(1);close(fd[1]);}child_signals();_exit(choose());}
    close(fd[1]);
    if(child==(pid_t)-1){close(fd[0]);out("Cannot allocate chooser (errno ");number(errno);out(").\n");return;}
    rc=wait_child(child);
    if(!rc){
        while(n<(int)sizeof(r)){got=read(fd[0],(char *)&r+n,sizeof(r)-n);if(got<0&&errno==EINTR)continue;if(got<=0)break;n+=got;}
        if(n==(int)sizeof(r)){do {got=read(fd[0],&extra,1);}while(got<0&&errno==EINTR);if(got!=0)n=-1;}
    }
    close(fd[0]);
    if(rc||interrupted||n!=(int)sizeof(r)||!valid(&r)){out("Returned to queue (unchanged).\n");return;}
    if(run(&r,1)||interrupted){out("MIDI validation failed; queue unchanged.\n");return;}
    for(i=0;i<count;++i)if(queue[i].mode==r.mode&&!strcasecmp(queue[i].name,r.name)){selected=i;out("Selected existing track.\n");return;}
    if(count==COUNT){out("Queue full (32 tracks).\n");return;}
    queue[count]=r;selected=count++;out("Added to queue.\n");
}
static void show(void)
{
    unsigned i;out("\nSIGNAL / DECK  (compact Tandy MIDI)\n");
    if(!count)out("Empty queue.\n");
    for(i=0;i<count;++i){out(i==selected?"> ":"  ");number(i+1);out(" ");out(queue[i].name);out(" / ");out(mode_name(queue[i].mode));out("\n");}
    out("L Saved   Enter Play   P/N Prev/Next   Q Quit\nChoice: ");
}
int main(int argc,char **argv)
{
    char line[8];int rc;
    if(argc==2&&!strcmp(argv[1],"--help")){out("SignalDeck compact Tandy-only saved MIDI queue.\nUsage: sdtandy\nChoose saved MIDI in this directory with L.\nEnter plays. Space pauses/resumes; +/- adjust volume.\nCtrl+C stops. In the queue, P/N selects and Q quits.\nEvery admitted track passes the installed production MIDI validator.\nRequires the retained Tandy focusmid helper. No other sound device,\nnetworking or activity meters. Use sigdeck for the full deck.\n");return 0;}
    if(argc!=1)return 2;
    if(sizeof(struct sd_pick)!=14)return 1;
    if(signal(SIGINT,signal_stop)==SIG_ERR||signal(SIGTERM,signal_stop)==SIG_ERR||signal(SIGHUP,signal_stop)==SIG_ERR)return 1;
    for(;;){
        if(interrupted==SIGTERM||interrupted==SIGHUP)break;
        interrupted=0;show();if(!sd_read_line(line,sizeof(line)))break;
        if(interrupted)continue;
        if(!*line){if(count){rc=run(&queue[selected],0);out(rc?"Playback stopped or unavailable.\n":"Playback complete.\n");}continue;}
        if(strlen(line)!=1)continue;
        switch(tolower((unsigned char)line[0])){case 'q':return 0;case 'l':add();break;case 'p':if(count)selected=(selected+count-1)%count;break;case 'n':if(count)selected=(selected+1)%count;break;}
    }
    return 0;
}
