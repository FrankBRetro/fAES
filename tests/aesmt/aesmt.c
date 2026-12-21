/*
 * aesmt.c - two GEM programs at once under MiNT (phase 3 of
 *           doc/mint-aes-plan.txt)
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * Build: m68k-atari-mint-gcc -O2 aesmt.c -o AESMT.PRG
 *
 * Run AESMT.PRG from the desktop under MiNT.  It starts a second copy of
 * itself ("AESMT.PRG child <apid>") with Pexec(100) ("load and go, don't
 * wait"), so that the two run at the same time as two MiNT processes,
 * each with its own AES application id, and then checks:
 *
 *   ids      both appl_init() calls succeed with different ids, and
 *            appl_search() lists the child as an application
 *   ping     20 messages each way with appl_write()/evnt_multi(), in order
 *   windows  each opens a window over the other; the redraws (WM_REDRAW,
 *            wind_get() rectangle lists, objc_draw()) are handled by
 *            each process for its own window
 *   update   while the child holds wind_update(BEG_UPDATE) for 300 ms,
 *            the parent's wind_update(BEG_UPDATE) waits for it, and
 *            does not deadlock
 *   busy     while the child computes for one second without calling
 *            the AES, the parent's evnt_timer() calls keep returning
 *            (impossible with a single-tasking AES)
 *   exit     the child's appl_exit() and termination; its exit code
 *            reports the number of its own failures
 *   dead     a second child ("AESMT.PRG dead <apid>") opens a window
 *            over the parent's, takes wind_update(BEG_UPDATE) and
 *            terminates without appl_exit(): the AES must clean up
 *            (phase 4): the parent gets the redraw for the uncovered
 *            area, can take wind_update(), and the child's id is no
 *            longer listed by appl_search().  If the AES does not clean
 *            up, the parent hangs in wind_update() at this point.
 *   version  in MiNT mode the AES says it is 4.0 and multitasking
 *            (global[0] = 0x0400, global[1] = -1), as MultiTOS
 *   launch   (phase 4b) two more copies are started with shel_write():
 *            mode 1 (GEM program) and mode 0 (by extension); each
 *            returns at once with the AES id that the copy then gets
 *            from appl_init(); both run alongside the parent
 *   bcast    shel_write(7) sends a message to both copies
 *   newmsg   shel_write(9) (understands AP_TERM) returns 1
 *   chexit   the parent gets CH_EXIT for each copy, with its AES id and
 *            exit code (7 and 8)
 *   deny     (phase 4e) shel_write(4) (shutdown) returns 0 while a
 *            program that has not said it understands AP_TERM runs
 *   tfail    a copy that understands AP_TERM (shel_write(9)) refuses
 *            the shutdown with AP_TFAIL (shel_write(10), code 99): the
 *            parent gets SHUT_COMPLETED with word 3 = 0, the copy's id
 *            and 99, and nothing shuts down.  The desktop also gets
 *            AP_TERM, so it exits and comes back when the shutdown fails.
 *   screen   (phase 4d) the screen manager runs as a MiNT process of its
 *            own, "SCRENMGR" in U:\PROC (it also runs the accessories)
 *
 * If AESMT.ARG exists and contains "slow", the parent stops for 3 s at a
 * few points (its window title says which), to look at the screen.
 *
 * Results go to AESMT.TXT (the child's lines are copied in from
 * AESMTC.TXT): PASS/FAIL/INFO lines and "DONE pass=N fail=N".  Every
 * wait has a time limit, so a broken AES gives FAIL lines, not a hang.
 *
 * Its own minimal AES binding, as in tests/aesconf.
 */

#include <osbind.h>
#include <mintbind.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef short WORD;

static WORD control[5];
static WORD global[15];
static WORD int_in[16];
static WORD int_out[16];
static long addr_in[8];
static long addr_out[8];
static void *aespb[6] = { control, global, int_in, int_out, addr_in, addr_out };

static WORD aes(WORD op, WORD nin, WORD nout, WORD nain, WORD naout)
{
    control[0] = op;
    control[1] = nin;
    control[2] = nout;
    control[3] = nain;
    control[4] = naout;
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

/* ---- the AES calls used ------------------------------------------------ */

#define MU_KEYBD    0x01
#define MU_BUTTON   0x02
#define MU_MESAG    0x10
#define MU_TIMER    0x20

#define WM_REDRAW   20
#define WF_WORKXYWH 4
#define WF_FIRSTXYWH 11
#define WF_NEXTXYWH 12
#define BEG_UPDATE  1
#define END_UPDATE  0

/* our own message types */
#define MT_PING     0x4d01      /* child -> parent, msg[3] = sequence */
#define MT_PONG     0x4d02      /* parent -> child, msg[3] = sequence */
#define MT_LOCKED   0x4d03      /* child holds wind_update() */
#define MT_BUSY     0x4d04      /* child starts computing */
#define MT_IDLE     0x4d05      /* child stopped computing */
#define MT_BYE      0x4d06      /* child is about to exit */
#define MT_GO       0x4d07      /* parent -> child: next step */
#define MT_DEAD     0x4d08      /* second child: about to terminate */
#define MT_HELLO    0x4d09      /* launched copy: running, msg[3] = global[2] */
#define MT_BCAST    0x4d0a      /* parent -> everybody (shel_write(7)) */
#define MT_GOTBC    0x4d0b      /* launched copy got the broadcast */
#define CH_EXIT     80
#define AP_TERM     50
#define AP_TFAIL    51
#define SHUT_COMPLETED 60

static WORD appl_init(void)       { return aes(10, 0, 1, 0, 0); }
static WORD appl_exit(void)       { return aes(19, 0, 1, 0, 0); }

static WORD appl_write(WORD id, WORD len, WORD *buf)
{
    int_in[0] = id;
    int_in[1] = len;
    addr_in[0] = (long)buf;
    return aes(12, 2, 1, 1, 0);
}

static WORD appl_search(WORD mode, char *name, WORD *type, WORD *id)
{
    int_in[0] = mode;
    addr_in[0] = (long)name;
    aes(18, 1, 3, 1, 0);
    *type = int_out[1];
    *id = int_out[2];
    return int_out[0];
}

static WORD shel_write(WORD doex, WORD isgr, WORD iscr, void *cmd, char *tail)
{
    int_in[0] = doex;
    int_in[1] = isgr;
    int_in[2] = iscr;
    addr_in[0] = (long)cmd;
    addr_in[1] = (long)tail;
    return aes(121, 3, 1, 2, 0);
}

static WORD evnt_timer(long ms)
{
    int_in[0] = (WORD)(ms & 0xffff);
    int_in[1] = (WORD)(ms >> 16);
    return aes(24, 2, 1, 0, 0);
}

/* evnt_multi() for messages and a timer; returns the event mask */
static WORD evnt_mesag_timeout(WORD *msg, long ms)
{
    memset(int_in, 0, sizeof(int_in));
    int_in[0] = MU_MESAG | MU_TIMER;
    int_in[14] = (WORD)(ms & 0xffff);
    int_in[15] = (WORD)(ms >> 16);
    addr_in[0] = (long)msg;
    return aes(25, 16, 7, 1, 0);
}

static WORD wind_create(WORD kind, WORD x, WORD y, WORD w, WORD h)
{
    int_in[0] = kind;
    int_in[1] = x; int_in[2] = y; int_in[3] = w; int_in[4] = h;
    return aes(100, 5, 1, 0, 0);
}

static WORD wind_open(WORD wh, WORD x, WORD y, WORD w, WORD h)
{
    int_in[0] = wh;
    int_in[1] = x; int_in[2] = y; int_in[3] = w; int_in[4] = h;
    return aes(101, 5, 1, 0, 0);
}

static WORD wind_close(WORD wh)   { int_in[0] = wh; return aes(102, 1, 1, 0, 0); }
static WORD wind_delete(WORD wh)  { int_in[0] = wh; return aes(103, 1, 1, 0, 0); }
static WORD wind_update(WORD how) { int_in[0] = how; return aes(107, 1, 1, 0, 0); }

static WORD wind_get(WORD wh, WORD what, WORD *x, WORD *y, WORD *w, WORD *h)
{
    int_in[0] = wh;
    int_in[1] = what;
    aes(104, 2, 5, 0, 0);
    *x = int_out[1]; *y = int_out[2]; *w = int_out[3]; *h = int_out[4];
    return int_out[0];
}

static WORD wind_set_name(WORD wh, char *name)
{
    int_in[0] = wh;
    int_in[1] = 2;              /* WF_NAME */
    int_in[2] = (WORD)((long)name >> 16);
    int_in[3] = (WORD)(long)name;
    int_in[4] = int_in[5] = 0;
    return aes(105, 6, 1, 0, 0);
}

/* one G_BOX object, filled, used to draw each window's work area */
typedef struct {
    WORD next, head, tail;
    unsigned short type, flags, state;
    long spec;
    WORD x, y, w, h;
} OBJECT;

static OBJECT box[1] = { { -1, -1, -1, 20 /* G_BOX */, 0x20 /* LASTOB */, 0, 0L, 0, 0, 0, 0 } };

static WORD objc_draw(OBJECT *tree, WORD x, WORD y, WORD w, WORD h)
{
    int_in[0] = 0;              /* start object */
    int_in[1] = 8;              /* depth */
    int_in[2] = x; int_in[3] = y; int_in[4] = w; int_in[5] = h;
    addr_in[0] = (long)tree;
    return aes(42, 6, 1, 1, 0);
}

/* ---- results ----------------------------------------------------------- */

static FILE *report;
static int npass, nfail;
static const char *who = "parent";

static void result(int ok, const char *test, const char *detail)
{
    if (ok)
        npass++;
    else
        nfail++;
    fprintf(report, "%s %-7s %-8s %s\n", ok ? "PASS" : "FAIL", who, test, detail);
    fflush(report);
}

static void info(const char *detail)
{
    fprintf(report, "INFO %-7s %s\n", who, detail);
    fflush(report);
}

/* the 200 Hz system timer (wall time; clock() would be CPU time) */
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

/* ---- window handling (both processes) --------------------------------- */

static WORD my_wh = -1;
static int nredraw;

static int slow;

/* "slow" mode: stop for 3 s, with the step in our window's title */
static void pause_at(char *title)
{
    if (!slow || my_wh <= 0)
        return;
    wind_set_name(my_wh, title);
    evnt_timer(3000);
}


static void redraw(WORD wh, WORD rx, WORD ry, WORD rw, WORD rh)
{
    WORD x, y, w, h;

    if (wh != my_wh)
    {
        result(0, "windows", "WM_REDRAW for a window that is not ours");
        return;
    }
    nredraw++;
    wind_update(BEG_UPDATE);
    wind_get(wh, WF_WORKXYWH, &box[0].x, &box[0].y, &box[0].w, &box[0].h);
    wind_get(wh, WF_FIRSTXYWH, &x, &y, &w, &h);
    while (w && h)
    {
        /* intersect with the area to redraw */
        WORD x2 = (x + w < rx + rw) ? x + w : rx + rw;
        WORD y2 = (y + h < ry + rh) ? y + h : ry + rh;
        if (x < rx) x = rx;
        if (y < ry) y = ry;
        if (x2 > x && y2 > y)
            objc_draw(box, x, y, x2 - x, y2 - y);
        wind_get(wh, WF_NEXTXYWH, &x, &y, &w, &h);
    }
    wind_update(END_UPDATE);
}

/*
 * wait up to 'ms' for a message of type 'want' (0 = any), handling
 * window redraws on the way; returns TRUE and the message, or FALSE
 */
static int wait_msg(WORD want, WORD *msg, long ms)
{
    long end = ticks() + ms / 5;
    long left;
    WORD ev;

    while ((left = (end - ticks()) * 5) > 0)
    {
        ev = evnt_mesag_timeout(msg, left);
        if (!(ev & MU_MESAG))
            continue;
        if (msg[0] == WM_REDRAW)
        {
            redraw(msg[3], msg[4], msg[5], msg[6], msg[7]);
            if (want == WM_REDRAW)
                return 1;
            continue;
        }
        if (!want || msg[0] == want)
            return 1;
        {
            char s[60];
            sprintf(s, "unexpected message %d while waiting for %d", msg[0], want);
            info(s);
        }
    }
    return 0;
}

static void send(WORD to, WORD type, WORD a, WORD b)
{
    WORD msg[8];

    msg[0] = type;
    msg[1] = global[2];
    msg[2] = 0;
    msg[3] = a;
    msg[4] = b;
    msg[5] = msg[6] = msg[7] = 0;
    appl_write(to, 16, msg);
}

static void open_window(WORD x, WORD y, WORD w, WORD h, long colour, char *name)
{
    /* border 1 pixel; border/text colour 1, solid pattern, interior 'colour' */
    box[0].spec = 0x00010000L | 0x1170 | colour;
    my_wh = wind_create(0x000b, x, y, w, h);  /* NAME | CLOSER | MOVER */
    if (my_wh <= 0)
    {
        result(0, "windows", "wind_create() failed");
        return;
    }
    wind_set_name(my_wh, name);
    if (!wind_open(my_wh, x, y, w, h))
        result(0, "windows", "wind_open() failed");
}

static void close_window(void)
{
    if (my_wh > 0)
    {
        wind_close(my_wh);
        wind_delete(my_wh);
    }
    my_wh = -1;
}

/* ---- the child --------------------------------------------------------- */

static int child(WORD parent)
{
    WORD msg[8], i;
    char s[80];
    long t;
    int got;

    who = "child";
    report = fopen("AESMTC.TXT", "w");
    if (!report)
        return 99;

    if (appl_init() < 0 || global[2] < 0)
    {
        result(0, "ids", "appl_init() failed");
        fclose(report);
        return 98;
    }
    sprintf(s, "apid %d, parent %d, MiNT pid %d, global[1] %d", global[2], parent, (int)Pgetpid(), global[1]);
    info(s);
    result(global[2] != parent, "ids", "own application id");

    /* ping */
    for (i = 0, got = 0; i < 20; i++)
    {
        send(parent, MT_PING, i, 0);
        if (!wait_msg(MT_PONG, msg, 5000))
            break;
        if (msg[3] == i && msg[1] == parent)
            got++;
    }
    sprintf(s, "%d of 20 replies, in order", got);
    result(got == 20, "ping", s);

    /* windows: ours on top of the parent's */
    nredraw = 0;
    open_window(150, 60, 200, 100, 2 /* red */, " child ");
    got = wait_msg(WM_REDRAW, msg, 3000);
    result(got && nredraw >= 1, "windows", "child window redrawn by the child");

    /* update: hold wind_update() for 300 ms */
    if (!wait_msg(MT_GO, msg, 5000))
        result(0, "update", "no go from the parent");
    wind_update(BEG_UPDATE);
    send(parent, MT_LOCKED, 0, 0);
    t = ticks();
    while (ticks() - t < 60)        /* 300 ms, without calling the AES */
        ;
    wind_update(END_UPDATE);

    /* busy: compute for one second without calling the AES */
    if (!wait_msg(MT_GO, msg, 5000))
        result(0, "busy", "no go from the parent");
    send(parent, MT_BUSY, 0, 0);
    t = ticks();
    while (ticks() - t < 200)
        ;
    send(parent, MT_IDLE, 0, 0);

    /* exit */
    if (!wait_msg(MT_GO, msg, 5000))
        result(0, "exit", "no go from the parent");
    close_window();
    send(parent, MT_BYE, (WORD)nfail, 0);
    result(appl_exit() != 0, "exit", "appl_exit()");
    fclose(report);

    return nfail;
}

/* ---- the second child: terminates without appl_exit() ------------------ */

static int dead_child(WORD parent)
{
    WORD msg[8];

    if (appl_init() < 0)
        return 98;
    open_window(100, 80, 150, 80, 4 /* blue */, " dead ");
    wait_msg(WM_REDRAW, msg, 2000);
    wind_update(BEG_UPDATE);
    send(parent, MT_DEAD, 0, 0);
    Pterm(3);                   /* no wind_update(END_UPDATE), no appl_exit() */
    return 3;
}

/* ---- copies started with shel_write() --------------------------------- */

static int launched(WORD parent, int code)
{
    WORD msg[8];

    if (appl_init() < 0)
        return 98;
    send(parent, MT_HELLO, global[2], 0);
    if (!wait_msg(MT_BCAST, msg, 10000))
        return 97;
    send(parent, MT_GOTBC, global[2], 0);
    wait_msg(MT_GO, msg, 10000);
    appl_exit();
    return code;
}

/* a copy that refuses to terminate */
static int tfail_copy(WORD parent)
{
    WORD msg[8];

    if (appl_init() < 0)
        return 98;
    shel_write(9, 1, 0, NULL, NULL);        /* we understand AP_TERM */
    send(parent, MT_HELLO, global[2], 0);
    if (wait_msg(AP_TERM, msg, 20000))
    {
        memset(msg, 0, sizeof(msg));
        msg[0] = AP_TFAIL;
        msg[1] = 99;
        shel_write(10, 0, 0, msg, NULL);
    }
    wait_msg(MT_GO, msg, 20000);
    appl_exit();
    return 0;
}

/* ---- the parent -------------------------------------------------------- */

static void copy_child_report(void)
{
    FILE *f = fopen("AESMTC.TXT", "r");
    char line[160];

    if (!f)
    {
        result(0, "exit", "no AESMTC.TXT from the child");
        return;
    }
    while (fgets(line, sizeof(line), f))
    {
        fputs(line, report);
        if (!strncmp(line, "PASS", 4))
            npass++;
        else if (!strncmp(line, "FAIL", 4))
            nfail++;
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    WORD msg[8], cid = -1, i, type, id;
    char s[100], name[10], tail[20];
    long pid, t, rc;
    int got, n, found;

    if (argc >= 3 && !strcmp(argv[1], "child"))
        return child((WORD)atoi(argv[2]));
    if (argc >= 3 && !strcmp(argv[1], "dead"))
        return dead_child((WORD)atoi(argv[2]));
    if (argc >= 4 && !strcmp(argv[1], "launched"))
        return launched((WORD)atoi(argv[2]), atoi(argv[3]));
    if (argc >= 3 && !strcmp(argv[1], "tfail"))
        return tfail_copy((WORD)atoi(argv[2]));

    report = fopen("AESMT.TXT", "w");
    if (!report)
        return 1;
    Fdelete("AESMTC.TXT");
    {
        FILE *f = fopen("AESMT.ARG", "r");
        char line[40];

        if (f)
        {
            if (fgets(line, sizeof(line), f) && strstr(line, "slow"))
                slow = 1;
            fclose(f);
        }
    }

    if (appl_init() < 0)
    {
        result(0, "ids", "appl_init() failed");
        fclose(report);
        return 1;
    }
    sprintf(s, "apid %d, MiNT pid %d, AES version 0x%04x, global[1] %d",
        global[2], (int)Pgetpid(), (unsigned short)global[0], global[1]);
    info(s);
    {
        _DTA *olddta = Fgetdta(), dta;

        Fsetdta(&dta);
        rc = Fsfirst("U:\\PROC\\SCRENMGR.*", 0x17);
        sprintf(s, "U:\\PROC\\SCRENMGR.*: %s", rc == 0 ? dta.dta_name : "not found");
        Fsetdta(olddta);
        result(rc == 0, "screen", s);
    }
    result(global[0] == 0x0400 && global[1] == -1, "version", "AES 4.0, multitasking (global[1] = -1)");

    open_window(20, 40, 300, 140, 3 /* green */, " parent ");
    wait_msg(WM_REDRAW, msg, 2000);

    /* start the child: "load and go, don't wait" */
    n = sprintf(tail + 1, "child %d", global[2]);
    tail[0] = (char)n;
    pid = Pexec(100, "AESMT.PRG", tail, NULL);
    sprintf(s, "Pexec(100) returned %ld", pid);
    info(s);
    if (pid <= 0)
    {
        result(0, "ids", "could not start the child");
        goto done;
    }

    /* ping: answer each message; the first one gives the child's id */
    for (i = 0, got = 0; i < 20; i++)
    {
        if (!wait_msg(MT_PING, msg, 10000))
            break;
        if (cid < 0)
            cid = msg[1];
        if (msg[3] == i && msg[1] == cid)
            got++;
        send(cid, MT_PONG, msg[3], 0);
    }
    sprintf(s, "%d of 20 messages, in order, child apid %d", got, cid);
    result(got == 20, "ping", s);
    if (cid < 0)
        goto done;
    result(cid != global[2], "ids", "different application ids");

    /* the child is listed by appl_search() as an application */
    found = 0;
    for (n = appl_search(0, name, &type, &id); n; n = appl_search(1, name, &type, &id))
    {
        sprintf(s, "appl_search: id %d type %d name '%s'", id, type, name);
        info(s);
        if (id == cid && (type & 2))
            found = 1;
    }
    result(found, "ids", "appl_search() lists the child as an application");

    /* windows: the child opens its window over ours (see "exit") */
    t = ticks();
    while (ticks() - t < 300)       /* 1.5 s: handle our messages meanwhile */
        wait_msg(-1, msg, 200);

    /* update: the child takes wind_update() and holds it 300 ms */
    send(cid, MT_GO, 0, 0);
    if (!wait_msg(MT_LOCKED, msg, 5000))
        result(0, "update", "child did not report the lock");
    else
    {
        t = ticks();
        wind_update(BEG_UPDATE);    /* must wait for the child */
        t = ticks() - t;
        wind_update(END_UPDATE);
        sprintf(s, "waited %ld ms for the child's wind_update()", t * 5);
        result(t >= 20, "update", s);   /* at least 100 ms of the 300 */
    }

    /* busy: our timer events keep coming while the child computes */
    send(cid, MT_GO, 0, 0);
    if (!wait_msg(MT_BUSY, msg, 5000))
        result(0, "busy", "child did not start computing");
    else
    {
        n = 0;
        t = ticks();
        rc = 0;
        while (ticks() - t < 600)   /* 3 s at most */
        {
            evnt_mesag_timeout(msg, 50);
            if (msg[0] == MT_IDLE)
            {
                rc = 1;
                break;
            }
            if (msg[0] == WM_REDRAW)
                redraw(msg[3], msg[4], msg[5], msg[6], msg[7]);
            n++;
            msg[0] = 0;
        }
        sprintf(s, "%d evnt_multi() returns while the child computed for 1 s", n);
        result(rc && n >= 5, "busy", s);
    }

    /* exit: the child closes its window, which uncovers part of ours */
    nredraw = 0;
    send(cid, MT_GO, 0, 0);
    got = wait_msg(MT_BYE, msg, 5000);
    result(got, "exit", "child said goodbye");
    t = ticks();
    rc = -1;
    while (ticks() - t < 1000)      /* 5 s */
    {
        rc = Pwaitpid((short)pid, 1 /* WNOHANG */, NULL);
        if (rc != 0)
            break;
        evnt_timer(50);
    }
    sprintf(s, "child terminated: Pwaitpid() = 0x%08lx (exit code = child's failures)", rc);
    result(rc > 0 && ((rc >> 16) & 0xffff) == pid, "exit", s);

    /* our window was redrawn where the child's window had covered it */
    if (!nredraw)
        wait_msg(WM_REDRAW, msg, 1000);
    sprintf(s, "%d redraw(s) of the parent window after the child's closed", nredraw);
    result(nredraw >= 1, "windows", s);
    pause_at(" after child ");

    /* dead: a child that terminates without appl_exit() */
    n = sprintf(tail + 1, "dead %d", global[2]);
    tail[0] = (char)n;
    pid = Pexec(100, "AESMT.PRG", tail, NULL);
    if (pid <= 0)
    {
        result(0, "dead", "could not start the second child");
        goto done;
    }
    if (!wait_msg(MT_DEAD, msg, 10000))
    {
        result(0, "dead", "second child did not report");
        goto done;
    }
    cid = msg[1];
    t = ticks();
    rc = 0;
    while (ticks() - t < 1000 && rc == 0)   /* 5 s */
    {
        rc = Pwaitpid((short)pid, 1 /* WNOHANG */, NULL);
        if (rc == 0)
            evnt_timer(50);
    }
    sprintf(s, "second child (apid %d) terminated: Pwaitpid() = 0x%08lx", cid, rc);
    result(rc > 0 && (rc & 0xff) == 3, "dead", s);

    /* its window covered part of ours: the AES must close it */
    nredraw = 0;
    wait_msg(WM_REDRAW, msg, 5000);
    sprintf(s, "%d redraw(s) of the parent window after the dead child's window went", nredraw);
    result(nredraw >= 1, "dead", s);

    t = ticks();
    wind_update(BEG_UPDATE);        /* hangs if the dead child still has it */
    t = ticks() - t;
    wind_update(END_UPDATE);
    sprintf(s, "wind_update() free again (waited %ld ms)", t * 5);
    result(1, "dead", s);

    found = 0;
    for (n = appl_search(0, name, &type, &id); n; n = appl_search(1, name, &type, &id))
        if (id == cid && type == 2)
            found = 1;
    result(!found, "dead", "appl_search() no longer lists the dead child");
    pause_at(" after dead ");

    /* launch: two copies with shel_write(), modes 1 and 0 */
    {
        WORD id1, id2, hello1 = 0, hello2 = 0, bc1 = 0, bc2 = 0, ex1 = -1, ex2 = -1;
        char tail1[40], tail2[40];

        n = sprintf(tail1 + 1, "launched %d 7", global[2]);
        tail1[0] = (char)n;
        id1 = shel_write(1, 1, 0, "AESMT.PRG", tail1);
        n = sprintf(tail2 + 1, "launched %d 8", global[2]);
        tail2[0] = (char)n;
        id2 = shel_write(0, 0, 0, "AESMT.PRG", tail2);
        sprintf(s, "shel_write(1) returned %d, shel_write(0) returned %d", id1, id2);
        result(id1 > 0 && id2 > 0 && id1 != id2 && id1 != global[2] && id2 != global[2], "launch", s);

        t = ticks();
        while ((!hello1 || !hello2) && ticks() - t < 2000)     /* 10 s */
        {
            if (!wait_msg(MT_HELLO, msg, 1000))
                continue;
            if (msg[3] == id1 && msg[1] == id1)
                hello1 = 1;
            else if (msg[3] == id2 && msg[1] == id2)
                hello2 = 1;
            else
            {
                sprintf(s, "hello from apid %d (msg[3] %d)", msg[1], msg[3]);
                info(s);
            }
        }
        result(hello1 && hello2, "launch", "both copies run, each with the AES id shel_write() returned");

        result(shel_write(9, 1, 0, NULL, NULL) == 1, "newmsg", "shel_write(9) accepted");

        memset(msg, 0, sizeof(msg));
        msg[0] = MT_BCAST;
        msg[1] = global[2];
        rc = shel_write(7, 0, 0, msg, NULL);
        t = ticks();
        while ((!bc1 || !bc2) && ticks() - t < 1000)
        {
            if (!wait_msg(MT_GOTBC, msg, 1000))
                continue;
            if (msg[1] == id1)
                bc1 = 1;
            if (msg[1] == id2)
                bc2 = 1;
        }
        sprintf(s, "shel_write(7) returned %ld; both copies got the message", rc);
        result(rc == 1 && bc1 && bc2, "bcast", s);

        send(id1, MT_GO, 0, 0);
        send(id2, MT_GO, 0, 0);
        t = ticks();
        while ((ex1 < 0 || ex2 < 0) && ticks() - t < 2000)
        {
            if (!wait_msg(CH_EXIT, msg, 1000))
                continue;
            if (msg[3] == id1)
                ex1 = msg[4];
            else if (msg[3] == id2)
                ex2 = msg[4];
            else
            {
                sprintf(s, "CH_EXIT for apid %d, code %d", msg[3], msg[4]);
                info(s);
            }
        }
        sprintf(s, "CH_EXIT: apid %d code %d, apid %d code %d", id1, ex1, id2, ex2);
        result(ex1 == 7 && ex2 == 8, "chexit", s);
    }
    /* deny / tfail: shutdown requests that must not shut anything down */
    {
        WORD id, gotid = 0;
        char tail3[40];

        /* a copy that does not understand AP_TERM: shutdown is refused */
        n = sprintf(tail3 + 1, "launched %d 0", global[2]);
        tail3[0] = (char)n;
        id = shel_write(1, 1, 0, "AESMT.PRG", tail3);
        if (wait_msg(MT_HELLO, msg, 10000))
            gotid = msg[1];
        rc = shel_write(4, 1, 0, NULL, NULL);
        sprintf(s, "shel_write(4) returned %ld with apid %d (no AP_TERM) running", rc, gotid);
        result(id > 0 && gotid == id && rc == 0, "deny", s);
        /* let it finish: broadcast, go, CH_EXIT */
        memset(msg, 0, sizeof(msg));
        msg[0] = MT_BCAST;
        msg[1] = global[2];
        send(id, MT_BCAST, 0, 0);
        wait_msg(MT_GOTBC, msg, 5000);
        send(id, MT_GO, 0, 0);
        wait_msg(CH_EXIT, msg, 10000);

        /* a copy that understands AP_TERM, but refuses */
        n = sprintf(tail3 + 1, "tfail %d", global[2]);
        tail3[0] = (char)n;
        id = shel_write(1, 1, 0, "AESMT.PRG", tail3);
        gotid = 0;
        if (wait_msg(MT_HELLO, msg, 10000))
            gotid = msg[1];
        shel_write(9, 1, 0, NULL, NULL);
        rc = shel_write(4, 1, 0, NULL, NULL);       /* partial shutdown */
        sprintf(s, "shel_write(4) returned %ld (apid %d understands AP_TERM)", rc, gotid);
        result(rc == 1, "tfail", s);
        if (rc == 1)
        {
            got = wait_msg(SHUT_COMPLETED, msg, 30000);
            sprintf(s, "SHUT_COMPLETED: %d %d %d (want 0 %d 99)", got ? msg[3] : -1, msg[4], msg[5], id);
            result(got && msg[3] == 0 && msg[4] == id && msg[5] == 99, "tfail", s);
        }
        send(id, MT_GO, 0, 0);
        wait_msg(CH_EXIT, msg, 10000);
    }

    pause_at(" before exit ");

done:
    close_window();
    appl_exit();
    copy_child_report();
    fprintf(report, "DONE pass=%d fail=%d\n", npass, nfail);
    fclose(report);
    return nfail ? 1 : 0;
}
