#!/usr/bin/env python3
#
# run.py - run AESDEEP.PRG in Hatari and be its mouse and keyboard
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# usage: run.py <drive folder> <fifo> <hatari command...>
#
# The drive folder must start AESDEEP.PRG by itself.  The program asks for
# events with HOST.CMD on that drive, see aesdeep.c; it is done when
# AESDEEP.TXT ends with DONE.

import os
import subprocess
import sys
import time


def main():
    drive, fifo, command = sys.argv[1], sys.argv[2], sys.argv[3:]
    out = os.path.join(drive, 'AESDEEP.TXT')
    ask = os.path.join(drive, 'HOST.CMD')
    for f in (out, ask, fifo):
        if os.path.exists(f):
            os.remove(f)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
    p = subprocess.Popen(command + ['--cmd-fifo', fifo], env=env, stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    while not os.path.exists(fifo):
        time.sleep(.1)
    time.sleep(.3)
    pipe = os.open(fifo, os.O_WRONLY)

    def event(text, pause=.06):
        os.write(pipe, ('hatari-event ' + text + '\n').encode())
        time.sleep(pause)

    start = seen = time.time()
    size = 0
    while p.poll() is None and time.time() - start < float(os.environ.get('LIMIT', '900')):
        if os.path.exists(ask):
            time.sleep(.35)
            try:
                lines = open(ask).read().split('\n')
                os.remove(ask)
            except FileNotFoundError:
                continue
            for line in lines:
                w = line.split()
                if not w:
                    continue
                if w[0] == 'w':
                    time.sleep(int(w[1]) / 1000)
                elif w[0] == 'm':       # in steps: one packet has 127 at most
                    x, y = int(w[1]), int(w[2])
                    while x or y:
                        sx, sy = max(-100, min(100, x)), max(-100, min(100, y))
                        event('mousemove %d %d' % (sx, sy), .04)
                        x, y = x - sx, y - sy
                elif w[0] == 's':
                    os.write(pipe, b'hatari-shortcut screenshot\n')
                    time.sleep(.2)
                elif w[0] == 'd':
                    event('leftdown')
                elif w[0] == 'u':
                    event('leftup')
                elif w[0] == 'k':
                    event('keypress 0x%02x' % int(w[1]))
                elif w[0] == 'D':
                    event('keydown 0x%02x' % int(w[1]))
                elif w[0] == 'U':
                    event('keyup 0x%02x' % int(w[1]))
        time.sleep(.05)
        if os.path.exists(out):
            s = os.path.getsize(out)
            if s != size:
                size, seen = s, time.time()
                if open(out, errors='replace').read().endswith('DONE\n'):
                    break
            elif time.time() - seen > 40:   # it hangs: Return and a click
                print('stuck after: ' + open(out, errors='replace').read().split('\n')[-2], flush=True)
                os.write(pipe, b'hatari-shortcut screenshot\n')
                event('keypress 0x1c', .3)
                event('leftdown', .2)
                event('leftup')
                seen = time.time() - 30
    os.write(pipe, b'hatari-shortcut quit\n')
    time.sleep(.5)
    p.kill()
    return 0


sys.exit(main())
