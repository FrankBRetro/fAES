#!/bin/sh
# hostcheck.sh - run the EMUDESK.PRG boundary check with the host compiler
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# For machines without the m68k cross toolchain.  The sources are copied,
# m68k inline assembler is removed, and the desktop + util C files are
# compiled for the host purely to list which symbols they define and use.
# The definitive check is "make emudesk-check" with the real toolchain.
#
# usage: tests/emudesk/hostcheck.sh   (from the top of the EmuTOS tree,
#        after "make desk/desk_rsc.c desk/icons.c util/langs.c
#        obj/header.h include/i18nconf.h obj/version.c")

set -e
TOP=$(pwd)
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

python3 -I "$HERE/strip_asm.py" "$TOP" "$WORK/src"
mkdir -p "$WORK/obj"
cd "$WORK/src"
CFLAGS="-m32 -c -w -fno-stack-protector -fno-pie -Iinclude -Idesk -DWITH_AES=1 -DWITH_DESK=0 -DWITH_CLI=1 -DCONF_DESK_STANDALONE=1"

for f in desk/*.c util/doprintf.c util/gemdos.c util/intmath.c util/langs.c \
         util/miscutil.c util/nls.c util/optimize.c util/rectfunc.c util/string.c \
         obj/version.c; do
    case $f in *.tr.c) continue;; esac
    b=$(basename "$f" .c)
    s=$f
    [ -f "${f%.c}.tr.c" ] && s=${f%.c}.tr.c
    gcc $CFLAGS "$s" -o "$WORK/obj/$b.o"
done

# symbols provided by the assembler files that are linked into EMUDESK.PRG
grep -ho '\.globl[[:space:]]*_[A-Za-z0-9_]*' desk/deskstart.S util/memmove.S \
    util/memset.S util/miscasm.S util/optimopt.S util/stringasm.S |
    awk '{print $2}' | sed 's/^_//' > "$WORK/asmsyms.txt"

cd "$TOP"
EXTRA_DEFINED="$WORK/asmsyms.txt" python3 -I "$HERE/check_boundary.py" nm "$WORK"/obj/*.o
