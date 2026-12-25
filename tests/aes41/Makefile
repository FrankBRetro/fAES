# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

# AES 4.1: tool bars, scrolling menus, submenus, shel_write() and appl_getinfo()

CC = m68k-atari-mint-gcc
CFLAGS = -Wall -O2

all: AES41.PRG

AES41.PRG: aes41.c
	$(CC) $(CFLAGS) aes41.c -o AES41.PRG

clean:
	$(RM) AES41.PRG AES41.TXT
