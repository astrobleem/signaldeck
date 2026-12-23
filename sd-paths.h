/* Installed names for the regular ELKS and FAT-safe EPT builds. */
#ifndef SD_PATHS_H
#define SD_PATHS_H

#ifndef SD_BIN
#define SD_BIN "/bin/"
#endif
#ifdef SD_EPT_83
#define SD_MENU_CMD "sigdeck"
#define SD_BROWSER_CMD "sdmland"
#define SD_MODULE_CMD "sdmodply"
#define SD_TANDY_CMD "tandyply"
#define SD_DEFAULT_MUSIC "/lib/sigdeck/"
#else
#define SD_MENU_CMD "signaldeck"
#define SD_BROWSER_CMD "sdmodland"
#define SD_MODULE_CMD "sdmodplay"
#define SD_TANDY_CMD "tandyplay"
#define SD_DEFAULT_MUSIC "/lib/signaldeck/"
#endif
#ifndef SD_MUSIC
#define SD_MUSIC SD_DEFAULT_MUSIC
#endif

#endif
