# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

# Colour icons, to look at (see cicon.c)

CC = m68k-atari-mint-gcc
CFLAGS = -Wall -O2

all: CICON.PRG CICON.RSC

CICON.PRG: cicon.c
	$(CC) $(CFLAGS) cicon.c -o CICON.PRG

CICON.RSC: mkcicon.py
	python3 mkcicon.py

clean:
	$(RM) CICON.PRG CICON.RSC
