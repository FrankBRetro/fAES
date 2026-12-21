# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

# Phase 3 of doc/mint-aes-plan.txt: two GEM programs at once under MiNT

CC = m68k-atari-mint-gcc
CFLAGS = -Wall -O2

all: AESMT.PRG

AESMT.PRG: aesmt.c
	$(CC) $(CFLAGS) aesmt.c -o AESMT.PRG

clean:
	$(RM) AESMT.PRG AESMT.TXT AESMTC.TXT
