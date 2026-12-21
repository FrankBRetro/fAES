# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.

CC = m68k-atari-mint-gcc
# no -mshort: these are ordinary MiNTLib programs, and a toolchain
# without an -mshort MiNTLib would silently link the 32-bit library
CFLAGS = -Wall -O2

all: AESBENCH.PRG

AESBENCH.PRG: aesbench.c
	$(CC) $(CFLAGS) aesbench.c -o AESBENCH.PRG

clean:
	$(RM) AESBENCH.PRG AESBENCH.CSV *.csv emutos.sym profile.txt profile-summary.txt aesbench.prof

# the benchmark is not part of "make test": it is slow and its results
# are only meaningful when compared with another AES
.PHONY : test bench
test:
	@true
bench: all
	./hatari.sh
