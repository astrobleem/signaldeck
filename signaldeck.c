/* SignalDeck's text-mode entry point; UI never requires helper commands. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include "sd-paths.h"
#include "sd-help.h"

#define ONLINE SD_BIN SD_BROWSER_CMD
#define PLAYER SD_BIN SD_VGM_CMD
#define LOCAL SD_BIN "decklocal"
#define CATALOG SD_MUSIC "local.tsv"
#ifdef SD_CARD_FM
#define CARD_ONLINE "/root/decknet"
#define CARD_FM "/root/yardlight.vgm"
#endif
#define SBMODULE "/root/sb220.kmc"

static int run(const char *cmd, const char *a, const char *b, const char *c)
{
    int pid=(int)fork(), got, status=0;
    if (pid<0) {
        puts("Could not start playback or browsing.");
        return 1;
    }
    if (!pid) {
        execl(cmd,cmd,a,b,c,(char *)0);
        static const char msg[]="This feature is not available on this image.\n";
        write(2,msg,sizeof(msg)-1);
        _exit(1);
    }
    do { got=(int)waitpid(pid,&status,0); } while (got<0 && errno==EINTR);
    return got<0 || status!=0;
}

static int yes_file(const char *s, int x)
{
    struct stat st;
    return !stat(s,&st) && S_ISREG(st.st_mode) && (!x || !access(s,X_OK));
}

#include "deck-line.h"

static int contains(const char *s,const char *word)
{
    unsigned n;
    if (!*word) return 1;
    for (;*s;++s) {
        for(n=0;word[n] && s[n] &&
            tolower((unsigned char)word[n])==tolower((unsigned char)s[n]);++n)
            ;
        if(!word[n]) return 1;
    }
    return 0;
}

static int music_exists(const char *file)
{
    char path[96];
    if (!*file || strlen(file)+sizeof(SD_MUSIC)>sizeof(path) ||
        strchr(file,'/') || strchr(file,'\\') || !strcmp(file,"..") ||
        !strcmp(file,".")) return 0;
    strcpy(path,SD_MUSIC);
    strcat(path,file);
    return yes_file(path,0);
}

static int catalog(const char *query,const char *id,int show)
{
    char row[256],*f[5],*n;
    unsigned i;
    int count=0;
    FILE *fp=fopen(CATALOG,"r");
    if (!fp) return 0;
    while (fgets(row,sizeof(row),fp)) {
        n=strchr(row,'\n');
        if (!n) {
            int c;
            while ((c=fgetc(fp))!=EOF && c!='\n') ;
            continue;
        }
        *n=0;
        if(n>row && n[-1]=='\r') n[-1]=0;
        f[0]=row;
        for(i=1;i<5;i++) {
            n=strchr(f[i-1],'\t');
            if(!n) break;
            *n=0;
            f[i]=n+1;
        }
        if(i<4 || strchr(f[i-1],'\t') || !*f[0] || !*f[1] ||
           (!strcmp(f[0],"sweetmix") || !strcmp(f[0],"sweetpsg") || !strcmp(f[0],"sweetpsg2")) || !music_exists(f[3]) ||
           (i==5 && *f[4] && !music_exists(f[4])))
            continue;
        if(id && strcmp(id,f[0])) continue;
        if(!contains(f[0],query) && !contains(f[1],query) && !contains(f[2],query))
            continue;
        if(show) printf("  %s  %s (%s)\n",f[0],f[1],f[2]);
        ++count;
    }
    fclose(fp);
    return count;
}

static int browse(void)
{
    if (yes_file(ONLINE,1)) {
#ifdef SD_CARD_FM
        if (yes_file(CARD_ONLINE,1) && run("/bin/sh",CARD_ONLINE,0,0))
            return 1;
#endif
        return run(ONLINE,0,0,0);
    }
    puts("Online browsing is not installed on this image.");
    return 1;
}

static int is_download(const char *id)
{
    return strlen(id)==12 && !memcmp(id,"track",5) &&
           isdigit((unsigned char)id[5]) && isdigit((unsigned char)id[6]) &&
           isdigit((unsigned char)id[7]) && (!strcasecmp(id+8,".vgm") || !strcasecmp(id+8,".mod"));
}

static int play(const char *id)
{
    if ((is_download(id) || (strlen(id)>4 && !strcasecmp(id+strlen(id)-4,".mid") && !strchr(id,'/') && !strchr(id,'\\'))) && yes_file(ONLINE,1) && yes_file(id,0))
        return run(ONLINE,"--play",id,0);
    if (yes_file(LOCAL,1) && catalog("",id,0))
        return run(LOCAL,"play",id,0);
    puts("That song is not in this library.");
    return 1;
}

int main(int argc,char **argv)
{
    char input[80];
    int local, online, text_mode=0;
#ifdef SD_CARD_FM
    int card_fm;
#endif
    if (sd_show_help(argc, argv,
        "SignalDeck: Browse Modland for MOD, VGM and VGZ music.\n"
        "Usage: " SD_MENU_CMD " [--text | browse | play TRACK | library | find WORD]\n"
        "Start with no arguments for the full-screen deck: B Browse, L Saved.\n"
        "L lists 8.3 MOD, VGM, WAV and MID files in the current directory.\n"
        "Enter plays the queued track; S stops. MIDI needs an optional helper.\n"
        "Optional MIDI helpers: " SD_MIDI_CMD " and " SD_GUS_CMD ". Core EPT omits both.\n"
        "--text uses the original lightweight menu (also used without a tty).\n"
        "SignalDeck selects its installed playback helpers for you.\n"))
        return 0;
    if (argc == 2 && !strcmp(argv[1], "--text")) {
        text_mode = 1;
        argc = 1;
    }
    if (argc == 1 && !text_mode && isatty(0) && isatty(1) && yes_file(PLAYER,1)) {
        execl(PLAYER, PLAYER, "--library", (char *)0);
        puts("Full-screen deck unavailable; using the text menu.");
    }
    local=yes_file(LOCAL,1) && catalog("",0,0);
    online=yes_file(ONLINE,1);
#ifdef SD_CARD_FM
    card_fm=online && yes_file(CARD_FM,0) && yes_file(SD_BIN SD_OPL_CMD,1);
#endif
    if(argc>1) {
        if (!strcmp(argv[1],"browse")) return browse();
        if (!strcmp(argv[1],"library")) return !catalog("",0,1);
        if (!strcmp(argv[1],"find") && argc==3) return !catalog(argv[2],0,1);
        if (!strcmp(argv[1],"play") && argc==3) {
            /* Keep the old audio-check aliases working, but leave them off the menu. */
            if (!strcmp(argv[2],"spring") && yes_file(SBMODULE,0) &&
                yes_file(SD_BIN "deckpcm",1) && music_exists("spring.wav")) {
                if(run(SD_BIN "kmodctl","ensure",SBMODULE,0)) return 1;
                return run(SD_BIN "deckpcm","--deck","--sb-pcm", SD_MUSIC "spring.wav");
            }
            return play(argv[2]);
        }
        if (!strcmp(argv[1],"fm") && argc==3 && !strcmp(argv[2],"spring") &&
            yes_file(SD_BIN "oplplay",1) && music_exists("springfm.vgm"))
            return run(SD_BIN "oplplay","--adlib-388",SD_MUSIC "springfm.vgm",0);
        if (!strcmp(argv[1],"speaker") && music_exists("SPRINGC.PCS") && yes_file(PLAYER,1))
            return run(PLAYER,"--deck","--pc-speaker",SD_MUSIC "SPRINGC.PCS");
        puts("Run " SD_MENU_CMD " to open the music menu.");
        return 1;
    }
    for (;;) {
        puts("\nSignalDeck");
        if (online) puts("  B  Browse online tracks\n  P  Play a saved track");
#ifdef SD_CARD_FM
        if (card_fm) puts("  D  Yard Light (offline FM demo)");
#endif
        if (local) puts("  L  List bundled songs\n  F  Find bundled songs");
        if (!online && !local) puts("  No music sources are installed.");
        puts("  Q  Quit");
        printf("Choose: ");
        if (!sd_read_line(input,sizeof(input))) return 0;
        switch (tolower((unsigned char)*input)) {
        case 'b': browse(); break;
        case 'p':
            printf("Saved track filename (Enter goes back): ");
            if(!sd_read_line(input,sizeof(input))) return 0;
            if(*input) play(input);
            break;
#ifdef SD_CARD_FM
        case 'd':
            if (card_fm) run(ONLINE,"--play",CARD_FM,0);
            break;
#endif
        case 'l':
        case 'f':
            if (!local) { puts("No bundled songs are installed."); break; }
            if (tolower((unsigned char)*input)=='f') {
                printf("Search: ");
                if (!sd_read_line(input,sizeof(input))) return 0;
            } else *input=0;
            if (!catalog(input,0,1)) { puts("No matches."); break; }
            printf("Choose a song by its code (Enter goes back): ");
            if (!sd_read_line(input,sizeof(input))) return 0;
            if (*input) play(input);
            break;
        case 'q': return 0;
        case 0: break;
        default: puts("Choose a letter from the menu.");
        }
    }
}
