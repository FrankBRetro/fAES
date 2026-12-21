#!/bin/sh
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# watchscreen.sh - find what writes to given screen offsets while
# EmuTOS boots (with MiNT, if the drive's AUTO folder has it enabled).
#
# Used for the stray pixels on the top screen line seen when the EmuTOS
# AES starts under MiNT 1.04: they sit at byte offsets 40 and 88 from the
# start of the screen in both ST low and ST medium, which points at memory
# writes rather than drawing.
#
# Run 1 stops when the AES shell starts (_sh_main) to read the screen
# address (_v_bas_ad at $44e).  Run 2 boots again with breakpoints that
# trigger whenever the long words at those offsets change, and logs the
# program counter of each change (":trace": the emulation continues).
#
#   HATARI, EMUTOS       as for the other test scripts
#   DRIVE=<dir>          the C: drive (default ../../../ST-EMUTOS-test)
#   OFFSETS="40 88 64"   byte offsets from the screen start to watch
#                        (64: a word with no visible fault, for comparison)
#   ADDRS="44e"          also watch these absolute addresses (hex), e.g.
#                        44e = v_bas_ad, to see who moves the screen
#   STACK=1              also dump the stack at each change (to find the
#                        caller's return address)
#   VBLS=1500            how long each run lasts (50 per second)
#   HATARI_ARGS="..."    default "--machine ste --cpu-exact on"
#   DUMP=1               run 2 does not watch: it dumps the first 8 screen
#                        lines when DUMP_AT is reached (default _sh_main,
#                        the AES shell start; e.g. DUMP_AT=_mn_bar for
#                        just before the menu bar is drawn) (dump-summary.txt
#                        lists the non-zero bytes); compare with and
#                        without MiNT
#   WINDOW=1             show the Hatari window during run 2 (normal
#                        speed), to see whether the fault appeared; the
#                        window closes by itself when the run ends
#
# Output: watch.txt (raw Hatari output) and watch-summary.txt (each
# change with the ROM function or "RAM" for MiNT/program code).

cd "$(dirname "$0")" || exit 1
. ../include/hatari.sh
need_hatari
default_emutos
SYM=${SYM:-${EMUTOS%.img}.sym}
DRIVE=${DRIVE:-../../../ST-EMUTOS-test}
OFFSETS=${OFFSETS:-40 88 64}
VBLS=${VBLS:-1500}
HATARI_ARGS=${HATARI_ARGS:---machine ste --cpu-exact on}
export SDL_AUDIODRIVER=dummy
if [ -z "$WINDOW" ]; then
    export SDL_VIDEODRIVER=dummy
    FF="--fast-forward on"
else
    FF="--fast-forward off"
fi

[ -f "$SYM" ] || { echo "ERROR: no symbol file $SYM"; exit 1; }
[ -d "$DRIVE" ] || { echo "ERROR: no drive folder $DRIVE"; exit 1; }
[ -f "$DRIVE/AUTO/MINTNP.PRG" ] || echo "NOTE: $DRIVE/AUTO/MINTNP.PRG not found: MiNT will not be loaded"
cp "$SYM" emutos.sym

# run 1: the screen address
cat > run1.ini <<EOT
symbols emutos.sym
b pc = _sh_main :once :file base.ini
c
EOT
cat > base.ini <<EOT
m \$44e-\$452
m \$ff8200-\$ff8210
m \$42e-\$432
m \$436-\$43a
m \$84-\$88
m \$b4-\$b8
m \$b8-\$bc
m \$5a0-\$5a4
EOT
rm -f watch.txt watch-summary.txt
echo "Run 1: finding the screen address..."
SDL_VIDEODRIVER=dummy "$HATARI" --log-level fatal --sound off --fast-forward on --run-vbls "$VBLS" \
    --fast-boot on --tos "$EMUTOS" -d "$DRIVE" --parse run1.ini $HATARI_ARGS \
    < /dev/null > run1.txt 2>&1
BASE=$(python3 -I - run1.txt <<'EOP'
import re, sys
for line in open(sys.argv[1], errors='replace'):
    m = re.match(r'^\s*\$?0*44[eE]\s*:?\s*((?:[0-9a-fA-F]{2}\s+){3}[0-9a-fA-F]{2})', line)
    if m:
        print(''.join(m.group(1).split()))
        break
EOP
)
if [ -z "$BASE" ]; then
    echo "ERROR: could not read the screen address; see run1.txt"
    exit 1
fi
echo "Screen at \$$BASE"

if [ -n "$DUMP" ]; then
    END=$(printf '%x' $((0x$BASE + 1280)))
    {
        echo "b pc = ${DUMP_AT:-_sh_main} :once :file dump.ini"
        echo "c"
    } > run2.ini
    echo "m \$$BASE-\$$END" > dump.ini
    echo "Run 2: dumping the first 8 screen lines at ${DUMP_AT:-_sh_main}..."
    SDL_VIDEODRIVER=dummy "$HATARI" --log-level fatal --sound off --fast-forward on --run-vbls "$VBLS" \
        --fast-boot on --tos "$EMUTOS" -d "$DRIVE" --parse run2.ini $HATARI_ARGS \
        < /dev/null > dump.txt 2>&1
    rm -f run1.ini base.ini run2.ini dump.ini
    python3 -I - "$BASE" dump.txt > dump-summary.txt <<'EOP'
import re, sys
base = int(sys.argv[1], 16)
mem = {}
for line in open(sys.argv[2], errors='replace'):
    m = re.match(r'^\s*\$?([0-9a-fA-F]{6,8}):\s*((?:[0-9a-fA-F]{2}\s+)+)', line)
    if m:
        a = int(m.group(1), 16)
        for i, b in enumerate(m.group(2).split()):
            mem[a + i] = int(b, 16)
print('screen at $%06x; memory %d bytes read' % (base, len(mem)))
for line in range(8):
    nz = [(o, mem[base + line * 160 + o]) for o in range(160)
          if mem.get(base + line * 160 + o, 0)]
    print('line %d: %s' % (line, ' '.join('%d:%02x' % x for x in nz) if nz else 'all zero'))
EOP
    cat dump-summary.txt
    exit 0
fi

# run 2: watch the offsets
{
    echo "symbols emutos.sym"
    echo "b pc = _sh_main :trace"
    echo "b pc = _gsx_graphic :trace"
    for o in $OFFSETS; do
        a=$(printf '%x' $((0x$BASE + o)))
        echo "b (\$$a).l ! (\$$a).l :trace :file show.ini"
    done
    for a in $ADDRS; do
        echo "b (\$$a).l ! (\$$a).l :trace :file show.ini"
    done
    echo "c"
} > run2.ini
# on each change: the registers, i.e. the PC just after the writing
# instruction (shown with the nearest symbol)
echo "r" > show.ini
if [ -n "$STACK" ]; then
    echo "m a7" >> show.ini
    echo "m usp" >> show.ini
fi
echo "Run 2: watching offsets $OFFSETS..."
"$HATARI" --log-level fatal --sound off $FF --run-vbls "$VBLS" \
    --fast-boot on --tos "$EMUTOS" -d "$DRIVE" --parse run2.ini $HATARI_ARGS \
    < /dev/null > watch.txt 2>&1
rm -f run1.ini base.ini run2.ini show.ini

python3 -I - "$SYM" watch.txt > watch-summary.txt <<'EOP'
import bisect, re, sys
syms = []
for line in open(sys.argv[1]):
    p = line.split()
    if len(p) == 3 and p[1] in 'TtWw':
        syms.append((int(p[0], 16), p[2]))
syms.sort()
addrs = [a for a, _ in syms]
def name(pc):
    if pc < 0xe00000 or pc >= 0xf00000:
        return 'RAM (MiNT, program or accessory)'
    i = bisect.bisect_right(addrs, pc) - 1
    return '%s+0x%x' % (syms[i][1], pc - syms[i][0]) if i >= 0 else '?'
change = None
for line in open(sys.argv[2], errors='replace'):
    line = line.rstrip()
    m = re.match(r'^\s*\$([0-9a-fA-F]+) = \$([0-9a-fA-F]+)', line)
    if m:
        change = (m.group(1), m.group(2))
        continue
    m = re.match(r'^\s*([12])\. CPU breakpoint', line)
    if m:
        print('--- %s reached' % ('_gsx_graphic' if m.group(1) == '2' else '_sh_main (AES shell starts)'))
        continue
    m = re.search(r'\bPC[:=]\s*\$?([0-9a-fA-F]{6,8})', line) or \
        re.match(r'^([0-9a-fA-F]{8}) ', line)
    if m and change:
        pc = int(m.group(1), 16)
        print('$%s = $%-10s PC %08x  %s' % (change[0], change[1], pc, name(pc)))
        change = None
EOP
echo "Done: see watch-summary.txt (raw output in watch.txt)"
