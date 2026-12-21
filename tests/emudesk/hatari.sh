#!/bin/sh
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# Boot test for the standalone desktop:
#   1. an AES-only ROM (built with WITH_DESK=0) must find and start
#      EMUDESK.PRG from C:\, and the desktop must open its window;
#   2. without EMUDESK.PRG the AES must keep running (it shows an
#      alert) and no desktop must appear.
#
#   HATARI=<program>     Hatari (default: on the PATH, else the macOS app)
#   EMUTOS=<rom image>   (default ../../etos1024k.img, else ../../split/aes-only/
#                        etos1024k.img; built WITH_DESK=0)
#   HATARI_ARGS="..."    extra Hatari options, e.g. "--machine ste"

echo "EMUDESK.PRG boot test (with Hatari):"

cd "$(dirname "$0")" || exit 1
. ../include/hatari.sh
need_hatari
default_emutos
export SDL_VIDEODRIVER=dummy
export SDL_AUDIODRIVER=dummy

if [ ! -f ../../EMUDESK.PRG ]; then
    echo "ERROR: build EMUDESK.PRG first (make emudesk)."
    exit 1
fi

DRIVE=$(mktemp -d)
trap 'rm -rf "$DRIVE"' EXIT
cp DESKCHK.ACC "$DRIVE/DESKCHK.ACC"
cat > "$DRIVE/EMUDESK.INF" <<EOT
#R 01
#E 1A E1 FF $ST_REZ 00
#Q 41 40 43 40 43 40
#W 00 00 02 06 26 0C 00 C:\\*.*@
#M 00 00 01 FF A DISK A@ @
#M 02 00 00 FF C DISK C@ @
#T 00 08 03 FF   TRASH@ @
EOT

run_hatari() {
    rm -f "$DRIVE/DESKCHK.TXT"
    "$HATARI" --log-level fatal --sound off --fast-forward on --run-vbls 3000 \
        --fast-boot on --natfeats on --tos "$EMUTOS" -d "$DRIVE" $HATARI_ARGS >/dev/null 2>&1
    if [ ! -f "$DRIVE/DESKCHK.TXT" ]; then
        echo "ERROR: DESKCHK.TXT has not been created (accessory not run?)."
        exit 1
    fi
}

echo -n "- desktop loaded from disk ... "
cp ../../EMUDESK.PRG "$DRIVE/EMUDESK.PRG"
run_hatari
if ! grep -q '^FOUND' "$DRIVE/DESKCHK.TXT"; then
    echo "ERROR: the AES did not start EMUDESK.PRG:"; cat "$DRIVE/DESKCHK.TXT"; exit 1
fi
if ! grep -q '^WINDOW' "$DRIVE/DESKCHK.TXT"; then
    echo "ERROR: EMUDESK.PRG started but did not open its window:"; cat "$DRIVE/DESKCHK.TXT"; exit 1
fi
echo "OK ($(tr '\n' ' ' < "$DRIVE/DESKCHK.TXT"))"

echo -n "- no EMUDESK.PRG on disk ... "
rm -f "$DRIVE/EMUDESK.PRG"
run_hatari
if grep -q '^FOUND' "$DRIVE/DESKCHK.TXT"; then
    echo "ERROR: a desktop ran without EMUDESK.PRG: is $EMUTOS built with WITH_DESK=0?"; exit 1
fi
if ! grep -q '^NOTFOUND' "$DRIVE/DESKCHK.TXT"; then
    echo "ERROR: unexpected result:"; cat "$DRIVE/DESKCHK.TXT"; exit 1
fi
echo "OK"

echo "All done."
