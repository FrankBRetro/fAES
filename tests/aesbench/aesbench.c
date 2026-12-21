/*
 * aesbench.c - AES micro-benchmark, for comparing AES implementations
 *              (e.g. the EmuTOS AES against Atari's MultiTOS AES 4.0x)
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * Build: m68k-atari-mint-gcc -O2 aesbench.c -o AESBENCH.PRG
 *
 * Each test repeats one AES operation until at least MIN_TICKS of the
 * 200 Hz system timer (_hz_200) have passed, then reports the time per
 * call.  Results go to AESBENCH.CSV:  test,calls,ticks,us_per_call
 *
 * Tests that draw ("draw" in the name) include VDI time; the "noclip"
 * variants clip everything away, so they measure the AES's own object
 * tree work.  Use compare.py to put two result files side by side, and
 * profile.sh to find out where the time goes inside the EmuTOS AES.
 *
 * The program holds wind_update(BEG_UPDATE) during drawing tests so
 * that other applications (under MultiTOS) cannot draw in between; for
 * fair results, run it with nothing else active.
 */

#include <osbind.h>
#include <stdio.h>
#include <string.h>

typedef short WORD;
typedef unsigned short UWORD;
typedef long LONG;

#define MIN_TICKS   400L        /* 2 seconds per test */

static WORD control[5], global[15], int_in[16], int_out[16];
static LONG addr_in[8], addr_out[8];
static void *aespb[6] = { control, global, int_in, int_out, addr_in, addr_out };

static WORD aes(WORD op, WORD ni, WORD no, WORD nai, WORD nao)
{
    control[0] = op; control[1] = ni; control[2] = no; control[3] = nai; control[4] = nao;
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

/* ---- timing ------------------------------------------------------------ */

static LONG read_hz200(void)
{
    return *(volatile LONG *)0x4baL;
}

static LONG ticks(void)
{
    return Supexec(read_hz200);
}

static FILE *csv;
static WORD apid, wchar, hchar, wbox, hbox, scrw, scrh;

typedef void (*BENCH)(void);

/*
 * Optional test selection: names (or prefixes ending in '*') separated by spaces,
 * from the command line or from the first line of AESBENCH.ARG (a program
 * started by the desktop has no command line).  Empty: run every test.
 */
static char only[128];

static int selected(const char *name)
{
    const char *p = only;

    if (!only[0])
        return 1;
    while (*p) {
        size_t len;
        while (*p == ' ')
            p++;
        len = strcspn(p, " ");
        if (len && p[len-1] == '*') {           /* prefix */
            if (strncmp(name, p, len - 1) == 0)
                return 1;
        } else if (len && strlen(name) == len && strncmp(name, p, len) == 0)
            return 1;
        p += len;
    }
    return 0;
}

static void read_selection(int argc, char **argv)
{
    FILE *f;
    int i;

    for (i = 1; i < argc; i++) {
        if (strlen(only) + strlen(argv[i]) + 2 > sizeof(only))
            break;
        strcat(only, argv[i]);
        strcat(only, " ");
    }
    if (only[0])
        return;
    f = fopen("AESBENCH.ARG", "r");
    if (!f)
        return;
    if (!fgets(only, sizeof(only), f))
        only[0] = '\0';
    fclose(f);
    only[strcspn(only, "\r\n")] = '\0';
}

static void run(const char *name, BENCH setup, BENCH body, BENCH teardown)
{
    LONG n = 0, t0, t1, batch = 1;

    if (!selected(name))
        return;
    if (setup)
        setup();
    t0 = ticks();
    do {
        LONG i;
        for (i = 0; i < batch; i++)
            body();
        n += batch;
        if (batch < 1024)
            batch *= 2;
        t1 = ticks();
    } while (t1 - t0 < MIN_TICKS);
    if (teardown)
        teardown();

    /* 1 tick = 5000 us */
    fprintf(csv, "%s,%ld,%ld,%ld.%02ld\n", name, n, t1 - t0,
            ((t1 - t0) * 5000L) / n, (((t1 - t0) * 500000L) / n) % 100);
}

/* ---- test objects ------------------------------------------------------ */

typedef struct {
    WORD next, head, tail;
    UWORD type, flags, state;
    LONG spec;
    WORD x, y, w, h;
} OBJ;

#define G_BOX       20
#define G_BUTTON    26
#define G_IBOX      25
#define G_STRING    28
#define G_TITLE     32
#define LASTOB      0x0020

#define NDLG    21
static OBJ dlg[NDLG];
static char label[] = "Benchmark item";
static char btext[] = "OK";

/* a dialog: root box, 4 boxes of 4 strings each, one button = 21 objects */
static void make_dialog(void)
{
    WORD i, j, o = 1;

    memset(dlg, 0, sizeof(dlg));
    dlg[0].next = -1; dlg[0].head = 1; dlg[0].type = G_BOX; dlg[0].spec = 0x00021100L;
    dlg[0].w = 40 * wchar; dlg[0].h = 18 * hchar;
    dlg[0].x = (scrw - dlg[0].w) / 2; dlg[0].y = (scrh - dlg[0].h) / 2;
    for (i = 0; i < 4; i++) {
        WORD box = o++;
        dlg[box].type = G_BOX; dlg[box].spec = 0x00011100L;
        dlg[box].x = wchar; dlg[box].y = hchar + i * 4 * hchar;
        dlg[box].w = 38 * wchar; dlg[box].h = 4 * hchar - 2;
        dlg[box].head = o;
        for (j = 0; j < 3; j++) {
            WORD s = o++;
            dlg[s].type = G_STRING; dlg[s].spec = (LONG)label;
            dlg[s].x = wchar + j * 12 * wchar; dlg[s].y = hchar;
            dlg[s].w = 11 * wchar; dlg[s].h = hchar;
            dlg[s].head = dlg[s].tail = -1;
            dlg[s].next = (j < 2) ? o : box;
        }
        dlg[box].tail = o - 1;
        dlg[box].next = o;
    }
    dlg[o].type = G_BUTTON; dlg[o].spec = (LONG)btext; dlg[o].flags = LASTOB | 0x0007;
    dlg[o].x = 16 * wchar; dlg[o].y = 17 * hchar; dlg[o].w = 8 * wchar; dlg[o].h = hchar;
    dlg[o].head = dlg[o].tail = -1; dlg[o].next = 0;
    dlg[0].tail = o;
}

static char title[] = " Bench ";
static OBJ menu[7];

static void make_menu(void)
{
    memset(menu, 0, sizeof(menu));
    menu[0].next = -1; menu[0].head = 1; menu[0].tail = 4; menu[0].type = G_IBOX;
    menu[0].w = scrw; menu[0].h = 25 * hchar;
    menu[1].next = 4; menu[1].head = menu[1].tail = 2; menu[1].type = G_BOX;
    menu[1].spec = 0x00001100L; menu[1].w = scrw; menu[1].h = hchar + 2;
    menu[2].next = 1; menu[2].head = menu[2].tail = 3; menu[2].type = G_IBOX;
    menu[2].x = 2 * wchar; menu[2].w = 7 * wchar; menu[2].h = hchar + 3;
    menu[3].next = 2; menu[3].head = menu[3].tail = -1; menu[3].type = G_TITLE;
    menu[3].spec = (LONG)title; menu[3].w = 7 * wchar; menu[3].h = hchar + 3;
    menu[4].next = 0; menu[4].head = menu[4].tail = 5; menu[4].type = G_IBOX;
    menu[4].y = hchar + 3; menu[4].w = scrw; menu[4].h = 20 * hchar;
    menu[5].next = 4; menu[5].head = menu[5].tail = 6; menu[5].type = G_BOX;
    menu[5].spec = 0x00FF1100L; menu[5].x = 2 * wchar; menu[5].w = 16 * wchar; menu[5].h = hchar;
    menu[6].next = 5; menu[6].head = menu[6].tail = -1; menu[6].type = G_STRING;
    menu[6].flags = LASTOB; menu[6].spec = (LONG)label; menu[6].w = 16 * wchar; menu[6].h = hchar;
}

/* ---- benchmark bodies -------------------------------------------------- */

static WORD wh[3];
static WORD msg[8];

static void b_evnt_timer(void)   { int_in[0] = 0; int_in[1] = 0; aes(24, 2, 1, 0, 0); }
static void b_evnt_multi(void)
{
    memset(int_in, 0, 16 * sizeof(WORD));
    int_in[0] = 0x0027;             /* MU_KEYBD|MU_BUTTON|MU_M1|MU_TIMER */
    int_in[1] = 1; int_in[2] = 1; int_in[3] = 1;
    int_in[4] = 1; int_in[5] = 0; int_in[6] = 0; int_in[7] = 1; int_in[8] = 1;   /* leave a 1x1 box */
    addr_in[0] = (LONG)msg;
    aes(25, 16, 7, 1, 0);
}
static void b_message(void)
{
    msg[0] = 0x4242; msg[1] = apid; msg[2] = 0;
    int_in[0] = apid; int_in[1] = 16; addr_in[0] = (LONG)msg;
    aes(12, 2, 1, 1, 0);            /* appl_write */
    addr_in[0] = (LONG)msg;
    aes(23, 0, 1, 1, 0);            /* evnt_mesag */
}
static void b_mkstate(void)      { aes(79, 0, 5, 0, 0); }
static void b_mouse(void)
{
    int_in[0] = 256; addr_in[0] = 0; aes(78, 1, 1, 1, 0);      /* M_OFF */
    int_in[0] = 257; addr_in[0] = 0; aes(78, 1, 1, 1, 0);      /* M_ON */
}
static void b_update(void)
{
    int_in[0] = 1; aes(107, 1, 1, 0, 0);
    int_in[0] = 0; aes(107, 1, 1, 0, 0);
}
static void b_wind_get(void)     { int_in[0] = wh[0]; int_in[1] = 4; aes(104, 2, 5, 0, 0); }
static void b_wind_calc(void)
{
    int_in[0] = 1; int_in[1] = 0x0fef;
    int_in[2] = 40; int_in[3] = 40; int_in[4] = 200; int_in[5] = 120;
    aes(108, 6, 5, 0, 0);
}
static void b_wind_set_name(void)
{
    int_in[0] = wh[0]; int_in[1] = 2;
    {
        LONG name = (LONG)" AESBENCH ";   /* pointer: high word first */
        int_in[2] = (WORD)(name >> 16);
        int_in[3] = (WORD)name;
    }
    int_in[4] = int_in[5] = 0;
    aes(105, 6, 1, 0, 0);
}
static void b_wind_cycle(void)
{
    WORD h;
    int_in[0] = 0x0fef; int_in[1] = 0; int_in[2] = hbox; int_in[3] = scrw; int_in[4] = scrh - hbox;
    h = aes(100, 5, 1, 0, 0);
    int_in[0] = h; int_in[1] = 60; int_in[2] = 60; int_in[3] = 240; int_in[4] = 120;
    aes(101, 5, 1, 0, 0);
    int_in[0] = h; aes(102, 1, 1, 0, 0);
    int_in[0] = h; aes(103, 1, 1, 0, 0);
}
static void b_rectlist(void)
{
    int_in[0] = wh[0]; int_in[1] = 11;              /* WF_FIRSTXYWH */
    aes(104, 2, 5, 0, 0);
    while (int_out[3] && int_out[4]) {
        int_in[0] = wh[0]; int_in[1] = 12;          /* WF_NEXTXYWH */
        aes(104, 2, 5, 0, 0);
    }
}
static void b_objc_draw(void)
{
    int_in[0] = 0; int_in[1] = 8;
    int_in[2] = 0; int_in[3] = 0; int_in[4] = scrw; int_in[5] = scrh;
    addr_in[0] = (LONG)dlg;
    aes(42, 6, 1, 1, 0);
}
static void b_objc_draw_noclip(void)
{
    int_in[0] = 0; int_in[1] = 8;
    int_in[2] = 0; int_in[3] = 0; int_in[4] = 1; int_in[5] = 1;   /* 1x1 clip outside the tree */
    addr_in[0] = (LONG)dlg;
    aes(42, 6, 1, 1, 0);
}
static void b_objc_find(void)
{
    int_in[0] = 0; int_in[1] = 8;
    int_in[2] = dlg[0].x + 30 * wchar; int_in[3] = dlg[0].y + 14 * hchar;
    addr_in[0] = (LONG)dlg;
    aes(43, 4, 1, 1, 0);
}
static void b_objc_offset(void)  { int_in[0] = 19; addr_in[0] = (LONG)dlg; aes(44, 1, 3, 1, 0); }
static void b_objc_change(void)
{
    int_in[0] = 20; int_in[1] = 0;
    int_in[2] = 0; int_in[3] = 0; int_in[4] = scrw; int_in[5] = scrh;
    int_in[6] = dlg[20].state ^ 1; int_in[7] = 1;
    addr_in[0] = (LONG)dlg;
    aes(47, 8, 1, 1, 0);
}
static void b_form_center(void)  { addr_in[0] = (LONG)dlg; aes(54, 0, 5, 1, 0); }
static void b_form_dial(void)
{
    WORD i;
    for (i = 0; i < 9; i++)
        int_in[i] = 0;
    int_in[5] = dlg[0].x; int_in[6] = dlg[0].y; int_in[7] = dlg[0].w; int_in[8] = dlg[0].h;
    int_in[0] = 0; aes(51, 9, 1, 0, 0);     /* FMD_START */
    int_in[0] = 3; aes(51, 9, 1, 0, 0);     /* FMD_FINISH */
    /* drain the redraw messages FMD_FINISH may have queued for us */
    for (;;) {
        memset(int_in, 0, 16 * sizeof(WORD));
        int_in[0] = 0x0030; addr_in[0] = (LONG)msg;      /* MU_MESAG|MU_TIMER, 0 ms */
        if (!(aes(25, 16, 7, 1, 0) & 0x0010))
            break;
    }
}
static void b_menu_bar(void)     { int_in[0] = 1; addr_in[0] = (LONG)menu; aes(30, 1, 1, 1, 0); }
static void b_menu_icheck(void)  { int_in[0] = 6; int_in[1] = !(menu[6].state & 4); addr_in[0] = (LONG)menu; aes(31, 2, 1, 1, 0); }

static void upd_on(void)  { int_in[0] = 1; aes(107, 1, 1, 0, 0); }
static void upd_off(void) { int_in[0] = 0; aes(107, 1, 1, 0, 0); }

static void open_windows(void)
{
    WORD i;
    for (i = 0; i < 3; i++) {
        int_in[0] = 0x0fef; int_in[1] = 0; int_in[2] = hbox; int_in[3] = scrw; int_in[4] = scrh - hbox;
        wh[i] = aes(100, 5, 1, 0, 0);
        int_in[0] = wh[i]; int_in[1] = 20 + 40 * i; int_in[2] = 40 + 20 * i;
        int_in[3] = scrw / 2; int_in[4] = scrh / 2;
        aes(101, 5, 1, 0, 0);
    }
}
static void close_windows(void)
{
    WORD i;
    for (i = 0; i < 3; i++) {
        int_in[0] = wh[i]; aes(102, 1, 1, 0, 0);
        int_in[0] = wh[i]; aes(103, 1, 1, 0, 0);
    }
}

int main(int argc, char **argv)
{
    read_selection(argc, argv);
    apid = aes(10, 0, 1, 0, 0);
    if (apid < 0)
        return 1;
    aes(77, 0, 5, 0, 0);
    wchar = int_out[1]; hchar = int_out[2]; wbox = int_out[3]; hbox = int_out[4];
    int_in[0] = 0; int_in[1] = 4; aes(104, 2, 5, 0, 0);    /* WF_WORKXYWH: desktop area */
    scrw = int_out[1] + int_out[3]; scrh = int_out[2] + int_out[4];
    int_in[0] = 0; addr_in[0] = 0; aes(78, 1, 1, 1, 0);    /* ARROW */

    csv = fopen("AESBENCH.CSV", "w");
    if (!csv)
        return 1;
    fprintf(csv, "# AES version 0x%04x, screen %dx%d, char %dx%d\n",
            (UWORD)global[0], scrw, scrh, wchar, hchar);
    {
        /* drawing speed depends on this: compare runs with the same setting */
        short blit = Blitmode(-1);
        fprintf(csv, "# blitter %s\n", (blit & 2) ? ((blit & 1) ? "present, on" : "present, off")
                                               : "not present");
    }
    if (only[0])
        fprintf(csv, "# only: %s\n", only);
    fprintf(csv, "test,calls,ticks,us_per_call\n");

    make_dialog();
    make_menu();

    run("evnt_timer_0",       NULL, b_evnt_timer, NULL);
    run("evnt_multi_poll",    NULL, b_evnt_multi, NULL);
    run("message_self",       NULL, b_message, NULL);
    run("graf_mkstate",       NULL, b_mkstate, NULL);
    run("graf_mouse_offon",   NULL, b_mouse, NULL);
    run("wind_update_pair",   NULL, b_update, NULL);
    run("wind_calc",          NULL, b_wind_calc, NULL);
    open_windows();
    run("wind_get_work",      NULL, b_wind_get, NULL);
    run("wind_set_name_draw", NULL, b_wind_set_name, NULL);
    run("wind_rectlist",      NULL, b_rectlist, NULL);
    close_windows();
    run("wind_cycle_draw",    NULL, b_wind_cycle, NULL);
    run("objc_draw_21",       upd_on, b_objc_draw, upd_off);
    run("objc_draw_21_noclip", upd_on, b_objc_draw_noclip, upd_off);
    run("objc_find",          NULL, b_objc_find, NULL);
    run("objc_offset",        NULL, b_objc_offset, NULL);
    run("objc_change_draw",   upd_on, b_objc_change, upd_off);
    run("form_center",        NULL, b_form_center, NULL);
    run("form_dial_pair",     NULL, b_form_dial, NULL);
    run("menu_bar_draw",      NULL, b_menu_bar, NULL);
    run("menu_icheck",        NULL, b_menu_icheck, NULL);

    int_in[0] = 0; addr_in[0] = (LONG)menu; aes(30, 1, 1, 1, 0);   /* remove menu */
    fprintf(csv, "# done\n");
    fclose(csv);
    aes(19, 0, 1, 0, 0);
    return 0;
}
