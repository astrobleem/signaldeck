# Standalone compact Tandy MIDI helper. Keep the same ia16 flags as the
# independently qualified focusmid build.
CC = ia16-elf-gcc
ELKS ?= ../../
CPPFLAGS += -I$(ELKS)/include -I$(ELKS)/elks/include -I$(ELKS)/libc/include -DSD_EPT_NAMES
CFLAGS += -Os -Wall -Wextra -Werror -march=i8086 -melks-libc -mregparmcall
MIDI_SRC = midiplay.c midi/SMF.C midi/MIDISYN.C midi/INSTR.C midi/OPLMIDI.C midi/TWINPSG.C midi/PSGOUT.C
MIDI_HDR = $(wildcard midi/*.H) midi/gm168.h status.inc status.h ptime.inc pause.inc opl-port.h sd-paths.h sd-help.h
.PHONY: all clean
all: eptnames/playmidi
eptnames/playmidi: $(MIDI_SRC) $(MIDI_HDR) Makefile
	mkdir -p eptnames
	$(CC) $(CPPFLAGS) $(CFLAGS) -x c -DSMF_FAR= -Wno-misleading-indentation -Wno-unused-function -o $@ $(MIDI_SRC)
clean:
	rm -f eptnames/playmidi
