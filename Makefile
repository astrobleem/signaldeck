# Put the ELKS ia16-elf toolchain and ELKS tools/bin (elf2elks) on PATH.
CC = ia16-elf-gcc
ELKS ?= ../../
CPPFLAGS += -I$(ELKS)/include -I$(ELKS)/elks/include -I$(ELKS)/libc/include
CFLAGS += -Os -Wall -Wextra -Werror -march=i8086 -melks-libc -mregparmcall

.PHONY: all clean
all: signaldeck sdmodland sdunvgz sdpcspk sdmodplay elksvgm sbpcm opl2play 26kplay tandyplay

signaldeck: signaldeck.c deck-line.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ signaldeck.c

sdmodland: sdmodland.c modland-http.inc modland-play.inc deck-line.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ sdmodland.c

sdunvgz: sdunvgz.c vgz.c vgz.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -maout-stack=6144 -o $@ sdunvgz.c vgz.c

sdmodplay: sdmodplay.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ sdmodplay.c

sdpcspk: pcspeaker-vgm.c stream.inc ptime.inc status.inc status.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ pcspeaker-vgm.c

elksvgm: elksvgm.c ui.inc ptime.inc status.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ elksvgm.c

sbpcm: sbpcm.c sbpcm-main.c sbpcm.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ sbpcm.c sbpcm-main.c

opl2play: opl2play.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ opl2play.c

26kplay: 26kplay.c stream.inc ptime.inc fade.inc overlay.inc status.inc status.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ 26kplay.c

tandyplay: tandyplay.c stream.inc ptime.inc fade.inc status.inc status.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tandyplay.c

clean:
	rm -f signaldeck sdmodland sdunvgz sdpcspk sdmodplay elksvgm sbpcm opl2play 26kplay tandyplay
