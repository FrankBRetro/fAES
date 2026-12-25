# loadaes.mk - the AES as a program: GEMAES.SYS
#
# Copyright (C) 2026 The EmuTOS development team
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# make -f loadaes.mk UNIQUE=uk GEMAES.SYS
#
# One language, like EMUDESK.PRG.  Start it from MINT.CNF or SPRINT.CNF with
# GEM=C:\MULTITOS\GEMAES.SYS.  Linked with -nostdlib and without any BIOS,
# BDOS or VDI object: whatever else the AES uses of those is a link error.

include Makefile

AESPRG_UTIL_SRC = doprintf.c gemdos.c intmath.c langs.c memmove.S memset.S \
                  miscasm.S miscutil.c nls.c optimize.c optimopt.S \
                  rectfunc.c string.c stringasm.S
AESPRG_SRC = gemstart.S $(filter-out gemstart.S,$(aes_src)) aesext.c
AESPRG_OBJ = $(addprefix obj/aesprg/,$(patsubst %.c,%.o,$(patsubst %.S,%.o,$(AESPRG_SRC) $(AESPRG_UTIL_SRC)))) \
             obj/aesprg/version.o
AESPRG_CFLAGS = $(MULTILIBFLAGS) $(CFLAGS_COMPILE) $(INC) -Iaes -DWITH_AES=1 -DWITH_DESK=0 -DWITH_CLI=0 \
                -DTARGET_1024 -DCONF_AES_LOADABLE=1 -DCONF_WITH_WORKSPACES=1

GEMAES.SYS: $(AESPRG_OBJ)
	$(LD) $(AESPRG_OBJ) -lgcc -Wl,-Map=gemaes.map -o $@ -s

obj/aesprg:
	mkdir -p $@

AESPRG_DEPS = $(wildcard include/*.h aes/*.h) include/i18nconf.h obj/header.h loadaes.mk | obj/aesprg

obj/aesprg/%.o: aes/%.tr.c $(AESPRG_DEPS)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
obj/aesprg/%.o: aes/%.c $(AESPRG_DEPS)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
obj/aesprg/%.o: aes/%.S $(AESPRG_DEPS)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
obj/aesprg/%.o: util/%.c $(AESPRG_DEPS)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
obj/aesprg/%.o: util/%.S $(AESPRG_DEPS)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
obj/aesprg/version.o: obj/version.c | obj/aesprg
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
