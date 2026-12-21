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

all: AESCONF.PRG

AESCONF.PRG: aesconf.c
	$(CC) $(CFLAGS) aesconf.c -o AESCONF.PRG

clean:
	$(RM) AESCONF.PRG AESCONF.TXT AES40.SPE

.PHONY : test
test:
	@python3 -I check_static.py ../.. --fail-on-missing=1.4 || exit 1
	@$(MAKE) all
	@if . ../include/hatari.sh && find_hatari; then \
		./hatari.sh || exit 1; \
	else \
		echo "Skipped AES conformance run with Hatari (not installed)."; \
	fi
