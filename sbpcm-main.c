#include <stdio.h>
#include <string.h>
#include "sbpcm.h"
#include "sd-paths.h"
#include "sd-help.h"

static const char usage_text[] =
    "Play uncompressed 8-bit mono PCM WAV at 4-20 kHz through /dev/dsp.\n"
    "Usage: " SD_PCM_CMD " FILE.WAV | " SD_PCM_CMD " --live FILE.WAV | " SD_PCM_CMD " --check FILE.WAV | " SD_PCM_CMD " --test\n"
    "--live: P/Space pause or resume; +/- volume (0-100%); Q/Esc stop.\n"
    "Pause drains queued audio before retaining the next sample position.\n"
    "Controls work between DMA blocks; queued audio can delay their effect.\n"
    "--check validates and reads the WAV without opening the Sound Blaster.\n"
    "--test validates an original embedded silent WAV; no audio device access.\n";

int main(int argc, char **argv)
{
    enum sbpcm_result status;
    struct sbpcm_info w;
    int check, demo;
    unsigned long ms;
    if (sd_show_help(argc, argv, usage_text))
        return 0;
    check = argc == 3 && !strcmp(argv[1], "--check");
    demo = argc == 2 && !strcmp(argv[1], "--test");
    if (check || demo) {
        status = demo ? sbpcm_test(&w) : sbpcm_check_file(argv[2], &w);
        if (status == SBPCM_OK) {
            ms = w.samples / w.rate * 1000UL + (w.samples % w.rate) * 1000UL / w.rate;
            printf("%s: %lu Hz, %lu sample bytes, %lu ms; no device access.\n",
                   demo ? "Silent PCM diagnostic passed" : "Valid PCM WAV",
                   w.rate, w.samples, ms);
        } else
            fprintf(stderr, "%s; no device access.\n",
                    status == SBPCM_IO ? "WAV read/cleanup failed" : sbpcm_result_text(status));
        return status;
    }
    if (argc == 3 && !strcmp(argv[1], "--live") && argv[2][0] != '-') {
        status = sbpcm_play_live_file(argv[2]);
        fprintf(status == SBPCM_OK ? stdout : stderr, "%s\n", sbpcm_result_text(status));
        return status;
    }
    if (argc != 2 || !strcmp(argv[1], "--check") || !strcmp(argv[1], "--live")) {
        fputs(usage_text, stderr);
        return 2;
    }
    status = sbpcm_play_file(argv[1]);
    fprintf(status == SBPCM_OK ? stdout : stderr, "%s\n", sbpcm_result_text(status));
    return status;
}
