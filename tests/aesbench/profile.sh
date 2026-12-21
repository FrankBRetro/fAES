#!/bin/sh
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# Runs aesbench.prg under EmuTOS in Hatari with the CPU profiler on,
# and adds up the time per EmuTOS component and function (profile_summary.py),
# to show which AES (and VDI) functions take the time: those are the
# candidates for assembler.  Hatari runs without a window.
#
#   HATARI=<program>    Hatari (default: on the PATH, else the macOS app)
#   EMUTOS=<rom image>  built with WITH_DESK=0 (default ../../etos1024k.img,
#                       or ../../split/aes-only/etos1024k.img after "make all")
#   SYM=<symbol file>   the matching symbols, as made by "make 1024"
#                       (default: the .sym file next to the ROM image)
#   MAP=<map file>      the matching map, for the per-component summary
#                       (default: the .map file next to the ROM image)
#   TESTS="<names>"     only these AESBENCH tests (exact names, or prefixes
#                       ending in '*', e.g. TESTS="objc_draw_21 menu_*");
#                       default: all
#   BLITTER=on|off      the desktop's blitter setting (default on)
#   HATARI_ARGS="..."   machine options (default "--machine ste --cpu-exact on";
#                       Hatari also applies your saved hatari.cfg first)
#
# The Hatari debugger commands used (profile, symbols, breakpoints with
# :file) are those of Hatari 2.x; check "help profile" in your Hatari's
# debugger if anything is rejected.

cd "$(dirname "$0")" || exit 1
. ../include/hatari.sh
need_hatari
default_emutos
SYM=${SYM:-${EMUTOS%.img}.sym}
export SDL_VIDEODRIVER=dummy
export SDL_AUDIODRIVER=dummy

if [ ! -f "$SYM" ]; then
    echo "ERROR: no symbol file $SYM (build the ROM with \"make 1024 WITH_DESK=0\")"
    exit 1
fi
cp "$SYM" emutos.sym
HATARI_ARGS=${HATARI_ARGS:---machine ste --cpu-exact on}
case "${BLITTER:-on}" in
    off) E2=61 ;;
    *)   E2=E1 ;;
esac
rm -f AESBENCH.ARG
if [ -n "$TESTS" ]; then
    printf '%s\r\n' "$TESTS" > AESBENCH.ARG
fi

cat > EMUDESK.INF <<EOT
#R 01
#Z 01 C:\\AESBENCH.PRG@
#E 1A $E2 FF $ST_REZ 00
EOT

# Profile from boot until AESBENCH.PRG calls appl_exit(), its last AES
# call: the AES handles it in ap_exit(), which nothing else calls.  (Not
# sh_find(): gcc inlines it where the AES looks for EMUDESK.PRG, so a
# breakpoint on it never hits.)  At that point save the profile and stop
# profiling, so the "desktop not found" alert that follows is not counted.  Hatari then exits normally
# at --run-vbls: quitting from the breakpoint loses its buffered output.
# ":trace" keeps the debugger from stopping.  Hatari's input is empty
# (/dev/null): its debugger reads commands from the input when a
# breakpoint hits, and a "quit" there would end Hatari before the profile
# is saved.
cat > profdump.ini <<EOT
profile save aesbench.prof
profile off
EOT
cat > profstart.ini <<EOT
symbols emutos.sym
profile on
b pc = _ap_exit :trace :once :file profdump.ini
c
EOT

rm -f aesbench.prof profile.txt profile-summary.txt AESBENCH.CSV   # no stale results
echo "Profiling AESBENCH.PRG under $EMUTOS (no window; takes a minute or two)..."
"$HATARI" --log-level fatal --sound off --fast-forward on --run-vbls 12000 \
    --fast-boot on --natfeats on --tos "$EMUTOS" -d . \
    --parse profstart.ini $HATARI_ARGS < /dev/null > profile.txt 2>&1

rm -f EMUDESK.INF AESBENCH.ARG profstart.ini profdump.ini
MAP=${MAP:-${EMUTOS%.img}.map}
if [ -f "$MAP" ] && python3 -I profile_summary.py "$SYM" "$MAP" aesbench.prof profile.txt > profile-summary.txt; then
    cat profile-summary.txt
    echo
    echo "Summary in profile-summary.txt; Hatari output in profile.txt"
else
    echo "No summary (needs $MAP and profile data); Hatari output in profile.txt"
fi
