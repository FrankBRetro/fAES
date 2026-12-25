/*
 * planes.c - workspaces with fewer planes: a picture, checks, and how long it takes
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

/*
 * PLANES.PRG without arguments opens the workspaces one after the other and starts
 * itself in each; with "run" it draws and measures.  Results go to PLANES.TXT.
 * The mode comes from PLANES.ARG if there is one: hexadecimal numbers for
 * shel_write(0x57), such as 4101 (640 x 200, one plane).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>

static short ctl[5], gl[16], in[16], out[16];
static long ai[8], ao[8];
static void *ab[6] = { ctl, gl, in, out, ai, ao };
static short c[12], ii[256], pi[256], io[128], po[128];
static void *vb[5] = { c, ii, pi, io, po };
static short h, wx, wy;
static FILE *f;
static int fails;

static void trap2(long d1, short d0)
{
    __asm__ volatile ("move.l %0,d1\n\tmove.w %1,d0\n\ttrap #2" :: "g"(d1), "g"(d0)
                      : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}

static short aes(int op, int ni, int no, int na)
{
    ctl[0] = op;
    ctl[1] = ni;
    ctl[2] = no;
    ctl[3] = na;
    ctl[4] = 0;
    trap2((long)ab, 200);
    return out[0];
}

static void vdi(int op, int np, int ni)
{
    c[0] = op;
    c[1] = np;
    c[3] = ni;
    c[6] = h;
    trap2((long)vb, 115);
}

static long hz;

static long rd(void)
{
    hz = *(volatile long *)0x4ba;
    return 0;
}

static long now(void)
{
    Supexec(rd);
    return hz * 5;
}

static void check(const char *s, long got, long want)
{
    if (got == want)
        return;
    fails++;
    fprintf(f, "FAIL %s: %ld, not %ld\n", s, got, want);
}

static void set(int op, int v)
{
    ii[0] = v;
    vdi(op, 0, 1);
}

static void text(int x, int y, const char *s)
{
    int i;

    for (i = 0; s[i]; i++)
        ii[i] = s[i];
    pi[0] = x;
    pi[1] = y;
    vdi(8, 1, i);
}

static void rect(int op, int x, int y, int x2, int y2)
{
    pi[0] = x;
    pi[1] = y;
    pi[2] = x2;
    pi[3] = y2;
    vdi(op, 2, 0);
}

static short pixel(int x, int y)
{
    pi[0] = x;
    pi[1] = y;
    vdi(105, 1, 0);
    return io[1];
}

typedef struct { void *p; short w, h, wd, st, pl, r[3]; } FDB;

static void copy(int mode, FDB *s, int sx, int sy, FDB *d, int dx, int dy, int w, int hh)
{
    *(FDB **)&c[7] = s;
    *(FDB **)&c[9] = d;
    pi[0] = sx;
    pi[1] = sy;
    pi[2] = sx + w - 1;
    pi[3] = sy + hh - 1;
    pi[4] = dx;
    pi[5] = dy;
    pi[6] = dx + w - 1;
    pi[7] = dy + hh - 1;
    ii[0] = mode;
    vdi(109, 4, 1);
}

static void clip(int on, int x, int y, int x2, int y2)
{
    ii[0] = on;
    pi[0] = x;
    pi[1] = y;
    pi[2] = x2;
    pi[3] = y2;
    vdi(129, 2, 1);
}

static int run(void)
{
    static FDB scr, mem;
    static short bits[4 * 16 * 64];
    static char line[82];
    int i, k, b, planes, ncol, cols, old;
    long t;

    aes(77, 0, 5, 0);
    h = out[0];
    for (i = 0; i < 10; i++)
        ii[i] = 1;
    ii[10] = 2;
    vdi(100, 0, 11);
    h = c[6];
    wx = io[0] + 1;
    wy = io[1] + 1;
    ncol = io[13];
    cols = wx / 8;
    ii[0] = 1;
    vdi(102, 0, 1);
    planes = io[4];
    f = fopen("C:\\PLANES.TXT", "a");
    fprintf(f, "== %d x %d, %d colours, %d planes, AES %d planes\n", wx, wy, ncol, planes, gl[10]);
    check("colours", ncol, 1L << planes);
    check("planes of the AES", gl[10], planes);
    in[0] = 256;
    aes(78, 1, 1, 1);

    /* a picture */
    set(32, 1);
    set(23, 1);
    set(25, 0);
    rect(114, 0, 0, wx - 1, wy - 1);
    set(25, 1);
    rect(114, 3, 20, 40, 60);
    set(25, 2);
    rect(114, 50, 20, 100, 60);
    set(25, 3);
    rect(114, 110, 20, 150, 60);
    check("rectangle, left", pixel(3, 40), 1);
    check("rectangle, beside it", pixel(2, 40), 0);
    check("rectangle, right", pixel(40, 40), 1);
    check("rectangle, beside it", pixel(41, 40), 0);
    check("rectangle, pen 2", pixel(70, 40), (ncol > 2) ? 2 : 1);
    check("rectangle, pen 3", pixel(130, 40), (ncol > 2) ? 3 : 1);
    ii[0] = 0;
    ii[1] = 5;
    vdi(39, 0, 2);
    text(0, 0, "Aligned text, 8 x 8");
    text(3, 10, "Text that is not aligned");
    set(22, 2);
    text(160, 0, "Pen 2");
    set(22, 1);
    set(32, 3);
    text(8, 24, "XOR XOR");
    set(32, 2);
    text(160, 24, "Transparent");
    set(32, 1);
    set(106, 1);
    text(160, 34, "Bold");
    set(106, 0);
    ii[0] = 2;
    ii[1] = 4;
    set(23, 2);
    set(24, 4);
    rect(114, 160, 44, 220, 60);
    set(23, 1);
    /* a frame that is filled, for v_contourfill() */
    set(17, 1);
    for (i = 0; i < 5; i++)
    {
        static const short px[5] = { 230, 300, 300, 230, 230 }, py[5] = { 20, 20, 60, 60, 20 };

        pi[2*i] = px[i];
        pi[2*i+1] = py[i];
    }
    vdi(6, 5, 0);
    set(25, 1);
    pi[0] = 260;
    pi[1] = 40;
    ii[0] = 1;
    vdi(103, 1, 1);
    check("contour fill inside", pixel(280, 50), 1);
    check("contour fill outside", pixel(305, 50), 0);

    /* memory and back, shifted */
    mem.p = bits;
    mem.w = 256;
    mem.h = 64;
    mem.wd = 16;
    mem.pl = planes;
    copy(3, &scr, 0, 0, &mem, 0, 0, 160, 64);
    copy(3, &mem, 0, 0, &scr, 5, 70, 160, 64);
    check("memory and back", pixel(8, 110), pixel(3, 40));
    check("memory and back, pen 2", pixel(75, 110), pixel(70, 40));
    /* on the screen: down, overlapping, with a clip rectangle */
    clip(1, 0, 0, wx - 1, 180);
    copy(3, &scr, 0, 64, &scr, 160, 70, 160, 70);
    copy(3, &scr, 160, 70, &scr, 160, 74, 150, 70);
    check("copy down", pixel(168, 120), pixel(8, 110));
    clip(0, 0, 0, 0, 0);
    text(0, 184, "The last line of the picture");
    in[0] = 5000;                       /* time to look at it */
    in[1] = 0;
    aes(24, 2, 1, 0);

    /* how long it takes */
    for (i = 0; i < 80; i++)
        line[i] = 33 + (i * 7 & 63);
    line[cols] = 0;
    old = Blitmode(-1);
    for (b = 0; b < 2; b++)
    {
        if (b && !(old & 2))
            break;
        Blitmode((old & ~1) | b);
        t = now();
        for (i = 0; i < 20; i++)
            for (k = 0; k < 25; k++)
                text(0, k * 8, line);
        fprintf(f, "%s: 500 lines of text %ld ms", b ? "blitter" : "none   ", now() - t);
        t = now();
        for (i = 0; i < 100; i++)
            copy(3, &scr, 0, 8, &scr, 0, 0, wx, 192);
        fprintf(f, ", 100 scrolls %ld", now() - t);
        t = now();
        for (i = 0; i < 100; i++)
            rect(114, 0, 0, wx - 1, wy - 1);
        fprintf(f, ", 100 fills %ld", now() - t);
        set(25, 0);
        t = now();
        for (i = 0; i < 200; i++)
        {
            copy(3, &scr, 0, 8, &scr, 0, 0, wx, 192);
            text(0, 192, line);
        }
        fprintf(f, ", 200 lines of output %ld\n", now() - t);
        set(25, 1);
    }
    Blitmode(old);
    fprintf(f, "%d failed\n", fails);
    fclose(f);
    vdi(101, 0, 0);
    aes(19, 0, 1, 0);

    return 0;
}

int main(int argc, char **argv)
{
    static short modes[8] = { 0x4001, 0x4101, 0x4000, 0x4200, 0x4100 };
    static short msg[8];
    int n = 5, i, id;
    unsigned int m;

    if (aes(10, 0, 1, 0) < 0)
        return 1;
    if (argc > 1)
        return run();

    remove("C:\\PLANES.TXT");
    f = fopen("C:\\PLANES.ARG", "r");
    if (f)
    {
        for (n = 0; (n < 8) && (fscanf(f, "%x", &m) == 1); n++)
            modes[n] = m;
        fclose(f);
    }
    for (i = 0; i < n; i++)
    {
        in[0] = 0x57;
        in[1] = 0;
        in[2] = modes[i];
        ai[0] = (long)"C:\\PLANES.PRG";
        ai[1] = (long)"\3run";
        id = aes(121, 3, 1, 2);
        if (!id)
            continue;
        do                              /* until it has gone */
        {
            ai[0] = (long)msg;
            aes(23, 0, 1, 1);
        }
        while (msg[0] != 90);
    }
    aes(19, 0, 1, 0);

    return 0;
}
