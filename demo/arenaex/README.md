# Project Arena — twin PSG demo

A six-minute (5:59.56) transcription of the Project Arena background track for
the Tandy 1000 EX's onboard SN76489-compatible PSG at C0h and a second PSG
enabled on PicoMEM at 2C0h. Tested by Chad on his physical Tandy 1000 EX:
the track played and sounded good.

On your Tandy, boot real-mode ELKS with both PSGs enabled. Download these
three files into the same directory:

- [arenaex.vgm](arenaex.vgm) — the exact 320,558-byte dual-PSG score.
- [playtwin](playtwin) — the matching 8088-compatible SignalDeck helper.
- [play](play) — optional short launcher.

Transfer in binary mode. From the directory on ELKS:

```sh
chmod +x playtwin
sh play check
sh play
```

Ctrl+C stops playback and mutes both chips. Direct playback is also possible
with `./playtwin --tandy-ex --psg2 2c0 arenaex.vgm`.

This is a separate playable demo, not part of the v0.1.0 EPT package. It
uses the dedicated dual-PSG helper; the ordinary single-PSG player cannot
play the second chip. No PCM, DAC or PC speaker is required. The helper
uses a 200 KiB cache when available and falls back to disk streaming.
Source is in [src/](src/), with `make -C src ELKS=/path/to/elks` for
the ia16-elf-gcc toolchain.
