# fAES

A fork of [EmuTOS](https://emutos.sourceforge.io/) that splits its AES, VDI
and desktop (EmuDesk) into separately loadable components, and makes the AES
multitasking under MiNT 1.04 (the MultiTOS 1.0 kernel), as Atari planned for
AES 4.0.

EmuTOS is the work of the EmuTOS development team: see `doc/authors.txt`.
It is based on GEM by Digital Research, Caldera and Lineo.
This fork keeps its licence, the GNU General Public License version 2 or
later (`doc/license.txt`). New files are Copyright (C) 2026 Francis C Bullen.

This is a separate project. The EmuTOS team did not make these changes, has not
approved them, and is not to blame for their faults: please report problems at
https://github.com/FrankBRetro/fAES/issues and not to them. For EmuTOS itself,
go to its own page.

The new code was written with an AI model, Anthropic's Claude, directed and
tested by Francis C Bullen.

## What is here

- **Standalone desktop and components**: EMUDESK.PRG and the split build
  (`make` targets in `Makefile`); see `doc/standalone-desktop.txt`, which also
  has the speed work, memory use and the AESBENCH results against MultiTOS.
- **MiNT-aware AES** (`aes/gemmint.c`): under MiNT the ROM AES runs AES calls
  from several MiNT processes; see `doc/mint-aes-plan.txt` for the design,
  the phases and their test results, and `doc/aes-globals.txt` for the
  inventory of the AES's globals. Without MiNT nothing changes.
- **AES loaded from disk**: `make -f loadaes.mk UNIQUE=uk GEMAES.SYS` makes the
  same AES as a program for `GEM=` in MINT.CNF or SPRINT.CNF. It runs on an
  Atari TOS (tested with 2.06) and takes 133 KB of memory.
- **Several programs at once**: menu bars and windows follow MultiTOS; with
  the [SpriNT](https://github.com/FrankBRetro/sprint) kernel the AES needs no
  polling.
- **AES 4.0 calls**: appl_getinfo, appl_search, rsrc_rcfix, and in MiNT mode
  shel_write's AES 4.0 modes, CH_EXIT, AP_TERM / shutdown.
- **Tests** (`tests/`): AESCONF (conformance against the AES specification),
  AESBENCH (speed), AESMT (several programs at once under MiNT), AESUI (the
  interactive functions, played with appl_tplay()),
  `tests/mint/gemrom.S` (GEMROM.PRG: starts the ROM AES as MiNT's GEM).

## Status

See the status section of `doc/mint-aes-plan.txt`. On 23 December 2026, in
Hatari (STE, 4 MB): AESUI 39, AESMT 26 and AESCONF 68 passed, none failed, in
the ROM and loaded on TOS 2.06, with SpriNT; the ROM version also with MiNT 1.04.
Not tried yet: the loaded AES on a TT, a Falcon or real hardware, and changing
the resolution with it.
