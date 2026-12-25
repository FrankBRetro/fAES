# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

# Workspaces

CC = m68k-atari-mint-gcc
CFLAGS = -Wall -O2

all: VWKTEST.PRG

VWKTEST.PRG: vwktest.c
	$(CC) $(CFLAGS) vwktest.c -o VWKTEST.PRG

clean:
	$(RM) VWKTEST.PRG VWKTEST.TXT
