/* Private IPC between the deck and its modal browser. Never a shell command. */
#ifndef SD_PICK_H
#define SD_PICK_H
#include <string.h>
#define SD_PICK_FD 3
struct sd_pick {
    char mode;
    char name[13];
};

/* A single relative FAT-safe filename, [1..8].[MOD/VGM/WAV/MID]. */
static int sd_track_name(const char *s)
{
    unsigned n = 0;
    while (n < 8 && s[n] && s[n] != '.') {
        const char c = s[n++];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
    }
    if (!n || s[n] != '.' || strlen(s + n) != 4)
        return 0;
    return !strcasecmp(s+n, ".mod") || !strcasecmp(s+n, ".vgm") ||
           !strcasecmp(s+n, ".wav") || !strcasecmp(s+n, ".mid");
}
#endif
