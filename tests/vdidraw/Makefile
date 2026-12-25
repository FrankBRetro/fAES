# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

# Workspaces with fewer vdidraw

CC = m68k-atari-mint-gcc
CFLAGS = -Wall -O2

all: VDIDRAW.PRG

VDIDRAW.PRG: vdidraw.c
	$(CC) $(CFLAGS) vdidraw.c -o VDIDRAW.PRG -lgem

clean:
	$(RM) VDIDRAW.PRG VDIDRAW.TXT
