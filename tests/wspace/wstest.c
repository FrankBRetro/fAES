/*
 * wstest.c - workspaces: several screens, each with programs of its own
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * Needs the SpriNT kernel and the AES loaded from disk.  WSTEST.PRG opens a
 * second workspace with another copy of itself in it, and checks that the
 * two do not get in each other's way:
 *
 *   info     appl_getinfo(AI_WORKSPACE): one workspace, ours, shown
 *   open     shel_write(SHW_WORKSPACE, WSO_OPEN) starts the copy in
 *            workspace 2, which is shown then
 *   lock     we hold wind_update(BEG_UPDATE) and BEG_MCTRL; the copy gets
 *            both at once all the same
 *   windows  the copy's window is not among ours, nor the other way round
 *   screen   what the copy draws while it is hidden is on its own screen,
 *            and none of it on the one that is shown
 *   colours  vs_color() of the hidden copy does not change what we see;
 *            vq_color() gives each its own
 *   mouse    the hidden copy hides the pointer: ours stays on
 *   button   graf_mkstate() of the hidden copy: no button
 *   alert    the hidden copy waits in form_alert(): we go on; it can end by
 *            itself when shown (appl_tplay() presses Return)
 *   close    WSO_CLOSE: the copy ends, the workspace goes, memory is back
 *   many     as many as there is memory for, and all of them closed
 *
 * Results in C:\\WSTEST.TXT.
 */

#include <osbind.h>
#include <mintbind.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef short WORD;

static WORD control[5], global[15], int_in[16], int_out[16];
static long addr_in[8], addr_out[8];
static void *aespb[6] = { control, global, int_in, int_out, addr_in, addr_out };

static WORD aes(WORD op, WORD nin, WORD nout, WORD nain)
{
    control[0] = op;
    control[1] = nin;
    control[2] = nout;
    control[3] = nain;
    control[4] = 0;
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

#define MU_MESAG    0x10
#define MU_TIMER    0x20
#define WM_REDRAW   20
#define WM_TOPPED   21
#define AP_TERM     50
#define CH_EXIT     80

static WORD deskx, desky, deskw, deskh, wchar, hchar;
static FILE *report;
static int npass, nfail;

static long hz200;

static long read_hz200(void)
{
    hz200 = *(volatile long *)0x4baL;
    return 0;
}

static long ticks(void)
{
    Supexec(read_hz200);
    return hz200;
}

static WORD update(WORD how)
{
    int_in[0] = how;
    return aes(107, 1, 1, 0);
}

static WORD wget(WORD wh, WORD what, WORD *out)
{
    int_in[0] = wh;
    int_in[1] = what;
    aes(104, 2, 5, 0);
    memcpy(out, int_out + 1, 4 * sizeof(WORD));
    return int_out[0];
}

static WORD wset(WORD wh, WORD what, WORD a, WORD b, WORD c, WORD d)
{
    int_in[0] = wh;
    int_in[1] = what;
    int_in[2] = a; int_in[3] = b; int_in[4] = c; int_in[5] = d;
    return aes(105, 6, 1, 0);
}

static void wptr(WORD wh, WORD what, const char *s)
{
    wset(wh, what, (WORD)((long)s >> 16), (WORD)(long)s, 0, 0);
}

/* wait for a message, 'ms' at most */
static WORD wait_msg(WORD *msg, long ms)
{
    memset(int_in, 0, sizeof(int_in));
    int_in[0] = MU_MESAG | MU_TIMER;
    int_in[14] = (WORD)(ms & 0xffff);
    int_in[15] = (WORD)(ms >> 16);
    addr_in[0] = (long)msg;
    return (aes(25, 16, 7, 1) & MU_MESAG) != 0;
}

/* ---- the VDI -------------------------------------------------------------- */

static WORD vcontrl[12], vintin[128], vptsin[128], vintout[128], vptsout[128];
static void *vdipb[5] = { vcontrl, vintin, vptsin, vintout, vptsout };
static WORD vh;

static void vdi(WORD op, WORD npts, WORD nint)
{
    vcontrl[0] = op;
    vcontrl[1] = npts;
    vcontrl[3] = nint;
    vcontrl[6] = vh;
    __asm__ volatile
    (
        "move.l  %0,d1\n\t"
        "moveq   #0x73,d0\n\t"
        "trap    #2"
    :
    : "g"(vdipb)
    : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc"
    );
}

static void open_vdi(void)
{
    WORD i;

    aes(77, 0, 5, 0);
    vh = int_out[0];
    for (i = 0; i < 10; i++)
        vintin[i] = 1;
    vintin[10] = 2;
    vdi(100, 0, 11);
    vh = vcontrl[6];
}

static void bar(WORD colour, WORD x, WORD y, WORD w, WORD h)
{
    vintin[0] = 1; vdi(23, 0, 1);           /* solid */
    vintin[0] = colour; vdi(25, 0, 1);
    vptsin[0] = x; vptsin[1] = y; vptsin[2] = x + w - 1; vptsin[3] = y + h - 1;
    vdi(114, 2, 0);
}

/* the VDI's value of the colour of a pixel */
static WORD pixel(WORD x, WORD y)
{
    vptsin[0] = x; vptsin[1] = y;
    vdi(105, 1, 0);
    return vintout[1];
}

static void set_colour(WORD n, WORD r, WORD g, WORD b)
{
    vintin[0] = n; vintin[1] = r; vintin[2] = g; vintin[3] = b;
    vdi(14, 0, 4);
}

/* what the hardware has for colour 2 */
static WORD register2(void)
{
    long sp = Super(0L), vdo = 0, *jar = *(long **)0x5a0;
    WORD v;

    for (; jar && jar[0]; jar += 2)
        if (jar[0] == 0x5f56444fL)
            vdo = jar[1];
    v = *(volatile WORD *)((vdo >> 16) == 3 ? 0xffff9808L : (vdo >> 16) == 2 ? 0xffff8404L : 0xffff8244L);
    Super((void *)sp);
    return v;
}


static WORD red_of(WORD n)
{
    vintin[0] = n; vintin[1] = 0;
    vdi(26, 0, 2);
    return vintout[1];
}

/* ---- both ------------------------------------------------------------------ */

#define MT_HELLO    0x4d20      /* copy: workspace, window */
#define MT_DO       0x4d21      /* do step msg[3] */
#define MT_DONE     0x4d22      /* done, 4 results */

static WORD apid;

static void send(WORD to, WORD type, WORD a, WORD b, WORD c, WORD d, WORD e)
{
    WORD msg[8];

    msg[0] = type; msg[1] = apid; msg[2] = 0;
    msg[3] = a; msg[4] = b; msg[5] = c; msg[6] = d; msg[7] = e;
    int_in[0] = to; int_in[1] = 16;
    addr_in[0] = (long)msg;
    aes(12, 2, 1, 1);
}

static WORD await(WORD type, WORD *msg, long ms)
{
    long end = ticks() + ms / 5;

    while (ticks() < end)
        if (wait_msg(msg, 100L) && msg[0] == type)
            return 1;
    return 0;
}

static WORD wsinfo(WORD *out)
{
    int_in[0] = 0x5753;
    aes(130, 1, 5, 0);
    memcpy(out, int_out + 1, 4 * sizeof(WORD));
    return int_out[0];
}

static WORD wsdo(WORD op, WORD n, char *cmd, char *tail)
{
    int_in[0] = 0x57; int_in[1] = op; int_in[2] = n;
    addr_in[0] = (long)cmd; addr_in[1] = (long)tail;
    return aes(121, 3, 1, 2);
}

static WORD window(const char *name, WORD x, WORD y, WORD w, WORD h)
{
    WORD wh;

    int_in[0] = 1;
    int_in[1] = deskx; int_in[2] = desky; int_in[3] = deskw; int_in[4] = deskh;
    wh = aes(100, 5, 1, 0);
    wptr(wh, 2, name);
    int_in[0] = wh;
    int_in[1] = x; int_in[2] = y; int_in[3] = w; int_in[4] = h;
    aes(101, 5, 1, 0);
    return wh;
}

/* ---- the copy -------------------------------------------------------------- */

static int copy(WORD parent)
{
    WORD msg[8], i[4], wh, r[4];
    long t;

    int_in[0] = 9; int_in[1] = 1; int_in[2] = 0;
    addr_in[0] = addr_in[1] = 0;
    aes(121, 3, 1, 2);
    wsinfo(i);
    wh = window(" the copy ", 200, 60, 200, 80);
    send(parent, MT_HELLO, i[1], wh, 0, 0, 0);
    for (;;)
    {
        if (!wait_msg(msg, 60000L) || msg[0] == AP_TERM)
            break;
        if (msg[0] == WM_REDRAW)
        {
            wget(wh, 4, r);
            update(1);
            bar(0, r[0], r[1], r[2], r[3]);
            update(0);
        }
        if (msg[0] != MT_DO)
            continue;
        r[0] = r[1] = r[2] = r[3] = 0;
        switch (msg[3])
        {
        case 1:                 /* both locks */
            t = ticks();
            update(1); update(3);
            r[0] = (WORD)((ticks() - t) * 5);
            update(2); update(0);
            break;
        case 2:                 /* windows: ours on top, the parent's unknown */
            wget(0, 10, i);
            r[0] = i[0] == wh;
            int_in[0] = 45; int_in[1] = 60;
            r[1] = aes(106, 2, 1, 0);
            break;
        case 3:                 /* draw */
            bar(1, 40, 60, 60, 40);
            r[0] = pixel(50, 70);
            break;
        case 4:                 /* colours */
            set_colour(1, 1000, 0, 0);
            r[0] = red_of(1);
            break;
        case 9:                 /* ... with the XBIOS */
            Setcolor(2, 0x0123);
            r[0] = register2();
            break;
        case 5:                 /* the pointer */
            vdi(123, 0, 0);
            vdi(123, 0, 0);
            break;
        case 6:
            vintin[0] = 1; vdi(122, 0, 1);
            vintin[0] = 1; vdi(122, 0, 1);
            break;
        case 7:                 /* the button */
            aes(79, 0, 5, 0);
            r[0] = int_out[3];
            break;
        case 8:
            send(parent, MT_DONE, 8, 0, 0, 0, 0);
            int_in[0] = 1;
            addr_in[0] = (long)"[1][An alert in|a hidden workspace][OK|No]";
            r[0] = aes(52, 1, 1, 1);
            msg[3] = 9;
            break;
        }
        send(parent, MT_DONE, msg[3], r[0], r[1], r[2], r[3]);
    }
    int_in[0] = wh; aes(102, 1, 1, 0);
    int_in[0] = wh; aes(103, 1, 1, 0);
    vdi(101, 0, 0);
    aes(19, 0, 1, 0);
    return 0;
}

/* ---- the first one --------------------------------------------------------- */

static void line(int ok, const char *what, const char *detail)
{
    if (ok >= 0)
        ok ? npass++ : nfail++;
    fprintf(report, "%s %-8s %s\n", ok < 0 ? "INFO" : ok ? "PASS" : "FAIL", what, detail);
    fflush(report);
}

static WORD ask(WORD id, WORD step, WORD *msg)
{
    send(id, MT_DO, step, 0, 0, 0, 0);
    return await(MT_DONE, msg, 5000L);
}

static void gone(void)
{
    WORD i[4], n;

    for (n = 0; n < 50; n++)
    {
        wsinfo(i);
        if (i[0] == 1)
            break;
        wait_msg((WORD[8]){ 0 }, 200L);
    }
}

/* SpriNT: who has which memory */
/* KB free in all: the pieces, not only the largest */
static long freekb(void)
{
    static char b[4096];
    char *q, *k;
    long n = 0, sum = 0;
    int fd = Fopen("U:\\KERN\\MEMMAP", 0);

    if (fd < 0)
        return Mxalloc(-1L, 0) / 1024;
    n = Fread(fd, sizeof(b) - 1L, b);
    Fclose(fd);
    b[n > 0 ? n : 0] = 0;
    for (q = b; (q = strstr(q, "K free")) != NULL; q++)
    {
        for (k = q; k > b && k[-1] >= '0' && k[-1] <= '9'; k--)
            ;
        sum += atol(k);
    }
    return sum;
}

static void memmap(const char *when)
{
    static char b[2048];
    int fd = Fopen("U:\\KERN\\MEMMAP", 0);
    long n;

    if (fd < 0)
        return;
    n = Fread(fd, sizeof(b) - 1, b);
    Fclose(fd);
    if (n > 0)
    {
        b[n] = 0;
        fprintf(report, "INFO memory %s:\n%s", when, b);
    }
}

int main(int argc, char **argv)
{
    static char s[200], tail[20];
    WORD msg[8], i[4], id = -1, wh, n, r[4], k, before_red;
    long before = 0, after;

    apid = aes(10, 0, 1, 0);
    wget(0, 4, r);
    deskx = r[0]; desky = r[1]; deskw = r[2]; deskh = r[3];
    open_vdi();
    aes(77, 0, 5, 0);
    wchar = int_out[1]; hchar = int_out[2];
    if (argc > 1)
        return copy(atoi(argv[1]));

    report = fopen("C:\\WSTEST.TXT", "w");
    int_in[0] = 0; addr_in[0] = 0;
    aes(78, 1, 1, 1);

    n = wsinfo(i);
    sprintf(s, "supported %d: %d there, mine %d, shown %d, next %d", n, i[0], i[1], i[2], i[3]);
    line(n == 1 && i[0] == 1 && i[1] == 1 && i[2] == 1 && i[3] == 2, "info", s);
    if (n != 1)
        goto out;

    sprintf(tail + 1, "%d", apid);
    tail[0] = strlen(tail + 1);
    wh = window(" the first ", 20, 40, 300, 100);
    wait_msg(msg, 500L);
    wget(wh, 4, r);
    bar(0, r[0], r[1], r[2], r[3]);

    for (k = 0; k < 2; k++)         /* the second time for the memory */
    {
        before = Mxalloc(-1L, 0);
        n = wsdo(0, 0, "C:\\WSTEST.PRG", tail);
        id = await(MT_HELLO, msg, 15000L) ? msg[1] : -1;
        wsinfo(i);
        sprintf(s, "returned %d, the copy (id %d) is in %d, shown %d, there are %d", n, id, id >= 0 ? msg[3] : 0, i[2], i[0]);
        line(n == 2 && id >= 0 && msg[3] == 2 && i[2] == 2 && i[0] == 2, "open", s);
        if (id < 0)
            goto out;
        if (k)
            break;
        wait_msg(msg, 1000L);

        update(1); update(3);
        n = ask(id, 1, msg);
        update(2); update(0);
        sprintf(s, "answer %d after %d ms", n, msg[4]);
        line(n && msg[4] < 200, "lock", s);

        n = ask(id, 2, msg);
        wget(0, 10, r);
        sprintf(s, "the copy's is on top there: %d, at our title it finds %d; on top here: %d", msg[4], msg[5], r[0] == wh);
        line(n && msg[4] == 1 && msg[5] == 0 && r[0] == wh, "windows", s);

        n = wsdo(1, 1, NULL, NULL);
        wait_msg(msg, 1000L);
        sprintf(s, "%d", n);
        line(n == 1, "show", s);
        n = pixel(50, 70);
        ask(id, 3, msg);
        sprintf(s, "pixel here %d before, %d after; there %d", n, pixel(50, 70), msg[4]);
        line(n == 0 && pixel(50, 70) == 0 && msg[4] == 1, "screen", s);

        before_red = red_of(1);
        ask(id, 4, msg);
        sprintf(s, "red of colour 1 here %d before, %d after; there %d", before_red, red_of(1), msg[4]);
        line(red_of(1) == before_red && msg[4] > 900, "colours", s);

        before_red = register2();
        n = ask(id, 9, msg);
        r[0] = register2();
        wsdo(1, 2, NULL, NULL);
        r[1] = register2();
        wsdo(1, 1, NULL, NULL);
        sprintf(s, "here %04x before, %04x after; there %04x; here again %04x", before_red & 0xffff, r[0] & 0xffff, r[1] & 0xffff, register2() & 0xffff);
        line(n && r[0] == before_red && r[1] != before_red && register2() == before_red, "Setcolor", s);

        ask(id, 5, msg);
        wait_msg(msg, 3000L);       /* a picture now shows our pointer */
        ask(id, 6, msg);
        ask(id, 7, msg);
        sprintf(s, "%d", msg[4]);
        line(msg[4] == 0, "button", s);

        send(id, MT_DO, 8, 0, 0, 0, 0);
        n = await(MT_DONE, msg, 3000L);
        wait_msg(msg, 1500L);
        after = ticks();
        update(1);
        aes(24, 2, 1, 0);
        update(0);
        sprintf(s, "it waits: %d, we took %ld ms", n, (ticks() - after) * 5);
        line(n && ticks() - after < 100, "alert", s);
        wsdo(1, 2, NULL, NULL);
        wait_msg(msg, 2500L);       /* a picture shows it */
        {
            static struct { long kind, value; } key[2] = { { 0, 100L }, { 3, 0x1c0d0000L } };

            int_in[0] = 2; int_in[1] = 100;
            addr_in[0] = (long)key;
            aes(14, 2, 1, 1);
        }
        n = await(MT_DONE, msg, 6000L);
        sprintf(s, "it ended: %d, button %d", n, n ? msg[4] : 0);
        line(n && msg[4] == 1, "alert2", s);

        n = wsdo(2, 2, NULL, NULL);
        gone();
        wsinfo(i);
        sprintf(s, "returned %d, %d there, shown %d", n, i[0], i[2]);
        line(n == 1 && i[0] == 1 && i[2] == 1, "close", s);
        wait_msg(msg, 1000L);
    }
    n = wsdo(2, 2, NULL, NULL);
    gone();
    wait_msg(msg, 1000L);
    after = Mxalloc(-1L, 0);
    sprintf(s, "%ld bytes not back", before - after);
    line(before - after < 1024, "memory", s);

    memmap("before");
    before = freekb();
    for (k = 2; k < 10; k++)
    {
        n = wsdo(0, 0, "C:\\WSTEST.PRG", tail);
        if (n != k)
            break;
        await(MT_HELLO, msg, 15000L);
    }
    sprintf(s, "%d opened, the next returned %d, then %ld KB free", k - 2, n, Mxalloc(-1L, 0) / 1024);
    line(k > 3, "many", s);
    wait_msg(msg, 1000L);
    for (n = 2; n < k; n++)
        wsdo(2, n, NULL, NULL);
    gone();
    for (n = 0; n < 10; n++)
        wait_msg(msg, 500L);
    wsinfo(i);
    after = freekb();
    sprintf(s, "%d there, shown %d, %ld KB not back", i[0], i[2], before - after);
    line(i[0] == 1 && i[2] == 1 && before - after < 40, "all gone", s);
    memmap("after");

    int_in[0] = wh; aes(102, 1, 1, 0);
    int_in[0] = wh; aes(103, 1, 1, 0);
out:
    fprintf(report, "DONE pass=%d fail=%d\n", npass, nfail);
    fclose(report);
    vdi(101, 0, 0);
    aes(19, 0, 1, 0);
    return 0;
}
