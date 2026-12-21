/*
 * deskchk.c - accessory used by the EMUDESK.PRG boot test
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * Build: m68k-atari-mint-gcc -O2 deskchk.c -o DESKCHK.ACC
 *
 * Loaded by the AES before the desktop starts.  Every half second it
 * looks for an application called "EMUDESK"; once found, it waits a few
 * seconds and checks that a window is on top (EMUDESK.INF opens one).
 * It writes the result to DESKCHK.TXT:
 *   FOUND apid=<n> after=<ms>   the AES started EMUDESK.PRG
 *   WINDOW top=<handle>         the desktop opened its window
 *   NOWINDOW                    ... or it did not
 *   NOTFOUND                    no desktop after 30 seconds
 */

#include <osbind.h>
#include <stdio.h>

typedef short WORD;
typedef long LONG;

static WORD control[5], global[15], int_in[16], int_out[16];
static LONG addr_in[8], addr_out[8];
static void *aespb[6] = { control, global, int_in, int_out, addr_in, addr_out };

static WORD aes(WORD op, WORD ni, WORD no, WORD nai)
{
    control[0] = op; control[1] = ni; control[2] = no; control[3] = nai; control[4] = 0;
    __asm__ volatile
    (
        "move.l  %0,d1\n\t"
        "move.w  #200,d0\n\t"
        "trap    #2"
    :
    : "g"(aespb)
    : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc"
    );
    return int_out[0];
}

static void evnt_timer(WORD ms)
{
    int_in[0] = ms; int_in[1] = 0;
    aes(24, 2, 1, 0);
}

static void report(const char *line, WORD a, LONG b)
{
    FILE *f = fopen("C:\\DESKCHK.TXT", "a");
    if (f) {
        fprintf(f, line, a, b);
        fclose(f);
    }
}

int main(void)
{
    WORD apid, desk = -1;
    LONG t;

    apid = aes(10, 0, 1, 0);                        /* appl_init */
    int_in[0] = apid; addr_in[0] = (LONG)"  DESKCHK";
    aes(35, 1, 1, 1);                               /* menu_register */

    for (t = 0; t < 30000 && desk < 0; t += 500) {
        evnt_timer(500);
        addr_in[0] = (LONG)"EMUDESK ";
        desk = aes(13, 0, 1, 1);                    /* appl_find */
    }
    if (desk < 0)
        report("NOTFOUND\n", 0, 0);
    else {
        report("FOUND apid=%d after=%ld\n", desk, t);
        evnt_timer(3000);                           /* let it draw */
        int_in[0] = 0; int_in[1] = 10;              /* wind_get(0, WF_TOP) */
        aes(104, 2, 5, 0);
        if (int_out[1] > 0)
            report("WINDOW top=%d\n", int_out[1], 0);
        else
            report("NOWINDOW\n", 0, 0);
    }

    for (;;) {                                      /* accessories never exit */
        static WORD msg[8];
        addr_in[0] = (LONG)msg;
        aes(23, 0, 1, 1);                           /* evnt_mesag */
    }
    return 0;
}
