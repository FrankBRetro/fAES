# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

# What an AES answers, for comparing two of them (see aesdeep.c)

CC = m68k-atari-mint-gcc
CFLAGS = -Wall -O2

all: AESDEEP.PRG

AESDEEP.PRG: aesdeep.c
	$(CC) $(CFLAGS) aesdeep.c -o AESDEEP.PRG

clean:
	$(RM) AESDEEP.PRG
