/*
 * aes41.c - AES 4.0/4.1: what the other tests leave out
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
 * AES41.PRG checks what it can by itself and writes AES41.TXT, then opens a
 * window for the rest: a tool bar, a popup that scrolls, submenus in the popup
 * and in the menu bar.  Everything that happens is written to AES41.TXT too.
 * Quit with the closer of the window.
 *
 * It also starts itself: with the arguments "limit", "nolimit" or "argv".
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>

typedef short WORD;

#define min(a, b) (((a) < (b)) ? (a) : (b))
#define max(a, b) (((a) > (b)) ? (a) : (b))

static WORD control[5], global[16], in[16], out[16];
static long ai[8], ao[8];
static void *pb[6] = { control, global, in, out, ai, ao };

static WORD aes(int op, int ni, int no, int na)
{
    control[0] = op;
    control[1] = ni;
    control[2] = no;
    control[3] = na;
    control[4] = 0;
    __asm__ volatile (
        "move.l  %0,d1\n\t"
        "move.w  #200,d0\n\t"
        "trap    #2"
    :
    : "g"(pb)
    : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc"
    );
    return out[0];
}

typedef struct
{
    WORD next, head, tail;
    unsigned short type, flags, state;
    long spec;
    WORD x, y, w, h;
} OBJECT;

typedef struct
{
    OBJECT *tree;
    WORD menu, item, scroll, keys;
} MENU;

static FILE *f;
static WORD npass, nfail, wchar, hchar;

static void check(const char *what, long got, long want)
{
    if (got == want)
        npass++;
    else
    {
        nfail++;
        fprintf(f, "FAIL %s: %ld, not %ld\n", what, got, want);
    }
}

static void info(WORD type, WORD a, WORD b, WORD c, WORD d)
{
    char s[20];

    sprintf(s, "getinfo %d", type);
    in[0] = type;
    check(s, aes(130, 1, 5, 0), 1);
    check(s, out[1], a);
    check(s, out[2], b);
    check(s, out[3], c);
    check(s, out[4], d);
}

static WORD wget(WORD wh, WORD what)
{
    in[0] = wh;
    in[1] = what;
    return aes(104, 2, 5, 0);
}

static WORD wset(WORD wh, WORD what, WORD a, WORD b, WORD c, WORD d)
{
    in[0] = wh;
    in[1] = what;
    in[2] = a;
    in[3] = b;
    in[4] = c;
    in[5] = d;
    return aes(105, 6, 1, 0);
}

static WORD shwrite(WORD a, WORD b, WORD c, const void *cmd, const void *tail)
{
    in[0] = a;
    in[1] = b;
    in[2] = c;
    ai[0] = (long)cmd;
    ai[1] = (long)tail;
    return aes(121, 3, 1, 2);
}

/* wait for the CH_EXIT of a program, returns its exit code */
static long child(WORD id)
{
    WORD msg[8], i;

    for (i = 0; i < 100; i++)
    {
        memset(in, 0, sizeof(in));
        in[0] = 0x30;
        in[14] = 100;
        ai[0] = (long)msg;
        if ((aes(25, 16, 7, 1) & 0x10) && (msg[0] == 90) && (msg[3] == id))
            return msg[4];
    }
    return -999;
}

static OBJECT nest[] =
{
    { -1, 1, 1, 20, 0, 0, 0x1100, 100, 100, 100, 50 },
    { 0, 2, 2, 20, 0x400, 0, 0x1100, 20, 10, 60, 30 },      /* 3D */
    { 1, -1, -1, 20, 0x20, 0, 0x1100, 5, 5, 20, 10 }
};

static OBJECT tools[] =
{
    { -1, 1, 4, 20, 0, 0, 0x1100, 0, 0, 100, 20 },
    { 2, -1, -1, 26, 0x40, 0, (long)"One", 4, 2, 56, 16 },
    { 3, -1, -1, 26, 0x40, 0, (long)"Popup", 68, 2, 56, 16 },
    { 4, -1, -1, 26, 0x40, 8, (long)"Off", 132, 2, 56, 16 },
    { 0, -1, -1, 26, 0x60, 0, (long)"Tools", 196, 2, 56, 16 }
};

#define NPOP 30
static OBJECT pop[NPOP + 1], sub1[4], sub2[4], menu[19];
static char poptext[NPOP][16];

static void box(OBJECT *t, WORD n, WORD w)
{
    WORD i;

    memset(t, 0, (n + 1) * sizeof(OBJECT));
    t[0].next = -1;
    t[0].head = 1;
    t[0].tail = n;
    t[0].type = 20;
    t[0].spec = 0xff1100;
    t[0].w = w * wchar;
    t[0].h = n * hchar;
    for (i = 1; i <= n; i++)
    {
        t[i].next = (i == n) ? 0 : i + 1;
        t[i].head = t[i].tail = -1;
        t[i].type = 28;
        t[i].y = (i - 1) * hchar;
        t[i].w = w * wchar;
        t[i].h = hchar;
    }
    t[n].flags = 0x20;
}

static WORD attach(OBJECT *tree, WORD item, OBJECT *sub, WORD start, WORD scroll)
{
    static MENU m;

    m.tree = sub;
    m.menu = 0;
    m.item = start;
    m.scroll = scroll;
    m.keys = 0;
    in[0] = 1;
    in[1] = item;
    ai[0] = (long)tree;
    ai[1] = (long)&m;
    return aes(37, 2, 1, 2);
}

static void mobj(WORD i, WORD next, WORD head, WORD tail, WORD type, long spec,
                 WORD x, WORD y, WORD w, WORD h)
{
    OBJECT *o = menu + i;

    o->next = next;
    o->head = head;
    o->tail = tail;
    o->type = type;
    o->flags = 0;
    o->state = 0;
    o->spec = spec;
    o->x = x * wchar;
    o->y = y * hchar;
    o->w = w * wchar;
    o->h = h * hchar;
}

static void checks(char *me)
{
    static char env[2048], cmd[128];
    static WORD ptr[37];
    long ext[5];
    WORD msg[8], id, n, i, rest;

    info(4, 1, 1, 1, 1);
    info(5, 1, 0, 0, 0);
    info(6, 1, 1, 1, 0);
    info(8, 1, 1, 0, 0);
    info(9, 1, 1, 1, 1);
    info(10, 0x0f0a, 0, 1, 1);
    info(11, 0x01ff, 0, 7, 1);
    info(13, 1, 1, 0, 0);
    in[0] = 99;
    check("getinfo 99", aes(130, 1, 5, 0), 0);

    /* appl_read(-1) does not wait */
    in[0] = -1;
    in[1] = 16;
    ai[0] = (long)msg;
    check("appl_read(-1), nothing", aes(11, 2, 1, 1), 0);
    in[0] = global[2];
    in[1] = 16;
    msg[0] = 1234;
    ai[0] = (long)msg;
    aes(12, 2, 1, 1);
    msg[0] = 0;
    in[0] = -1;
    in[1] = 16;
    ai[0] = (long)msg;
    check("appl_read(-1)", aes(11, 2, 1, 1), 1);
    check("appl_read(-1), message", msg[0], 1234);

    /* objc_xfind */
    in[0] = 0;
    in[1] = 8;
    in[2] = 127;
    in[3] = 117;
    ai[0] = (long)nest;
    check("objc_xfind", aes(49, 4, 1, 1), 2);

    /* graf_mouse: keep and get back */
    in[0] = 258;
    ai[0] = (long)ptr;
    check("graf_mouse 258", aes(78, 1, 1, 1), 1);
    in[0] = 259;
    check("graf_mouse 259", aes(78, 1, 1, 1), 1);

    /* the environment of the AES */
    n = shwrite(8, 0, 0, NULL, NULL);
    check("env size", n > 1, 1);
    check("env set", shwrite(8, 1, 0, "AES41=yes", NULL), 1);
    check("env size after", shwrite(8, 0, 0, NULL, NULL), n + 10);
    check("env replace", shwrite(8, 1, 0, "AES41=no", NULL), 1);
    check("env size after 2", shwrite(8, 0, 0, NULL, NULL), n + 9);
    memset(env, 1, sizeof(env));
    check("env copy", shwrite(8, 2, sizeof(env), env, NULL), 0);
    for (i = 0; env[i] && strcmp(env + i, "AES41=no"); i += strlen(env + i) + 1)
        ;
    check("env has it", env[i] != 0, 1);
    rest = shwrite(8, 2, 4, env, NULL);
    check("env copy 4", rest, n + 9 - 4);
    check("env remove", shwrite(8, 1, 0, "AES41=", NULL), 1);
    check("env size at end", shwrite(8, 0, 0, NULL, NULL), n);

    /* the rest starts programs: ourselves */
    strcpy(cmd, "\5limit");
    ext[0] = (long)me;
    ext[1] = 250000L;
    ext[2] = ext[3] = ext[4] = 0;
    id = shwrite(1 | 0x100, 1, 0, ext, cmd);
    check("start with a limit", id > 0, 1);
    check("less than the limit", child(id), 1);
    strcpy(cmd, "\7nolimit");
    id = shwrite(1, 1, 0, me, cmd);
    check("no limit", child(id), 1);

    memset(env, 0, sizeof(env));
    env[0] = 0xff;
    strcpy(env + 1, "argv");
    for (i = 0; i < 60; i++)
        sprintf(env + strlen(env), " %d", i);
    id = shwrite(1, 1, 1, me, env);
    check("start with ARGV", id > 0, 1);
    check("60 arguments more", child(id), 62);

    fprintf(f, "%d passed, %d failed\n", npass, nfail);
}

static long mem_most(void)
{
    return Malloc(-1L);
}

int main(int argc, char **argv)
{
    static char me[128], title[] = "AES 4.1", name[] = " Test ";
    WORD wh, msg[8], ev, i, x, y, w, h;
    MENU m, res;

    if (aes(10, 0, 1, 0) < 0)
        return 1;
    if ((argc > 1) && !strcmp(argv[1], "limit"))
        i = (mem_most() < 250000L) ? 1 : 2;
    else if ((argc > 1) && !strcmp(argv[1], "nolimit"))
        i = (mem_most() > 300000L) ? 1 : 2;
    else if ((argc > 1) && !strcmp(argv[1], "argv"))
        i = argc;
    else
        i = 0;
    if (i)
    {
        aes(19, 0, 1, 0);
        return i;
    }

    f = fopen("AES41.TXT", "w");
    if (!f)
        return 1;
    setvbuf(f, NULL, _IONBF, 0);
    aes(77, 0, 5, 0);
    wchar = out[1];
    hchar = out[2];

    ai[0] = (long)me;
    strcpy(me, "AES41.PRG");
    aes(124, 0, 1, 1);                  /* shel_find */
    fprintf(f, "%s", me);
    if (getenv("FROMCNF"))              /* setenv in GEM.CNF */
        fprintf(f, ", FROMCNF=%s OTHER=%s", getenv("FROMCNF"), getenv("OTHER"));
    fprintf(f, "\n");
    in[0] = 0;
    aes(78, 1, 1, 1);                   /* arrow */
    checks(me);

    /* menus */
    box(pop, NPOP, 16);
    for (i = 0; i < NPOP; i++)
    {
        sprintf(poptext[i], "  Line %-2d     ", i + 1);
        pop[i+1].spec = (long)poptext[i];
    }
    pop[17].state = 8;
    box(sub1, 3, 12);
    sub1[1].spec = (long)"  Red       ";
    sub1[2].spec = (long)strdup("  More...   ");
    sub1[3].spec = (long)"  Blue      ";
    box(sub2, 3, 10);
    sub2[1].spec = (long)"  Small   ";
    sub2[2].spec = (long)"  Medium  ";
    sub2[3].spec = (long)"  Large   ";

    mobj(0, -1, 1, 5, 25, 0, 0, 0, 80, 25);
    mobj(1, 5, 2, 2, 20, 0x1100, 0, 0, 80, 1);
    mobj(2, 1, 3, 4, 25, 0, 2, 0, 12, 1);
    mobj(3, 4, -1, -1, 32, (long)" Desk ", 0, 0, 6, 1);
    mobj(4, 2, -1, -1, 32, (long)name, 6, 0, 6, 1);
    for (i = 1; i <= 4; i++)
        menu[i].h += 3;
    mobj(5, 0, 6, 15, 25, 0, 0, 1, 80, 19);
    menu[5].y += 3;
    mobj(6, 15, 7, 14, 20, 0xff1100, 2, 0, 20, 8);
    mobj(7, 8, -1, -1, 28, (long)"  About AES41...", 0, 0, 20, 1);
    for (i = 8; i <= 14; i++)           /* the AES puts the accessories there */
        mobj(i, (i == 14) ? 6 : i + 1, -1, -1, 28, (long)"--------------------", 0, i - 7, 20, 1);
    mobj(15, 5, 16, 18, 20, 0xff1100, 8, 0, 14, 3);
    mobj(16, 17, -1, -1, 28, (long)"  Plain", 0, 0, 14, 1);
    mobj(17, 18, -1, -1, 28, (long)strdup("  Colours     "), 0, 1, 14, 1);
    mobj(18, 15, -1, -1, 28, (long)strdup("  Lines       "), 0, 2, 14, 1);
    menu[18].flags = 0x20;
    fprintf(f, "attach %d", attach(menu, 17, sub1, 1, 0));
    fprintf(f, " %d", attach(sub1, 2, sub2, 2, 0));
    fprintf(f, " %d", attach(menu, 18, pop, 1, 1));
    fprintf(f, " %d\n", attach(pop, 18, sub1, 1, 0));
    in[0] = 1;
    ai[0] = (long)menu;
    aes(30, 1, 1, 1);

    for (i = 1; i <= 4; i++)
        tools[i].h = hchar + 2;
    tools[0].h = hchar + 6;

    in[0] = 0x3f;                       /* name, closer, fuller, mover, info, sizer */
    in[1] = 60;
    in[2] = 60;
    in[3] = 360;
    in[4] = 100;
    wh = aes(100, 5, 1, 0);
    wset(wh, 2, (long)title >> 16, (WORD)(long)title, 0, 0);
    wset(wh, 3, (long)"The info line" >> 16, (WORD)(long)"The info line", 0, 0);
    wget(wh, 4);
    fprintf(f, "set tool bar %d", wset(wh, 30, (long)tools >> 16, (WORD)(long)tools, 0, 0));
    wget(wh, 30);
    fprintf(f, " %d\n", *(OBJECT **)&out[1] == tools);
    in[0] = wh;
    in[1] = 60;
    in[2] = 60;
    in[3] = 360;
    in[4] = 100;
    aes(101, 5, 1, 0);
    wget(wh, 4);
    fprintf(f, "work %d %d %d %d", out[1], out[2], out[3], out[4]);
    wget(wh, 31);
    fprintf(f, ", tools %d %d %d %d", out[1], out[2], out[3], out[4]);
    wget(wh, 32);
    fprintf(f, ", next %d %d\n", out[3], out[4]);

    for (;;)
    {
        ai[0] = (long)msg;
        aes(23, 0, 1, 1);
        if (msg[0] != 20)
            fprintf(f, "msg %d: %d %d %d %d %d\n", msg[0], msg[3], msg[4], msg[5], msg[6], msg[7]);
        if (msg[0] == 22)
            break;
        switch(msg[0])
        {
        case 10:
            in[0] = msg[3];
            in[1] = 1;
            ai[0] = (long)menu;
            aes(33, 2, 1, 1);
            fprintf(f, "  from %s\n", (*(OBJECT **)&msg[5] == menu) ? "menu" :
                    (*(OBJECT **)&msg[5] == sub1) ? "sub1" :
                    (*(OBJECT **)&msg[5] == sub2) ? "sub2" :
                    (*(OBJECT **)&msg[5] == pop) ? "pop" : "?");
            break;
        case 21:
            wset(wh, 10, 0, 0, 0, 0);
            break;
        case 27:
        case 28:
            wset(wh, 5, msg[4], msg[5], msg[6], msg[7]);
            break;
        case 37:
            if (msg[4] == 4)            /* the tool bar goes, and comes back */
            {
                wset(wh, 30, 0, 0, 0, 0);
                wget(wh, 4);
                fprintf(f, "  without: %d %d %d %d\n", out[1], out[2], out[3], out[4]);
                in[0] = 500;
                in[1] = 0;
                aes(24, 2, 1, 0);
                wset(wh, 30, (long)tools >> 16, (WORD)(long)tools, 0, 0);
            }
            if (msg[4] == 2)
            {
                wget(wh, 31);
                x = out[1];
                y = out[2];
                m.tree = pop;
                m.menu = 0;
                m.item = 15;
                m.scroll = 1;
                m.keys = 0;
                memset(&res, 0, sizeof(res));
                in[0] = x + 68;
                in[1] = y;
                ai[0] = (long)&m;
                ai[1] = (long)&res;
                ev = aes(36, 2, 1, 2);
                fprintf(f, "  popup %d: %s %d\n", ev, (res.tree == pop) ? "pop" :
                        (res.tree == sub1) ? "sub1" : (res.tree == sub2) ? "sub2" : "-", res.item);
            }
            break;
        case 20:
            in[0] = 1;
            aes(107, 1, 1, 0);
            ev = 11;
            for (;;)
            {
                wget(wh, ev);
                if (!out[3] || !out[4])
                    break;
                x = out[1];
                y = out[2];
                w = out[3];
                h = out[4];
                {
                    static OBJECT white = { -1, -1, -1, 20, 0x20, 0, 0x70, 0, 0, 2000, 1000 };

                    in[0] = 0;
                    in[1] = 0;
                    in[2] = max(x, msg[4]);
                    in[3] = max(y, msg[5]);
                    in[4] = min(x + w, msg[4] + msg[6]) - in[2];
                    in[5] = min(y + h, msg[5] + msg[7]) - in[3];
                    ai[0] = (long)&white;
                    if ((in[4] > 0) && (in[5] > 0))
                        aes(42, 6, 1, 1);
                }
                ev = 12;
            }
            in[0] = 0;
            aes(107, 1, 1, 0);
            break;
        }
    }

    in[0] = wh;
    aes(102, 1, 1, 0);
    in[0] = wh;
    aes(103, 1, 1, 0);
    aes(19, 0, 1, 0);
    fprintf(f, "end\n");
    fclose(f);

    return nfail != 0;
}
