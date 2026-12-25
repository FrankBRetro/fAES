/*
 * aesdeep.c - write down what an AES answers, to compare two of them
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * AESCONF looks at calls, AESUI at whether they do their job.  This program
 * judges nothing: it writes the answers to AESDEEP.TXT, one line for each
 * step.  Run it on Atari's AES 4.0 and on ours, and compare.py shows where
 * they differ.
 *
 * The mouse and the keys are real ones, not appl_tplay(), which some
 * functions of MultiTOS do not take notice of.  They come from the machine
 * that runs the emulator: before it calls the AES, the program writes what
 * it needs to C:\HOST.CMD, and run.py does that with Hatari's --cmd-fifo:
 *   w MS       wait
 *   m DX DY    move the mouse
 *   d, u       press, release the left button
 *   k SCAN     a key;  D SCAN, U SCAN: only down, only up (Shift)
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
#define G_FBOXTEXT  30
#define G_TITLE     32
#define SELECTABLE  0x01
#define DEFAULT     0x02
#define EXIT        0x04
#define EDITABLE    0x08
#define RBUTTON     0x10
#define LASTOB      0x20
#define TOUCHEXIT   0x40
#define HIDETREE    0x80
#define SELECTED    0x01
#define DISABLED    0x08

static FILE *report;
static WORD apid, wchar, hchar, wbox, hbox;
static WORD deskx, desky, deskw, deskh;

/* one line: "test  what  values" */
static void val(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vfprintf(report, fmt, ap);
    va_end(ap);
    fprintf(report, "\n");
    fflush(report);
}

static void wait(long ms)
{
    aes(24, 2, 1, 0, (int)(ms & 0xffff), (int)(ms >> 16));
}

/* ---- the host -------------------------------------------------------------- */

static char cmd[2000];
static WORD hx, hy;             /* where the mouse will be */

static void h_begin(void)
{
    cmd[0] = 0;
    aes(79, 0, 5, 0);
    hx = int_out[1];
    hy = int_out[2];
}

static void h_add(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsprintf(cmd + strlen(cmd), fmt, ap);
    va_end(ap);
}

static void h_move(WORD x, WORD y)
{
    h_add("m %d %d\n", x - hx, y - hy);
    hx = x;
    hy = y;
}

static void h_click(WORD x, WORD y)
{
    h_move(x, y);
    h_add("w 200\nd\nw 80\nu\n");
}

static void h_key(WORD scan)            { h_add("k %d\n", scan); }

static void h_shift(WORD scan)          { h_add("D 42\nk %d\nU 42\n", scan); }

/* the host starts 0.3 s after it has seen the file */
static void h_go(void)
{
    long h;

    h = Fcreate("C:\\HOST.TMP", 0);
    if (h < 0)
        return;
    Fwrite((short)h, (long)strlen(cmd), cmd);
    Fclose((short)h);
    Frename(0, "C:\\HOST.TMP", "C:\\HOST.CMD");
}

/* what has not been used goes away: no key or click for the next test */
static void flush(void)
{
    static WORD msg[8];
    WORD i;

    for (i = 0; i < 40; i++)
        if ((aes(25, 16, 7, 1, 0x33, 1,1,1, 0,0,0,0,0, 0,0,0,0,0, 60,0, msg) & 0x13) == 0)
            break;
}

/* ---- trees -------------------------------------------------------------- */

static void ob(OBJECT *t, WORD n, WORD next, WORD head, WORD tail, WORD type, WORD flags,
               long spec, WORD x, WORD y, WORD w, WORD h)
{
    t += n;
    t->next = next; t->head = head; t->tail = tail; t->type = type; t->flags = flags;
    t->state = 0; t->spec = spec; t->x = x; t->y = y; t->w = w; t->h = h;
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

static WORD dx, dy, dw, dh;

static void show(OBJECT *tree)
{
    aes(54, 0, 5, 1, tree);
    dx = int_out[1]; dy = int_out[2]; dw = int_out[3]; dh = int_out[4];
    lock(1);
    aes(51, 9, 1, 0, 0, 0, 0, 0, 0, (int)dx, (int)dy, (int)dw, (int)dh);
    aes(42, 6, 1, 1, 0, 8, (int)dx, (int)dy, (int)dw, (int)dh, tree);
}

static void hide(void)
{
    aes(51, 9, 1, 0, 3, 0, 0, 0, 0, (int)dx, (int)dy, (int)dw, (int)dh);
    lock(0);
    flush();
}

static void middle(OBJECT *tree, WORD obj, WORD *x, WORD *y)
{
    aes(44, 1, 3, 1, (int)obj, tree);
    *x = int_out[1] + tree[obj].w/2;
    *y = int_out[2] + tree[obj].h/2;
}

/* ---- editing ------------------------------------------------------------ */

static char t1[12], t2[12], t3[12];
static char v2[] = "9", v3[] = "FFFFFFFFFFF";
static TEDINFO te1 = { t1, "Name: ________", "XXXXXXXX", 3, 0, 0, 0x1180, 0, 0, 9, 15 };
static TEDINFO te2 = { t2, "Date: __/__/__", "999999", 3, 0, 0, 0x1180, 0, 0, 7, 15 };
static TEDINFO te3 = { t3, "File: ________.___", v3, 3, 0, 0, 0x1180, 0, 0, 12, 19 };
static OBJECT form[7];

static void make_form(void)
{
    WORD w = wchar, h = hchar;

    (void)v2;
    ob(form, 0, -1, 1, 6, G_BOX, 0, 0x21100L, 0, 0, 34*w, 12*h);
    ob(form, 1, 2, -1, -1, G_FTEXT, EDITABLE, (long)&te1, 2*w, 2*h, 14*w, h);
    ob(form, 2, 3, -1, -1, G_FTEXT, EDITABLE, (long)&te2, 2*w, 4*h, 14*w, h);
    ob(form, 3, 4, -1, -1, G_FTEXT, EDITABLE, (long)&te3, 2*w, 6*h, 18*w, h);
    ob(form, 4, 5, -1, -1, G_BUTTON, SELECTABLE|EXIT|DEFAULT, (long)"OK", 2*w, 9*h, 8*w, h);
    ob(form, 5, 6, -1, -1, G_BUTTON, SELECTABLE|EXIT, (long)"Cancel", 12*w, 9*h, 8*w, h);
    ob(form, 6, 0, -1, -1, G_BUTTON, SELECTABLE|TOUCHEXIT|LASTOB, (long)"Touch", 22*w, 9*h, 8*w, h);
}

/* type 'keys' (scan codes, -scan: with Shift) into a dialog, then Return */
static void edit(const char *what, const char *a, const char *b, const char *c, WORD start, const WORD *keys)
{
    WORD r;

    make_form();
    strcpy(t1, a); strcpy(t2, b); strcpy(t3, c);
    show(form);
    h_begin();
    for ( ; *keys; keys++)
        if (*keys < 0)
            h_shift(-*keys);
        else
            h_key(*keys);
    h_add("w 200\nk 28\n");
    h_go();
    r = aes(50, 1, 1, 1, (int)start, form);
    val("edit    %-14s returns %d [%s] [%s] [%s]", what, r, t1, t2, t3);
    hide();
}

#define ESC 1
#define BS  14
#define TAB 15
#define LFT 75
#define RGT 77
#define UP  72
#define DN  80
#define DEL 83
#define INS 82
#define HOM 71
#define K_A 30
#define K_B 48
#define K_C 46
#define K_X 45
#define K_1 2
#define K_2 3
#define K_3 4
#define K_DOT 52
#define K_SLASH 53
#define K_SPC 57
#define K_MINUS 12

static void test_edit(void)
{
    static const WORD e1[] = { K_A, K_B, K_C, 0 };
    static const WORD e2[] = { BS, BS, K_X, 0 };
    static const WORD e3[] = { LFT, LFT, K_X, 0 };
    static const WORD e4[] = { LFT, LFT, DEL, 0 };
    static const WORD e5[] = { ESC, K_X, 0 };
    static const WORD e6[] = { K_A,K_A,K_A,K_A,K_A,K_B,K_B,K_B,K_X,K_C, 0 };
    static const WORD e7[] = { LFT, K_X, 0 };
    static const WORD e8[] = { LFT,LFT,LFT,LFT,LFT,LFT, K_X, 0 };
    static const WORD e9[] = { LFT, RGT, RGT, RGT, K_X, 0 };
    static const WORD e10[] = { TAB, K_1, K_2, K_3, 0 };
    static const WORD e11[] = { K_1, K_A, K_2, K_SPC, K_3, 0 };
    static const WORD e12[] = { K_1, K_SLASH, K_2, K_SLASH, K_3, 0 };
    static const WORD e13[] = { DN, K_1, UP, K_X, 0 };
    static const WORD e14[] = { UP, K_X, 0 };
    static const WORD e15[] = { TAB, TAB, TAB, K_X, 0 };
    static const WORD e16[] = { -TAB, K_X, 0 };
    static const WORD e17[] = { K_A, K_DOT, K_B, 0 };
    static const WORD e18[] = { K_A, K_DOT, BS, K_B, 0 };
    static const WORD e19[] = { K_A, K_SPC, K_B, K_MINUS, 0 };
    static const WORD e20[] = { HOM, K_X, 0 };
    static const WORD e21[] = { -LFT, K_X, 0 };
    static const WORD e22[] = { -HOM, K_X, 0 };
    static const WORD e23[] = { INS, K_X, 0 };
    static const WORD e24[] = { DEL, BS, 0 };
    static const WORD e25[] = { LFT, LFT, LFT, BS, 0 };
    static const WORD e26[] = { K_A,K_A,K_A,K_A,K_A,K_A,K_A,K_A, K_B, K_C, 0 };
    static const WORD e27[] = { K_1,K_1,K_2,K_2,K_3,K_3,K_1, 0 };
    static const WORD e28[] = { K_1,K_1,K_2,K_2, BS, BS, BS, K_3, 0 };

    edit("type", "", "", "", 1, e1);
    edit("append", "abc", "", "", 1, e1);
    edit("backspace", "abc", "", "", 1, e2);
    edit("insert", "abc", "", "", 1, e3);
    edit("delete", "abc", "", "", 1, e4);
    edit("escape", "abc", "", "", 1, e5);
    edit("too long", "", "", "", 1, e6);
    edit("insert in full", "abcdefgh", "", "", 1, e7);
    edit("left at start", "abc", "", "", 1, e8);
    edit("right at end", "abc", "", "", 1, e9);
    edit("tab", "", "", "", 1, e10);
    edit("digits only", "", "", "", 2, e11);
    edit("template char", "", "", "", 2, e12);
    edit("full date", "", "", "", 2, e27);
    edit("back over /", "", "", "", 2, e28);
    edit("down and up", "a", "", "", 1, e13);
    edit("up at first", "a", "", "", 1, e14);
    edit("tab at last", "a", "", "", 1, e15);
    edit("shift tab", "a", "", "", 2, e16);
    edit("dot", "", "", "", 3, e17);
    edit("dot, back", "", "", "", 3, e18);
    edit("name chars", "", "", "", 3, e19);
    edit("full name", "", "", "", 3, e26);
    edit("home", "abc", "", "", 1, e20);
    edit("shift left", "abc", "", "", 1, e21);
    edit("shift home", "abc", "", "", 1, e22);
    edit("insert key", "abc", "", "", 1, e23);
    edit("end: del, bs", "abc", "", "", 1, e24);
    edit("start: bs", "abc", "", "", 1, e25);
    edit("start field 0", "", "", "", 0, e1);
}

/* objc_edit() directly: the positions */
static void test_objcedit(void)
{
    static const WORD keys[] = { 0x1e61, 0x3920, 0x0e08, 0x4b00, 0x4d00, 0x537f, 0x011b, 0x0f09 };
    WORD i, pos;

    make_form();
    strcpy(t1, "abc"); t2[0] = t3[0] = 0;
    show(form);
    for (i = 1; i <= 3; i++) {
        pos = aes(46, 4, 2, 1, (int)i, 0, 0, 1, form) ? int_out[1] : -99;
        val("oedit   init field %d: %d pos %d", i, int_out[0], pos);
        aes(46, 4, 2, 1, (int)i, 0, (int)pos, 3, form);
        val("oedit   end: %d %d", int_out[0], int_out[1]);
    }
    aes(46, 4, 2, 1, 1, 0, 0, 1, form);
    pos = int_out[1];
    for (i = 0; i < 8; i++) {
        aes(46, 4, 2, 1, 1, (int)keys[i], (int)pos, 2, form);
        val("oedit   key %04x at %d: %d pos %d [%s]", (unsigned short)keys[i], pos, int_out[0], int_out[1], t1);
        pos = int_out[1];
    }
    aes(46, 4, 2, 1, 1, 0, (int)pos, 3, form);
    hide();
}

/* form_keybd(), form_button() directly */
static void test_formkb(void)
{
    static const WORD keys[] = { 0x1e61, 0x1c0d, 0x720d, 0x0f09, 0x5000, 0x4800, 0x011b, 0x6100, 0x6200 };
    WORD i, o;

    make_form();
    t1[0] = t2[0] = t3[0] = 0;
    show(form);
    for (o = 1; o <= 3; o++)
        for (i = 0; i < 9; i++) {
            form[4].state = 0;
            aes(55, 3, 3, 1, (int)o, (int)keys[i], 0, form);
            val("formkb  field %d key %04x: %d next %d char %04x state %d", o, (unsigned short)keys[i],
                int_out[0], int_out[1], (unsigned short)int_out[2], form[4].state);
        }
    form[4].state = 0;
    aes(56, 2, 2, 1, 5, 1, form);
    val("formbt  exit button: %d next %d state %d", int_out[0], int_out[1], form[5].state);
    aes(56, 2, 2, 1, 6, 1, form);
    val("formbt  touchexit, 1 click: %d next %d state %d", int_out[0], int_out[1], form[6].state);
    aes(56, 2, 2, 1, 6, 2, form);
    val("formbt  touchexit, 2 clicks: %d next %04x state %d", int_out[0], (unsigned short)int_out[1], form[6].state);
    aes(56, 2, 2, 1, 2, 1, form);
    val("formbt  edit field: %d next %d", int_out[0], int_out[1]);
    aes(56, 2, 2, 1, 0, 1, form);
    val("formbt  the box: %d next %d", int_out[0], int_out[1]);
    form[5].state = DISABLED;
    aes(56, 2, 2, 1, 5, 1, form);
    val("formbt  disabled: %d next %d state %d", int_out[0], int_out[1], form[5].state);
    hide();
}

/* form_do() with the mouse */
static OBJECT radio[8];

static void make_radio(void)
{
    WORD w = wchar, h = hchar;

    ob(radio, 0, -1, 1, 6, G_BOX, 0, 0x21100L, 0, 0, 40*w, 8*h);
    ob(radio, 1, 2, -1, -1, G_BUTTON, SELECTABLE|RBUTTON, (long)"R1", 2*w, 2*h, 6*w, h);
    ob(radio, 2, 3, -1, -1, G_BUTTON, SELECTABLE|RBUTTON, (long)"R2", 10*w, 2*h, 6*w, h);
    ob(radio, 3, 4, -1, -1, G_BUTTON, SELECTABLE|RBUTTON, (long)"R3", 18*w, 2*h, 6*w, h);
    ob(radio, 4, 5, -1, -1, G_BUTTON, SELECTABLE, (long)"Check", 26*w, 2*h, 8*w, h);
    ob(radio, 5, 6, -1, -1, G_BUTTON, SELECTABLE|EXIT, (long)"Exit", 2*w, 5*h, 8*w, h);
    ob(radio, 6, 0, -1, -1, G_BUTTON, SELECTABLE|TOUCHEXIT|LASTOB, (long)"Touch", 14*w, 5*h, 8*w, h);
    radio[1].state = SELECTED;
}

static void states(const char *what, WORD r)
{
    WORD i;
    char s[8];

    for (i = 1; i <= 6; i++)
        s[i-1] = '0' + (radio[i].state & 7);
    s[6] = 0;
    val("mouse   %-14s returns %04x states %s", what, (unsigned short)r, s);
}

static void test_formmouse(void)
{
    WORD x, y, x2, y2, r;

    make_radio(); show(radio);
    h_begin();
    middle(radio, 2, &x, &y); h_click(x, y); h_add("w 400\n");
    middle(radio, 5, &x, &y); h_click(x, y);
    h_go();
    r = aes(50, 1, 1, 1, 0, radio);
    states("radio, exit", r); hide();

    make_radio(); show(radio);
    h_begin();
    middle(radio, 4, &x, &y); h_click(x, y); h_add("w 500\n"); h_click(x, y); h_add("w 500\n"); h_click(x, y);
    h_add("w 400\n");
    middle(radio, 1, &x, &y); h_click(x, y); h_add("w 400\n");  /* already selected */
    middle(radio, 6, &x, &y); h_click(x, y);
    h_go();
    r = aes(50, 1, 1, 1, 0, radio);
    states("check 3x, touch", r); hide();

    /* press on the exit button, let go beside it; then press beside, let go on it */
    make_radio(); show(radio);
    h_begin();
    middle(radio, 5, &x, &y); middle(radio, 0, &x2, &y2); y2 += 3*hchar;
    h_move(x, y); h_add("w 200\nd\nw 300\n"); h_move(x2, y2); h_add("w 300\nu\nw 400\n");
    h_add("d\nw 200\n"); h_move(x, y); h_add("w 200\nu\nw 400\n");
    middle(radio, 6, &x, &y); h_click(x, y);
    h_go();
    r = aes(50, 1, 1, 1, 0, radio);
    states("off and on", r); hide();

    make_radio(); radio[5].state = DISABLED; show(radio);
    h_begin();
    middle(radio, 5, &x, &y); h_click(x, y); h_add("w 400\n");
    middle(radio, 6, &x, &y); h_move(x, y); h_add("w 200\nd\nw 60\nu\nw 60\nd\nw 60\nu\n");
    h_go();
    r = aes(50, 1, 1, 1, 0, radio);
    states("disabled, 2x", r); hide();
}

/* ---- alerts ------------------------------------------------------------- */

static void alert(const char *what, WORD def, const char *text, WORD scan)
{
    WORD r;

    h_begin(); h_add("w 400\n"); h_key(scan); h_add("w 900\nk 28\n"); h_go();
    r = aes(52, 1, 1, 1, (int)def, (char *)text);
    val("alert   %-14s %d", what, r);
    wait(1200L);
    flush();
}

static void test_alert(void)
{
    alert("return, def 1", 1, "[1][One line][ OK ]", 28);
    alert("return, def 2", 2, "[2][Two|lines][Yes|No]", 28);
    alert("return, def 3", 3, "[3][Three|lines|of text][A|B|C]", 28);
    alert("enter, def 2", 2, "[0][No icon][A|B|C]", 114);
    /* no default: Return must do nothing; then the second button */
    h_begin(); h_add("w 400\nk 28\nw 900\n"); h_click(336, 125); h_add("w 1500\n"); h_click(336, 125); h_go();
    val("alert   def 0, click B %d", aes(52, 1, 1, 1, 0, "[1][No default, so Return|does nothing][A|B]"));
    wait(2000L);
    flush();
}

/* ---- windows ------------------------------------------------------------ */

/* windows get letters, since two AESs do not count them in the same way */
static WORD handles[2];

static const char *wname(WORD wh)
{
    static char other[4][12];
    static WORD n;

    if (wh > 0 && wh == handles[0])
        return "A";
    if (wh > 0 && wh == handles[1])
        return "B";
    if (wh <= 0) {
        n = (n + 1) & 3;
        sprintf(other[n], "%d", wh);
        return other[n];
    }
    return "other";
}

static const char *owner(WORD id)
{
    return id == apid ? "me" : id < 0 ? "none" : "other";
}

static WORD open_win(WORD kind, WORD x, WORD y, WORD w, WORD h)
{
    static char *name = "AESDEEP";
    WORD wh = aes(100, 5, 1, 0, (int)kind, (int)x, (int)y, (int)w, (int)h);

    aes(105, 6, 1, 0, (int)wh, 2, (int)((long)name >> 16), (int)(WORD)(long)name, 0, 0);
    aes(101, 5, 1, 0, (int)wh, (int)x, (int)y, (int)w, (int)h);
    handles[handles[0] ? 1 : 0] = wh;
    return wh;
}

static void shut(WORD wh)
{
    if (handles[1] == wh)
        handles[1] = 0;
    else
        handles[0] = 0;
    aes(102, 1, 1, 0, (int)wh);
    aes(103, 1, 1, 0, (int)wh);
}

static void get(const char *what, WORD wh, WORD field)
{
    aes(104, 2, 5, 0, (int)wh, (int)field);
    if (field == 10) {
        val("wind    %-16s get 10: %d  %s owner %s below %s", what, int_out[0], wname(int_out[1]), owner(int_out[2]), wname(int_out[3]));
        return;
    }
    if (field == 20) {
        val("wind    %-16s get 20: %d  owner %s open %d above %s below %s", what, int_out[0], owner(int_out[1]), int_out[2],
            wname(int_out[3]), wname(int_out[4]));
        return;
    }
    if (field == 25) {
        val("wind    %-16s get 25: %d  %s", what, int_out[0], wname(int_out[1]));
        return;
    }
    val("wind    %-16s get %2d: %d  %d %d %d %d", what, field, int_out[0], int_out[1], int_out[2], int_out[3], int_out[4]);
}

/* the rectangle list, as a number of them and their area */
static void rects(const char *what, WORD wh)
{
    long area = 0;
    WORD n = 0, x1 = 9999, y1 = 9999, x2 = -9999, y2 = -9999;

    aes(107, 1, 1, 0, 1);
    aes(104, 2, 5, 0, (int)wh, 11);
    while (int_out[3] && int_out[4] && n < 100) {
        n++;
        area += (long)int_out[3] * int_out[4];
        if (int_out[1] < x1) x1 = int_out[1];
        if (int_out[2] < y1) y1 = int_out[2];
        if (int_out[1] + int_out[3] > x2) x2 = int_out[1] + int_out[3];
        if (int_out[2] + int_out[4] > y2) y2 = int_out[2] + int_out[4];
        aes(104, 2, 5, 0, (int)wh, 12);
    }
    aes(107, 1, 1, 0, 0);
    val("rects   %-16s %s area %ld within %d %d %d %d", what, n ? "some" : "none", area, x1, y1, x2, y2);
}

/* the messages that are waiting, without those about redrawing */
static void messages(const char *what)
{
    static WORD msg[8];
    WORD i, n = 0;
    char line[200];

    line[0] = 0;
    for (i = 0; i < 60 && n < 8; i++) {
        memset(msg, 0, sizeof(msg));
        if (!(aes(25, 16, 7, 1, 0x30, 0,0,0, 0,0,0,0,0, 0,0,0,0,0, 200,0, msg) & 0x10))
            break;
        if (msg[0] == 20)
            continue;
        sprintf(line + strlen(line), " (%d: %s %d %d %d %d)", msg[0], wname(msg[3]), msg[4], msg[5], msg[6], msg[7]);
        n++;
    }
    val("msgs    %-16s%s", what, n ? line : " none");
}

static void test_wind(void)
{
    static const WORD kinds[] = { 0, 1, 0x0b, 0x0fff, 0x1c1 };
    WORD w1, w2, i;

    for (i = 0; i < 5; i++) {
        aes(108, 6, 5, 0, 0, (int)kinds[i], 100, 50, 200, 80);
        val("calc    kind %03x border: %d  %d %d %d %d", kinds[i], int_out[0], int_out[1], int_out[2], int_out[3], int_out[4]);
        aes(108, 6, 5, 0, 1, (int)kinds[i], 100, 50, 200, 80);
        val("calc    kind %03x work:   %d  %d %d %d %d", kinds[i], int_out[0], int_out[1], int_out[2], int_out[3], int_out[4]);
    }
    get("desktop", 0, 4); get("desktop", 0, 5); get("desktop", 0, 6); get("desktop", 0, 7);
    get("desktop", 0, 17 + 3);
    get("no such window", 7, 4);
    aes(104, 2, 5, 0, 0, 99);
    val("wind    get 99: %d", int_out[0]);

    w1 = open_win(0x0fff, 40, 30, 300, 100);
    wait(400L);
    get("open", w1, 4); get("open", w1, 5); get("open", w1, 6); get("open", w1, 7);
    get("open", w1, 8); get("open", w1, 9); get("open", w1, 15); get("open", w1, 16);
    get("open", w1, 20); get("open", w1, 24); get("open", w1, 25);
    rects("open", w1);
    messages("open");

    aes(105, 6, 1, 0, (int)w1, 5, 60, 40, 250, 90);
    val("wind    move: %d", int_out[0]);
    get("moved", w1, 4); get("moved", w1, 5); get("moved", w1, 6);
    aes(105, 6, 1, 0, (int)w1, 5, 80, 50, 250, 90);
    get("moved again", w1, 6);
    messages("moved");

    for (i = 0; i < 4; i++) {
        static const WORD v[] = { -5, 0, 500, 1200 };
        aes(105, 6, 1, 0, (int)w1, 8, (int)v[i], 0, 0, 0);
        aes(105, 6, 1, 0, (int)w1, 16, (int)v[i], 0, 0, 0);
        val("wind    slide %d: set %d", v[i], int_out[0]);
        get("slide", w1, 8); get("slide", w1, 16);
    }

    w2 = open_win(0x0b, 200, 60, 200, 100);
    wait(400L);
    messages("second opened");
    get("lower", w1, 20); get("upper", w2, 20);
    aes(105, 6, 1, 0, (int)w1, 24, 1, 0, 0, 0);
    val("wind    set WF_BEVENT: %d", int_out[0]);
    get("lower", w1, 24);
    aes(105, 6, 1, 0, (int)w1, 24, 0, 0, 0, 0);
    get("lower", w1, 24);
    get("top", 0, 10); get("top", w1, 10);
    rects("lower", w1); rects("upper", w2);
    val("find    upper %d", aes(106, 2, 1, 0, 210, 110) == w2);
    val("find    lower %d", aes(106, 2, 1, 0, 90, 100) == w1);
    val("find    desktop %d", aes(106, 2, 1, 0, 600, 180));
    val("find    menu bar %d", aes(106, 2, 1, 0, 5, 2));

    aes(105, 6, 1, 0, (int)w2, 25, 0, 0, 0, 0);             /* WF_BOTTOM */
    val("wind    to the bottom: %d", int_out[0]);
    aes(104, 2, 5, 0, 0, 10);
    val("wind    then on top: %s", int_out[1] == w1 ? "the first" : int_out[1] == w2 ? "the second" : "?");
    aes(104, 2, 5, 0, 0, 25);
    val("wind    then at the bottom: %s", int_out[1] == w1 ? "the first" : int_out[1] == w2 ? "the second" : "?");
    rects("first now", w1); rects("second now", w2);
    messages("bottom");
    aes(105, 6, 1, 0, (int)w2, 10, 0, 0, 0, 0);
    aes(104, 2, 5, 0, 0, 10);
    val("wind    topped: %s", int_out[1] == w2 ? "the second" : "?");
    messages("topped");

    /* partly outside of the screen */
    aes(105, 6, 1, 0, (int)w2, 5, (int)(deskx + deskw - 60), (int)(desky + deskh - 40), 200, 100);
    rects("off the screen", w2);
    get("off the screen", w2, 5);
    aes(105, 6, 1, 0, (int)w2, 5, 200, 60, 200, 100);
    messages("back");

    val("close   %d", aes(102, 1, 1, 0, (int)w2));
    messages("closed");
    get("closed", w2, 5);
    val("open    again %d", aes(101, 5, 1, 0, (int)w2, 200, 60, 200, 100));
    get("again", w2, 6);
    val("close   %d", aes(102, 1, 1, 0, (int)w2));
    val("delete  %d", aes(103, 1, 1, 0, (int)w2));
    val("close   a deleted one: %d", aes(102, 1, 1, 0, (int)w2));
    val("delete  a deleted one: %d", aes(103, 1, 1, 0, (int)w2));
    shut(w1);
    flush();
}

/* the gadgets, with the mouse */
static void test_gadgets(void)
{
    WORD wh, x, y, w, h, wx, wy, ww, wh_;

    wh = open_win(0x0fff, 60, 30, 300, 110);
    aes(105, 6, 1, 0, (int)wh, 15, 300, 0, 0, 0);
    aes(105, 6, 1, 0, (int)wh, 16, 300, 0, 0, 0);
    aes(105, 6, 1, 0, (int)wh, 9, 0, 0, 0, 0);
    wait(400L);
    flush();
    aes(104, 2, 5, 0, (int)wh, 5);
    x = int_out[1]; y = int_out[2]; w = int_out[3]; h = int_out[4];
    aes(104, 2, 5, 0, (int)wh, 4);
    wx = int_out[1]; wy = int_out[2]; ww = int_out[3]; wh_ = int_out[4];

    h_begin(); h_click(x + wbox/2, y + hbox/2); h_go(); wait(1500L); messages("closer");
    h_begin(); h_click(x + w - wbox/2, y + hbox/2); h_go(); wait(1500L); messages("fuller");
    h_begin(); h_click(wx + ww + wbox/2, wy + hbox/2); h_go(); wait(1500L); messages("arrow up");
    h_begin(); h_click(wx + ww + wbox/2, wy + wh_ - hbox/2); h_go(); wait(1500L); messages("arrow down");
    h_begin(); h_click(wx + wbox/2, y + h - hbox/2); h_go(); wait(1500L); messages("arrow left");
    h_begin(); h_click(wx + ww - wbox/2, y + h - hbox/2); h_go(); wait(1500L); messages("arrow right");
    h_begin(); h_click(wx + ww + wbox/2, wy + wh_ - hbox - hbox/2); h_go(); wait(1500L); messages("page down");
    h_begin(); h_click(wx + ww - wbox - wbox/2, y + h - hbox/2); h_go(); wait(1500L); messages("page right");
    /* the slider, to its end and beyond */
    h_begin(); h_move(wx + ww + wbox/2, wy + hbox + hbox/2); h_add("w 200\nd\nw 500\n");
    h_move(wx + ww + wbox/2, wy + wh_ + 20); h_add("w 400\nu\n"); h_go(); wait(3000L); messages("slider");
    /* move it by the title, make it bigger */
    h_begin(); h_move(x + w/2, y + hbox/2); h_add("w 200\nd\nw 500\n"); h_move(x + w/2 + 30, y + hbox/2 + 10);
    h_add("w 400\nu\n"); h_go(); wait(3000L); messages("mover");
    h_begin(); h_move(x + w - wbox/2, y + h - hbox/2); h_add("w 200\nd\nw 500\n"); h_move(x + w - wbox/2 + 40, y + h - hbox/2 + 15);
    h_add("w 400\nu\n"); h_go(); wait(3000L); messages("sizer");
    h_begin(); h_move(x + w - wbox/2, y + h - hbox/2); h_add("w 200\nd\nw 500\n"); h_move(x + 10, y + 5);
    h_add("w 400\nu\n"); h_go(); wait(3000L); messages("sizer, tiny");
    shut(wh);
    flush();
}

static void test_windnew(void)
{
    WORD w1, w2;

    w1 = open_win(1, 40, 30, 200, 100);
    w2 = open_win(1, 80, 50, 200, 100);
    aes(107, 1, 1, 0, 1);
    val("windnew before: find %d", aes(106, 2, 1, 0, 100, 100) == w2);
    aes(109, 0, 0, 0);
    val("windnew after: find %d", aes(106, 2, 1, 0, 100, 100));
    aes(104, 2, 5, 0, 0, 10);
    val("windnew top %d", int_out[1]);
    val("windnew close an old one: %d", aes(102, 1, 1, 0, (int)w1));
    val("windnew close the other: %d", aes(102, 1, 1, 0, (int)w2));
    w1 = open_win(1, 40, 30, 200, 100);
    val("windnew a new one: %d", w1 > 0);
    shut(w1);
    flush();
}

/* a click in a window which is not on top, without and with WF_BEVENT */
static void test_bevent(void)
{
    static WORD msg[8];
    WORD w1, w2, i, ev;

    w1 = open_win(1, 40, 40, 200, 100);
    w2 = open_win(1, 300, 60, 200, 80);
    wait(300L);
    flush();
    for (i = 0; i < 4; i++) {
        if (i == 1 || i == 2)
            aes(105, 6, 1, 0, (int)w1, 24, (int)(i == 1), 0, 0, 0);
        memset(msg, 0, sizeof(msg));
        h_begin();
        h_click(i == 3 ? 400 : 100, 100);
        h_go();
        ev = aes(25, 16, 7, 1, 0x32, 1,1,1, 0,0,0,0,0, 0,0,0,0,0, 4000,0, msg);
        val("bevent  %s: %s %d %s", i == 0 ? "off" : i == 1 ? "on" : i == 2 ? "off again" : "the top one",
            ev & 0x10 ? "message" : ev & 2 ? "button" : "nothing", msg[0], wname(msg[3]));
        wait(600L);
        flush();
        aes(104, 2, 5, 0, 0, 10);
        val("bevent  on top: %s", wname(int_out[1]));
    }
    shut(w2);
    shut(w1);
    flush();
}

/* ---- menus -------------------------------------------------------------- */

#define T_TEST  4
#define M_TEST  15
static OBJECT menu[20];
static OBJECT sub[5], pop[12];

static void make_menu(void)
{
    static char *acc[6] = { "1", "2", "3", "4", "5", "6" };
    WORD i, w = wchar, h = hchar;

    ob(menu, 0, -1, 1, 5, G_IBOX, 0, 0L, 0, 0, deskx + deskw, desky + deskh);
    ob(menu, 1, 5, 2, 2, G_BOX, 0, 0x1100L, 0, 0, deskx + deskw, h + 2);
    ob(menu, 2, 1, 3, 4, G_IBOX, 0, 0L, 2*w, 0, 13*w, h + 3);
    ob(menu, 3, 4, -1, -1, G_TITLE, 0, (long)" DEEP ", 0, 0, 7*w, h + 3);
    ob(menu, 4, 2, -1, -1, G_TITLE, 0, (long)" Test ", 7*w, 0, 6*w, h + 3);
    ob(menu, 5, 0, 6, 15, G_IBOX, 0, 0L, 0, h + 3, deskx + deskw, deskh);
    ob(menu, 6, 15, 7, 14, G_BOX, 0, 0xff1100L, 2*w, 0, 20*w, 8*h);
    ob(menu, 7, 8, -1, -1, G_STRING, 0, (long)"  About...", 0, 0, 20*w, h);
    ob(menu, 8, 9, -1, -1, G_STRING, 0, (long)"--------------------", 0, h, 20*w, h);
    menu[8].state = DISABLED;
    for (i = 0; i < 6; i++)
        ob(menu, 9 + i, i < 5 ? 10 + i : 6, -1, -1, G_STRING, 0, (long)acc[i], 0, (2 + i)*h, 20*w, h);
    ob(menu, 15, 5, 16, 19, G_BOX, 0, 0xff1100L, 9*w, 0, 18*w, 4*h);
    ob(menu, 16, 17, -1, -1, G_STRING, 0, (long)"  Item one        ", 0, 0, 18*w, h);
    ob(menu, 17, 18, -1, -1, G_STRING, 0, (long)"  Off             ", 0, h, 18*w, h);
    menu[17].state = DISABLED;
    ob(menu, 18, 19, -1, -1, G_STRING, 0, (long)"  More            ", 0, 2*h, 18*w, h);
    ob(menu, 19, 15, -1, -1, G_STRING, LASTOB, (long)"  Item last       ", 0, 3*h, 18*w, h);

    ob(sub, 0, -1, 1, 3, G_BOX, 0, 0xff1100L, 0, 0, 12*w, 3*h);
    ob(sub, 1, 2, -1, -1, G_STRING, 0, (long)"  Sub one   ", 0, 0, 12*w, h);
    ob(sub, 2, 3, -1, -1, G_STRING, 0, (long)"  Sub two   ", 0, h, 12*w, h);
    ob(sub, 3, 0, -1, -1, G_STRING, LASTOB, (long)"  Sub three ", 0, 2*h, 12*w, h);
}

/* x, y of a line of the Test menu */
static WORD mx(void)            { return 9*wchar + 5*wchar; }
static WORD my(WORD line)       { return hchar + 3 + line*hchar + hchar/2; }

static void menumsg(const char *what)
{
    static WORD msg[8];
    OBJECT *t;
    WORD ok;

    memset(msg, 0, sizeof(msg));
    ok = aes(25, 16, 7, 1, 0x30, 0,0,0, 0,0,0,0,0, 0,0,0,0,0, 500,0, msg) & 0x10;
    memcpy(&t, &msg[5], sizeof(t));
    val("menu    %-16s %s %d %d %d %s %d  title state %d", what, ok ? "message" : "nothing", msg[0], msg[3], msg[4],
        t == menu ? "bar" : t == sub ? "sub" : t ? "?" : "0", msg[7], menu[T_TEST].state);
    aes(33, 2, 1, 1, T_TEST, 1, menu);
    flush();
}

static WORD inquire;    /* letter q before M */

static void test_menu(void)
{
    static MENU m;
    WORD wh, i;

    make_menu();
    wh = open_win(1, 420, 100, 180, 60);
    aes(30, 1, 1, 1, 1, menu);
    wait(400L);
    flush();
    val("menubar inquire: %d", aes(30, 1, 1, 1, -1, NULL) == apid);

    h_begin(); h_move(2*wchar + 9*wchar, hchar/2); h_add("w 400\n"); h_click(mx(), my(0)); h_go();
    wait(2500L); menumsg("first");
    h_begin(); h_move(2*wchar + 9*wchar, hchar/2); h_add("w 400\n"); h_click(mx(), my(1)); h_go();
    wait(2500L); menumsg("disabled");
    h_begin(); h_move(2*wchar + 9*wchar, hchar/2); h_add("w 400\n"); h_click(500, 60); h_go();
    wait(2500L); menumsg("beside it");
    h_begin(); h_move(2*wchar + 9*wchar, hchar/2); h_add("w 200\nd\nw 300\n"); h_move(mx(), my(3)); h_add("w 300\nu\n"); h_go();
    wait(2500L); menumsg("held down");

    /* menu_icheck, ienable, tnormal, text */
    aes(31, 2, 1, 1, 16, 1, menu); val("icheck  %d state %d", int_out[0], menu[16].state);
    aes(31, 2, 1, 1, 16, 0, menu); val("icheck  %d state %d", int_out[0], menu[16].state);
    aes(32, 2, 1, 1, 16, 0, menu); val("ienable %d state %d", int_out[0], menu[16].state);
    aes(32, 2, 1, 1, 16, 1, menu); val("ienable %d state %d", int_out[0], menu[16].state);
    aes(32, 2, 1, 1, (int)(T_TEST | 0x8000), 0, menu); val("ienable title: %d state %d", int_out[0], menu[T_TEST].state);
    aes(32, 2, 1, 1, (int)(T_TEST | 0x8000), 1, menu); val("ienable title: %d state %d", int_out[0], menu[T_TEST].state);

    /* sub-menus */
    {
        static long set[6];
        aes(39, 1, 1, 1, 0, set);
        val("menuset %d: %ld %ld %ld %ld %d", int_out[0], set[0], set[1], set[2], set[3], (WORD)(set[4] >> 16));
    }
    m.tree = sub; m.menu = 0; m.item = 1; m.scroll = 0; m.keystate = 0;
    val("attach  %d", aes(37, 2, 1, 2, 1, 18, menu, &m));
    val("attach  item: flags %04x type %04x", menu[18].flags & 0xffff, menu[18].type);
    if (inquire) {      /* ends the program on Atari's AES 4.1 */
        memset(&m, 0, sizeof(m));
        i = aes(37, 2, 1, 2, 0, 18, menu, &m);
        val("attach  inquire %d: tree %d menu %d item %d scroll %d", i, m.tree == sub, m.menu, m.item, m.scroll);
        val("attach  inquire, none there: %d", aes(37, 2, 1, 2, 0, 16, menu, &m));
    }
    for (i = 1; i <= 3; i++) {
        val("istart  set %d: %d", i, aes(38, 3, 1, 1, 1, 0, (int)i, sub));
        val("istart  get: %d", aes(38, 3, 1, 1, 0, 0, 0, sub));
    }
    aes(38, 3, 1, 1, 1, 0, 1, sub);

    h_begin(); h_move(2*wchar + 9*wchar, hchar/2); h_add("w 400\n"); h_move(mx(), my(2)); h_add("w 2500\ns\n");
    h_move(mx() + 9*wchar, my(2)); h_add("w 300\n"); h_move(27*wchar + 5*wchar, my(3)); h_add("w 300\ns\nd\nw 80\nu\n"); h_go();
    wait(9000L); menumsg("sub-menu, two");
    h_begin(); h_move(2*wchar + 9*wchar, hchar/2); h_add("w 400\n"); h_click(mx(), my(2)); h_go();
    wait(6000L); menumsg("its own item");
    h_begin(); h_move(2*wchar + 9*wchar, hchar/2); h_add("w 400\n"); h_move(mx(), my(2)); h_add("w 2500\n");
    h_click(mx(), my(0)); h_go();
    wait(9000L); menumsg("back to first");
    if (inquire)
    val("attach  remove: %d", aes(37, 2, 1, 2, 2, 18, menu, NULL));
    val("attach  item: flags %04x type %04x", menu[18].flags & 0xffff, menu[18].type);

    aes(30, 1, 1, 1, 0, menu);
    shut(wh);
    flush();
}

static void popup(const char *what, WORD x, WORD y, WORD item, WORD scroll, WORD line, WORD px)
{
    static MENU in, out;
    WORD r;

    in.tree = pop; in.menu = 0; in.item = item; in.scroll = scroll; in.keystate = 0;
    memset(&out, 0, sizeof(out));
    h_begin(); h_add("w 400\n"); h_click(px, y + (line - item + 1)*hchar - hchar/2); h_go();
    r = aes(36, 2, 1, 2, (int)x, (int)y, &in, &out);
    val("popup   %-14s %d item %d tree %d menu %d scroll %d box %d %d", what, r, out.item, out.tree == pop, out.menu, out.scroll,
        pop[0].x, pop[0].y);
    flush();
}

static void test_popup(void)
{
    static char *names[10] = { "  Line 1", "  Line 2", "  Line 3", "  Line 4", "  Line 5", "  Line 6", "  Line 7", "  Line 8", "  Line 9", "  Line 10" };
    WORD i;

    ob(pop, 0, -1, 1, 10, G_BOX, 0, 0xff1100L, 0, 0, 14*wchar, 10*hchar);
    for (i = 1; i <= 10; i++)
        ob(pop, i, i < 10 ? i+1 : 0, -1, -1, G_STRING, i == 10 ? SELECTABLE|LASTOB : SELECTABLE, (long)names[i-1],
           0, (i-1)*hchar, 14*wchar, hchar);
    pop[4].state = DISABLED;
    popup("first line", 200, 60, 1, 0, 1, 230);
    popup("third line", 200, 60, 1, 0, 3, 230);
    popup("disabled", 200, 60, 1, 0, 4, 230);
    popup("starts at 5", 200, 80, 5, 0, 6, 230);
    popup("beside it", 200, 60, 1, 0, 2, 500);
    pop[4].state = 0;
    popup("off the right", deskx + deskw - 40, 60, 1, 0, 2, deskx + deskw - 30);
}

/* ---- events ------------------------------------------------------------- */

static void multi(const char *what, WORD flags, WORD clicks, WORD mask, WORD st, WORD ms)
{
    static WORD msg[8];

    aes(25, 16, 7, 1, (int)flags, (int)clicks, (int)mask, (int)st, 0, 100,60,50,40, 1, 100,60,50,40, (int)ms, 0, msg);
    val("multi   %-16s %02x at %d %d button %d keys %d key %04x clicks %d", what, int_out[0], int_out[1], int_out[2], int_out[3],
        int_out[4], (unsigned short)int_out[5], int_out[6]);
    if (int_out[0] & 0x02)          /* until it is up again */
        aes(21, 3, 5, 0, 1, (int)mask, 0);
    wait(700L);
    flush();
}

static void test_events(void)
{
    lock(1);
    h_begin(); h_move(300, 100); h_add("w 200\nk 30\n"); h_go(); multi("a key", 0x21, 0,0,0, 4000);
    h_begin(); h_shift(30); h_go(); multi("shift key", 0x21, 0,0,0, 4000);
    h_begin(); h_key(59); h_go(); multi("F1", 0x21, 0,0,0, 4000);
    h_begin(); h_add("d\nw 100\nu\n"); h_go(); multi("a click", 0x22, 1,1,1, 4000);
    h_begin(); h_add("d\nw 80\nu\nw 100\nd\nw 80\nu\n"); h_go(); multi("two clicks", 0x22, 2,1,1, 4000);
    h_begin(); h_add("d\nw 1200\nu\n"); h_go(); multi("held, 2 wanted", 0x22, 2,1,1, 4000);
    h_begin(); h_move(120, 80); h_go(); multi("into rect 1", 0x24, 0,0,0, 4000);
    h_begin(); h_move(300, 120); h_go(); multi("out of rect 2", 0x28, 0,0,0, 4000);
    h_begin(); h_go(); multi("only the timer", 0x20, 0,0,0, 700);
    h_begin(); h_go(); multi("out, at once", 0x28, 0,0,0, 4000);
    h_begin(); h_add("d\nw 100\nu\n"); h_go(); multi("not down (256)", 0x22, 257,1,1, 4000);
    lock(0);
    val("dclick  set 0: %d", aes(26, 2, 1, 0, 0, 1));
    val("dclick  get: %d", aes(26, 2, 1, 0, 3, 0));
    val("dclick  set 2: %d", aes(26, 2, 1, 0, 2, 1));
}

static void test_record(void)
{
    static long rec[2*24];
    WORD n, i;

    for (i = 0; i < 48; i++)
        rec[i] = 0x55555555L;
    h_begin(); h_move(200, 60); h_add("w 300\nk 30\nw 300\nd\nw 100\nu\nw 200\n");
    for (i = 0; i < 12; i++)
        h_add("k 31\nw 100\n");
    h_go();
    n = aes(15, 1, 1, 1, 12, rec);
    val("record  %d, not more than asked for: %d", n, rec[24] == 0x55555555L);
    for (i = 0; i < 12; i++)
        if (rec[2*i] == 3 || rec[2*i] == 1)
            val("record  event %ld value %08lx", rec[2*i], rec[2*i+1]);
    wait(2500L);
    flush();
}

/* ---- the rest ----------------------------------------------------------- */

static void test_info(void)
{
    static WORD rc[5];
    WORD i;

    val("global  version %04x count %d", global[0], global[1]);
    for (i = 0; i <= 12; i++) {
        aes(130, 1, 5, 0, (int)i);
        val("getinfo %2d: %d  %d %d %d %d", i, int_out[0], int_out[1], int_out[2], int_out[3], int_out[4]);
    }
    (void)rc;
}

/* objects: finding, order, changing */
static void test_objects(void)
{
    OBJECT *t = radio;
    WORD x, y, i;

    make_radio();
    t[0].x = 50; t[0].y = 40;
    middle(t, 3, &x, &y);
    val("find    %d", aes(43, 4, 1, 1, 0, 8, (int)x, (int)y, t));
    val("find    depth 0: %d", aes(43, 4, 1, 1, 0, 0, (int)x, (int)y, t));
    val("find    outside: %d", aes(43, 4, 1, 1, 0, 8, 1, 1, t));
    t[3].flags |= HIDETREE;
    val("find    hidden: %d", aes(43, 4, 1, 1, 0, 8, (int)x, (int)y, t));
    t[3].flags &= ~HIDETREE;
    aes(44, 1, 3, 1, 3, t);
    val("offset  %d: %d %d", int_out[0], int_out[1], int_out[2]);

    val("order   %d", aes(45, 2, 1, 1, 1, -1, t));      /* 1 to the end */
    for (i = 0; i <= 6; i++) val("order   %d: %d %d %d", i, t[i].next, t[i].head, t[i].tail);
    val("order   %d", aes(45, 2, 1, 1, 6, 0, t));
    for (i = 0; i <= 6; i++) val("order   %d: %d %d %d", i, t[i].next, t[i].head, t[i].tail);
    val("delete  %d", aes(41, 1, 1, 1, 4, t));
    for (i = 0; i <= 6; i++) val("delete  %d: %d %d %d", i, t[i].next, t[i].head, t[i].tail);
    val("add     %d", aes(40, 2, 1, 1, 2, 4, t));
    for (i = 0; i <= 6; i++) val("add     %d: %d %d %d", i, t[i].next, t[i].head, t[i].tail);
    val("delete  the root: %d", aes(41, 1, 1, 1, 0, t));
    make_radio();
    show(radio);
    i = aes(47, 8, 1, 1, 4, 0, (int)dx, (int)dy, (int)dw, (int)dh, 1, 1, t);
    val("change  %d state %d", i, t[4].state);
    i = aes(47, 8, 1, 1, 4, 0, (int)dx, (int)dy, (int)dw, (int)dh, 1, 1, t);
    val("change  the same: %d state %d", i, t[4].state);
    hide();
}

int main(void)
{
    static char which[40] = "ieofmaMpOwgbnEr";
    FILE *f;
    char *p;

    report = fopen("C:\\AESDEEP.TXT", "w");
    if (!report)
        return 1;
    apid = aes(10, 0, 1, 0);
    aes(77, 0, 5, 0);
    wchar = int_out[1]; hchar = int_out[2]; wbox = int_out[3]; hbox = int_out[4];
    aes(104, 2, 5, 0, 0, 4);
    deskx = int_out[1]; desky = int_out[2]; deskw = int_out[3]; deskh = int_out[4];
    aes(78, 1, 1, 1, 0, NULL);
    f = fopen("C:\\AESDEEP.ARG", "r");
    if (f) {
        if (!fgets(which, sizeof(which), f))
            which[0] = 0;
        fclose(f);
    }
    for (p = which; *p; p++)
        switch (*p) {
        case 'i': test_info(); break;
        case 'e': test_edit(); break;
        case 'o': test_objcedit(); break;
        case 'f': test_formkb(); break;
        case 'm': test_formmouse(); break;
        case 'a': test_alert(); break;
        case 'O': test_objects(); break;
        case 'w': test_wind(); break;
        case 'g': test_gadgets(); break;
        case 'b': test_bevent(); break;
        case 'n': test_windnew(); break;
        case 'q': inquire = 1; break;
        case 'M': test_menu(); break;
        case 'p': test_popup(); break;
        case 'E': test_events(); break;
        case 'r': test_record(); break;
        }
    val("DONE");
    fclose(report);
    aes(19, 0, 1, 0);
    return 0;
}
