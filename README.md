# Signal Deck for ELKS

Browse tracker music online and play MOD, MIDI and retro game VGM files on a real
16-bit PC. The full-screen, keyboard-driven deck opens directly from the
ELKS text console. Browse tracks, save them locally, build a play queue and
play music on your installed sound hardware without a graphical desktop or
web browser.

![SignalDeck main dashboard on ELKS with an empty queue and no audio hardware selected](screenshots/deck-elks.png)

## MIDI playback

SignalDeck can browse local FAT-safe `.MID` files and play them through the
Tandy EX/HX’s three PSG tone voices and noise channel. In the full-screen
deck press **L** (Saved), select a MIDI, then choose **T** (Default) or
**C** (Chamber). Enter plays; S stops and mutes, P/N changes tracks.
The renderer reuses the original [Tandy Winamp](https://github.com/astrobleem/oemsound-tandy)
streaming MIDI parser, instrument envelopes and voice allocator. It handles
SMF format 0/1, PPQN tempo changes, running status, program changes, sustain,
volume, expression, modulation and pitch bend. Unsupported messages and
percussion outside the original PSG range are skipped; low notes are octave-folded.
A three-voice chip is not a General MIDI sample bank. The file is read directly
with bounded track windows and an optional far-memory cache. No conversion step.

For a manual build, install the `playmidi` helper alongside `sigdeck`,
`playvgm` and `modbrows` (standard non-EPT name: `midiplay`).

```sh
playmidi --check arena.mid
playmidi --tandy-ex arena.mid
playmidi --tandy-ex --chamber side.mid
```

The check validates the complete file and models the PSG renderer without
port access. Playback requires real-mode IBM PC ELKS and a matching Tandy BIOS
signature. The supported bound is 1 MiB, 16 tracks, 65,000 events and ten minutes.

### PC-98 26K MIDI

On real-mode PC-98 ELKS, the MIDI chooser offers **P** for an idle
reset-default PC-9801-26/K (YM2203) at 188h/18Ah. It uses three FM tone
channels and three SSG channels; percussion shares the single SSG noise
generator and occupies one of those SSG channels. GM family timbres are
approximations, not samples. The six meters show keyed FM operators and
programmed SSG levels, not measured audio.

```sh
playmidi --check --pc98-26k side.mid
playmidi --pc98-26k side.mid
```

The check models the renderer without touching hardware. Ordinary IBM PC
ELKS refuses 26K playback, and a responding port is not sound-card detection.

### Sound Blaster / AdLib FM

Select **F** for a saved MIDI track to use an idle OPL2-compatible interface
at port 388h (including OPL3 in its backward-compatible mode). The same
streaming parser and clock drive up to nine simultaneous FM voices.
The three dashboard meters show keyed voice counts, not measured audio levels.

```sh
playmidi --check --adlib-388 arena.mid
playmidi --adlib-388 side.mid
```

FM timbres approximate the 16 General MIDI program families and percussion
with two-operator instruments; this is not a sampled General MIDI bank.
Volume, expression, sustain, modulation and default-range pitch bend are
supported; audio is mono. Bank selection, pan, effects, aftertouch and RPN /
NRPN are not modeled. Notes outside the chip's range are octave-folded.
The oldest pedal-held voice, then the oldest active voice, is replaced when
all nine voices are occupied. Stop, end-of-file and errors mute both
operators of all voices.

An idle FM interface must be explicitly selected; a responding port is not
proof that a sound card is present. Use real-mode IBM PC ELKS. A Sound Blaster
DSP-only configuration, including a PicoGUS in GUS mode, cannot provide FM at
388h. This backend is distinct from MOD/PCM and does not require /dev/dsp.
### Gravis UltraSound / PicoGUS

Select **G** when a matching local bank exists (for example, `side.mid` and
`side.gfb`). The native GF1 player uses up to 20 sample voices at roughly
30.9 kHz, with a 128 KiB bank limit and a reversible memory probe at base 240h. It supports
velocity layers, looping samples, volume, expression, sustain and pitch bend.
Its dashboard meter counts active voices, not audio level.

```sh
playgus --check side.mid side.gfb
playgus side.mid side.gfb
```

Use a bank prepared for that MIDI file from a SoundFont you have access to.
The optional host-side `tools/guspack.py` can prepare a compact bank; it requires
Python with `mido` and `sf2utils` on the development computer, not ELKS.
GF1 extended registers use 342h through 347h: do not run the player if
another device overlaps these ports (for example PicoMEM NE2000 at 340h).
No SoundFont or general-purpose sample bank is included. The helper rejects
unsupported or oversized banks before playback. Native ELKS/QEMU playback
and stop were tested; physical GF1/PicoGUS MIDI testing is pending.

For direct terminal playback in a build from this source, use
`playgus --live file.mid file.gfb`. **+/-** changes the master volume
from 0 to 100 percent without changing MIDI controls, and **Q/Esc** stops
cleanly. Volume zero mutes the voices while the score continues; GF1
live controls do not offer cursor-preserving pause/resume. The ordinary
`playgus file.mid file.gfb` command retains its existing behavior.
These controls were exercised with QEMU's virtual GUS, not physical hardware.

SignalDeck [v0.2.3](https://github.com/astrobleem/signaldeck/releases/tag/v0.2.3)
adds optional EMS source caching for MOD playback, retaining v0.2.2's
twin-PSG VGM helper and the existing playback modes. The hosted EPT package
is built separately; check `ept list` for its available stable version.
Check `playmidi --help`, `playpcm --help`, `playgus --help` and
`playtwin --help` on ELKS when the matching helper is installed.

## Install with EPT

The [sigdeck recipe](https://github.com/sammothxc/ept/blob/main/recipes/sigdeck.pkg)
has merged into the official [EPT repository](https://ept-repo.com/). The package
name is now `sigdeck`. With ELKS networking running, check the hosted catalog
using either full or tiny EPT:

```sh
ept list
```

Install and launch the available stable package:

```sh
ept install sigdeck
sigdeck
```

The full EPT client also supports `ept search sigdeck`. If a nightly build is
available, use `ept install -n sigdeck` with full EPT for development testing. Existing `signaldeck` installations should keep their packages and user
music until the rename/upgrade path is verified against the hosted repository.
Do not remove `tplay` as part of this recipe update.

## Playable demo: Project Arena on twin PSG

[Try the six-minute Tandy 1000 EX + PicoMEM demo](demo/arenaex/README.md), with
the VGM and dedicated 8088 player. Tested on physical hardware; separate from
the EPT package.

## Play your first track

1. Run `sigdeck` to open the full-screen deck. Press **B** to browse
   Modland, or **L** to choose a saved track from the current directory.
2. In the browser, enter a number to open a folder or select a compatible
   four-channel MOD. Use `/word` to filter the list. **V/M** switch VGM/MOD.
3. Confirm the download with **Y**. Choose the offered playback device;
   **S** queues a compatible MOD for Sound Blaster or PicoGUS in Sound Blaster
   mode. Enter at this device prompt keeps the file without queueing it.
4. The selected track returns to the same deck and joins its play queue.
   Press **Enter** to play, **S** to stop, **P/N** to select the previous/next
   track, **A** to cycle play-through behavior, or **Q** to quit.
   **Q** in the browser or saved picker returns to the deck without changing the queue.

**Browse and save a MOD** (native ELKS capture with an isolated test catalog):

![SignalDeck browser with a selected test MOD saved and ready to queue](screenshots/modland-elks.png)

**Return to the same deck with Sound Blaster selected** (a separate native
ELKS run with emulated Sound Blaster; the four-channel MOD played to completion):

![SignalDeck full-screen MOD deck and play queue](screenshots/mod-play-elks.png)

The same dashboard changes its header and activity display with the selected
player. No audio device is assumed at startup. PCM, MOD and OPL2 currently
have no live activity bars or clock in the deck; the PC-98 and Tandy views
retain their actual chip meters, and PC speaker shows its selected source voice.
The queue holds up to 32 file/device entries during a session.
See the same mixed queue with [PC speaker selected](screenshots/deck-spkr.png) or
[PC-98 selected](screenshots/deck-pc98.png); selecting a mode is not proof that
its hardware exists on the guest.

For scripts, redirected output, or a lightweight text-only fallback use
`sigdeck --text` (the original menu, with **P** for a saved filename). The
legacy `sigdeck browse` and `sigdeck play TRACK` commands remain available.

A compatible MOD is mixed directly on your PC; no WAV conversion is needed.
Press **V** in the browser for supported VGM/VGZ game music, then select
an offered compatible playback device and return to the queue. Hardware and
format limits are described below.

## One frontend, separate helpers

Start **`sigdeck`**. It is the frontend for browsing, saving and playing music;
you do not need to remember or run the separate hardware players. The menu
chooses the appropriate installed helper for the selected track and playback
device. In an interactive terminal the full-screen deck is the default.
Each command also accepts **`--help`** to describe its purpose and usage.

The descriptive EPT build uses the first column. Older installations may use
the second column. Run `sigdeck` with either profile. The original EPT recipe
only installs the first ten commands.

| Current EPT command | Previous EPT name | What it does |
| --- | --- | --- |
| `sigdeck` | `sigdeck` | Main full-screen deck with browse, saved tracks and play queue |
| `modbrows` | `sdmland` | Browse and download compatible MOD and VGM/VGZ files from Modland |
| `playmod` | `sdmodply` | Mix four-channel ProTracker MOD music in real time to Sound Blaster PCM |
| `playvgm` | `elksvgm` | Full-screen library/queue, VGM playback, and hardware-specific deck |
| `playopl2` | `opl2play` | Play compatible AdLib/Sound Blaster OPL2 FM scores |
| `play26k` | `26kplay` | Play compatible PC-98 26/K FM and SSG scores |
| `playtand` | `tandyply` | Play compatible Tandy PSG scores |
| `playpcm` | `sbpcm` | Play supported uncompressed mono WAV audio through ELKS PCM |
| `playpc` | `sdpcspk` | Play a single-voice PC-speaker reduction of supported PSG scores |
| `unvgz` | `sdunvgz` | Unpack compressed VGM files; the browser invokes this automatically |
| `playmidi` | `midiplay` | Play MIDI through Tandy PSG or OPL2 FM |
| `playgus` | `playgus` | Play MIDI through GF1 with a matching local sample bank |

For example, `sigdeck --help` explains the frontend; `playmod --help`
explains supported MOD playback options in the renamed profile. The source profiles build the same helpers under their respective names,
including the optional `modems` and `playtwin` binaries.
The source includes uncompressed reference pages in `man/`. The docs-only
EPT recipe update installs `/lib/man1/sigdeck.1`. Use `man sigdeck`.
Once the MIDI package is qualified, `man playmidi` and `man playgus` will
cover the additional helpers. To add an
optional local catalog, create `/lib/sigdeck`.

## Build from source (optional)

EPT users do not need the toolchain. For a manual build use the
[ELKS](https://github.com/ghaerr/elks) ia16-elf compiler and `elf2elks`.
The regular build and the older EPT build retain their existing names.

```sh
make ELKS=/path/to/elks EPT_83=2      # renamed commands in eptnames/
make ELKS=/path/to/elks EPT_83=1      # previous EPT names in ept83/
make ELKS=/path/to/elks               # traditional manual names
```

When copying a build manually, install the executables from the **same**
profile in `/bin`; do not mix names from different profiles. Start
`sigdeck` for either FAT-safe build or `signaldeck` for the traditional
manual build.

## Formats and hardware

The browser uses plain HTTP over your existing ELKS network. It opens the
ProTracker catalog when the MOD player is installed. **V/M** switch between
VGM and MOD, **N/P** page the list, and **B/Q** go back or quit. Saved tracks
use names such as `track001.mod` and `track001.vgm`.

The four-channel MOD player mixes the original samples live through ELKS
`/dev/dsp` (8-bit mono, about 11 kHz). No pre-rendering or WAV conversion.
Use a Sound Blaster PCM-enabled ELKS kernel. PicoGUS must be in Sound Blaster
mode with matching port, IRQ and DMA settings.

On real-mode ELKS with the supported `/dev/ems` storage device and sufficient
free contiguous EMS pages, `playmod --sbems FILE.MOD` uses the separate
`modems` helper. It copies and verifies the original source file, closes
the disk file before opening PCM, then mixes live from EMS. It does not
pre-render audio. Set `SD_MOD_EMS=1` in the environment before launching
SignalDeck to use this mode for ordinary MOD selections. Unset it or set it
to `0` to retain the normal disk-based player. Explicit EMS selection refuses
before audio if the helper or cache is unavailable; it never silently falls
back to disk streaming. The EMS helper retains its 270-second playback
guard. This mode was tested through a complete MOD on a real CompuADD with
PicoMEM and PicoGUS; it is not a general fix for BIOS disk/audio contention.

The browser and mixer accept four-channel ProTracker files up to 2,163,710
bytes (128 patterns and 31 samples of at most 65,534 bytes each).
The mixer keeps one pattern and a 1 KiB window per voice in memory,
regardless of file size. It supports slides, arpeggio, vibrato, volume,
tempo, jumps, loops and sample offsets. It omits uncommon effects such as
sample mutation and filter control. Playback lasts up to ten minutes.
Press S to stop in the deck or Ctrl+C when running the player directly.
XM, S3M and other module formats are not supported.

For VGM, VGZ unpacks on the machine and the deck offers only installed
compatible playback modes. The PC speaker is a one-voice, tones-only
fallback for supported single PSG scores that drops other voices and noise.

The hardware-music deck is an 80×25 keyboard player for real-mode ELKS.
The PC-98 and Tandy
screens show actual key/volume state sent to the selected chip, not a
spectrum or an estimate of sound pressure. On the direct PC-98 and
Tandy screens the meters repaint about ten times a second, redraw only
the cells that changed, and briefly hold a peak marker that also catches
key-ons and volume blips between repaints. A due chip write always goes
before the display, which only uses spare time between writes. The two Sound Blaster paths
are separate: digital PCM through ELKS or melodic OPL2 at port 388h.

## Screenshots

Captured in DOSBox-X running ELKS with non-musical chip test signals.

**PC-98 / 26/K FM + SSG**

![Signal Deck playing on an emulated PC-98 with FM and SSG activity bars](screenshots/pc98-fm-ssg.png)

**Tandy 1000 / SN76489 PSG**

![Signal Deck playing on an emulated Tandy with tone and noise volume bars](screenshots/tandy-psg.png)

## Advanced: direct hardware-music deck

Most users should start the frontend instead. For direct CLI use, the
examples below use `playvgm` in the renamed profile. Substitute `elksvgm`
if you use the previous EPT or traditional manual build. Make sure the
other executables from that same build are installed in `/bin` and the
tracks are accessible. Run from an ANSI-enabled 80×25 console:

```sh
playvgm --deck --pc98-26ks track1.vgm track2.vgm
playvgm --deck --pc98-26k track.vgm
playvgm --deck --pc98-stream track1.vgm --percussion track1.cue track2.vgm
playvgm --deck --tandy-ex track.vgm
playvgm --deck --tandy-stream long1.vgm long2.vgm
playvgm --deck --sb-pcm track1.wav track2.wav
playvgm --deck --adlib-388 track.vgm
```

Use the hardware mode that matches the installed, idle device. File
case should match the names on the guest filesystem. Press **Enter**
to play the selected track from the start, **S** to stop, **P/N** to
switch tracks, and **Q** to quit. Switching during playback stops the
current track and starts the newly selected track.

**A** cycles what happens when a track ends: **Once** (stop; the
default), **Next** (play the next track, stopping after the last) or
**All** (repeat the queue). In Next and All a looping score plays its
loop body `N` times (`--deck --loops N`, default 2) and fades out over
the last five seconds before the deck moves on; in Once, streamed
scores loop until Stop and direct scores play once. The fade lowers PSG
levels, YM2203 carrier levels and SSG fixed levels; an SSG voice on the
hardware envelope drops out half way through the fade.

- **PC-9801-26/K** at I/O 188h (`No 26/K at 188h` means nothing
  answered there; in DOSBox-X set `pc-98 fm board io port=0x188`, whose
  default is 0x88): raw, single YM2203 stream at 3.9936 MHz. Use
  `--pc98-26ks` for FM and fixed-volume SSG tone/noise, or
  `--pc98-26k` for FM only. FM-only tracks work in either queue. The
  SSG mode preserves GPIO direction, does not touch GPIO data ports,
  and refuses timer or hardware-envelope commands. It requires successful
  SSG readback before playback.
- **Tandy 1000 EX**: raw single-chip SN76489-style PSG stream at 3.579545 MHz.
- **Sound Blaster PCM**: uncompressed 8-bit unsigned mono WAV, 4–20 kHz,
  through a working ELKS `/dev/dsp`. Use a kernel with its Sound Blaster PCM driver.
  For direct terminal playback, `playpcm --live file.wav` enables **P/Space**
  to pause or resume, **+/-** for 0–100 percent volume, and **Q/Esc** to stop.
  Pause first drains the accepted DMA blocks, retaining the next unread
  sample; queued audio can delay control response. Volume affects later
  submitted samples, and stop may discard queued audio. The ordinary
  `playpcm file.wav` command is unchanged. These controls were tested with
  QEMU's virtual Sound Blaster, not physical hardware.
- **AdLib / Sound Blaster OPL2**: raw single YM3812 stream at
  3.579545 MHz and a confirmed idle OPL2-compatible interface at 388h;
  melodic and rhythm-mode playback, without OPL3 or CSM. This is not a PCM mode.

The ordinary VGM modes have an 8 KiB and two-minute limit. OPL2 instead
streams up to 512 KiB within the same two-minute limit. No helper directly plays
VGZ, data blocks or multi-chip scores. Both `--pc98-stream` and
`--tandy-stream` can replay loops. PCM streams up to ten minutes.
Both streaming VGM views show live meters and a clock reported by their
helpers. The delegated PCM and OPL2 views omit the meters and clock.
The deck does not pause, seek, mute individual channels or fade.

### Tandy streaming

`--tandy-stream` runs the Tandy helper (`playtand` in the renamed profile) for scores beyond the direct
player's 8 KiB and two minutes: raw single-chip SN76489-family VGM at
3.579545 MHz with the Tandy noise shape (feedback 0x0006, 15-bit shift
register, no flags), up to 512 KiB and ten minutes, on a Tandy 1000 EX.
It shares the PC-98 helper's streaming core: a full validating walk before any
port write, a GD3 tag validated and skipped, the loop point replayed until
Stop or Next, live meters and clock, and all four channels muted on exit.
Only `0x50` PSG writes are accepted; a data byte must follow a tone
latch. Game Gear stereo, other chips, other clocks and the Sega or BBC
noise shapes are refused. If the first PSG byte after the loop point is a
data byte whose latch differs at the end of the song, the track plays
once instead of looping. `playtand --check FILE.VGM` (or the corresponding existing helper name) validates without
hardware access.

For a dual-PSG score with a sampled backing track, render the mix on a
host to 8-bit unsigned mono WAV at 4–20 kHz,
then use `playvgm --deck --sb-pcm mix.wav` with Sound Blaster PCM.

`tests/signal_breaker.vgm` is the 44.8 s YM2203 test score for `--pc98-stream` (loops at 6.4 s).
`tests/signal_breaker.py` regenerates it and `tests/signal_breaker.s98` byte for byte.

### Optional 26K streaming and beeper cues

`--pc98-stream` is a separate real-mode PC-98 mode behind the PC-98 helper (`play26k` in the renamed profile).
It accepts bounded raw single-YM2203 VGM with a 128-byte header
(256 KiB/600 s max), using an idle reset-default 26/K board. It accepts
3.9936 MHz and 4 MHz scores; playing the latter on a 26/K lowers pitch
about 0.16%. Stock `--pc98-26ks` is unchanged.

Beyond the direct player's FM and fixed-volume SSG writes, the helper
accepts exactly these YM2203 writes: `0x27 = 0x40` (FM3 special mode,
timers left stopped), `0x2D = 0x00` (the reset-default prescaler), the
FM3 slot frequencies `0xA8–0xAA`/`0xAC–0xAE`, and the SSG hardware
envelope (`0x0B`/`0x0C` period, `0x0D` shape 0–15, level `0x10` in
`0x08–0x0A`). Timer values and timer/IRQ bits in `0x27`, `0x2E`/`0x2F`,
the SSG I/O ports `0x0E`/`0x0F` and every other register are refused
before any hardware write. A GD3 tag is validated (`Gd3 ` v1.00, exact
length, eleven terminated strings) and skipped, never displayed. The
header's AY8910 flag byte `0x7A` may be 0 or 1; a real chip ignores it.

A track with a VGM loop point replays from it until Stop or Next, on
the same absolute schedule. Tracks paired with a cue play once, since a
cue covers a single pass, as do tracks whose header loop length does not
match the score. On exit the helper mutes FM and SSG, then
returns FM3 mode, SSG-EG and the SSG envelope registers it changed to
their reset or read-back values, so the next track does not inherit them.
While the helper validates a score it also copies it to far memory when
ELKS can spare the space, so playback and loop replays never wait on the
disk; otherwise it streams from the file as before. The validating pass
still reads the whole file before the first note, so a large score on a
floppy takes a few seconds to start.
`play26k --check FILE.VGM [FILE.CUE]` (or the corresponding existing helper name) runs the same preflight with no
hardware access.

Under the deck, the helper reports its position, the pass length and the
level per channel about ten times a second over a pipe on fd 3, only in
spare time before its next chip write, and drops a report rather than
wait. SSG voices in hardware-envelope mode show `E`; such a voice sounds
even with tone and noise off. Run on its own, the helper reports nothing.

`--percussion FILE.CUE` applies only to the immediately preceding VGM.
The queue shows `+` beside these tracks. A cue must be authored for that
exact track; the helper checks the duration, and you choose which cue
to pair with each file. It adds pitched kick and snare pulses through the PC-98
built-in speaker, not sample playback. Without an explicit cue, this
mode does not touch the beeper. The optional overlay expects an idle,
reset-default speaker and can refuse an incompatible state. The beeper
is a shared device; do not use another beeper program at the same time.
Playback cleanup gates the speaker off and restores the standard
2 kHz PIT pitch, not a previously programmed custom divider. Use
`pcspeaker=true` in DOSBox-X and set a modest speaker mix, such as
`mixer spkr 18 /noshow` before boot. Full-volume speaker plus 26K can
clip in the emulator's mix. A WAV or a sample ROM is not a cue file.

Timing: the direct player and both streaming helpers schedule chip writes
on a sub-tick clock built from the kernel's jiffies (read once through
`/dev/kmem`) and the count of 8254 channel 0, as ELKS's own `get_ptime()`
does. They sleep to within one ELKS tick of a write and spin the rest,
so writes land within about a millisecond instead of on the next 10 ms
tick. Without `/dev/kmem` they fall back to tick timing.

PC-98 and Tandy chip demonstrations were exercised in DOSBox-X booting
real-mode ELKS. On physical CompuADD hardware, PC-speaker output and a
1:58 four-channel MOD through PicoGUS in Sound Blaster mode played to
completion. The browsing capture above used an isolated catalog; it is not
proof of live Modland service availability.

Without `--deck`, the PC-98 and Tandy arguments retain one-shot CLI
playback: `playvgm --pc98-26k track.vgm` and
`playvgm --tandy-ex track.vgm` (or `elksvgm` in existing builds).

Prebuilt executables and music files are not included.

### Twin Tandy VGM (optional helper)

Build/install the separate `playtwin` helper for dual-PSG VGM scores on an
EX with the PicoMEM PSG enabled at 2C0h. This is explicit, never selected
for a single-chip score. `playtwin --check --psg2 2c0 FILE.VGM` validates
without audio output. `playvgm --deck --tandy-stream --psg2 2c0 FILE.VGM`
uses the native two-chip helper. The browser offers the twin choice only
if the installed helper accepts the file. Single-chip VGM options and
twin MIDI behavior are unchanged.
