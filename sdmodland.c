/* Streaming text-mode Modland picker. Network names are data, not shell
 * strings; playback only starts on an explicit hardware selection. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <arpa/inet.h>

#include "sd-paths.h"
#include "sd-limits.h"
#include "sd-help.h"
#include "sd-pick.h"

#ifndef SD_MOD_HOST
#define SD_MOD_HOST "ftp.modland.com"
#endif
#ifndef SD_MOD_PORT
#define SD_MOD_PORT 80
#endif
#define MAX_FILE (512UL * 1024UL)
#define O_BINARY 0
#define VGM_ROOT "/pub/modules/Video%20Game%20Music/"
#define MOD_ROOT "/pub/modules/Protracker/"
static const char *root;
#define MOD_URL 240
#define MOD_HEADER_MAX 8192UL
#define MOD_NO_LENGTH (~0UL)
#define MOD_LIST_MAX (4UL * 1024UL * 1024UL)
#define MOD_PER_PAGE 14

enum mod_kind { MOD_SKIP, MOD_DIR, MOD_VGM, MOD_VGZ, MOD_MODULE };
struct mod_item {
    char part[MOD_URL + 1];
    enum mod_kind kind;
};

/* Avoid dynamic allocation on 8088; retain only the visible page. */
static struct mod_item mod_items[MOD_PER_PAGE];
static unsigned mod_tmp_id;
static char mod_copy_buf[1024];
static int pick_mode, picked;

static void modal_header(const char *label)
{
    if (!pick_mode || !isatty(1)) return;
    fputs("\033[0m\033[2J\033[H\033[35mSIGNAL\033[0m / \033[36mDECK\033[0m\n"
          "\033[34m+--------------------------------------------------------------------------+"
          "\033[0m\n\033[46m ", stdout);
    printf("%-72s ",label);
    fputs("\033[0m\n",stdout);
}

static void pick_track(char mode, const char *file)
{
    struct sd_pick record;
    if (!sd_track_name(file)) {
        puts("Cannot queue this filename.");
        return;
    }
    memset(&record, 0, sizeof(record));
    record.mode = mode;
    strcpy(record.name, file);
    if (write(SD_PICK_FD, &record, sizeof(record)) == sizeof(record)) {
        picked = 1;
        puts("Added to deck.");
    } else puts("Could not return track to deck.");
}

static int mod_hex(int ch)
{
    if ('0' <= ch && ch <= '9') return ch - '0';
    if ('A' <= ch && ch <= 'F') return ch - 'A' + 10;
    if ('a' <= ch && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

/* Accept a single relative path component, not complete/absolute URLs.
 * Decoding is for validation and display only, never for the request.
 * Do not let a second decode produce a path delimiter or control byte. */
static enum mod_kind mod_decode(const char *part, char *view)
{
    unsigned i = 0, j = 0, n = strlen(part);
    int ch, a, b, dir = n && part[n - 1] == '/';
    if (dir) --n;
    while (i < n) {
        ch = (unsigned char)part[i++];
        if (ch == '%') {
            if (i + 2 > n || (a = mod_hex(part[i++])) < 0 ||
                (b = mod_hex(part[i++])) < 0)
                return MOD_SKIP;
            ch = (a << 4) | b;
        } else if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                     (ch >= '0' && ch <= '9') || strchr("._-~()+!,'", ch))) {
            return MOD_SKIP;
        }
        if (ch < 32 || ch == 127 || strchr("/\\:%?#", ch))
            return MOD_SKIP;
        view[j++] = ch >= 128 ? '?' : (char)ch;
    }
    view[j] = 0;
    if (!j || !strcmp(view, ".") || !strcmp(view, ".."))
        return MOD_SKIP;
    if (dir) return MOD_DIR;
    if (j >= 4 && !strcasecmp(view + j - 4, ".vgm")) return MOD_VGM;
    if (j >= 4 && !strcasecmp(view + j - 4, ".vgz")) return MOD_VGZ;
    if (j >= 4 && !strcasecmp(view + j - 4, ".mod")) return MOD_MODULE;
    return MOD_SKIP;
}

/* The public index uses <a href="name"> on each row. Ignore annotations,
 * sorting controls, and any tags outside this narrow shape. A bounded
 * tag scanner also handles HTML where an anchor begins on a new line. */
static int mod_next(FILE *in, struct mod_item *item, char *view)
{
    static const char lead[] = "a href=";
    unsigned i, n;
    int c, quote;
    while ((c = fgetc(in)) != EOF) {
        if (c != '<') continue;
        for (i = 0; lead[i]; ++i) {
            c = fgetc(in);
            if (c == EOF || tolower((unsigned char)c) != lead[i]) break;
        }
        if (lead[i]) {
            if (c == '<') ungetc(c, in);
            continue;
        }
        quote = fgetc(in);
        if (quote != '"' && quote != '\'') continue;
        n = 0;
        while ((c = fgetc(in)) != EOF && c != quote) {
            if (n < MOD_URL + 1) {
                if (n < MOD_URL) item->part[n] = (char)c;
                ++n;
            }
            if (c == '<' || c == '\r' || c == '\n' || !c) {
                if (c == '<') ungetc(c, in);
                break;
            }
        }
        if (c != quote || !n || n > MOD_URL) continue;
        item->part[n] = 0;
        item->kind = mod_decode(item->part, view);
        if (item->kind != MOD_SKIP) return 1;
    }
    return 0;
}

static int mod_temp(char name[13])
{
    unsigned i;
    for (i = 0; i < 256; ++i) {
        int fd;
        sprintf(name, "sd%05u.tmp", mod_tmp_id++);
        fd = open(name, O_CREAT | O_EXCL | O_RDWR | O_BINARY,
                  0600);
        if (fd >= 0) return fd;
        if (errno != EEXIST) return -1;
    }
    return -1;
}

#include "modland-http.inc"

static int mod_unpack(const char *file, char plain[13])
{
    int fd, pid, waited, status;
    fd = mod_temp(plain);
    if (fd < 0) return 0;
    pid = (int)fork();
    if (!pid) {
        if (dup2(fd,1)<0) _exit(1);
        if (fd!=1) close(fd);
        execl(SD_BIN SD_VGZ_CMD, SD_VGZ_CMD, file, (char *)0);
        _exit(127);
    }
    close(fd);
    if(pid>=0) {
        do { waited=(int)waitpid(pid,&status,0); } while(waited<0 && errno==EINTR);
        if(waited==pid && WIFEXITED(status) && WEXITSTATUS(status)==0) return 1;
    }
    unlink(plain);
    return 0;
}

/* Publish only through O_EXCL so neither DOS nor a redirector can
 * replace an existing track when an auto-generated name collides. */
static int mod_publish(const char *tmp, const char *ext, char file[13])
{
    int dst = -1, src;
    unsigned i;
    int n, ok = 0;
    src = open(tmp, O_RDONLY | O_BINARY);
    if (src < 0) return 0;
    for (i = 1; i <= 999; ++i) {
        sprintf(file, "track%03u.%s", i, ext);
        dst = open(file, O_WRONLY | O_CREAT | O_EXCL | O_BINARY,
                   0600);
        if (dst >= 0 || errno != EEXIST) break;
    }
    if (dst >= 0) {
        while ((n = read(src, mod_copy_buf, sizeof(mod_copy_buf))) > 0)
            if (write(dst, mod_copy_buf, n) != n) break;
        ok = !n;
        if (close(dst) != 0) ok = 0;
        if (!ok) unlink(file);
    }
    close(src);
    return ok;
}

#include "deck-line.h"

#include "modland-play.inc"

static int mod_contains(const char *name, const char *search)
{
    unsigned len = strlen(search);
    for (; *name; ++name)
        if (!strncasecmp(name, search, len)) return 1;
    return !len;
}

static void mod_back(char *url)
{
    char *slash;
    if (strlen(url) <= strlen(root)) return;
    url[strlen(url) - 1] = 0;
    slash = strrchr(url, '/');
    slash[1] = 0;
}

static unsigned mod_page(FILE *in, const char *url, const char *filter,
                         unsigned page, int *more)
{
    struct mod_item item;
    char view[MOD_URL + 1];
    unsigned seen = 0, printed = 0, start = page * MOD_PER_PAGE;
    *more = 0;
    rewind(in);
    modal_header("BROWSE MODLAND / choose a track");
    printf("\nModland %s / %.56s\n", strcmp(root,MOD_ROOT)?"VGM":"ProTracker", url + strlen(root));
    if (*filter) printf("Filter: %.60s\n", filter);
    while (mod_next(in, &item, view)) {
        const char *label;
        if (!mod_contains(view, filter)) continue;
        if (seen++ < start) continue;
        if (printed == MOD_PER_PAGE) { *more = 1; break; }
        label = item.kind == MOD_DIR ? "/" : item.kind == MOD_VGZ ? " [VGZ]" :
                item.kind == MOD_MODULE ? " [MOD]" : " [VGM]";
        mod_items[printed++] = item;
        printf(" %2u  %.60s%s\n", printed, view, label);
    }
    if (!printed) puts("No matching folders or tracks.");
    return printed;
}

/* List only bounded current-directory files. No shell, path or network
 * access is needed; the normal validators select a compatible renderer. */
static int pick_saved(void)
{
    static char items[MOD_PER_PAGE][13];
    char input[16], *end;
    unsigned page=0, i, seen, shown;
    int more;
    long n;
    DIR *dir;
    struct dirent *entry;
    struct stat st;
    while (!picked) {
        dir=opendir(".");
        if (!dir) { puts("Cannot open saved-track directory."); return 1; }
        modal_header("SAVED TRACKS / current directory");
        shown=seen=0;
        more=0;
        while ((entry=readdir(dir)) != 0) {
            if (!sd_track_name(entry->d_name) || stat(entry->d_name,&st) ||
                !S_ISREG(st.st_mode)) continue;
            if (seen++ < (unsigned long)page*MOD_PER_PAGE) continue;
            if (shown==MOD_PER_PAGE) { more=1; break; }
            strcpy(items[shown++],entry->d_name);
        }
        closedir(dir);
        for (i=0;i<shown;++i) printf(" %2u  %s\n",i+1,items[i]);
        if (!shown) puts("No saved MOD, VGM, WAV, or MIDI tracks. Browse to download music.");
        printf("Number, Q return%s%s: ",more?", N next":"",page?", P prev":"");
        if (!sd_read_line(input,sizeof(input)) || !strcasecmp(input,"q") || !*input) break;
        if (more && !strcasecmp(input,"n") && page<65534u) { ++page; continue; }
        if (page && !strcasecmp(input,"p")) { --page; continue; }
        n=strtol(input,&end,10);
        if (*end || n<1 || (unsigned long)n>shown) continue;
        if (is_midi(items[n-1])) mod_play_midi(items[n-1]);
        else if (is_module(items[n-1])) mod_play_module(items[n-1]);
        else if (!strcasecmp(items[n-1]+strlen(items[n-1])-4,".wav")) {
            if (access(SD_BIN SD_PCM_CMD,X_OK) || access("/dev/dsp",W_OK))
                puts("PCM player or /dev/dsp is unavailable.");
            else {
                puts("S Sound Blaster (8-bit mono PCM WAV)");
                printf("Choice (Enter cancels): ");
                if (sd_read_line(input,sizeof(input)) && !strcasecmp(input,"s"))
                    pick_track('w',items[n-1]);
            }
        } else if (mod_vgm(items[n-1])) mod_play(items[n-1]);
        else puts("Not a complete VGM score.");
        if (!picked) {
            printf("Enter to return to saved tracks: ");
            if (!sd_read_line(input,sizeof(input))) break;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    char url[MOD_URL + 1], selected[MOD_URL + 1];
    char tmp[13], line[64], filter[63], *end;
    int quit = 0, more, newdir;
    unsigned page, shown;
    long n;
    FILE *listing;

    if (sd_show_help(argc, argv,
        "Browse Modland for MOD, VGM and VGZ (VGZ needs the unpacker).\n"
        "Usage: " SD_BROWSER_CMD " [--play FILE]\n"
        "Run without arguments to browse (network required), or use --play\n"
        "to choose a player for a local MOD, VGM or MID (optional MIDI helper).\n"
        "M selects MOD, V selects VGM online; no network needed for --play.\n"
        "Usually launched from the " SD_MENU_CMD " menu.\n"))
        return 0;
    if (argc==3 && !strcmp(argv[1],"--play")) {
        if (is_midi(argv[2])) {mod_play_midi(argv[2]);return 0;}
        if (is_module(argv[2])) {mod_play_module(argv[2]);return 0;}
        if (!mod_vgm(argv[2])) {
            puts("Not a complete VGM score.");
            return 1;
        }
        mod_play(argv[2]);
        return 0;
    }
    if (argc==2 && !strcmp(argv[1],"--pick-saved")) {
        pick_mode=1;
        return pick_saved();
    }
    if (argc==2 && !strcmp(argv[1],"--pick")) pick_mode=1;
    else if (argc!=1) return 1;
    root=access(SD_BIN SD_MODULE_CMD,X_OK)==0?MOD_ROOT:VGM_ROOT;
    strcpy(url,root);
    while (!quit && !picked) {
        if (mod_http(url, tmp, MOD_LIST_MAX)) {
            if (!strcmp(url, root)) return 1;
            mod_back(url);
            continue;
        }
        listing = fopen(tmp, "rb");
        if (!listing) { perror("Could not read the downloaded listing"); unlink(tmp); return 1; }
        page = 0;
        *filter = 0;
        newdir = 0;
        while (!quit && !newdir && !picked) {
            shown = mod_page(listing, url, filter, page, &more);
            printf("Number, /filter, M MOD, V VGM, B back, Q quit%s%s: ",
                   more ? ", N next" : "", page ? ", P previous" : "");
            if (!sd_read_line(line, sizeof(line)) || !strcasecmp(line, "q"))
                quit = 1;
            else if (!strcasecmp(line, "b")) {
                if (!strcmp(url, root)) quit = 1;
                else { mod_back(url); newdir = 1; }
            } else if (!strcasecmp(line,"m") || !strcasecmp(line,"v")) {
                root=tolower((unsigned char)line[0])=='m'?MOD_ROOT:VGM_ROOT;
                strcpy(url,root);
                newdir=1;
            } else if (!strcasecmp(line, "n") && more)
                ++page;
            else if (!strcasecmp(line, "p") && page)
                --page;
            else if (*line == '/') {
                strcpy(filter, line + 1);
                page = 0;
            } else {
                n = strtol(line, &end, 10);
                if (*end || n < 1 || (unsigned long)n > shown) continue;
                --n;
                if (strlen(url) + strlen(mod_items[n].part) > MOD_URL) {
                    puts("This archive path exceeds the browser limit.");
                    continue;
                }
                strcpy(selected, url);
                strcat(selected, mod_items[n].part);
                if (mod_items[n].kind == MOD_DIR) {
                    strcpy(url, selected);
                    newdir = 1;
                } else {
                    mod_download(selected, mod_items[n].kind);
                }
            }
        }
        fclose(listing);
        unlink(tmp);
    }
    return 0;
}
