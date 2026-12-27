.POSIX:

VERSION = 1
PATCHLEVEL = 1
SUBLEVEL = 0
EXTRAVERSION =
NAME = Hell-Revealed

RAFATERM_VERSION = $(VERSION).$(PATCHLEVEL).$(SUBLEVEL)$(EXTRAVERSION)

CC = cc
CFLAGS = -std=c99 -Wall -Wextra
LDFLAGS =
LDLIBS = -lutil
SDL2_CONFIG = sdl2-config
PYTHON = python3
TTF = Px437_IBM_VGA_8x16.ttf

all: rafaterm

rafaterm: src/main.c include/font.h
	$(CC) $(CFLAGS) -DVERSION='"$(RAFATERM_VERSION)"' -DCODENAME='"$(NAME)"' \
		-Iinclude $$($(SDL2_CONFIG) --cflags) $(LDFLAGS) \
		-o rafaterm src/main.c $$($(SDL2_CONFIG) --libs) $(LDLIBS)

# Not part of "all": font.h is committed, so Python is optional.
font:
	$(PYTHON) utils/ttf2bin.py $(TTF) cp437_8x16.bin
	{ cat utils/font_header.h && xxd -i cp437_8x16.bin; } > font.h.tmp
	mv font.h.tmp include/font.h

run: rafaterm
	./rafaterm

clean:
	rm -f rafaterm cp437_8x16.bin font.h.tmp