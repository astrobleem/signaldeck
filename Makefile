# Put the ELKS ia16-elf toolchain and ELKS tools/bin (elf2elks) on PATH.
CC = ia16-elf-gcc
ELKS ?= ../../
CPPFLAGS += -I$(ELKS)/include -I$(ELKS)/elks/include -I$(ELKS)/libc/include
CFLAGS += -Os -Wall -Wextra -Werror -march=i8086 -melks-libc -mregparmcall

# EPT_83=1 is the existing recipe; EPT_83=2 opts into the descriptive names.
OLD_BINS = signaldeck sdmodland sdunvgz sdpcspk sdmodplay elksvgm sbpcm opl2play 26kplay tandyplay midiplay playgus playtwin modems
NEW_BINS = sigdeck modbrows unvgz playpc playmod playvgm playpcm playopl2 play26k playtand playmidi playgus playtwin modems
BINS = $(OLD_BINS)
ifeq ($(EPT_83),1)
CPPFLAGS += -DSD_EPT_83
OUT = ept83/
endif
ifeq ($(EPT_83),2)
CPPFLAGS += -DSD_EPT_NAMES
OUT = eptnames/
BINS = $(NEW_BINS)
endif
TARGETS = $(addprefix $(OUT),$(BINS))

.PHONY: all clean
all: $(TARGETS)

ifneq ($(OUT),)
$(TARGETS) $(OUT)sdtandy: | $(OUT)
$(OUT):
	mkdir -p $@
endif

# $(1): existing build name; $(2): descriptive build name;
# $(3): source files; $(4): headers; $(5): optional linker flags.
define program
$(OUT)$(if $(filter 2,$(EPT_83)),$(2),$(1)): $(3) $(4) sd-paths.h sd-help.h
	$$(CC) $$(CPPFLAGS) $$(CFLAGS) $(5) -o $$@ $(3)
endef

$(eval $(call program,signaldeck,sigdeck,signaldeck.c,deck-line.h,))
# Explicit Tandy-only compact queue (not included in all/install).
$(eval $(call program,sdtandy,sdtandy,sdtandy.c,deck-line.h sd-pick.h,-maout-heap=1024 -maout-stack=2048))
$(eval $(call program,sdmodland,modbrows,sdmodland.c,modland-http.inc modland-play.inc deck-line.h sd-pick.h sd-limits.h,))
$(eval $(call program,sdunvgz,unvgz,sdunvgz.c vgz.c,vgz.h,-maout-stack=6144))
$(eval $(call program,sdpcspk,playpc,pcspeaker-vgm.c,stream.inc ptime.inc status.inc status.h,))
$(eval $(call program,sdmodplay,playmod,sdmodplay.c,sd-limits.h,))
# Optional EMS source cache has the identical guarded player in a separate 8.3 helper.
$(eval $(call program,modems,modems,sdmodplay.c,sd-limits.h sd-ems.h,-DSD_MOD_FULL_ONLY))
$(eval $(call program,elksvgm,playvgm,elksvgm.c,ui.inc ptime.inc status.h sd-pick.h,))
$(eval $(call program,sbpcm,playpcm,sbpcm.c sbpcm-main.c,sbpcm.h,))
$(eval $(call program,opl2play,playopl2,opl2play.c,opl-port.h,))
$(eval $(call program,26kplay,play26k,26kplay.c,stream.inc ptime.inc fade.inc overlay.inc status.inc status.h opn-port.h,))
$(eval $(call program,tandyplay,playtand,tandyplay.c,stream.inc ptime.inc fade.inc status.inc status.h,))
# Previously qualified dual PSG helper; isolate its cache and status protocol.
$(eval $(call program,playtwin,playtwin,twin/playtwin.c,twin/stream.inc twin/ptime.inc twin/fade.inc twin/status.inc twin/status.h twin/cache.inc twin/play.inc,))

MIDI_SRC = midiplay.c midi/SMF.C midi/MIDISYN.C midi/INSTR.C midi/OPLMIDI.C midi/TWINPSG.C midi/PSGOUT.C midi/OPNMIDI.C
MIDI_HDR = $(wildcard midi/*.H) midi/gm168.h midi/gmopl.h midi/gm26.h midi/pitgm.h midi/pitplay.h status.inc status.h ptime.inc opl-port.h opn-port.h
$(eval $(call program,midiplay,playmidi,$(MIDI_SRC),$(MIDI_HDR),-x c -DSMF_FAR= -Wno-misleading-indentation -Wno-unused-function))

$(eval $(call program,playgus,playgus,gusmidi.c midi/SMF.C,midi/SMF.H status.inc status.h gfctl.inc,-x c -DSMF_FAR= -Wno-misleading-indentation -Wno-unused-function -maout-heap=0x1000 -maout-stack=0x1000))

# The compact helper carries the physically qualified smaller Tandy engine.
ifeq ($(EPT_83),2)
FOCUS_SRC = $(wildcard focus/*.c focus/*.h focus/*.inc focus/midi/*) focus/Makefile
$(OUT)focusmid: $(FOCUS_SRC) | $(OUT)
	$(MAKE) -C focus ELKS="$(abspath $(ELKS))" eptnames/playmidi
	cp focus/eptnames/playmidi $@
endif

clean:
	rm -f $(OLD_BINS) sdtandy $(addprefix ept83/,$(OLD_BINS)) $(addprefix eptnames/,$(NEW_BINS)) eptnames/sdtandy eptnames/focusmid
	$(MAKE) -C focus clean
	-rmdir ept83 eptnames 2>/dev/null
