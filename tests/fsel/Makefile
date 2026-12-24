# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

# The file selector with long names (see fseltest.c)

CC = m68k-atari-mint-gcc
CFLAGS = -Wall -O2

all: FSELTEST.PRG

FSELTEST.PRG: fseltest.c
	$(CC) $(CFLAGS) fseltest.c -o FSELTEST.PRG

clean:
	$(RM) FSELTEST.PRG
