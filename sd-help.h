/* Print explicit help before opening files, networking, or sound hardware. */
#ifndef SD_HELP_H
#define SD_HELP_H

#include <stdio.h>
#include <string.h>

static int sd_show_help(int argc, char **argv, const char *usage)
{
    if (argc != 2 || strcmp(argv[1], "--help"))
        return 0;
    fputs(usage, stdout);
    return 1;
}

#endif
