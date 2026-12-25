# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

# Several programs at once, some killed, and other people's programs

CC = m68k-atari-mint-gcc
CFLAGS = -Wall -O2

all: STRESS.PRG

STRESS.PRG: stress.c
	$(CC) $(CFLAGS) stress.c -o STRESS.PRG

clean:
	$(RM) STRESS.PRG STRESS.TXT
