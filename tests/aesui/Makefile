# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

# The interactive functions, played by a second copy (see aesui.c)

CC = m68k-atari-mint-gcc
CFLAGS = -Wall -O2

all: AESUI.PRG

AESUI.PRG: aesui.c
	$(CC) $(CFLAGS) aesui.c -o AESUI.PRG

clean:
	$(RM) AESUI.PRG AESUI.TXT
