/*
 * stress.c - many programs at once under MiNT, some of them killed
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * STRESS.PRG is started without arguments and reads C:\STRESS.ARG, one
 * test in each line; it writes C:\STRESS.TXT.
 *
 *   apps <seconds> <path>    start a program, wait, ask it to end with
 *                            AP_TERM, kill it if it does not, and compare
 *                            the free memory; twice, as the first time may
 *                            leave something in a cache
 *   load <seconds> <n>       n copies of STRESS.PRG do different work at the
 *                            same time (see worker()); every few seconds
 *                            one is killed and another one started
 *   move <seconds> <n>       the same, and none is killed
 *
 *   spac <seconds> <n>       n workspaces with a copy each, and two copies in
 *            ours; they are shown in turn, twice a second, and now
 *            and then a copy is killed, with which its workspace goes,
 *            and another one opened (needs the AES with workspaces)
 *
 * After each test no window may be left, wind_update() must be free,
 * no copy may be alive and the memory must be back.  A test that hangs
 * shows as a missing DONE; the last line says how far it got.
 */

#include <osbind.h>
#include <mint/cookie.h>
#include <mint/falcon.h>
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
#define CH_EXIT     90

typedef struct
{
    WORD next, head, tail;
    unsigned short type, flags, state;
    long spec;
    WORD x, y, w, h;
} OBJECT;

static WORD deskx, desky, deskw, deskh, wchar, hchar;
static FILE *report;
static int npass, nfail;
static int stop;             /* line "stop": wait for ever where something is wrong */
static WORD apid;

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

static void draw(OBJECT *tree, const WORD *r)
{
    int_in[0] = 0;
    int_in[1] = 8;
    memcpy(int_in + 2, r, 4 * sizeof(WORD));
    addr_in[0] = (long)tree;
    aes(42, 6, 1, 1);
}

static WORD clip(WORD *r, const WORD *with)
{
    WORD x2 = r[0] + r[2] < with[0] + with[2] ? r[0] + r[2] : with[0] + with[2];
    WORD y2 = r[1] + r[3] < with[1] + with[3] ? r[1] + r[3] : with[1] + with[3];

    if (r[0] < with[0])
        r[0] = with[0];
    if (r[1] < with[1])
        r[1] = with[1];
    r[2] = x2 - r[0];
    r[3] = y2 - r[1];
    return r[2] > 0 && r[3] > 0;
}

/* ---- a worker ----------------------------------------------------------- */

static OBJECT box[4];
static OBJECT menu[10];

static void ob(OBJECT *o, WORD next, WORD head, WORD tail, WORD type, WORD flags, long spec, WORD x, WORD y, WORD w, WORD h)
{
    o->next = next; o->head = head; o->tail = tail;
    o->type = type; o->flags = flags; o->state = 0; o->spec = spec;
    o->x = x; o->y = y; o->w = w; o->h = h;
}

static void redraw(WORD wh, WORD *area)
{
    WORD r[4];

    update(1);
    wget(wh, 4, &box[0].x);
    wget(wh, 11, r);
    while (r[2] && r[3])
    {
        if (clip(r, area))
            draw(box, r);
        wget(wh, 12, r);
    }
    update(0);
}

/* returns 0 when it is time to end */
static int messages(WORD wh, long ms)
{
    WORD msg[8];

    while (wait_msg(msg, ms))
    {
        ms = 0;
        if (msg[0] == AP_TERM)
            return 0;
        if (msg[0] == WM_REDRAW && wh > 0 && msg[3] == wh)
            redraw(wh, msg + 4);
        if (msg[0] == WM_TOPPED && wh > 0 && msg[3] == wh)
            wset(wh, 10, 0, 0, 0, 0);
    }
    return 1;
}

static WORD newwin(WORD id, const char *name)
{
    WORD wh, w = deskw / 3, h = deskh / 3;

    int_in[0] = 0xfef;
    int_in[1] = deskx; int_in[2] = desky; int_in[3] = deskw; int_in[4] = deskh;
    wh = aes(100, 5, 1, 0);
    if (wh <= 0)
        return -1;
    wptr(wh, 2, name);
    wptr(wh, 3, " info ");
    int_in[0] = wh;
    int_in[1] = deskx + (rand() % (deskw - w)); int_in[2] = desky + (rand() % (deskh - h));
    int_in[3] = w; int_in[4] = h;
    aes(101, 5, 1, 0);
    return wh;
}

static void endwin(WORD wh)
{
    int_in[0] = wh;
    aes(102, 1, 1, 0);
    int_in[0] = wh;
    aes(103, 1, 1, 0);
}

/* what a worker does over and over; which one depends on its number */
static int step(WORD n, WORD id, WORD *wh)
{
    WORD r[4], i;
    char *p;

    switch (n % 6)
    {
    case 0:         /* move, size and top its window */
        wget(*wh, 5, r);
        r[0] = deskx + (rand() % (deskw - r[2] > 1 ? deskw - r[2] : 1));
        r[1] = desky + (rand() % (deskh - r[3] > 1 ? deskh - r[3] : 1));
        r[2] = deskw / 4 + rand() % (deskw / 4);
        r[3] = deskh / 4 + rand() % (deskh / 4);
        wset(*wh, 5, r[0], r[1], r[2], r[3]);
        wset(*wh, 10, 0, 0, 0, 0);
        break;
    case 1:         /* open and close windows */
        endwin(*wh);
        *wh = newwin(id, " open and close ");
        break;
    case 2:         /* a dialog on the screen for a moment */
        update(1);
        update(3);
        r[0] = deskx + deskw / 4; r[1] = desky + deskh / 4; r[2] = deskw / 2; r[3] = deskh / 2;
        int_in[0] = 0;
        memcpy(int_in + 5, r, sizeof(r));
        aes(51, 9, 1, 0);
        memcpy(&box[0].x, r, sizeof(r));
        draw(box, r);
        i = messages(-1, 100L);
        int_in[0] = 3;
        memcpy(int_in + 5, r, sizeof(r));
        aes(51, 9, 1, 0);
        update(2);
        update(0);
        if (!i)
            return 0;
        break;
    case 3:         /* its menu bar, title, name and sliders */
        int_in[0] = 1;
        addr_in[0] = (long)menu;
        aes(30, 1, 1, 1);
        for (i = 0; i < 4; i++)
            wset(*wh, 8 + (i & 1), rand() % 1000, 0, 0, 0);
        wptr(*wh, 2, (rand() & 1) ? " one name " : " another name ");
        int_in[0] = 3;
        int_in[1] = rand() & 1;
        addr_in[0] = (long)menu;
        aes(33, 2, 1, 1);
        break;
    case 4:         /* memory, files and the clipboard path */
        p = (char *)Malloc(8000L + rand() % 8000);
        if (p)
        {
            memset(p, n, 8000);
            Mfree(p);
        }
        i = Fopen("C:\\STRESS.ARG", 0);
        if (i > 0)
        {
            static char buf[64];
            Fread(i, 64L, buf);
            Fclose(i);
        }
        {
            static char scrap[256];
            addr_in[0] = (long)scrap;
            aes(80, 0, 1, 1);
        }
        wset(*wh, 25, 0, 0, 0, 0);
        break;
    default:        /* compute, and messages to itself and others */
        {
            volatile long l;
            static WORD msg[8];

            for (l = 0; l < 20000L; l++)
                ;
            msg[0] = 0x4d00;
            msg[1] = id;
            for (i = 0; i < 12; i++)
            {
                if (i == id)
                    continue;
                int_in[0] = i;
                int_in[1] = 16;
                addr_in[0] = (long)msg;
                if (rand() % 8 == 0)
                    aes(13, 0, 1, 0);       /* appl_find() of nothing useful */
            }
        }
    }
    return 1;
}

#define MT_HERE 0x4d10          /* a copy to the supervisor: number, MiNT process id */

static int worker(WORD n, WORD id, WORD boss)
{
    static char title[24];
    WORD wh, here[8] = { MT_HERE, 0, 0, 0, 0, 0, 0, 0 };

    /* it understands AP_TERM */
    int_in[0] = 9; int_in[1] = 1; int_in[2] = 0;
    addr_in[0] = addr_in[1] = 0;
    aes(121, 3, 1, 2);

    here[1] = id;
    here[3] = n;
    here[4] = Pgetpid();
    int_in[0] = boss; int_in[1] = 16;
    addr_in[0] = (long)here;
    aes(12, 2, 1, 1);

    srand(n * 77 + id);
    sprintf(title, " worker %d, id %d ", n, id);
    ob(box, -1, 1, 1, 20, 0, 0x21100L + (n % 4 + 2), 0, 0, 0, 0);
    ob(box + 1, 0, -1, -1, 28, 0x20, (long)title, wchar, hchar, 20 * wchar, hchar);

    ob(menu, -1, 1, 4, 25, 0, 0L, 0, 0, deskx + deskw, desky + deskh);
    ob(menu + 1, 4, 2, 2, 20, 0, 0x1100L, 0, 0, deskx + deskw, hchar + 2);
    ob(menu + 2, 1, 3, 3, 25, 0, 0L, 2 * wchar, 0, 8 * wchar, hchar + 3);
    ob(menu + 3, 2, -1, -1, 32, 0, (long)" Work ", 0, 0, 8 * wchar, hchar + 3);
    ob(menu + 4, 0, 5, 5, 25, 0, 0L, 0, hchar + 3, deskx + deskw, deskh);
    ob(menu + 5, 4, 6, 8, 20, 0, 0xff1100L, 2 * wchar, 0, 20 * wchar, 3 * hchar);
    ob(menu + 6, 7, -1, -1, 28, 0, (long)"  About", 0, 0, 20 * wchar, hchar);
    ob(menu + 7, 8, -1, -1, 28, 0, (long)"--------------------", 0, hchar, 20 * wchar, hchar);
    ob(menu + 8, 5, -1, -1, 28, 0x20, (long)"1", 0, 2 * hchar, 20 * wchar, hchar);

    wh = newwin(id, title);
    while (messages(wh, 20L + rand() % 100))
        if (!step(n, id, &wh))
            break;
    if (wh > 0)
        endwin(wh);
    if (n % 6 == 3)
    {
        int_in[0] = 0;
        addr_in[0] = (long)menu;
        aes(30, 1, 1, 1);
    }
    aes(19, 0, 1, 0);
    return 0;
}

/* ---- the supervisor ------------------------------------------------------ */

static void line(int ok, const char *what, const char *detail)
{
    if (ok >= 0)
        ok ? npass++ : nfail++;
    fprintf(report, "%s %-8s %s\n", ok < 0 ? "INFO" : ok ? "PASS" : "FAIL", what, detail);
    fflush(report);
}

/* the MiNT process that has AES id 'id', by its name in U:\PROC: -1 if none */
static int pid_of(const char *name, int not_these[], int n)
{
    static struct { char res[21]; char attr; short time, date; long size; char name[14]; } dta;
    char spec[32];
    void *old = Fgetdta();
    int i, pid, found = -1;
    long rc;

    sprintf(spec, "U:\\PROC\\%s.*", name);
    Fsetdta((void *)&dta);
    for (rc = Fsfirst(spec, 0x17); rc == 0; rc = Fsnext())
    {
        pid = atoi(strchr(dta.name, '.') ? strchr(dta.name, '.') + 1 : "0");
        for (i = 0; i < n; i++)
            if (not_these[i] == pid)
                break;
        if (i == n && pid != Pgetpid())
            found = pid;
    }
    Fsetdta(old);
    return found;
}

static WORD launch(char *path, const char *args)
{
    static char tail[128];

    tail[0] = strlen(args);
    strcpy(tail + 1, args);
    int_in[0] = 1; int_in[1] = 1; int_in[2] = 0;
    addr_in[0] = (long)path;
    addr_in[1] = (long)tail;
    return aes(121, 3, 1, 2);
}

/* the MiNT process id of copy 'n', that has just been started, or -1 */
static int here(int n)
{
    WORD msg[8];
    long end = ticks() + 30000L;  /* long: a busy 8 MHz machine */

    while (ticks() < end)
        if (wait_msg(msg, 200L) && msg[0] == MT_HERE && msg[3] == n)
            return msg[4];
    return -1;
}

/* wait for CH_EXIT of one program: 1 if it came */
static int gone(WORD id, long ms, WORD *code)
{
    WORD msg[8];
    long end = ticks() + ms / 5;

    while (ticks() < end)
        if (wait_msg(msg, 200L) && msg[0] == CH_EXIT && msg[3] == id)
        {
            *code = msg[4];
            return 1;
        }
    return 0;
}

static void term(WORD id)
{
    WORD msg[8] = { AP_TERM, 0, 0, 0, 0, AP_TERM, 0, 0 };

    int_in[0] = id;
    int_in[1] = 16;
    addr_in[0] = (long)msg;
    aes(12, 2, 1, 1);
}

static int windows(void)
{
    WORD r[4], wh, n = 0;

    for (wh = 1; wh < 32; wh++)
        if (wget(wh, 20, r) && r[1])
            n++;
    return n;
}

/* bytes free in all: the pieces, not only the largest */
static long avail(void)
{
    static char b[4096];
    char *q, *k;
    long n = 0, sum = 0;
    int fd = Fopen("U:\\KERN\\MEMMAP", 0);

    if (fd < 0)
        return Mxalloc(-1L, 0);
    n = Fread(fd, sizeof(b) - 1L, b);
    Fclose(fd);
    b[n > 0 ? n : 0] = 0;
    for (q = b; (q = strstr(q, "K free")) != NULL; q++)
    {
        for (k = q; k > b && k[-1] >= '0' && k[-1] <= '9'; k--)
            ;
        sum += atol(k);
    }
    return sum * 1024;
}

static void base83(const char *path, char *name)
{
    const char *p = strrchr(path, '\\');
    int i;

    p = p ? p + 1 : path;
    for (i = 0; i < 8 && p[i] && p[i] != '.'; i++)
        name[i] = p[i];
    name[i] = 0;
}

static void test_app(int secs, char *path)
{
    static char s[200];
    char name[10];
    long before, during, after = 0;
    int round, win, pid, w0;
    WORD id, code, how;

    base83(path, name);
    for (round = 1; round <= 2; round++)
    {
        w0 = windows();
        before = avail();
        id = launch(path, "");
        if (id <= 0)
        {
            sprintf(s, "%s did not start", path);
            line(0, "apps", s);
            return;
        }
        code = 0;
        how = 0;
        if (gone(id, secs * 1000L, &code))
        {
            sprintf(s, "%s ended by itself, code %d", name, code);
            line(0, "apps", s);
            continue;
        }
        win = windows() - w0;
        during = avail();
        pid = pid_of(name, NULL, 0);
        term(id);
        if (!gone(id, 20000L, &code))
        {
            how = 1;
            if (pid > 0)
                Pkill(pid, SIGKILL);
            if (!gone(id, 10000L, &code))
                how = 2;
        }
        wait_msg((WORD[8]){ 0 }, 1500L);
        after = avail();
        sprintf(s, "%s: %d windows, uses %ld KB, %s, code %d, %ld bytes not back", name, win, (before - during) / 1024,
                how == 0 ? "AP_TERM" : how == 1 ? "killed" : "STILL THERE", code, before - after);
        line(round == 1 && how < 2 ? -1 : how < 2 && before - after < 1024 && windows() == w0, "apps", s);
    }
}

#define MAXW 10

static void test_load(int secs, int n, int kill)
{
    static char s[200], arg[20];
    static WORD id[MAXW];
    static int pid[MAXW];
    static int first = 1;
    long before, end, nextkill, t, slowest;
    int ok, i, no = 0, kills = 0, w0;
    WORD code, msg[8];

    if (n > MAXW)
        n = MAXW;
    w0 = windows();
    before = avail();
    for (i = 0; i < n; i++)
    {
        sprintf(arg, "%d %d", no++, apid);
        id[i] = launch("C:\\STRESS.PRG", arg);
        pid[i] = here(no - 1);
    }
    end = ticks() + secs * 200L;
    nextkill = ticks() + 1000;
    while ((t = ticks()) < end)
    {
        wait_msg(msg, 500L);
        if (!kill || t < nextkill)
            continue;
        nextkill = t + 700;
        i = rand() % n;
        if (pid[i] > 0)
        {
            Pkill(pid[i], SIGKILL);
            if (!gone(id[i], 10000L, &code))
            {
                sprintf(s, "no CH_EXIT for id %d, pid %d", id[i], pid[i]);
                line(0, "load", s);
            }
            kills++;
        }
        sprintf(arg, "%d %d", no++, apid);
        id[i] = launch("C:\\STRESS.PRG", arg);
        pid[i] = here(no - 1);
        if (id[i] <= 0)
        {
            sprintf(s, "worker %d did not start", no - 1);
            line(0, "load", s);
        }
    }
    sprintf(s, "%d workers, %d killed, %d windows", no, kills, windows() - w0);
    line(-1, kill ? "load" : "move", s);

    slowest = 0;
    for (i = 0; i < n; i++)
        if (id[i] > 0)
        {
            t = ticks();
            term(id[i]);
            ok = gone(id[i], 60000L, &code);
            t = (ticks() - t) / 200;
            if (t > slowest)
                slowest = t;
            if (!ok)
            {
                sprintf(s, "id %d, pid %d did not end", id[i], pid[i]);
                line(0, kill ? "load" : "move", s);
                if (stop)
                {
                    line(-1, "STOPPED", "DONE");
                    for (;;)
                        wait_msg(msg, 200L);
                }
                if (pid[i] > 0)
                    Pkill(pid[i], SIGKILL);
            }
        }
    wait_msg(msg, 3000L);
    update(1);
    update(0);
    sprintf(s, "%d windows left, %ld bytes not back, the slowest took %ld s to end", windows() - w0, before - avail(), slowest);
    /* the first time the AES and the kernel take some memory that they keep */
    line(windows() == w0 && (first || before - avail() < 40000L), kill ? "load" : "move", s);
    first = 0;
}

static WORD wsinfo(WORD *out)
{
    int_in[0] = 0x5753;
    aes(130, 1, 5, 0);
    memcpy(out, int_out + 1, 4 * sizeof(WORD));
    return int_out[0];
}

static WORD wsdo(WORD op, WORD n, char *cmd, const char *args)
{
    static char tail[128];

    tail[0] = strlen(args);
    strcpy(tail + 1, args);
    int_in[0] = 0x57; int_in[1] = op; int_in[2] = n;
    addr_in[0] = (long)cmd; addr_in[1] = (long)tail;
    return aes(121, 3, 1, 2);
}

/* what this monitor can show, by chance; 0: the resolution we have */
static int any_mode(void)
{
    static const int tt[] = { 0, 1, 2, 4, 7 };
    static const int bits[] = { 0x08, 0x09, 0x0a, 0x0b, 0x01, 0x02, 0x03, 0x04 };
    long vdo = 0;
    int now;

    if (Getcookie(0x5f56444fL, &vdo) != C_FOUND)
        vdo = 0;
    if ((vdo >> 16) == 3)
    {
        now = VsetMode(-1);
        return 0x4000 | (now & 0x30) | bits[rand() % 8] | ((rand() & 1) ? 0x100 : 0);
    }
    if ((vdo >> 16) == 2)
        return 0x4000 | tt[rand() % 5];
    if (Getrez() == 2)
        return 0;
    return 0x4000 | (rand() & 1);
}


static void test_spaces(int secs, int n)
{
    static char s[200], arg[20];
    static int pid[MAXW], num[MAXW];
    WORD i[4], id[2], msg[8], code;
    int k, m, no = 0, kills = 0, shows = 0, refused = 0, bad = 0, w0;
    long before, end, t, nextkill;

    if (wsinfo(i) != 1)
    {
        line(-1, "spac", "no workspaces here");
        return;
    }
    if (n > 8)
        n = 8;
    w0 = windows();
    before = avail();
    for (k = 0; k < n; k++)
        pid[k] = -1;
    for (k = 0; k < 2; k++)
    {
        sprintf(arg, "%d %d", k * 2, apid);
        id[k] = launch("C:\\STRESS.PRG", arg);
        here(k * 2);
    }
    end = ticks() + secs * 200L;
    nextkill = ticks() + 2000;
    while ((t = ticks()) < end)
    {
        for (k = 0; k < n; k++)
        {
            if (pid[k] > 0)
                continue;
            sprintf(arg, "%d %d", no++, apid);
            num[k] = wsdo(0, any_mode(), "C:\\STRESS.PRG", arg);
            if (num[k] <= 0)
            {
                bad++;
                sprintf(s, "opening one failed, no. %d", no);
                line(-1, "spac", s);
                break;
            }
            pid[k] = here(no - 1);
            if (pid[k] < 0)
            {
                bad++;
                sprintf(s, "no. %d in number %d does not say anything", no - 1, num[k]);
                line(-1, "spac", s);
            }
        }
        for (k = 0; k < 6; k++)
        {
            m = rand() % (n + 1);
            if (wsdo(1, m == n ? 1 : num[m], NULL, "") == 1)
                shows++;
            else
                refused++;
            wait_msg(msg, 400L);
        }
        if (t > nextkill)
        {
            nextkill = t + 1500;
            k = rand() % n;
            if (pid[k] > 0)
                Pkill(pid[k], SIGKILL);
            pid[k] = -1;
            kills++;
            /* its number may be given again, so wait until it has gone */
            for (m = 0; m < 50; m++)
            {
                wsinfo(i);
                if (i[0] <= n)
                    break;
                wait_msg(msg, 200L);
            }
            if (m == 50)
            {
                bad++;
                sprintf(s, "number %d did not go", num[k]);
                line(-1, "spac", s);
            }
        }
    }
    wsinfo(i);
    sprintf(s, "%d opened, %d killed, shown %d times, %d refused, %d there", no, kills, shows, refused, i[0]);
    line(-1, "spac", s);
    for (m = 0; m < 20; m++)        /* refused while one has just started */
    {
        for (code = 0, k = 0; k < n; k++)
            if (pid[k] > 0)
            {
                if (wsdo(2, num[k], NULL, "") == 1)
                    pid[k] = -1;
                else
                    code++;
            }
        if (!code)
            break;
        wait_msg(msg, 500L);
    }
    for (k = 0; k < 2; k++)
    {
        term(id[k]);
        if (!gone(id[k], 60000L, &code))
        {
            bad++;
            sprintf(s, "no CH_EXIT for id %d", id[k]);
            line(-1, "spac", s);
        }
    }
    for (m = 0; m < 100; m++)
    {
        wsinfo(i);
        if (i[0] == 1)
            break;
        wait_msg(msg, 300L);
    }
    for (k = 0; k < 10; k++)
        wait_msg(msg, 300L);
    update(1);
    update(0);
    sprintf(s, "%d workspaces, number %d is shown, %d windows left, %d errors, %ld bytes not back", i[0], i[2], windows() - w0, bad, before - avail());
    line(i[0] == 1 && i[2] == 1 && windows() == w0 && !bad && before - avail() < 300000L, "spac", s);
}

int main(int argc, char **argv)
{
    static char l[128];
    char *p;
    WORD id, r[4];
    FILE *f;
    int secs;

    srand(1);
    id = aes(10, 0, 1, 0);
    if (id < 0)
        return 1;
    apid = id;
    aes(77, 0, 5, 0);
    wchar = int_out[1]; hchar = int_out[2];
    wget(0, 4, r);
    deskx = r[0]; desky = r[1]; deskw = r[2]; deskh = r[3];

    if (argc > 1)
        return worker(atoi(argv[1]), id, argc > 2 ? atoi(argv[2]) : 0);

    int_in[0] = 0;
    addr_in[0] = 0;
    aes(78, 1, 1, 1);
    report = fopen("C:\\STRESS.TXT", "w");
    f = fopen("C:\\STRESS.ARG", "r");
    while (report && f && fgets(l, sizeof(l), f))
    {
        for (p = l; *p; p++)
            if (*p == '\r' || *p == '\n')
                *p = 0;
        p = l + 5;
        if (!strncmp(l, "stop", 4))
            stop = 1;
        if (strlen(l) < 6)
            continue;
        secs = atoi(p);
        while (*p && *p != ' ')
            p++;
        while (*p == ' ')
            p++;
        line(-1, "start", l);
        if (!strncmp(l, "apps ", 5))
            test_app(secs, p);
        else if (!strncmp(l, "load ", 5))
            test_load(secs, atoi(p), 1);
        else if (!strncmp(l, "move ", 5))
            test_load(secs, atoi(p), 0);
        else if (!strncmp(l, "spac ", 5))
            test_spaces(secs, atoi(p));
    }
    if (f)
        fclose(f);
    if (report)
    {
        fprintf(report, "DONE pass=%d fail=%d\n", npass, nfail);
        fclose(report);
    }
    aes(19, 0, 1, 0);
    return 0;
}
