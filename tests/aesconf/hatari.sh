#!/bin/sh
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# Runs aesconf.prg as the autorun program under an AES, in Hatari.
#
#   HATARI=<program>     Hatari (default: on the PATH, else the macOS app)
#   EMUTOS=<rom image>   EmuTOS ROM (default ../../etos1024k.img, else
#                        ../../split/aes-only/etos1024k.img); build it
#                        with WITH_DESK=0 to test the AES-only ROM
#   AESCONF_ARGS="40"    also test AES 3.x/4.0 calls
#   HATARI_ARGS="..."    extra Hatari options (machine, memory, ...)
#
# To test Atari's AES instead (e.g. TOS 4.04, or TOS 2.06 + MultiTOS),
# point EMUTOS at that TOS image; for MultiTOS, start aesconf.prg from
# GEM.CNF ("run C:\AESCONF.PRG 40", or put "40" in AESCONF.ARG) instead of the #Z line.
# Results are written to AESCONF.TXT; compare two runs with:
#   grep -E '^(VAL|DEV)' A.TXT > a; grep -E '^(VAL|DEV)' B.TXT > b; diff a b

echo "AES conformance test (with Hatari):"

cd "$(dirname "$0")" || exit 1
. ../include/hatari.sh
need_hatari
default_emutos
export SDL_VIDEODRIVER=dummy
export SDL_AUDIODRIVER=dummy

cp aes40.spec AES40.SPE
rm -f AESCONF.TXT
cat > EMUDESK.INF <<EOT
#R 01
#Z 01 C:\\AESCONF.PRG@
#E 1A E1 FF $ST_REZ 00
#Q 41 40 43 40 43 40
#M 00 00 01 FF A DISK A@ @
#M 02 00 00 FF C DISK C@ @
#T 00 08 03 FF   TRASH@ @
EOT
echo "$AESCONF_ARGS" > AESCONF.ARG

"$HATARI" --log-level fatal --sound off --fast-forward on --run-vbls 2500 \
    --fast-boot on --natfeats on --tos "$EMUTOS" -d . $HATARI_ARGS >/dev/null 2>&1

rm -f EMUDESK.INF AESCONF.ARG
if [ ! -f AESCONF.TXT ]; then
    echo "ERROR: AESCONF.TXT has not been created."
    exit 1
fi
grep -E '^(FAIL|DEV|DONE|INFO)' AESCONF.TXT
if grep -q '^FAIL' AESCONF.TXT || ! grep -q '^DONE' AESCONF.TXT; then
    echo "ERROR: AES conformance test failed (see AESCONF.TXT)."
    exit 1
fi
echo "OK"
