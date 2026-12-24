/*
 * aesui.c - the AES's interactive functions, tested without a user
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * Build: m68k-atari-mint-gcc -O2 aesui.c -o AESUI.PRG
 *
 * Run AESUI.PRG from the desktop under MiNT, with the EmuTOS AES or with
 * MultiTOS's, and leave the mouse alone.  It starts a second copy of
 * itself, the "player", which plays mouse and key events with
 * appl_tplay() while this copy is inside form_do(), fsel_input() etc.
 * These are the functions that AESCONF skips, and the rules for menu bars
 * and windows of several programs.
 *
 * Results go to AESUI.TXT: PASS/FAIL lines, INFO lines (values where AESs
 * may differ: compare the files) and "DONE pass=N fail=N".  A function
 * that does not come back is helped out after 4 seconds by a Return key
 * and a click ("stuck").
 *
 * AESUI.ARG can hold letters for the tests to run, see main(): MultiTOS
 * does not come back from form_do(), graf_dragbox() etc. with a click from
 * appl_tplay() (it looks at the real mouse), so there use "mkwrfn".
 */

#include <osbind.h>
#include <mintbind.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>

typedef short WORD;

static WORD control[5], global[15], int_in[16], int_out[16];
static long addr_in[8], addr_out[8];
static void *aespb[6] = { control, global, int_in, int_out, addr_in, addr_out };

/* an AES call: nin words, then naddr pointers */
static WORD aes(WORD op, WORD nin, WORD nout, WORD naddr, ...)
{
    va_list ap;
    int i;

    va_start(ap, naddr);
    for (i = 0; i < nin; i++)
        int_in[i] = (WORD)va_arg(ap, int);
    for (i = 0; i < naddr; i++)
        addr_in[i] = (long)va_arg(ap, void *);
    va_end(ap);
    memset(int_out, 0, sizeof(int_out));
    control[0] = op;
    control[1] = nin;
    control[2] = nout;
    control[3] = naddr;
    control[4] = op == 112 ? 1 : 0;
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

typedef struct {
    WORD next, head, tail;
    unsigned short type, flags, state;
    long spec;
    WORD x, y, w, h;
} OBJECT;

typedef struct {
    char *text, *tmplt, *valid;
    WORD font, r1, just, color, r2, thick, txtlen, tmplen;
} TEDINFO;

typedef struct {
    OBJECT *tree;
    WORD menu, item, scroll, keystate;
} MENU;

#define G_BOX       20
#define G_IBOX      25
#define G_BUTTON    26
#define G_STRING    28
#define G_FTEXT     29
#define G_TITLE     32
#define SELECTABLE  0x01
#define DEFAULT     0x02
#define EXIT        0x04
#define EDITABLE    0x08
#define LASTOB      0x20

#define MN_SELECTED 10
#define WM_TOPPED   21

#define MT_PLAY     0x4d41
#define MT_BAR      0x4d42      /* player: show (msg[3]=1) or remove your menu bar */
#define MT_WIN      0x4d43      /* player: open (1) or close (0) a window */
#define MT_QUIT     0x4d44
#define MT_ACK      0x4d45
#define MT_LATE     0x4d46      /* player: graf_rubbox() in a second */

/* ---- shared by both copies --------------------------------------------- */

typedef struct { long event, value; } EVNT;

static struct shared {
    EVNT ev[64];
    WORD n, delay;
    volatile WORD busy;         /* the tested function has not returned yet */
    volatile WORD stuck;
    volatile WORD lowfirst;     /* appl_tplay() values: x, state in the low word */
    WORD parent;
    WORD win;                   /* the player's window */
    WORD meddle;                /* set and remove the menu bar before playing */
    char cmd[128], tail[128];   /* what shel_read() told the player */
} *sh;

static WORD apid, player;
static WORD wchar, hchar, wbox, hbox;

static void wait(long ms)
{
    aes(24, 2, 1, 0, (int)(ms & 0xffff), (int)(ms >> 16));
}

static void send(WORD to, WORD type, WORD a, long p)
{
    static WORD msg[8];

    msg[0] = type; msg[1] = apid; msg[2] = 0; msg[3] = a;
    msg[4] = (WORD)(p >> 16); msg[5] = (WORD)p; msg[6] = msg[7] = 0;
    aes(12, 2, 1, 1, to, 16, msg);
}

/* wait for a message of this type; 0 if it does not come */
static int wait_msg(WORD type, WORD *msg, long ms)
{
    long t;

    for (t = 0; t < ms; t += 100) {
        memset(msg, 0, 16);
        if (aes(25, 16, 7, 1, 0x30, 0,0,0, 0,0,0,0,0, 0,0,0,0,0, 100,0, msg) & 0x10) {
            if (msg[0] == type)
                return 1;
            t -= 100;
        }
    }
    return 0;
}

/* ---- the menu bar ------------------------------------------------------- */

#define T_TEST  4
#define M_DESK  6
#define M_TEST  15
#define I_ONE   16
#define I_TWO   17
#define I_LAST  18

static OBJECT menu[I_LAST+1];

static void ob(OBJECT *t, WORD n, WORD next, WORD head, WORD tail, WORD type, WORD flags,
               long spec, WORD x, WORD y, WORD w, WORD h)
{
    t += n;
    t->next = next; t->head = head; t->tail = tail; t->type = type; t->flags = flags;
    t->state = 0; t->spec = spec; t->x = x; t->y = y; t->w = w; t->h = h;
}

static void make_menu(void)
{
    static char *acc[6] = { "1", "2", "3", "4", "5", "6" };
    WORD i, w = wchar, h = hchar;
    WORD sw, sh_;

    aes(104, 2, 5, 0, 0, 4);
    sw = int_out[1] + int_out[3];
    sh_ = int_out[2] + int_out[4];
    ob(menu, 0, -1, 1, 5, G_IBOX, 0, 0L, 0, 0, sw, sh_);
    ob(menu, 1, 5, 2, 2, G_BOX, 0, 0x1100L, 0, 0, sw, h + 2);
    ob(menu, 2, 1, 3, 4, G_IBOX, 0, 0L, 2*w, 0, 13*w, h + 3);
    ob(menu, 3, 4, -1, -1, G_TITLE, 0, (long)" AESUI", 0, 0, 7*w, h + 3);
    ob(menu, 4, 2, -1, -1, G_TITLE, 0, (long)" Test", 7*w, 0, 6*w, h + 3);
    ob(menu, 5, 0, 6, 15, G_IBOX, 0, 0L, 0, h + 3, sw, sh_ - h - 3);
    ob(menu, 6, 15, 7, 14, G_BOX, 0, 0xff1100L, 2*w, 0, 20*w, 8*h);
    ob(menu, 7, 8, -1, -1, G_STRING, 0, (long)"  About AESUI...", 0, 0, 20*w, h);
    ob(menu, 8, 9, -1, -1, G_STRING, 0, (long)"--------------------", 0, h, 20*w, h);
    menu[8].state = 8;
    for (i = 0; i < 6; i++)
        ob(menu, 9 + i, i < 5 ? 10 + i : 6, -1, -1, G_STRING, 0, (long)acc[i], 0, (2 + i)*h, 20*w, h);
    ob(menu, 15, 5, 16, 18, G_BOX, 0, 0xff1100L, 9*w, 0, 16*w, 3*h);
    ob(menu, 16, 17, -1, -1, G_STRING, 0, (long)"  Item one", 0, 0, 16*w, h);
    ob(menu, 17, 18, -1, -1, G_STRING, 0, (long)"  Item two", 0, h, 16*w, h);
    ob(menu, 18, 15, -1, -1, G_STRING, LASTOB, (long)"  Item three", 0, 2*h, 16*w, h);
}

/* ---- the player ---------------------------------------------------------- */

static long word2(WORD a, WORD b)
{
    return sh->lowfirst ? ((long)b << 16) | (unsigned short)a
                        : ((long)a << 16) | (unsigned short)b;
}

static void ev(long event, long value)
{
    sh->ev[sh->n].event = event;
    sh->ev[sh->n++].value = value;
}
static void E_T(long ms)            { ev(0, ms); }
static void E_B(WORD st, WORD n)    { ev(1, word2(st, n)); }
static void E_M(WORD x, WORD y)     { ev(2, word2(x, y)); }
static void E_K(WORD code)          { ev(3, word2(code, 0)); }

/* the player handles every message itself */
static int player_main(void)
{
    static WORD msg[8];
    int i;

    make_menu();
    sh->win = -1;
    aes(120, 0, 1, 2, sh->cmd, sh->tail);
    send(sh->parent, MT_ACK, 0, 0L);
    for (;;) {
        aes(23, 0, 1, 1, msg);
        switch (msg[0]) {
        case MT_PLAY:
            wait((long)sh->delay);
            if (sh->meddle)
            {
                aes(30, 1, 1, 1, 1, menu);
                wait(200L);
                aes(30, 1, 1, 1, 0, menu);
                wait(200L);
            }
            aes(14, 2, 1, 1, (int)sh->n, 100, sh->ev);
            for (i = 0; i < 40 && sh->busy; i++)
                wait(100L);
            while (sh->busy) {
                sh->stuck++;
                sh->n = 0;
                E_K(0x1c0d);
                E_B(1, 1); E_T(200L); E_B(0, 1);
                aes(14, 2, 1, 1, (int)sh->n, 100, sh->ev);
                for (i = 0; i < 10 && sh->busy; i++)
                    wait(100L);
            }
            break;
        case MT_BAR:
            aes(30, 1, 1, 1, (int)msg[3], menu);
            send(sh->parent, MT_ACK, 0, 0L);
            break;
        case MT_WIN:
            if (msg[3]) {
                sh->win = aes(100, 5, 1, 0, 1, 60, 40, 200, 100);
                aes(105, 6, 1, 0, (int)sh->win, 2, (int)((long)"Player" >> 16),
                    (int)(WORD)(long)"Player", 0, 0);
                aes(101, 5, 1, 0, (int)sh->win, 60, 40, 200, 100);
            } else if (sh->win > 0) {
                aes(102, 1, 1, 0, (int)sh->win);
                aes(103, 1, 1, 0, (int)sh->win);
                sh->win = -1;
            }
            send(sh->parent, MT_ACK, 0, 0L);
            break;
        case MT_LATE:
            wait(1300L);
            aes(70, 4, 3, 0, 20, 20, 8, 8);
            send(sh->parent, MT_ACK, 0, 0L);
            break;
        case WM_TOPPED:
            aes(105, 6, 1, 0, (int)msg[3], 10, 0, 0, 0, 0);
            break;
        case MT_QUIT:
            aes(19, 0, 1, 0);
            return 0;
        }
    }
}

/* ---- the tests ------------------------------------------------------------ */

static FILE *report;
static int npass, nfail;

static void result(int ok, const char *test, const char *fmt, ...)
{
    va_list ap;

    fprintf(report, "%s %-10s ", ok ? "PASS" : "FAIL", test);
    va_start(ap, fmt);
    vfprintf(report, fmt, ap);
    va_end(ap);
    if (sh->stuck)
        fprintf(report, " (stuck: %d)", sh->stuck);
    fprintf(report, "\n");
    fflush(report);
    if (ok)
        npass++;
    else
        nfail++;
    sh->stuck = 0;
}

static void info(const char *fmt, ...)
{
    va_list ap;

    fprintf(report, "INFO ");
    va_start(ap, fmt);
    vfprintf(report, fmt, ap);
    va_end(ap);
    fprintf(report, "\n");
    fflush(report);
}

/* start the events collected with E_x(); then call the function, then done() */
static void play(WORD delay)
{
    sh->delay = delay;
    sh->busy = 1;
    send(player, MT_PLAY, 0, 0L);
}

static int done(void)
{
    sh->busy = 0;
    wait(300L);                 /* the player is back at evnt_mesag() */
    sh->n = 0;
    return !sh->stuck;
}

static int ask_player(WORD type, WORD a)
{
    static WORD msg[8];

    send(player, type, a, 0L);
    return wait_msg(MT_ACK, msg, 3000L);
}

static void lock(int on)
{
    if (on) {
        aes(107, 1, 1, 0, 1);
        aes(107, 1, 1, 0, 3);
    } else {
        aes(107, 1, 1, 0, 2);
        aes(107, 1, 1, 0, 0);
    }
}

/* wait until the player presses the button */
static void wait_down(void)
{
    aes(21, 3, 5, 0, 1, 1, 1);
}

static void test_mouse(void)
{
    /* are x and the button state in the high or the low word? */
    lock(1);
    sh->lowfirst = 0;
    E_M(200, 60);
    play(0); wait(500L); done();
    aes(79, 0, 5, 0);
    if (int_out[1] == 60 && int_out[2] == 200) {
        sh->lowfirst = 1;
        E_M(200, 60);
        play(0); wait(500L); done();
        aes(79, 0, 5, 0);
    }
    info("appl_tplay: x and the button state are in the %s word", sh->lowfirst ? "low" : "high");
    result(int_out[1] == 200 && int_out[2] == 60, "tplay", "mouse moved to %d,%d", int_out[1], int_out[2]);

    /* keyboard */
    E_K(0x1e61);
    play(200);
    aes(20, 0, 1, 0);
    { WORD k = int_out[0]; done();
      result(k == 0x1e61, "keybd", "evnt_keybd() returned 0x%04x", (unsigned short)k); }

    /* one click, two clicks */
    E_B(1, 1); E_T(200L); E_B(0, 1);
    play(200);
    aes(21, 3, 5, 0, 1, 1, 1);
    { WORD n = int_out[0], x = int_out[1], y = int_out[2], b = int_out[3];
      aes(21, 3, 5, 0, 1, 1, 0);
      done();
      result(n == 1 && x == 200 && y == 60 && b == 1, "button", "one click: %d at %d,%d button %d", n, x, y, b); }
    E_B(1, 2); E_T(200L); E_B(0, 1);
    play(200);
    aes(21, 3, 5, 0, 2, 1, 1);
    { WORD n = int_out[0];
      aes(21, 3, 5, 0, 1, 1, 0);
      done();
      result(n == 2, "button", "two clicks: %d", n); }

    /* into and out of a rectangle */
    E_M(50, 100); E_T(100L); E_M(110, 90); E_T(100L); E_M(20, 50);
    play(200);
    aes(22, 5, 5, 0, 0, 100, 80, 50, 40);
    { WORD x = int_out[1], y = int_out[2];
      result(x == 110 && y == 90, "mouse", "entered at %d,%d", x, y); }
    aes(22, 5, 5, 0, 1, 100, 80, 50, 40);
    { WORD x = int_out[1], y = int_out[2];
      done();
      result(x == 20 && y == 50, "mouse", "left at %d,%d", x, y); }
    lock(0);
}

static WORD win(WORD x, WORD y)
{
    static char *name = "AESUI";
    WORD wh = aes(100, 5, 1, 0, 1, (int)x, (int)y, 200, 100);

    aes(105, 6, 1, 0, (int)wh, 2, (int)((long)name >> 16), (int)(WORD)(long)name, 0, 0);
    aes(101, 5, 1, 0, (int)wh, (int)x, (int)y, 200, 100);
    return wh;
}

static void close_win(WORD wh)
{
    aes(102, 1, 1, 0, (int)wh);
    aes(103, 1, 1, 0, (int)wh);
    wait(500L);
}

/*
 * Bring this program to the front: with a window on top, its menu bar is shown
 * whatever ran before.  front(0) removes both.
 */
static void front(WORD on)
{
    static WORD wh;

    if (on)
    {
        wh = win(400, 80);
        aes(30, 1, 1, 1, 1, menu);
    }
    else
    {
        aes(30, 1, 1, 1, 0, menu);
        close_win(wh);
    }
    wait(300L);
}

static char edit[9];
static TEDINFO ted = { edit, "Name: ________", "XXXXXXXX", 3, 0, 0, 0x1180, 0, 0, 9, 15 };
static OBJECT form[4];

static void make_form(void)
{
    WORD w = wchar, h = hchar;

    ob(form, 0, -1, 1, 3, G_BOX, 0, 0x21100L, 0, 0, 30*w, 8*h);
    ob(form, 1, 2, -1, -1, G_FTEXT, EDITABLE, (long)&ted, 2*w, 2*h, 14*w, h);
    ob(form, 2, 3, -1, -1, G_BUTTON, SELECTABLE|EXIT|DEFAULT, (long)"OK", 2*w, 5*h, 8*w, h);
    ob(form, 3, 0, -1, -1, G_BUTTON, SELECTABLE|EXIT|LASTOB, (long)"Cancel", 16*w, 5*h, 8*w, h);
}

static void test_forms(int click)
{
    WORD r, x, y, w, h, cx, cy;

    make_form();
    aes(54, 0, 5, 1, form);
    x = int_out[1]; y = int_out[2]; w = int_out[3]; h = int_out[4];
    aes(44, 1, 3, 1, 3, form);
    cx = int_out[1] + form[3].w/2; cy = int_out[2] + form[3].h/2;

    lock(1);
    edit[0] = 0;
    aes(51, 9, 1, 0, 0, 0, 0, 0, 0, (int)x, (int)y, (int)w, (int)h);
    aes(42, 6, 1, 1, 0, 8, (int)x, (int)y, (int)w, (int)h, form);
    if (!click) {
    E_K(0x2368); E_K(0x1769); E_K(0x2c7a); E_K(0x0e08); E_T(200L); E_K(0x1c0d);
    play(300);
    r = aes(50, 1, 1, 1, 1, form);
    done();
    result((r & 0x7fff) == 2 && !strcmp(edit, "hi"), "form_do", "typing: exit object %d, text '%s'", r & 0x7fff, edit);
    } else {
    form[2].state = 0;
    E_M(cx, cy); E_T(200L); E_B(1, 1); E_T(200L); E_B(0, 1);
    play(300);
    r = aes(50, 1, 1, 1, 1, form);
    done();
    result((r & 0x7fff) == 3, "form_do", "click on Cancel: exit object %d", r & 0x7fff);
    result(form[3].state & 1, "form_do", "it is selected (state %d)", form[3].state);
    }
    aes(51, 9, 1, 0, 3, 0, 0, 0, 0, (int)x, (int)y, (int)w, (int)h);
    lock(0);
    if (click)
        return;

    E_K(0x1c0d);
    play(500);
    r = aes(52, 1, 1, 1, 2, "[1][AESUI:|the default is Two][One|Two|Three]");
    done();
    result(r == 2, "alert", "Return: button %d", r);
    E_K(0x1c0d);
    play(500);
    r = aes(53, 1, 1, 0, 2);
    done();
    info("form_error(2) and Return: %d", r);
}

/*
 * Another program changes its menu bar during our dialog: the dialog must
 * go on getting the mouse, and our menu bar must work afterwards.
 */
static void test_dialog(void)
{
    WORD r, i, x, y, w, h, cx, cy;

    front(1);
    make_form();
    aes(54, 0, 5, 1, form);
    x = int_out[1]; y = int_out[2]; w = int_out[3]; h = int_out[4];
    aes(44, 1, 3, 1, 3, form);
    cx = int_out[1] + form[3].w/2; cy = int_out[2] + form[3].h/2;

    lock(1);
    edit[0] = 0;
    aes(51, 9, 1, 0, 0, 0, 0, 0, 0, (int)x, (int)y, (int)w, (int)h);
    aes(42, 6, 1, 1, 0, 8, (int)x, (int)y, (int)w, (int)h, form);
    E_M(cx, cy); E_T(200L); E_B(1, 1); E_T(200L); E_B(0, 1);
    sh->meddle = 1;
    play(300);
    r = aes(50, 1, 1, 1, 1, form);
    done();
    sh->meddle = 0;
    aes(51, 9, 1, 0, 3, 0, 0, 0, 0, (int)x, (int)y, (int)w, (int)h);
    lock(0);
    result((r & 0x7fff) == 3 && !sh->stuck, "dialog", "clicked after another program changed the menu bar: %d", r & 0x7fff);
    i = aes(30, 1, 1, 1, -1, NULL);
    info("after the dialog: shown is the one of %d (we are %d)", i, apid);

    /* one menu bar for another */
    aes(30, 1, 1, 1, 0, menu);
    wait(300L);
    aes(30, 1, 1, 1, 1, menu);
    wait(300L);
    i = aes(30, 1, 1, 1, -1, NULL);
    result(i == apid, "bars", "ours removed and set again: shown is the one of %d (%d)", i, apid);
    front(0);
}

static OBJECT slide[2];

static void test_graf(void)
{
    WORD a, b, r;

    lock(1);
    E_M(100, 80); E_B(1, 1); E_T(400L); E_M(180, 120); E_T(300L); E_B(0, 1);
    play(200);
    wait_down();
    aes(70, 4, 3, 0, 100, 80, 20, 10);
    r = int_out[0]; a = int_out[1]; b = int_out[2];
    done();
    result(r && a >= 79 && a <= 81 && b >= 39 && b <= 41, "rubbox", "%d: %d x %d (80 x 40)", r, a, b);

    E_M(110, 90); E_B(1, 1); E_T(400L); E_M(150, 120); E_T(300L); E_B(0, 1);
    play(200);
    wait_down();
    aes(71, 8, 3, 0, 50, 30, 100, 80, 20, 30, 400, 160);
    r = int_out[0]; a = int_out[1]; b = int_out[2];
    done();
    result(r && a == 140 && b == 110, "dragbox", "%d: at %d,%d (140,110)", r, a, b);

    E_M(110, 90); E_B(1, 1); E_T(400L); E_M(600, 90); E_T(300L); E_B(0, 1);
    play(200);
    wait_down();
    aes(71, 8, 3, 0, 50, 30, 100, 80, 20, 30, 400, 160);
    a = int_out[1]; b = int_out[2];
    done();
    result(a == 370 && b == 80, "dragbox", "stays in its boundary: %d,%d (370,80)", a, b);

    ob(slide, 0, -1, 1, 1, G_BOX, 0, 0x11100L, 100, 60, 220, 20);
    ob(slide, 1, 0, -1, -1, G_BOX, SELECTABLE|LASTOB, 0x11100L, 0, 0, 20, 20);
    aes(42, 6, 1, 1, 0, 8, 90, 50, 250, 40, slide);
    E_M(110, 70); E_B(1, 1); E_T(400L); E_M(210, 70); E_T(300L); E_B(0, 1);
    play(200);
    wait_down();
    r = aes(76, 3, 1, 1, 0, 1, 0, slide);
    done();
    result(r >= 495 && r <= 505, "slidebox", "%d (500)", r);

    E_M(110, 70); E_B(1, 1); E_T(400L); E_B(0, 1);
    play(200);
    wait_down();
    r = aes(75, 4, 1, 1, 0, 1, 1, 0, slide);
    done();
    result(r == 1, "watchbox", "released inside: %d", r);
    E_M(110, 70); E_B(1, 1); E_T(400L); E_M(300, 140); E_T(300L); E_B(0, 1);
    play(200);
    wait_down();
    r = aes(75, 4, 1, 1, 0, 1, 1, 0, slide);
    done();
    result(r == 0, "watchbox", "released outside: %d", r);
    aes(51, 9, 1, 0, 3, 0, 0, 0, 0, 80, 40, 270, 60);
    lock(0);
}

static void test_fsel(void)
{
    static char path[128], file[16];
    WORD r;

    strcpy(path, "C:\\*.*"); file[0] = 0;
    path[0] = 'A' + Dgetdrv();
    E_K(0x1454); E_K(0x1245); E_K(0x1f53); E_K(0x1454); E_T(300L); E_K(0x1c0d);
    play(2500);
    aes(90, 0, 2, 2, path, file);
    r = int_out[0];
    done();
    result(r && !strcmp(file, "TEST"), "fsel", "typed: %d path '%s' file '%s'", r, path, file);
    strcpy(file, "GIVEN.TXT");
    E_K(0x1c0d);
    play(2500);
    aes(91, 0, 2, 3, path, file, "AESUI: a title");
    { WORD b = int_out[1]; r = int_out[0];
      done();
      result(r && b == 1 && !strcmp(file, "GIVEN.TXT"), "fsel_ex", "Return: %d button %d file '%s'", r, b, file); }
}

static void test_popup(void)
{
    static OBJECT pop[4];
    static MENU in, out;
    WORD r, w = wchar, h = hchar;

    ob(pop, 0, -1, 1, 3, G_BOX, 0, 0xff1100L, 0, 0, 14*w, 3*h);
    ob(pop, 1, 2, -1, -1, G_STRING, SELECTABLE, (long)"  First", 0, 0, 14*w, h);
    ob(pop, 2, 3, -1, -1, G_STRING, SELECTABLE, (long)"  Second", 0, h, 14*w, h);
    ob(pop, 3, 0, -1, -1, G_STRING, SELECTABLE|LASTOB, (long)"  Third", 0, 2*h, 14*w, h);
    in.tree = pop; in.menu = 0; in.item = 1; in.scroll = 0; in.keystate = 0;
    memset(&out, 0, sizeof(out));
    lock(1);
    E_M(100 + 3*w, 60 + h + h/2); E_T(400L); E_B(1, 1); E_T(200L); E_B(0, 1);
    play(700);
    r = aes(36, 2, 1, 2, 100, 60, &in, &out);
    done();
    lock(0);
    result(r == 1 && out.item == 2, "popup", "%d item %d", r, out.item);
}

/* a sum over the top 8 lines of the screen */
static unsigned long bar_sum(void)
{
    WORD rez = Getrez();
    unsigned short *p = (unsigned short *)Physbase();
    long i, n;
    unsigned long s = 0;

    if (rez > 2)
        return 0;
    n = (rez == 2 ? 80L : 160L) * 8 / 2;
    aes(78, 1, 1, 1, 256, NULL);        /* M_OFF */
    for (i = 0; i < n; i++)
        s = s * 31 + p[i];
    aes(78, 1, 1, 1, 257, NULL);        /* M_ON */
    return s;
}

static void test_menu(void)
{
    static WORD msg[8];
    WORD w = wchar, h = hchar;
    int ok;

    front(1);
    E_M(2*w + 9*w, h/2); E_T(400L); E_M(9*w + 4*w, h + 3 + h + h/2); E_T(400L);
    E_B(1, 1); E_T(100L); E_B(0, 1);
    play(200);
    ok = wait_msg(MN_SELECTED, msg, 4000L);
    done();
    result(ok && msg[3] == T_TEST && msg[4] == I_TWO, "menu", "title %d item %d (%d %d)", msg[3], msg[4], T_TEST, I_TWO);
    result(menu[T_TEST].state & 1, "menu", "the title stays selected until menu_tnormal()");
    aes(33, 2, 1, 1, T_TEST, 1, menu);
    front(0);
}

static void test_bars(void)
{
    WORD i;
    unsigned long a, b;
    int ok;

    front(1);
    menu[T_TEST].state |= 1;
    wait(300L);
    i = aes(30, 1, 1, 1, -1, NULL);
    result(i == apid, "bars", "menu_bar(-1): shown is the one of %d (%d)", i, apid);
    /* a program in the background sets its menu bar (not its first one) */
    ask_player(MT_BAR, 0);
    ok = ask_player(MT_BAR, 1);
    wait(300L);
    i = aes(30, 1, 1, 1, -1, NULL);
    result(ok && i == apid, "bars", "the player sets its own in the background: shown is the one of %d (%d)", i, apid);

    /* another program's menu bar is shown: ours is not drawn on */
    aes(30, 1, 1, 1, 0, menu);
    wait(300L);
    i = aes(30, 1, 1, 1, -1, NULL);
    info("we remove ours: shown is the one of %d (the player is %d)", i, player);
    a = bar_sum();
    aes(33, 2, 1, 1, T_TEST, 1, menu);
    b = bar_sum();
    result(a == b, "tnormal", "does not draw when our menu bar is not shown");
    result(!(menu[T_TEST].state & 1), "tnormal", "but our title is normal again");
    ask_player(MT_BAR, 0);
    front(0);
}

/*
 * A program calls graf_rubbox() late: the button is up again, or down again
 * somewhere else.  Here the player does it, while its button is held in the
 * border of our window; the player must get to know when it comes up.
 */
static void test_late(void)
{
    static WORD msg[8];
    WORD wh;
    int ok;

    wh = aes(100, 5, 1, 0, 0x1c1, 60, 40, 200, 100);
    aes(101, 5, 1, 0, (int)wh, 60, 40, 200, 100);
    sh->n = 0;
    send(player, MT_LATE, 0, 0L);
    wait(500L);
    /* our own appl_tplay() */
    E_M(260 - wbox/2, 140 - hbox/2); E_T(300L); E_B(1, 1); E_T(1500L); E_B(0, 1);
    aes(14, 2, 1, 1, (int)sh->n, 100, sh->ev);
    sh->n = 0;
    ok = wait_msg(MT_ACK, msg, 3000L);
    result(ok, "late", "graf_rubbox() with the button down in another program's window: %s", ok ? "came back" : "stuck");
    if (!ok) {      /* help it out: a click on its own */
        E_M(20, 180); E_B(1, 1); E_T(200L); E_B(0, 1);
        aes(14, 2, 1, 1, (int)sh->n, 100, sh->ev);
        sh->n = 0;
    }
    close_win(wh);
}

/* a scroll arrow held down: the program must get to work on the messages */
static void test_arrow(void)
{
    static WORD msg[8];
    WORD wh, n = 0;
    long t;

    wh = aes(100, 5, 1, 0, 0x1c1, 60, 40, 200, 100);    /* NAME, arrows, slider */
    aes(105, 6, 1, 0, (int)wh, 2, (int)((long)"Arrow" >> 16), (int)(WORD)(long)"Arrow", 0, 0);
    aes(101, 5, 1, 0, (int)wh, 60, 40, 200, 100);
    E_M(260 - wbox/2, 140 - hbox/2); E_T(300L); E_B(1, 1); E_T(1500L); E_B(0, 1);
    play(300);
    for (t = 0; t < 35; t++) {
        memset(msg, 0, sizeof(msg));
        if ((aes(25, 16, 7, 1, 0x30, 0,0,0, 0,0,0,0,0, 0,0,0,0,0, 100,0, msg) & 0x10)
            && (msg[0] == 24) && (msg[3] == wh) && (msg[4] == 3))
            n++;
    }
    done();
    result(n >= 5, "arrow", "WM_ARROWED while held for 1.5 s: %d", n);
    close_win(wh);
}

static WORD top_window(void)
{
    aes(104, 2, 5, 0, 0, 10);
    return int_out[1];
}


/*
 * What MultiTOS does when a program closes its top window depends on
 * whether the program whose window is below has a menu bar.  If it has, the
 * program that closed the window stays the active one.
 */
static void test_windows(void)
{
    WORD w1, w3, t, bar;

    for (bar = 0; bar < 2; bar++) {
        if (bar)
            ask_player(MT_BAR, 1);
        aes(30, 1, 1, 1, 1, menu);
        w1 = win(20, 30);
        ask_player(MT_WIN, 1);
        wait(500L);
        t = top_window();
        result(t == sh->win, "windows", "a new window is on top (%d, %d)", t, sh->win);
        result(int_out[2] == player && int_out[3] == w1, "windows",
               "wind_get(WF_TOP): its owner %d (%d), the window below %d (%d)", int_out[2], player, int_out[3], w1);
        w3 = win(100, 60);
        wait(500L);
        close_win(w3);
        t = top_window();
        if (bar)
            result(t == w1, "windows", "closing it brings our other one up, not the player's: %d (%d)", t, w1);
        else
            result(t == sh->win, "windows", "closing it activates the one of the player, without a menu bar: %d (%d)", t, sh->win);
        close_win(w1);
        t = top_window();
        if (bar)
            result(t != sh->win, "windows", "our last one closed: the player's is not active: %d (%d)", t, sh->win);
        else
            result(t == sh->win, "windows", "our last one closed: the player's is active: %d (%d)", t, sh->win);
        info("wind_get(WF_TOP) then gives %d %d %d", int_out[1], int_out[2], int_out[3]);
        aes(30, 1, 1, 1, 0, menu);
        ask_player(MT_WIN, 0);
        if (bar)
            ask_player(MT_BAR, 0);
        wait(300L);
    }
}

static void test_rsrc(void)
{
    static WORD rsc[32];
    OBJECT *o = (OBJECT *)&rsc[18], *t;
    FILE *f;
    WORD r;
    long *tr = (long *)&rsc[30];

    memset(rsc, 0, sizeof(rsc));
    rsc[1] = 36;
    rsc[2] = rsc[3] = rsc[4] = rsc[5] = rsc[6] = rsc[7] = rsc[8] = rsc[9] = 60;
    rsc[10] = 1; rsc[11] = 1; rsc[17] = 64;
    ob(o, 0, -1, -1, -1, G_BOX, LASTOB, 0x11100L, 2, 1, 10, 3);
    tr[0] = 36;
    f = fopen("AESUI.RSC", "wb");
    if (f) {
        fwrite(rsc, 1, 64, f);
        fclose(f);
    }
    r = aes(110, 0, 1, 1, "AESUI.RSC");
    result(r == 1, "rsrc", "rsrc_load: %d", r);
    if (r) {
        r = aes(112, 2, 1, 0, 0, 0);
        t = (OBJECT *)addr_out[0];
        result(r == 1 && t && t->x == 2*wchar && t->y == hchar && t->w == 10*wchar && t->h == 3*hchar,
               "rsrc", "rsrc_gaddr: tree and its coordinates");
        r = aes(113, 2, 1, 1, 0, 0, t);
        result(r == 1, "rsrc", "rsrc_saddr: %d", r);
        r = aes(111, 0, 1, 0);
        result(r == 1, "rsrc", "rsrc_free: %d", r);
    }
    remove("AESUI.RSC");
    r = aes(110, 0, 1, 1, "NOSUCH.RSC");
    result(r == 0, "rsrc", "a missing file: %d", r);
}

int main(int argc, char **argv)
{
    static WORD msg[8];
    static char tail[128], *p;
    long pid;

    if (argc > 2 && !strcmp(argv[1], "play")) {
        sh = (struct shared *)strtoul(argv[2], NULL, 16);
        apid = aes(10, 0, 1, 0);
        aes(77, 0, 5, 0);
        wchar = int_out[1]; hchar = int_out[2];
        return player_main();
    }

    report = fopen("AESUI.TXT", "w");
    if (!report)
        return 1;
    apid = aes(10, 0, 1, 0);
    aes(77, 0, 5, 0);
    wchar = int_out[1]; hchar = int_out[2]; wbox = int_out[3]; hbox = int_out[4];
    aes(78, 1, 1, 1, 0, NULL);          /* arrow */
    info("AES version 0x%04x, id %d, characters %dx%d", global[0], apid, wchar, hchar);

    sh = (struct shared *)Mxalloc((long)sizeof(*sh), 0x23);     /* global */
    memset(sh, 0, sizeof(*sh));
    sh->parent = apid;
    sprintf(tail + 1, "play %lx", (unsigned long)sh);
    tail[0] = (char)strlen(tail + 1);
    pid = Pexec(100, "AESUI.PRG", tail, NULL);
    if (pid < 0 || !wait_msg(MT_ACK, msg, 10000L)) {
        fprintf(report, "FAIL start: no player (%ld)\n", pid);
        fclose(report);
        aes(19, 0, 1, 0);
        return 1;
    }
    player = msg[1];
    {
        static char c[128], t[128];

        aes(120, 0, 1, 2, c, t);
        info("shel_read() here: '%s' tail %d '%s'", c, t[0], t + 1);
        info("shel_read() in the player (Pexec(100)): '%s' tail %d '%s'", sh->cmd, sh->tail[0], sh->tail + 1);
    }
    make_menu();

    strcpy(tail, "mkcgwrpfbdnal");
    {
        FILE *f = fopen("AESUI.ARG", "r");
        if (f) {
            if (!fgets(tail, sizeof(tail), f))
                strcpy(tail, "");
            fclose(f);
        }
    }
    for (p = tail; *p; p++) {
        switch (*p) {
        case 'm': test_mouse(); break;
        case 'k': test_forms(0); break;
        case 'c': test_forms(1); break;
        case 'g': test_graf(); break;
        case 'b': test_menu(); break;
        case 'n': test_bars(); break;
        case 'd': test_dialog(); break;
        case 'a': test_arrow(); break;
        case 'l': test_late(); break;
        case 'w': test_windows(); break;
        case 'r': test_rsrc(); break;
        case 'p': test_popup(); break;
        case 'f': test_fsel(); break;
        }
    }

    send(player, MT_QUIT, 0, 0L);
    wait(500L);
    fprintf(report, "DONE pass=%d fail=%d\n", npass, nfail);
    fclose(report);
    aes(19, 0, 1, 0);
    return nfail ? 1 : 0;
}
