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

all: DESKCHK.ACC

DESKCHK.ACC: deskchk.c
	$(CC) $(CFLAGS) deskchk.c -o DESKCHK.ACC

clean:
	$(RM) DESKCHK.ACC DESKCHK.TXT

.PHONY : test
test: all
	@if [ -f ../../EMUDESK.PRG ]; then \
		$(MAKE) -C ../.. emudesk-check || exit 1; \
	else \
		(cd ../.. && tests/emudesk/hostcheck.sh) || exit 1; \
	fi
	@if . ../include/hatari.sh && find_hatari; then \
		./hatari.sh || exit 1; \
	else \
		echo "Skipped EMUDESK.PRG boot test with Hatari (not installed)."; \
	fi
