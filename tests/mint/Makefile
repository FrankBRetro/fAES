# Makefile for tests/mint - GEMROM.PRG (MiNT toolchain)
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

CC = m68k-atari-mint-gcc

all: GEMROM.PRG

GEMROM.PRG: gemrom.S
	$(CC) -nostdlib -o $@ $< -s

clean:
	rm -f GEMROM.PRG
