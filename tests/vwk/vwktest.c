/*
 * vwktest.c - programs that end without closing their virtual workstation
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * The VDI of the ROM keeps its virtual workstations in a chain, each in
 * memory of the program that opened it.  When the program is gone, that
 * memory goes to somebody else, and the chain leads through it: the VDI
 * finds rubbish there, and writes to it when the next workstation is opened
 * or closed.  Here copies of this program end like that or are killed, we
 * take their memory and fill it, open and close workstations, and look
 * whether anybody has touched it.
 *
 *   VWKTEST.PRG [log file]
 */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <osbind.h>
#include <mintbind.h>

static short contrl[12], intin[128], ptsin[128], intout[128], ptsout[128];
static void *vpb[5] = { contrl, intin, ptsin, intout, ptsout };
static short gl[16], ctl[5], ain[16], aout[16];
static long ai[8], ao[8];
static void *apb[6] = { ctl, gl, ain, aout, ai, ao };
static FILE *f;
static int pass, fail;

static void vdi(short op, short np, short ni, short h)
{
    contrl[0] = op; contrl[1] = np; contrl[3] = ni; contrl[6] = h;
    __asm__ volatile ("move.l %0,%%d1\n\tmoveq #0x73,%%d0\n\ttrap #2"
        :: "g"(vpb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}

static short aes(short op, short ni, short no, short na)
{
    ctl[0] = op; ctl[1] = ni; ctl[2] = no; ctl[3] = na; ctl[4] = 0;
    __asm__ volatile ("move.l %0,%%d1\n\tmove.w #200,%%d0\n\ttrap #2"
        :: "g"(apb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
    return aout[0];
}

static short phys;

static short vopen(void)
{
    short i;

    for (i = 0; i < 10; i++)
        intin[i] = 1;
    intin[10] = 2;
    vdi(100, 0, 11, phys);
    return contrl[6];
}

static void check(int ok, const char *what)
{
    fprintf(f, "%s  %s\n", ok ? "pass" : "FAIL", what);
    fflush(f);
    if (ok) pass++; else fail++;
}

/* take the whole memory in pieces, filled, but 100 KB */
#define NP 64
static unsigned long *piece[NP];
static long len[NP];
static int np;

static void take(void)
{
    long n, i, spare = Malloc(100000L);

    for (np = 0; np < NP; np++)
    {
        n = Malloc(-1L);
        if (n > 400000L)
            n = 400000L;
        if (n < 1000)
            break;
        n &= ~3L;
        if (!(piece[np] = (unsigned long *)Malloc(n)))
            break;
        len[np] = n;
        for (i = 0; i < n / 4; i++)
            piece[np][i] = 0x00010001UL;    /* handle 1, an odd next one */
    }
    Mfree(spare);
}

static long touched(void)
{
    long bad = 0, i;
    int k;

    for (k = 0; k < np; k++)
        for (i = 0; i < len[k] / 4; i++)
            if (piece[k][i] != 0x00010001UL)
            {
                if (!bad)
                    fprintf(f, "      %lx is %08lx\n", (long)&piece[k][i], piece[k][i]);
                bad++;
            }
    return bad;
}

static void give(void)
{
    while (np > 0)
        Mfree(piece[--np]);
}

int main(int argc, char **argv)
{
    short h[4], i, k;
    long pid;
    char msg[80];

    aes(77, 0, 5, 0);
    phys = aout[0];
    if (argc > 1 && !strcmp(argv[1], "-e"))
    {
        vopen();
        vopen();
        Pterm(contrl[6] ? 0 : 1);
    }
    if (argc > 1 && !strcmp(argv[1], "-k"))
    {
        vopen();
        for (;;)
            Fselect(1000, 0L, 0L, 0L);
    }

    f = fopen(argc > 1 ? argv[1] : "C:\\VWKTEST.LOG", "w");
    if (!f)
        return 1;
    aes(10, 0, 1, 0);
    for (k = 0; k < 12; k++)
    {
        char tail[8];

        strcpy(tail, k & 1 ? "\002-k" : "\002-e");
        pid = Pexec(100, argc > 2 ? argv[2] : "C:\\VWKTEST.PRG", tail, 0L);
        if (pid <= 0)
        {
            check(0, "start a copy");
            break;
        }
        if (k & 1)
        {
            Fselect(600, 0L, 0L, 0L);
            Pkill(pid, 9);
        }
        Pwaitpid(pid, 0, 0L);
        ain[0] = 100; ain[1] = 0;
        aes(24, 2, 1, 0);           /* evnt_timer: the AES may clean up */

        take();
        for (i = 0; i < 4; i++)
            h[i] = vopen();
        for (i = 0; i < 4; i++)
            if (h[i])
            {
                intin[0] = 3;
                vdi(25, 0, 1, h[i]);
            }
        for (i = 0; i < 4; i++)
            if (h[i])
                vdi(101, 0, 0, h[i]);
        sprintf(msg, "round %d: handles %d %d %d %d", k + 1, h[0], h[1], h[2], h[3]);
        check(h[0] && h[1] > h[0] && h[2] > h[1] && h[3] > h[2] && h[3] < 40, msg);
        check(touched() == 0, "nobody else's memory written to");
        give();
    }
    fprintf(f, "%d passed, %d failed\nDONE\n", pass, fail);
    fclose(f);
    aes(19, 0, 1, 0);
    return 0;
}
