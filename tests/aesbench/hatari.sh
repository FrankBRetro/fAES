#!/bin/sh
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# Runs aesbench.prg as the autorun program in Hatari and keeps the
# result as <name>.csv.
#
#   HATARI=<program>     Hatari (default: on the PATH, else the macOS app)
#   EMUTOS=<rom image>   any TOS/EmuTOS image (default ../../etos1024k.img,
#                        else ../../split/aes-only/etos1024k.img)
#   NAME=<label>         result file name (default: emutos)
#   HATARI_ARGS="..."    machine options (default "--machine ste --cpu-exact on");
#                        use the SAME ones for every run
#                        you want to compare, e.g. "--machine ste --memsize 4"
#
# For Atari TOS + MultiTOS, boot a disk image or directory with MINT and
# MultiTOS installed instead, start AESBENCH.PRG from GEM.CNF, and copy
# AESBENCH.CSV out afterwards; then: ./compare.py emutos.csv multitos.csv

cd "$(dirname "$0")" || exit 1
. ../include/hatari.sh
need_hatari
HATARI_ARGS=${HATARI_ARGS:---machine ste --cpu-exact on}
default_emutos
NAME=${NAME:-emutos}
export SDL_VIDEODRIVER=dummy
export SDL_AUDIODRIVER=dummy

rm -f AESBENCH.CSV
cat > EMUDESK.INF <<EOT
#R 01
#Z 01 C:\\AESBENCH.PRG@
#E 1A E1 FF $ST_REZ 00
EOT
# no fast-forward: Hatari's timer must match emulated time
"$HATARI" --log-level fatal --sound off --fast-forward off --run-vbls 4000 \
    --fast-boot on --natfeats on --tos "$EMUTOS" -d . $HATARI_ARGS >/dev/null 2>&1
rm -f EMUDESK.INF
if ! grep -q '^# done' AESBENCH.CSV 2>/dev/null; then
    echo "ERROR: benchmark did not finish (increase --run-vbls?)"
    exit 1
fi
cp AESBENCH.CSV "$NAME.csv"
echo "Results in $NAME.csv"
