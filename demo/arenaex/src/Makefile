CC = ia16-elf-gcc
ELKS ?= ../../
CPPFLAGS += -I$(ELKS)/include -I$(ELKS)/elks/include -I$(ELKS)/libc/include
CFLAGS += -Os -Wall -Wextra -Werror -march=i8086 -melks-libc -mregparmcall
playtwin: playtwin.c stream.inc ptime.inc fade.inc status.inc status.h cache.inc play.inc
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ playtwin.c
