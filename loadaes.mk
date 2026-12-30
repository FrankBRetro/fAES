# loadaes.mk - the AES as a program: GEMAES.SYS
#
# Copyright (C) 2026 Francis C Bullen
# Parts of it: Copyright (C) 2002-2026 The EmuTOS development team
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# make -f loadaes.mk UNIQUE=uk GEMAES.SYS
# make -f loadaes.mk UNIQUE=uk LAYERS=1 obj/aesmac/GEMAES.SYS      for SpriNTtoMac
#
# One language, like EMUDESK.PRG.  Start it from MINT.CNF or SPRINT.CNF with
# GEM=C:\MULTITOS\GEMAES.SYS.  Linked with -nostdlib and without any BIOS,
# BDOS or VDI object: whatever else the AES uses of those is a link error.

include Makefile

# for size: a quarter smaller than with -O2, and no slower that one could measure on an ST; SpriNTtoMac
# has the memory
OPTFLAGS = $(if $(filter 1,$(LAYERS)),-O2,-Os)

AESPRG_DIR = $(if $(filter 1,$(LAYERS)),obj/aesmac,obj/aesprg)
AESPRG_BIN = $(if $(filter 1,$(LAYERS)),obj/aesmac/GEMAES.SYS,GEMAES.SYS)

AESPRG_UTIL_SRC = doprintf.c gemdos.c intmath.c langs.c memmove.S memset.S \
                  miscasm.S miscutil.c nls.c optimize.c optimopt.S \
                  rectfunc.c string.c stringasm.S
AESPRG_SRC = gemstart.S $(filter-out gemstart.S,$(aes_src)) aesext.c
AESPRG_OBJ = $(addprefix $(AESPRG_DIR)/,$(patsubst %.c,%.o,$(patsubst %.S,%.o,$(AESPRG_SRC) $(AESPRG_UTIL_SRC)))) \
             $(AESPRG_DIR)/version.o
AESPRG_CFLAGS = $(MULTILIBFLAGS) $(CFLAGS_COMPILE) $(INC) -Iaes -DWITH_AES=1 -DWITH_DESK=0 -DWITH_CLI=0 \
                -DTARGET_1024 -DCONF_AES_LOADABLE=1 -DCONF_WITH_WORKSPACES=1 -DCONF_WITH_LAYERS=$(LAYERS)

$(AESPRG_BIN): $(AESPRG_OBJ)
	$(LD) $(AESPRG_OBJ) -lgcc -Wl,-Map=$(basename $@).map -o $@ -s

$(AESPRG_DIR):
	mkdir -p $@

AESPRG_DEPS = $(wildcard include/*.h aes/*.h) include/i18nconf.h obj/header.h loadaes.mk | $(AESPRG_DIR)

$(AESPRG_DIR)/%.o: aes/%.tr.c $(AESPRG_DEPS)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
$(AESPRG_DIR)/%.o: aes/%.c $(AESPRG_DEPS)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
$(AESPRG_DIR)/%.o: aes/%.S $(AESPRG_DEPS)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
$(AESPRG_DIR)/%.o: util/%.c $(AESPRG_DEPS)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
$(AESPRG_DIR)/%.o: util/%.S $(AESPRG_DEPS)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
$(AESPRG_DIR)/version.o: obj/version.c | $(AESPRG_DIR)
	$(CC) $(AESPRG_CFLAGS) -c $< -o $@
