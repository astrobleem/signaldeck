#ifndef SBPCM_H
#define SBPCM_H

enum sbpcm_result {
    SBPCM_OK = 0,
    SBPCM_CANCELED,
    SBPCM_FILE,
    SBPCM_FORMAT,
    SBPCM_DEVICE,
    SBPCM_CONFIG,
    SBPCM_IO,
    SBPCM_TTY
};

struct sbpcm_info {
    unsigned long rate, samples;
};

/* Device-free decoding and complete input read. */
enum sbpcm_result sbpcm_check_file(const char *path, struct sbpcm_info *info);
enum sbpcm_result sbpcm_test(struct sbpcm_info *info);

/* Runs in a playback child or standalone. SIGINT/SIGTERM cancel and halt. */
enum sbpcm_result sbpcm_play_file(const char *path);
/* Explicit foreground terminal mode: drain at pause, never skip unread PCM. */
enum sbpcm_result sbpcm_play_live_file(const char *path);
const char *sbpcm_result_text(enum sbpcm_result result);

#endif
