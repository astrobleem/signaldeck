/* Installed names for regular, legacy EPT, and descriptive EPT builds. */
#ifndef SD_PATHS_H
#define SD_PATHS_H

#ifndef SD_BIN
#define SD_BIN "/bin/"
#endif
#if defined(SD_EPT_NAMES)
#define SD_MENU_CMD "sigdeck"
#define SD_BROWSER_CMD "modbrows"
#define SD_VGZ_CMD "unvgz"
#define SD_SPEAKER_CMD "playpc"
#define SD_MODULE_CMD "playmod"
#define SD_VGM_CMD "playvgm"
#define SD_PCM_CMD "playpcm"
#define SD_OPL_CMD "playopl2"
#define SD_PC98_CMD "play26k"
#define SD_TANDY_CMD "playtand"
#define SD_MIDI_CMD "playmidi"
#define SD_DEFAULT_MUSIC "/lib/sigdeck/"
#else
#ifdef SD_EPT_83
#define SD_MENU_CMD "sigdeck"
#define SD_BROWSER_CMD "sdmland"
#define SD_MODULE_CMD "sdmodply"
#define SD_TANDY_CMD "tandyply"
#define SD_MIDI_CMD "midiplay"
#define SD_DEFAULT_MUSIC "/lib/sigdeck/"
#else
#define SD_MENU_CMD "signaldeck"
#define SD_BROWSER_CMD "sdmodland"
#define SD_MODULE_CMD "sdmodplay"
#define SD_TANDY_CMD "tandyplay"
#define SD_MIDI_CMD "midiplay"
#define SD_DEFAULT_MUSIC "/lib/signaldeck/"
#endif
#define SD_VGZ_CMD "sdunvgz"
#define SD_SPEAKER_CMD "sdpcspk"
#define SD_VGM_CMD "elksvgm"
#define SD_PCM_CMD "sbpcm"
#define SD_OPL_CMD "opl2play"
#define SD_PC98_CMD "26kplay"
#endif
#define SD_GUS_CMD "playgus"
#define SD_TWIN_CMD "playtwin"
#ifndef SD_MUSIC
#define SD_MUSIC SD_DEFAULT_MUSIC
#endif

#endif
