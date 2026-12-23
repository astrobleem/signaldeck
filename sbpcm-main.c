#include <stdio.h>
#include "sbpcm.h"
#include "sd-paths.h"
#include "sd-help.h"

static const char usage_text[] =
    "Play uncompressed 8-bit mono PCM WAV at 4-20 kHz through /dev/dsp.\n"
    "Usage: " SD_PCM_CMD " FILE.WAV (ELKS Sound Blaster PCM driver)\n";

int main(int argc, char **argv)
{
    enum sbpcm_result status;
    if (sd_show_help(argc, argv, usage_text))
        return 0;
    if (argc != 2) {
        fputs(usage_text, stderr);
        return 2;
    }
    status = sbpcm_play_file(argv[1]);
    fprintf(status == SBPCM_OK ? stdout : stderr, "%s\n", sbpcm_result_text(status));
    return status;
}
