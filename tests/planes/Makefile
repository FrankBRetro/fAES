# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

# Workspaces with fewer planes

CC = m68k-atari-mint-gcc
CFLAGS = -Wall -O2

all: PLANES.PRG

PLANES.PRG: planes.c
	$(CC) $(CFLAGS) planes.c -o PLANES.PRG

clean:
	$(RM) PLANES.PRG PLANES.TXT
