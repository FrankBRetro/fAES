# hatari.sh - shared setup for the test scripts: find Hatari and the ROM
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# Sourced (". ../include/hatari.sh") by the scripts in tests/*/.
#
# HATARI: the Hatari program.  Default: "hatari" on the PATH, else the
#         macOS application bundle.  "find_hatari" returns false if none.
# EMUTOS: the ROM image.  Default: ../../etos1024k.img, or the copy that
#         "make all" leaves in ../../split/aes-only/.
# ST_REZ: the resolution EmuTOS starts in, written into the #E line of
#         EMUDESK.INF: 00 = ST low, 01 = ST medium (default, as used for
#         the baseline runs), 02 = ST high (needs a monochrome monitor).
#         Without it EmuTOS boots in ST low on a colour monitor.

ST_REZ=${ST_REZ:-01}

find_hatari() {
    if [ -n "$HATARI" ]; then
        [ -x "$HATARI" ] || command -v "$HATARI" >/dev/null 2>&1
        return
    fi
    for h in hatari /Applications/Hatari.app/Contents/MacOS/hatari \
             "$HOME/Applications/Hatari.app/Contents/MacOS/hatari"; do
        if command -v "$h" >/dev/null 2>&1; then
            HATARI=$h
            return 0
        fi
    done
    return 1
}

default_emutos() {
    if [ -z "$EMUTOS" ]; then
        EMUTOS=../../etos1024k.img
        [ -f "$EMUTOS" ] || EMUTOS=../../split/aes-only/etos1024k.img
    fi
    export EMUTOS
}

# exit with a message if Hatari cannot be found
need_hatari() {
    if ! find_hatari; then
        echo "ERROR: Hatari not found: put it on the PATH or set HATARI=/path/to/hatari"
        exit 1
    fi
}
