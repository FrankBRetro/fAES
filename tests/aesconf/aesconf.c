/*
 * aesconf.c - AES conformance test: calls every documented AES function
 *             that can run unattended, with the documented parameter
 *             counts, and checks inputs, outputs and results
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * Build: m68k-atari-mint-gcc -O2 aesconf.c -o AESCONF.PRG
 *
 * Run it (as an autorun program, or from any desktop) on each AES to be
 * compared.  It reads the function table from AES40.SPE (a copy of
 * aes40.spec) in the current directory and writes AESCONF.TXT.
 *
 * Command line (or the first line of AESCONF.ARG, since an autorun
 * program gets no command line):  [40] [all] [shel] [emutos]
 *   40   also call AES 3.x/4.0 functions (default: only 1.0/1.4 ones,
 *        because an AES shows a blocking alert for unknown functions)
 *   all  also call interactive and destructive functions (needs a user)
 *   shel also test the AES 4.0 shel_get(-1) size inquiry, for an AES
 *        that supports it without the other 4.0 calls (EmuTOS)
 *   emutos  "shel" plus the AES 3.x/4.0 calls EmuTOS implements:
 *        menu_settings, objc_sysvar, appl_search, appl_getinfo and
 *        rsrc_rcfix
 *
 * For each function call it checks:
 *   - nothing is written to int_out[]/addr_out[] beyond the documented
 *     number of entries (sentinel values)
 *   - int_in[]/addr_in[] are not modified
 *   - the result makes sense (per-function check)
 * and prints the outputs ("VAL" lines) so that two AESs can be diffed.
 * Outputs written beyond the documented count are reported as "DEV"
 * lines (with their values) rather than failures: they record how a
 * real AES behaves.  Unwritten outputs keep the sentinel 23130 (0x5a5a).
 *
 * This program uses its own minimal AES binding on purpose, so that the
 * exact control[] counts can be chosen; it does not need gemlib.
 */

#include <osbind.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef short WORD;
typedef unsigned short UWORD;
typedef long LONG;

#define SENT_W  ((WORD)0x5a5a)
#define SENT_L  0x5a5a5a5aL
#define NIN     16
#define NOUT    16
#define NAIN    8
#define NAOUT   8

static WORD control[5];
static WORD global[15];
static WORD int_in[NIN];
static WORD int_out[NOUT];
static LONG addr_in[NAIN];
static LONG addr_out[NAOUT];
static void *aespb[6] = { control, global, int_in, int_out, addr_in, addr_out };

static WORD save_in[NIN];
static LONG save_ain[NAIN];

static FILE *report;
static int npass, nfail, nskip, ndev;
static WORD apid;

/* ---- function table (from AES40.SPE) ---------------------------------- */

typedef struct {
    WORD op;
    char name[16];
    WORD ni, no, nai, nao;
    char since[6];
} SPEC;

static SPEC spec[100];
static int nspec;

static int load_spec(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[128];

    if (!f)
        return 0;
    while (fgets(line, sizeof(line), f) && nspec < 100) {
        SPEC *s = &spec[nspec];
        int op, ni, no, nai, nao;
        char *hash = strchr(line, '#');
        if (hash)
            *hash = 0;
        if (sscanf(line, "%d %15s %d %d %d %d %5s", &op, s->name, &ni, &no, &nai, &nao, s->since) == 7) {
            s->op = op; s->ni = ni; s->no = no; s->nai = nai; s->nao = nao;
            nspec++;
        }
    }
    fclose(f);
    return nspec;
}

static SPEC *find_spec(WORD op)
{
    int i;
    for (i = 0; i < nspec; i++)
        if (spec[i].op == op)
            return &spec[i];
    return NULL;
}

/* ---- raw AES call with checks ----------------------------------------- */

static void aes_trap(void)
{
    __asm__ volatile
    (
        "move.l  %0,d1\n\t"
        "move.w  #200,d0\n\t"
        "trap    #2"
    :
    : "g"(aespb)
    : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc"
    );
}

static char failmsg[160];

/*
 * output buffers passed to the AES are followed by GUARD_LEN guard bytes;
 * guard_ok() checks that the AES did not write past the documented size
 */
#define GUARD_LEN   32
#define GUARD_BYTE  0xa5

static void guard_set(void *buf, int size)
{
    memset((char *)buf + size, GUARD_BYTE, GUARD_LEN);
}

static int guard_ok(const void *buf, int size)
{
    const unsigned char *p = (const unsigned char *)buf + size;
    int i;

    for (i = 0; i < GUARD_LEN; i++)
        if (p[i] != GUARD_BYTE)
            return 0;
    return 1;
}

/*
 * call AES function 'op' with the documented counts (+extra outputs
 * declared if 'extra' > 0); returns 0 if the generic checks pass
 */
static int call(WORD op, int extra)
{
    SPEC *s = find_spec(op);
    int i;

    failmsg[0] = 0;
    if (!s) {
        sprintf(failmsg, "opcode %d not in spec", op);
        return -1;
    }
    for (i = 0; i < NOUT; i++)
        int_out[i] = SENT_W;
    for (i = 0; i < NAOUT; i++)
        addr_out[i] = SENT_L;
    memcpy(save_in, int_in, sizeof(save_in));
    memcpy(save_ain, addr_in, sizeof(save_ain));

    fprintf(report, "TRY  %3d %s\n", op, s->name);
    fflush(report);

    control[0] = op;
    control[1] = s->ni;
    control[2] = s->no + extra;
    control[3] = s->nai;
    control[4] = s->nao;
    aes_trap();

    if (extra)
        return 0;   /* the caller inspects what was written */

    /*
     * outputs beyond the documented count: real AESs sometimes write
     * them (Atari's AES 4.0 does for objc_offset), so report each one
     * as a DEV(iation) with its value, to compare between AESs
     */
    for (i = s->no; i < NOUT; i++)
        if (int_out[i] != SENT_W) {
            fprintf(report, "DEV  %3d %s: wrote int_out[%d]=%d (only %d documented)\n",
                    op, s->name, i, int_out[i], s->no);
            fflush(report);
            ndev++;
        }
    for (i = s->nao; i < NAOUT; i++)
        if (addr_out[i] != SENT_L) {
            fprintf(report, "DEV  %3d %s: wrote addr_out[%d]=0x%08lx (only %d documented)\n",
                    op, s->name, i, addr_out[i], s->nao);
            fflush(report);
            ndev++;
        }
    for (i = 0; i < s->ni; i++)
        if (int_in[i] != save_in[i]) {
            sprintf(failmsg, "modified int_in[%d]", i);
            return -1;
        }
    for (i = 0; i < s->nai; i++)
        if (addr_in[i] != save_ain[i]) {
            sprintf(failmsg, "modified addr_in[%d]", i);
            return -1;
        }
    return 0;
}

static void val(WORD op)
{
    SPEC *s = find_spec(op);
    int i;

    fprintf(report, "VAL  %3d %-14s", op, s ? s->name : "?");
    for (i = 0; s && i < s->no; i++)
        fprintf(report, " %d", int_out[i]);
    fprintf(report, "\n");
}

static void result(WORD op, int ok, const char *why)
{
    SPEC *s = find_spec(op);
    const char *name = s ? s->name : "?";

    if (ok) {
        fprintf(report, "PASS %3d %s\n", op, name);
        fflush(report);
        npass++;
    } else {
        fprintf(report, "FAIL %3d %s: %s\n", op, name, why && *why ? why : failmsg);
        fflush(report);
        nfail++;
    }
}

static void skip(WORD op, const char *why)
{
    SPEC *s = find_spec(op);
    fprintf(report, "SKIP %3d %s: %s\n", op, s ? s->name : "?", why);
    nskip++;
}

#define CHECK(op, cond, why) \
    do { if (call(op, 0)) result(op, 0, NULL); else { val(op); result(op, (cond), why); } } while (0)

/* ---- test objects ------------------------------------------------------ */

typedef struct {
    WORD next, head, tail;
    UWORD type, flags, state;
    LONG spec;
    WORD x, y, w, h;
} OBJ;

#define G_BOX       20
#define G_IBOX      25
#define G_STRING    28
#define G_TITLE     32
#define LASTOB      0x0020
#define SELECTABLE  0x0001
#define SELECTED    0x0001
#define CHECKED     0x0004
#define DISABLED    0x0008

static char str1[32] = "  Item one  ";
static char title1[] = " Test ";

/* a plain tree: root box with three children */
static OBJ tree[4];

static void make_tree(void)
{
    memset(tree, 0, sizeof(tree));
    tree[0].next = -1; tree[0].head = 1; tree[0].tail = 3;
    tree[0].type = G_BOX; tree[0].spec = 0x00011100L;
    tree[0].x = 32; tree[0].y = 48; tree[0].w = 160; tree[0].h = 96;
    tree[1].next = 2; tree[1].head = tree[1].tail = -1;
    tree[1].type = G_BOX; tree[1].spec = 0x00011100L;
    tree[1].x = 8; tree[1].y = 8; tree[1].w = 40; tree[1].h = 20;
    tree[2].next = 3; tree[2].head = tree[2].tail = -1;
    tree[2].type = G_STRING; tree[2].spec = (LONG)str1;
    tree[2].x = 8; tree[2].y = 40; tree[2].w = 96; tree[2].h = 16;
    tree[3].next = 0; tree[3].head = tree[3].tail = -1;
    tree[3].type = G_BOX; tree[3].flags = LASTOB; tree[3].spec = 0x00011100L;
    tree[3].x = 64; tree[3].y = 8; tree[3].w = 40; tree[3].h = 20;
}

/* a minimal valid menu: root, bar, active, title / screen, dropdown, item */
static OBJ menu[7];

static void make_menu(WORD wchar, WORD hchar, WORD width)
{
    memset(menu, 0, sizeof(menu));
    menu[0].next = -1; menu[0].head = 1; menu[0].tail = 4; menu[0].type = G_IBOX;
    menu[0].w = width; menu[0].h = 25 * hchar;
    menu[1].next = 4; menu[1].head = menu[1].tail = 2; menu[1].type = G_BOX;
    menu[1].spec = 0x00001100L; menu[1].w = width; menu[1].h = hchar + 2;
    menu[2].next = 1; menu[2].head = menu[2].tail = 3; menu[2].type = G_IBOX;
    menu[2].x = 2 * wchar; menu[2].w = 6 * wchar; menu[2].h = hchar + 3;
    menu[3].next = 2; menu[3].head = menu[3].tail = -1; menu[3].type = G_TITLE;
    menu[3].spec = (LONG)title1; menu[3].w = 6 * wchar; menu[3].h = hchar + 3;
    menu[4].next = 0; menu[4].head = menu[4].tail = 5; menu[4].type = G_IBOX;
    menu[4].y = hchar + 3; menu[4].w = width; menu[4].h = 20 * hchar;
    menu[5].next = 4; menu[5].head = menu[5].tail = 6; menu[5].type = G_BOX;
    menu[5].spec = 0x00FF1100L; menu[5].x = 2 * wchar; menu[5].w = 12 * wchar; menu[5].h = hchar;
    menu[6].next = 5; menu[6].head = menu[6].tail = -1; menu[6].type = G_STRING;
    menu[6].flags = LASTOB; menu[6].spec = (LONG)str1; menu[6].w = 12 * wchar; menu[6].h = hchar;
}

/* ---- the tests ---------------------------------------------------------- */

static int want40, wantall, wantshel, wantemu;

static int enabled(WORD op)
{
    SPEC *s = find_spec(op);

    if (!s)
        return 0;
    /* AES 3.x/4.0 calls the EmuTOS AES has (1024k/PRG builds) */
    if (wantemu && (op == 18 || op == 39 || op == 48 || op == 115 || op == 130))
        return 1;
    if (!strncmp(s->since, "1.0", 3) || !strncmp(s->since, "1.4", 3))
        return 1;
    return want40 && strcmp(s->since, "pcgem");
}

static void run_tests(void)
{
    WORD wchar, hchar, wbox, hbox, handle, wh, scrw, scrh;
    WORD msg[8], buf[8 + GUARD_LEN/2];
    static char path[128], cmd[128], tail[128];
    static WORD evbuf[16];
    static char scrap[128];
    static char shbuf[1024];
    int i;

    /* graf_handle: character and box sizes */
    CHECK(77, int_out[0] > 0 && int_out[1] > 0 && int_out[2] > 0 && int_out[3] > 0 && int_out[4] > 0,
          "non-positive size");
    handle = int_out[0]; wchar = int_out[1]; hchar = int_out[2]; wbox = int_out[3]; hbox = int_out[4];
    (void)handle;

    /* graf_handle again, declaring 2 extra outputs: does the AES write them? */
    call(77, 2);
    fprintf(report, "INFO graf_handle with control[2]=7: int_out[5..6] %s\n",
            (int_out[5] == SENT_W && int_out[6] == SENT_W) ? "untouched" : "written");

    /* wind_get(0, WF_WORKXYWH): the desktop area below the menu bar */
    int_in[0] = 0; int_in[1] = 4;   /* WF_WORKXYWH */
    CHECK(104, int_out[0] != 0 && int_out[3] > 0 && int_out[4] > 0, "no desktop size");
    scrw = int_out[1] + int_out[3];
    scrh = int_out[2] + int_out[4];

    /* appl_find: our own name */
    addr_in[0] = (LONG)"AESCONF ";
    CHECK(13, int_out[0] == apid, "did not find own apid");

    /* appl_write + appl_read: message round trip to ourselves */
    for (i = 0; i < 8; i++)
        msg[i] = 0x1230 + i;
    msg[0] = 0x4242; msg[1] = apid; msg[2] = 0;
    int_in[0] = apid; int_in[1] = 16; addr_in[0] = (LONG)msg;
    CHECK(12, int_out[0] > 0, "appl_write failed");
    memset(buf, 0, 16); guard_set(buf, 16);
    int_in[0] = apid; int_in[1] = 16; addr_in[0] = (LONG)buf;
    CHECK(11, int_out[0] > 0 && !memcmp(buf, msg, 16) && guard_ok(buf, 16),
          "message differs, or more than 16 bytes written");

    /* appl_write + evnt_mesag */
    int_in[0] = apid; int_in[1] = 16; addr_in[0] = (LONG)msg;
    call(12, 0);
    memset(buf, 0, 16); guard_set(buf, 16);
    addr_in[0] = (LONG)buf;
    CHECK(23, !memcmp(buf, msg, 16) && guard_ok(buf, 16),
          "message differs, or more than 16 bytes written");

    /* appl_tplay with no events */
    int_in[0] = 0; int_in[1] = 100; addr_in[0] = (LONG)evbuf;
    CHECK(14, 1, NULL);

    /* evnt_timer(0) */
    int_in[0] = 0; int_in[1] = 0;
    CHECK(24, 1, NULL);

    /* evnt_multi(MU_TIMER, 0 ms) */
    memset(int_in, 0, sizeof(int_in));
    int_in[0] = 0x20;   /* MU_TIMER */
    addr_in[0] = (LONG)buf;
    CHECK(25, int_out[0] & 0x20, "MU_TIMER not returned");

    /* evnt_mouse: wait to be inside the whole screen - returns at once */
    int_in[0] = 0; int_in[1] = 0; int_in[2] = 0; int_in[3] = scrw; int_in[4] = scrh;
    CHECK(22, 1, NULL);

    /* evnt_dclick: inquire */
    int_in[0] = 0; int_in[1] = 0;
    CHECK(26, int_out[0] >= 0 && int_out[0] <= 4, "rate out of range");

    /* graf_mkstate */
    CHECK(79, int_out[1] >= 0 && int_out[2] >= 0 && int_out[1] < scrw && int_out[2] < scrh,
          "mouse outside screen");

    /* graf_mouse: ARROW */
    int_in[0] = 0; addr_in[0] = 0;
    CHECK(78, 1, NULL);

    /* graf_growbox / graf_shrinkbox / graf_mbox */
    int_in[0] = 10; int_in[1] = 40; int_in[2] = 16; int_in[3] = 16;
    int_in[4] = 40; int_in[5] = 60; int_in[6] = 100; int_in[7] = 60;
    CHECK(73, int_out[0] != 0, "returned 0");
    CHECK(74, int_out[0] != 0, "returned 0");
    int_in[0] = 40; int_in[1] = 20; int_in[2] = 10; int_in[3] = 40; int_in[4] = 60; int_in[5] = 60;
    CHECK(72, int_out[0] != 0, "returned 0");

    /* object tree functions */
    make_tree();
    int_in[0] = 2; addr_in[0] = (LONG)tree;
    CHECK(44, int_out[1] == tree[0].x + 8 && int_out[2] == tree[0].y + 40, "wrong offset");

    int_in[0] = 0; int_in[1] = 8; int_in[2] = tree[0].x + 10; int_in[3] = tree[0].y + 10;
    addr_in[0] = (LONG)tree;
    CHECK(43, int_out[0] == 1, "did not find child 1");

    int_in[0] = 0; int_in[1] = 8; int_in[2] = 0; int_in[3] = 0; int_in[4] = scrw; int_in[5] = scrh;
    addr_in[0] = (LONG)tree;
    CHECK(42, 1, NULL);

    int_in[0] = 1; int_in[1] = 0; int_in[2] = 0; int_in[3] = 0; int_in[4] = scrw; int_in[5] = scrh;
    int_in[6] = SELECTED; int_in[7] = 0; addr_in[0] = (LONG)tree;
    CHECK(47, tree[1].state & SELECTED, "state not set");

    int_in[0] = 3; int_in[1] = 0; addr_in[0] = (LONG)tree;      /* move 3 to the head */
    CHECK(45, tree[0].head == 3, "not reordered");

    make_tree();
    int_in[0] = 3; addr_in[0] = (LONG)tree;
    CHECK(41, tree[0].tail == 2, "not deleted");
    int_in[0] = 0; int_in[1] = 3; addr_in[0] = (LONG)tree;
    CHECK(40, tree[0].tail == 3, "not added");

    /* objc_edit: not an editable object, ED_INIT then ED_END is harmless */
    make_tree();
    int_in[0] = 2; int_in[1] = 0; int_in[2] = 0; int_in[3] = 0; addr_in[0] = (LONG)tree;
    CHECK(46, 1, NULL);

    /* rsrc_obfix on a copy of the tree: character -> pixel coordinates */
    make_tree();
    tree[1].x = 2; tree[1].y = 1;
    int_in[0] = 1; addr_in[0] = (LONG)tree;
    CHECK(114, tree[1].x == 2 * wchar && tree[1].y == hchar, "not converted");

    /* menu functions on a plain tree */
    make_tree();
    int_in[0] = 2; int_in[1] = 1; addr_in[0] = (LONG)tree;
    CHECK(31, tree[2].state & CHECKED, "not checked");
    int_in[0] = 2; int_in[1] = 0; addr_in[0] = (LONG)tree;
    CHECK(32, tree[2].state & DISABLED, "not disabled");
    int_in[0] = 2; addr_in[0] = (LONG)tree; addr_in[1] = (LONG)"  Item two  ";
    CHECK(34, !strcmp(str1, "  Item two  "), "text not copied");
    int_in[0] = apid; addr_in[0] = (LONG)"  AESCONF";
    CHECK(35, 1, NULL);

    /*
     * menu_bar and menu_tnormal on a real menu: show it, highlight the
     * title and set it back to normal, then remove the menu.  (Atari's
     * AES only changes a title of the menu bar that is being shown.)
     */
    make_menu(wchar, hchar, scrw);
    int_in[0] = 1; addr_in[0] = (LONG)menu;
    CHECK(30, int_out[0] != 0, "returned 0");
    int_in[0] = 3; int_in[1] = 0; addr_in[0] = (LONG)menu;     /* reverse */
    CHECK(33, menu[3].state & SELECTED, "title not highlighted");
    int_in[0] = 3; int_in[1] = 1; addr_in[0] = (LONG)menu;     /* normal */
    CHECK(33, !(menu[3].state & SELECTED), "title still highlighted");
    int_in[0] = 0; addr_in[0] = (LONG)menu;
    call(30, 0);

    /* form functions */
    make_tree();
    addr_in[0] = (LONG)tree;
    CHECK(54, int_out[1] + int_out[3] / 2 >= scrw / 2 - 8 && int_out[1] + int_out[3] / 2 <= scrw / 2 + 8,
          "not centred");
    int_in[0] = 0;  /* FMD_START */
    int_in[1] = int_in[2] = int_in[3] = int_in[4] = 0;
    int_in[5] = 40; int_in[6] = 40; int_in[7] = 100; int_in[8] = 60;
    CHECK(51, int_out[0] != 0, "FMD_START failed");
    int_in[0] = 3;  /* FMD_FINISH */
    CHECK(51, int_out[0] != 0, "FMD_FINISH failed");
    make_tree();
    int_in[0] = 1; int_in[1] = 0; int_in[2] = 0; addr_in[0] = (LONG)tree;
    CHECK(55, 1, NULL);
    int_in[0] = 1; int_in[1] = 1; addr_in[0] = (LONG)tree;
    CHECK(56, 1, NULL);

    /* window manager */
    int_in[0] = 0x000b;     /* NAME|CLOSER|MOVER */
    int_in[1] = 0; int_in[2] = hbox; int_in[3] = scrw; int_in[4] = scrh - hbox;
    CHECK(100, int_out[0] > 0, "no handle");
    wh = int_out[0];
    if (wh > 0) {
        int_in[0] = wh; int_in[1] = 2;  /* WF_NAME */
        {
            LONG name = (LONG)" AESCONF ";   /* pointer: high word first */
            int_in[2] = (WORD)(name >> 16);
            int_in[3] = (WORD)name;
        }
        int_in[4] = int_in[5] = 0;
        CHECK(105, int_out[0] != 0, "wind_set failed");
        int_in[0] = wh; int_in[1] = 40; int_in[2] = 40; int_in[3] = 200; int_in[4] = 100;
        CHECK(101, int_out[0] != 0, "wind_open failed");

        int_in[0] = wh; int_in[1] = 5;  /* WF_CURRXYWH */
        CHECK(104, int_out[1] == 40 && int_out[2] == 40 && int_out[3] == 200 && int_out[4] == 100,
              "WF_CURRXYWH differs from wind_open");
        int_in[0] = 1; int_in[1] = 0x000b;  /* WC_WORK */
        int_in[2] = 40; int_in[3] = 40; int_in[4] = 200; int_in[5] = 100;
        CHECK(108, int_out[3] > 0 && int_out[3] <= 200 && int_out[4] > 0 && int_out[4] < 100,
              "bad work area");
        {
            WORD wx = int_out[1], wy = int_out[2], ww = int_out[3], whh = int_out[4];
            int_in[0] = wh; int_in[1] = 4;  /* WF_WORKXYWH */
            CHECK(104, int_out[1] == wx && int_out[2] == wy && int_out[3] == ww && int_out[4] == whh,
                  "WF_WORKXYWH differs from wind_calc");
        }
        int_in[0] = 60; int_in[1] = 80;
        CHECK(106, int_out[0] == wh, "wind_find did not find our window");
        int_in[0] = 1;  /* BEG_UPDATE */
        CHECK(107, int_out[0] != 0, "BEG_UPDATE failed");
        int_in[0] = 0;  /* END_UPDATE */
        CHECK(107, int_out[0] != 0, "END_UPDATE failed");
        int_in[0] = wh;
        CHECK(102, int_out[0] != 0, "wind_close failed");
        int_in[0] = wh;
        CHECK(103, int_out[0] != 0, "wind_delete failed");
    }

    /* scrap */
    addr_in[0] = (LONG)scrap;
    CHECK(80, 1, NULL);
    if (scrap[0]) {
        addr_in[0] = (LONG)scrap;
        CHECK(81, 1, NULL);
    } else
        skip(81, "no scrap directory set");

    /* shell */
    addr_in[0] = (LONG)cmd; addr_in[1] = (LONG)tail;
    CHECK(120, 1, NULL);
    int_in[0] = sizeof(shbuf); addr_in[0] = (LONG)shbuf;
    CHECK(122, 1, NULL);
    {
        /* shel_get must not write more than the length asked for */
        static char sg[16 + GUARD_LEN];
        guard_set(sg, 16);
        int_in[0] = 16; addr_in[0] = (LONG)sg;
        CHECK(122, guard_ok(sg, 16), "wrote more than the 16 bytes asked for");
    }
    if (want40 || wantshel) {
        /* AES 4.0: shel_get(-1) returns the buffer size and copies nothing
         * (older AESs copy ~64K instead: only with "40" or "shel") */
        static char sq[GUARD_LEN];
        guard_set(sq, 0);
        int_in[0] = -1; addr_in[0] = (LONG)sq;
        CHECK(122, int_out[0] > 0 && guard_ok(sq, 0), "size inquiry (-1) failed or copied data");
    } else
        skip(122, "shel_get(-1) size inquiry: AES 4.0 (use '40' or 'shel')");
    int_in[0] = (WORD)(strlen(shbuf) + 1); addr_in[0] = (LONG)shbuf;
    CHECK(123, 1, NULL);        /* put back exactly what we read */
    strcpy(path, "AESCONF.PRG");
    addr_in[0] = (LONG)path;
    CHECK(124, int_out[0] != 0, "did not find own program");
    {
        static char *penv;
        addr_in[0] = (LONG)&penv; addr_in[1] = (LONG)"PATH=";
        CHECK(125, 1, NULL);
    }

    /* AES 3.x / 4.0 functions (only with "40") */
    if (enabled(48)) {
        int_in[0] = 0; int_in[1] = 0; int_in[2] = 0; int_in[3] = 0;    /* LK3DIND inquire */
        CHECK(48, 1, NULL);
    } else skip(48, "AES 3.4 call (use '40')");
    if (enabled(39)) {
        /* MN_SET: LONG Display, Drag, Delay, Speed; WORD Height (18 bytes) */
        static char mnset[18 + GUARD_LEN];
        guard_set(mnset, 18);
        int_in[0] = 0; addr_in[0] = (LONG)mnset;        /* 0 = inquire */
        CHECK(39, guard_ok(mnset, 18), "wrote more than sizeof(MN_SET)");
    } else skip(39, "AES 3.3 call (use '40')");
    if (enabled(130)) {
        int_in[0] = 0;
        CHECK(130, int_out[0] != 0, "appl_getinfo(0) failed");
        int_in[0] = 1;
        CHECK(130, int_out[0] != 0 && int_out[1] > 0, "appl_getinfo(1): no small font");
        int_in[0] = 2;
        /* MultiTOS gives the VDI device number, Getrez()+2 (the
         * Compendium says Getrez()) */
        CHECK(130, int_out[0] != 0 && int_out[1] == Getrez() + 2 && int_out[2] >= 2,
              "appl_getinfo(2): wrong resolution (expected Getrez()+2) or colours");
        int_in[0] = 3;
        CHECK(130, int_out[0] != 0, "appl_getinfo(3) failed");
        fprintf(report, "INFO appl_getinfo(3): language %d\n", int_out[1]);
    } else skip(130, "AES 4.0 call (use '40')");
    if (enabled(18)) {
        static char name[9 + GUARD_LEN];
        int found_me = 0, found_sys = 0, n;

        guard_set(name, 9);
        int_in[0] = 0; addr_in[0] = (LONG)name;        /* 0 = APP_FIRST */
        CHECK(18, int_out[0] != 0 && guard_ok(name, 9),
              "appl_search(first) failed, or name longer than 9 bytes");
        /* walk the whole list: we must be there as an application */
        for (n = 0; n < 64 && int_out[0]; n++) {
            fprintf(report, "INFO appl_search: id %d type %d name '%s'\n", int_out[2], int_out[1], name);
            if (int_out[2] == apid && (int_out[1] & 2))
                found_me = 1;
            if (int_out[1] & 1)
                found_sys = 1;
            guard_set(name, 9);
            int_in[0] = 1; addr_in[0] = (LONG)name;    /* 1 = APP_NEXT */
            call(18, 0);
            if (!guard_ok(name, 9))
                break;
        }
        result(18, found_me && found_sys && guard_ok(name, 9),
               "appl_search(next): own application or the system process not listed");
    } else skip(18, "AES 4.0 call (use '40')");
    if (enabled(115)) {
        /*
         * a minimal resource in memory: header (18 words), one G_BOX at
         * x=2,y=1,w=10,h=3 characters, and a tree index pointing to it
         */
        static WORD rsc[32];
        OBJ *ob = (OBJ *)&rsc[18];
        LONG *trindex = (LONG *)&rsc[30];
        LONG **ptree;

        memset(rsc, 0, sizeof(rsc));
        rsc[1] = 36;            /* rsh_object */
        rsc[2] = rsc[3] = rsc[4] = rsc[5] = rsc[6] = rsc[7] = rsc[8] = 60;
        rsc[9] = 60;            /* rsh_trindex */
        rsc[10] = 1;            /* rsh_nobs */
        rsc[11] = 1;            /* rsh_ntree */
        rsc[17] = 64;           /* rsh_rssize */
        ob->next = ob->head = ob->tail = -1;
        ob->type = G_BOX; ob->flags = LASTOB; ob->spec = 0x00011100L;
        ob->x = 2; ob->y = 1; ob->w = 10; ob->h = 3;
        trindex[0] = 36;
        addr_in[0] = (LONG)rsc;
        CHECK(115, int_out[0] == 1, "rsrc_rcfix did not return 1");
        ptree = (LONG **)(((unsigned long)(unsigned short)global[5] << 16) | (unsigned short)global[6]);
        result(115, ptree == (LONG **)trindex && trindex[0] == (LONG)ob
                    && ob->x == 2 * wchar && ob->y == hchar && ob->w == 10 * wchar && ob->h == 3 * hchar,
               "rsrc_rcfix: tree pointers or object coordinates not fixed up");
    } else skip(115, "AES 4.0 call (use '40')");

    /* interactive or destructive: only with "all" */
    if (wantall) {
        addr_in[0] = (LONG)"[1][AESCONF: press OK][OK]"; int_in[0] = 1;
        CHECK(52, int_out[0] == 1, "wrong button");
        int_in[0] = -33;
        CHECK(53, 1, NULL);
        CHECK(20, 1, NULL);
        int_in[0] = 1; int_in[1] = 1; int_in[2] = 1;
        CHECK(21, 1, NULL);
        strcpy(path, "C:\\*.*"); scrap[0] = 0;
        addr_in[0] = (LONG)path; addr_in[1] = (LONG)scrap;
        CHECK(90, 1, NULL);
    } else {
        static const WORD inter[] = { 15, 20, 21, 36, 37, 38, 50, 52, 53, 70, 71, 75, 76, 90, 91, 109, 110, 111, 112, 113, 121 };
        for (i = 0; i < (int)(sizeof(inter)/sizeof(inter[0])); i++)
            skip(inter[i], "interactive, destructive or needs a file (use 'all')");
    }
    (void)wbox;
}

int main(int argc, char **argv)
{
    int i;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "40"))
            want40 = 1;
        if (!strcmp(argv[i], "all"))
            wantall = want40 = 1;
        if (!strcmp(argv[i], "shel"))
            wantshel = 1;
        if (!strcmp(argv[i], "emutos"))
            wantshel = wantemu = 1;
    }
    if (argc <= 1) {
        FILE *f = fopen("AESCONF.ARG", "r");
        char line[64];
        if (f) {
            if (fgets(line, sizeof(line), f)) {
                if (strstr(line, "40"))
                    want40 = 1;
                if (strstr(line, "all"))
                    wantall = want40 = 1;
                if (strstr(line, "shel"))
                    wantshel = 1;
                if (strstr(line, "emutos"))
                    wantshel = wantemu = 1;
            }
            fclose(f);
        }
    }

    report = fopen("AESCONF.TXT", "w");
    if (!report)
        return 1;

    if (!load_spec("AES40.SPE")) {
        fprintf(report, "ERROR cannot read AES40.SPE\n");
        fclose(report);
        return 1;
    }

    /* appl_init */
    if (call(10, 0)) {
        fprintf(report, "FAIL  10 appl_init: %s\n", failmsg);
        fclose(report);
        return 1;
    }
    apid = int_out[0];
    fprintf(report, "INFO AES version 0x%04x, apid %d, %d spec entries\n", (UWORD)global[0], apid, nspec);
    result(10, apid >= 0, "negative apid");

    run_tests();

    call(19, 0);    /* appl_exit */
    fprintf(report, "DONE pass=%d fail=%d skip=%d deviations=%d\n", npass, nfail, nskip, ndev);
    fclose(report);
    return nfail ? 1 : 0;
}
