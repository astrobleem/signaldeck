# Put the ELKS ia16-elf toolchain and ELKS tools/bin (elf2elks) on PATH.
CC = ia16-elf-gcc
ELKS ?= ../../
CPPFLAGS += -I$(ELKS)/include -I$(ELKS)/elks/include -I$(ELKS)/libc/include
CFLAGS += -Os -Wall -Wextra -Werror -march=i8086 -melks-libc -mregparmcall

BINS = signaldeck sdmodland sdunvgz sdpcspk sdmodplay elksvgm sbpcm opl2play 26kplay tandyplay
ifeq ($(EPT_83),1)
CPPFLAGS += -DSD_EPT_83
OUT = ept83/
endif

.PHONY: all clean
all: $(addprefix $(OUT),$(BINS))

ifeq ($(EPT_83),1)
$(addprefix $(OUT),$(BINS)): | ept83
ept83:
	mkdir -p $@
endif

$(OUT)signaldeck: signaldeck.c deck-line.h sd-paths.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ signaldeck.c

$(OUT)sdmodland: sdmodland.c modland-http.inc modland-play.inc deck-line.h sd-paths.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ sdmodland.c

$(OUT)sdunvgz: sdunvgz.c vgz.c vgz.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -maout-stack=6144 -o $@ sdunvgz.c vgz.c

$(OUT)sdmodplay: sdmodplay.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ sdmodplay.c

$(OUT)sdpcspk: pcspeaker-vgm.c stream.inc ptime.inc status.inc status.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ pcspeaker-vgm.c

$(OUT)elksvgm: elksvgm.c ui.inc ptime.inc status.h sd-paths.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ elksvgm.c

$(OUT)sbpcm: sbpcm.c sbpcm-main.c sbpcm.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ sbpcm.c sbpcm-main.c

$(OUT)opl2play: opl2play.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ opl2play.c

$(OUT)26kplay: 26kplay.c stream.inc ptime.inc fade.inc overlay.inc status.inc status.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ 26kplay.c

$(OUT)tandyplay: tandyplay.c stream.inc ptime.inc fade.inc status.inc status.h sd-paths.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tandyplay.c

clean:
	rm -f $(BINS) $(addprefix ept83/,$(BINS))
	-rmdir ept83 2>/dev/null
