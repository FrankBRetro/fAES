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

all: WSTEST.PRG

WSTEST.PRG: wstest.c
	$(CC) $(CFLAGS) wstest.c -o WSTEST.PRG

clean:
	$(RM) WSTEST.PRG WSTEST.TXT
