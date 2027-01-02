/*
 * gemws.c - workspaces: several screens, each with programs of its own
 *
 * Copyright (C) 2026 Francis C Bullen
 * Parts of it: Copyright (C) 2002-2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

/*
 * See gemws.h for what a workspace is.  One of them is on the monitor
 * (ws_front); the programs of the others go on running and draw into the
 * memory of their own screen.  How that works:
 *
 *  - The VDI and the BIOS draw to the address in _v_bas_ad, for the
 *    resolution that is in variables of theirs.  The kernel, SpriNT, keeps
 *    the address for each process, which a child inherits, and exchanges
 *    the variables when a program of another workspace gets the processor
 *    (GEMDOS 0x1f4, spr_vscreen()).  So the ROM's VDI works in several
 *    resolutions at a time, and there is no second one in memory.
 *  - Which variables those are is different in each TOS.  We find out, by
 *    opening the VDI twice in different resolutions and comparing
 *    (learn()): it takes a moment, and costs a few hundred bytes.
 *  - The mouse pointer, the palette and the keyboard are there once.  The
 *    AES has trap #2 anyway, so it sees the VDI calls: those for the mouse
 *    pointer and the colours are remembered for a workspace that is not
 *    shown, and done when it is (ws_vdi(), ws_show()).
 *  - Each workspace has a screen manager (ctlmgr()) of its own, an AES
 *    process like the first one.  They all run in the SCRENMGR process, and
 *    so does ws_service(): the memory must belong to a process that stays.
 *
 * Without SpriNT (MiNT, or no MiNT) there is the first one only.
 */

#include "emutos.h"

#if CONF_WITH_WORKSPACES

#include "struct.h"
#include "aesdefs.h"
#include "aesext.h"
#include "aesvars.h"
#include "obdefs.h"
#include "gemlib.h"
#include "gem_rsc.h"
#include "gemdos.h"
#include "gsxdefs.h"
#include "funcdef.h"
#include "xbiosbind.h"
#include "biosbind.h"
#include "gemaplib.h"
#include "gemasm.h"
#include "gemasync.h"
#include "gemctrl.h"
#include "gemdisp.h"
#include "gemevlib.h"
#include "gemfmalt.h"
#include "gemgsxif.h"
#include "geminit.h"
#include "geminput.h"
#include "gemmint.h"
#include "gemmnlib.h"
#include "gemoblib.h"
#include "gempd.h"
#include "gemwmlib.h"
#include "gemwrect.h"
#include "gsx2.h"
#include "rectfunc.h"
#include "string.h"
#include "intmath.h"
#include "has.h"
#include "gemgraf.h"
#include "gemqueue.h"
#include "gemshlib.h"
#include "asm.h"
#include "biosdefs.h"
#include "gemdosif.h"
#include "gemfslib.h"
#include "gemrslib.h"
#include "gemws.h"
#include "gemplane.h"
#include "gemfmlib.h"
#include "gemgrlib.h"
#include "gemflag.h"
#include "gemobjop.h"
#include "macvid.h"
#include "gemlayer.h"

/* in the tree of a menu bar */
#define THESCREEN       0
#define THEDESK         3
#define THEACTIVE       2

#define MAX_WS          (WS_NUMBERS - 1)

#define V_BAS_AD        (*(volatile LONG *)0x44e)

/* what each additional workspace needs, in one piece */
typedef struct
{
    WSPACE      e_ws;
    UDA         e_uda;              /* its screen manager */
    AESPD       e_pd;
    CDA         e_cda;
    OBJECT      e_obj[RS_NOBS];     /* the AES's dialogs */
    TEDINFO     e_ted[RS_NTED];
    char        e_msg[MAX_LINENUM][MAX_LINELEN+1];
    char        e_but[MAX_BUTNUM][MAX_BUTLEN+1];
    char        e_text[1];          /* the texts of e_ted, and more memory */
} EXTRA;

static WSPACE ws_first;
GLOBAL WSPACE *ws = &ws_first;
GLOBAL WSPACE *ws_front = &ws_first;

GLOBAL WORD ws_watch;               /* gemdosif.S: 0: all VDI calls are for the VDI, */
                                    /* 1: count the calls for the mouse pointer, */
                                    /* 2: there are several workspaces */
static BOOL can_do;                 /* the kernel has spr_screen() */
static BOOL direct;                 /* ws_vdi(): this call is ws_show()'s */

/*
 * The event blocks of the screen managers.  They go into the list that all
 * processes take theirs from, so they may have to stay for a while when the
 * workspace is closed.
 */
typedef struct mgrevb
{
    struct mgrevb *next;
    WORD    num;                    /* its workspace */
    EVB     evb[EVBS_PER_PD];
} MGREVB;
static MGREVB *mgr_evb;

#if CONF_WITH_LAYERS
/* WSO_WALL: the first ones have a name also before they are opened, as the desktop saves those */
static char ws_wall[9][LEN_WALL];

static char *wall_of(WORD n)
{
    WSPACE *w;

    if (n <= 9)
        return ws_wall[n-1];
    w = ws_nth(n);

    return w ? w->ws_wall : NULL;
}
#endif

/*
 * Who sends a message.  The gadget and the keys for another workspace are looked at in
 * forker(), and rlr is -1 there: a 68000 does not even read from there
 */
static WORD from_whom(void)
{
    return (rlr == (AESPD *)-1) ? 0 : rlr->p_pid;
}

/* for ws_service() */
static BOOL want_open;              /* somebody waits for a new one */
static WORD open_mode;              /* its resolution */
static WORD opened;                 /* its number */
static BOOL open_other;             /* WSO_OTHER */
static BOOL want_clean;             /* there may be an empty one */


/* SpriNT, 0x1f4: see sched.c there */
#define VS_TABLE    0
#define VS_USE      1
#define VS_FRONT    2
#define VS_FORGET   3
#define VS_NOW      4
#define VS_ROMMEM   5
#define VS_KEY      6
#define VS_VEX      7
#define VS_TAKE     8
#define VS_GIVE     9
#define VS_DIRTY    10
#define VS_BUSY     11
#define VS_ALONE    12

typedef struct
{
    UWORD       *addr;
    WORD        words;
} VRANGE;

typedef struct
{
    WORD        n;
    ULONG       *devtab;
    UBYTE       *curflag;
    VRANGE      r[1];
} VTABLE;

static LONG spr_vscreen(WORD op, void *arg)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.l  %2,-(sp)\n\t"
        "move.w  %1,-(sp)\n\t"
        "move.w  #0x1f4,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #8,sp"
         : "=r"(retval)
         : "ri"(op), "r"(arg)     /* not "g": the stack has moved by then */
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

static BOOL several;                /* the kernel knows about us */
static VSCREEN **vs_now;            /* its pointer to the one of the current process */

/* the workspace a struct VSCREEN is in */
#define ws_vsof(v)  ((WSPACE *)((char *)(v) - (LONG)&((WSPACE *)0)->ws_vs))


/* called from gem_main(), before there is any AES process */
void ws_init(void)
{
    ws = ws_front = &ws_first;
    bzero(&ws_first, sizeof(WSPACE));
    ws_first.ws_num = 1;
    several = FALSE;
    ws_watch = 0;
    can_do = FALSE;
    direct = FALSE;
    want_open = want_clean = FALSE;
    mgr_evb = NULL;
}


/* the pointer, among the variables of Line-A */
#define M_FORM      ((WORD *)((char *)linea() - 856))   /* 37 words */
#define M_HID_CT    (*(WORD *)((char *)linea() - 598))

static void *linea(void)
{
    register void *a0 __asm__("a0");

    __asm__ volatile (".word 0xa000" : "=r"(a0) : : "d0", "d1", "d2", "a1", "a2", "memory", "cc");
    return a0;
}


/*
 * A TOS program may set the VDI's vectors for the mouse and the clock.  The
 * kernel exchanges them with the rest, but only we can find out where they
 * are: vex_xxxx() puts a number there, and we look for it.  At spl7.
 */
static ULONG *vex_addr[4];

static ULONG vex(WORD op, ULONG adr)
{
    contrl[0] = op;
    contrl[1] = 0;
    contrl[3] = 0;
    contrl[6] = gl_handle;
    contrl[7] = HIWORD(adr);
    contrl[8] = LOWORD(adr);
    gsx2();
    return MAKE_ULONG(contrl[9], contrl[10]);
}

static void find_vex(void)
{
    static const WORD ops[4] = { BUT_VECX, MOT_VECX, CUR_VECX, TIM_VECX };
    ULONG was, *p, *end = *(ULONG **)0x432;     /* _membot */
    WORD i, sr;

    for (i = 0; i < 4; i++)
    {
        vex_addr[i] = NULL;
        sr = set_sr(0x2700);
        was = vex(ops[i], 0x5b2d17c4UL);
        for (p = (ULONG *)0x880L; p < end; p = (ULONG *)((UWORD *)p + 1))
            if (*p == 0x5b2d17c4UL)
            {
                vex(ops[i], 0x3c71e95aUL);
                if (*p == 0x3c71e95aUL)
                {
                    vex_addr[i] = p;
                    break;
                }
                vex(ops[i], 0x5b2d17c4UL);
            }
        vex(ops[i], was);
        set_sr(sr);
    }
    spr_vscreen(VS_VEX, vex_addr);
}


LONG ws_base(void)
{
    return (ws == &ws_first) ? V_BAS_AD : ws->ws_vs.vs_base;
}


/* the VDI workstation is open: the screen has its final address */
void ws_start(void)
{
    WORD i;

    ws_first.ws_vs.vs_base = V_BAS_AD;
    ws_first.ws_vs.vs_rez = Getrez();
    ws_first.ws_vs.vs_devtab = *(ULONG *)((char *)linea() - 692);
    ws_first.ws_vs.vs_mode = HAS_VIDEL ? VsetMode(-1) : -1;
    ws_first.ws_vmode = HAS_VIDEL ? ws_first.ws_vs.vs_mode : ws_first.ws_vs.vs_rez;
    for (i = 0; i < 3; i++)
        ws_first.ws_rsc[i] = rs_trees[i];
    if (gl_sprint)
        vs_now = (VSCREEN **)spr_vscreen(VS_NOW, NULL);
    if (gl_sprint && ((LONG)vs_now > 0))        /* an older one: EINVFN */
    {
        can_do = TRUE;
        ws_watch = 1;
    }
}


/* the AES ends: all others have gone */
#if !CONF_WITH_LAYERS
typedef void (*MOUSEVEC)(void);
extern void push_entry(void);       /* gemdosif.S: ws_mouse(), then push_old */
extern MOUSEVEC push_old;
MOUSEVEC push_old;

/* the VDI sets it anew whenever a workstation is opened */
static void push_hook(void)
{
    MOUSEVEC *vec = (MOUSEVEC *)((char *)Kbdvbase() + 16);

    if (*vec != push_entry)
    {
        push_old = *vec;
        *vec = push_entry;
    }
}

static void push_unhook(void)
{
    MOUSEVEC *vec = (MOUSEVEC *)((char *)Kbdvbase() + 16);

    if (*vec == push_entry)
        *vec = push_old;
}
#endif


void ws_stop(void)
{
#if CONF_WITH_LAYERS
    if (gl_layers)                  /* or the windows would stay there for ever */
    {
        lay_end(gl_layers);
        gl_layers = 0;
    }
#endif
    ws_watch = 0;
#if !CONF_WITH_LAYERS
    push_unhook();
#endif
    if (several)
        spr_vscreen(VS_FRONT, NULL);
    several = FALSE;
}


/* make w the current workspace: whoever draws now draws there */
void ws_use(WSPACE *w)
{
    ws = w;
    if (several && (*vs_now != &w->ws_vs))
        spr_vscreen(VS_USE, &w->ws_vs);
}


/* the workspace of AES process p */
WSPACE *ws_of(AESPD *p)
{
    return p->p_ws ? p->p_ws : &ws_first;
}


/* the workspace a process is in that the AES may not know yet */
WSPACE *ws_caller(void)
{
    return several ? ws_vsof(*vs_now) : &ws_first;
}



/*
 * The map.  Workspaces lie one below the other, in the order of their numbers.  Up to four of them can
 * belong together (WSO_GROUP, the four screens of the launcher): they are one block, 1 and 2 above, 3 and
 * 4 below, and one workspace for the user:
 *
 *      1
 *      1 2
 *      3 4
 *      3
 *
 * w->ws_set is the number of the group, 0: it is alone.  w->ws_part is its place there, 0 to 3.
 */
/* the one of w's block that has this place, or NULL */
WSPACE *ws_partof(const WSPACE *w, WORD part)
{
    WSPACE *q;

    for (q = &ws_first; q; q = q->ws_next)
        if (q->ws_set && (q->ws_set == w->ws_set) && (q->ws_part == part))
            break;

    return q;
}

/* the name of the group, or NULL.  One that is left over of a group is alone */
const char *ws_group(const WSPACE *w)
{
    WORD i, n = 0;

    if (!w->ws_set)
        return NULL;
    for (i = 0; i < 4; i++)
        if (ws_partof(w, i))
            n++;

    return (n > 1) ? w->ws_name : NULL;
}

/* where the block is that w belongs to: its lowest number */
WORD ws_place(const WSPACE *w)
{
    WSPACE *q;
    WORD i, n = w->ws_num;

    if (w->ws_set && ws_group(w))
        for (i = 0; i < 4; i++)
            if ((q = ws_partof(w, i)) != NULL)
                n = min(n, q->ws_num);

    return n;
}

/* what number it has for the user, where a block counts as one */
WORD ws_label(const WSPACE *w)
{
    WSPACE *q;
    WORD n = 1, place = ws_place(w);

    for (q = &ws_first; q; q = q->ws_next)
        if ((q->ws_num == ws_place(q)) && (q->ws_num < place))
            n++;

    return n;
}

/* the block below (or above) that of w: its first one, or NULL */
static WSPACE *ws_row(const WSPACE *w, BOOL below)
{
    WSPACE *q, *best = NULL;
    WORD place = ws_place(w);

    for (q = &ws_first; q; q = q->ws_next)
        if ((q->ws_num == ws_place(q)) && (below ? (q->ws_num > place) : (q->ws_num < place))
         && (!best || (below ? (q->ws_num < best->ws_num) : (q->ws_num > best->ws_num))))
            best = q;

    return best;
}

/* one of a block is wanted, but not said which: the one that was there last */
WSPACE *ws_grouped(WSPACE *w)
{
    WSPACE *q;

    if (ws_group(w))
        for (q = &ws_first; q; q = q->ws_next)
            if ((q->ws_set == w->ws_set) && q->ws_last)
                return q;

    return w;
}

WORD ws_round;                  /* the next ws_show() goes on from the last one to the first (1), or back (-1) */

/* from w one screen to the left, right, up or down on the map, or NULL.  round: after the last one comes the first */
static WSPACE *ws_neighbour(const WSPACE *w, WORD dx, WORD dy, BOOL round)
{
    WSPACE *q;
    WORD part = w->ws_part;
    BOOL block = ws_group(w) != NULL;

    ws_round = 0;
    if (dx)
        return (block && ((part & 1) == (dx < 0))) ? ws_partof(w, part ^ 1) : NULL;
    if (block && (((part & 2) != 0) == (dy < 0)) && ((q = ws_partof(w, part ^ 2)) != NULL))
        return q;
    q = ws_row(w, dy > 0);
    if (!q && round && dy)
    {
        WSPACE *more;

        for (q = (WSPACE *)w; (more = ws_row(q, dy < 0)) != NULL; )     /* the one at the other end */
            q = more;
        if ((q == w) && !block)
            return NULL;
        ws_round = (dy > 0) ? 1 : -1;
    }
    if (q && ws_group(q))               /* into it: at the left, from above its first row, from below the second */
    {
        WSPACE *in = ws_partof(q, (dy > 0) ? 0 : 2);

        q = in ? in : q;
    }

    return q;
}


WSPACE *ws_nth(WORD n)
{
    WSPACE *w;

    for (w = &ws_first; w; w = w->ws_next)
        if (w->ws_num == n)
            break;

    return w;
}


WORD ws_most(void)
{
    WSPACE *w;
    WORD n = 1;

    for (w = &ws_first; w; w = w->ws_next)
        n = max(n, w->ws_num);

    return n;
}


/* AES processes that programs of workspace w have */
static WORD ws_programs(WSPACE *w)
{
    AESPD *p;
    WORD i, n = 0;

    for (i = gl_poolfirst; i < totpds; i++)
    {
        p = pd_index(i);
        if ((p->p_mintpid != -1) && ((ws_of(p) == w) || (p->p_home == w)))
            n++;
    }

    return n;
}


/*
 * what we know about workspaces: how many there are, the caller's, the one
 * that is shown, and the lowest number without one (0: no more possible)
 */
WORD ws_info(WORD *count, WORD *mine, WORD *front, WORD *unused)
{
    WSPACE *w;
    WORD n, many = 0;

    for (w = &ws_first; w; w = w->ws_next)
        many++;
    *count = many;                  /* (who does not want to know passes the same place for all) */
    *mine = ws->ws_num;
    *front = ws_front->ws_num;
    for (n = 1; (n <= many) && ws_nth(n); n++)
        ;
    *unused = (can_do && (n <= MAX_WS)) ? n : 0;

    return can_do;
}


/* ---- the VDI ------------------------------------------------------------ */

static void vdi(WORD code, WORD nptsin, WORD nintin)
{
    contrl[0] = code;
    contrl[1] = nptsin;
    contrl[3] = nintin;
    contrl[6] = gl_handle;
    gsx2();
}


/*
 * The VDI of the ROM chains its virtual workstations through memory that it
 * allocates as the program that opens them.  Many programs end without
 * closing theirs, and some are killed: then the chain led through memory
 * that was somebody else's by now, and the VDI wrote there.  So that memory
 * is made the system's (VS_ROMMEM), we note who has opened which, and close
 * them when he is gone.
 */
#define NUM_VWKS    64
#define VWK_SPARE   (-1)            /* closed for the program, but not for the VDI: see open_or_close() */
#define VWK_OURS    (-2)            /* the AES's own one of a workspace: it stays when a program ends */
static struct
{
    WORD pid;                       /* 0: free; VWK_SPARE, VWK_OURS */
    WORD handle;
    WORD hides;                     /* how often it has switched the pointer off */
    WSPACE *w;                      /* ... and where */
} vwks[NUM_VWKS];

/* the pointer is switched off and on by a program's own workstation */
static void vwk_hides(WORD h, WSPACE *w, BOOL off, BOOL reset)
{
    WORD i;

    if (h == gl_handle)
        return;
    for (i = 0; i < NUM_VWKS; i++)
        if (vwks[i].pid && (vwks[i].handle == h))
        {
            vwks[i].w = w;
            if (off)
                vwks[i].hides++;
            else if (reset)
                vwks[i].hides = 0;
            else if (vwks[i].hides > 0)
                vwks[i].hides--;
            return;
        }
}

extern ULONG savetrap2;                         /* gemdosif.S */
void ws_romvdi(ULONG entry, VDIPB *pb);         /* gemdosif.S: trap #2 */

static void call_rom(WORD **pb)
{
    spr_vscreen(VS_ROMMEM, (void *)1L);
    ws_romvdi((ULONG)savetrap2, (VDIPB *)pb);
    spr_vscreen(VS_ROMMEM, NULL);
}

/* the entry with the highest handle, or -1 */
static WORD vwk_highest(void)
{
    WORD i, best = -1;

    for (i = 0; i < NUM_VWKS; i++)
        if (vwks[i].pid && ((best < 0) || (vwks[i].handle > vwks[best].handle)))
            best = i;

    return best;
}

/*
 * The VDI of Atari's TOS (1.62 at least) puts a new workstation at the end of its
 * list, also if it has got the handle of one that has been closed further up.  From
 * then on it does not find that one, and gives the same handle to everybody: then
 * programs, and the AES, change each other's colours and how text is aligned.  So
 * there must never be a gap: one that is closed while there are higher ones stays
 * open for the VDI, and goes together with the last of those.
 */
static void open_or_close(WORD **pb)
{
    WORD op = pb[0][0], h = pb[0][6], i, keep[4];
    WSPACE *w = ws_caller();

    if (op == CLOSE_VWORKSTATION)
    {
        pl_closed(h);
        i = vwk_highest();
        if ((i >= 0) && (vwks[i].handle > h))
            for (i = 0; i < NUM_VWKS; i++)
                if (vwks[i].pid && (vwks[i].handle == h))
                {
                    vwks[i].pid = VWK_SPARE;
                    vwks[i].hides = 0;
                    pb[0][2] = pb[0][4] = 0;
                    return;
                }
    }
    else if (w->ws_planes)
        pl_opening(w, pb, keep);

    call_rom(pb);

    if (op == OPEN_VWORKSTATION)
    {
        h = pb[0][6];
        if (w->ws_planes)
            pl_opened(w, pb, keep);
    }
    if (!h)
        return;
    for (i = 0; i < NUM_VWKS; i++)
        if (vwks[i].pid && (vwks[i].handle == h))
            vwks[i].pid = 0;
    if (op != OPEN_VWORKSTATION)
    {
        /* those that have waited for this one */
        while (((i = vwk_highest()) >= 0) && (vwks[i].pid == VWK_SPARE))
        {
            WORD ctrl[12], none[4];
            WORD *own[5];

            bzero(ctrl, sizeof(ctrl));
            ctrl[0] = CLOSE_VWORKSTATION;
            ctrl[6] = vwks[i].handle;
            own[0] = ctrl;
            own[1] = own[2] = own[3] = own[4] = none;
            vwks[i].pid = 0;
            call_rom(own);
        }
        return;
    }
    for (i = 0; i < NUM_VWKS; i++)
        if (!vwks[i].pid)
        {
            vwks[i].pid = direct ? VWK_OURS : mint_getprog();
            vwks[i].handle = h;
            vwks[i].hides = 0;
            return;
        }
}


/* close those of programs that have ended (from mint_reap()) */
void ws_vwks(void)
{
    WORD i;
    WSPACE *w;

    for (i = 0; i < NUM_VWKS; i++)
        if ((vwks[i].pid > 0) && !mint_alive(vwks[i].pid))
        {
            /* it ended while it was drawing: nobody else would bring the pointer back */
            for (w = &ws_first; w && (w != vwks[i].w); w = w->ws_next)
                ;
            for ( ; w && (vwks[i].hides > 0) && (w->ws_nhide > 0); vwks[i].hides--)
            {
                w->ws_nhide--;
                if (w == ws_front)
                {
                    BOOL was = direct;

                    direct = TRUE;
                    intin[0] = 1;
                    vdi(SHOW_CUR, 0, 1);
                    direct = was;
                }
            }
            contrl[0] = CLOSE_VWORKSTATION;
            contrl[1] = 0;
            contrl[3] = 0;
            contrl[6] = vwks[i].handle;
            open_or_close((WORD **)&vdipb);
        }
}


/*
 * A VDI call, before the VDI gets it (gemdosif.S).  While there is one
 * workspace only those for the mouse pointer come here, to be counted, and those
 * that open and close workstations.
 * Returns TRUE if the VDI must not see it: it is for something that is there
 * once, from a workspace that is not shown.
 */
BOOL ws_vdi(WORD **pb)
{
    WORD *ctrl = pb[0], *in = pb[1], *out = pb[3], *ptsout = pb[4];
    WSPACE *w;
    BOOL hidden;
    WORD *pal;

    if ((ctrl[0] == OPEN_VWORKSTATION) || (ctrl[0] == CLOSE_VWORKSTATION))
    {
        open_or_close(pb);
        return TRUE;
    }

    w = ws_caller();
    if (w->ws_planes && pl_vdi(w, pb, direct))
        return TRUE;

    if (direct)
        return FALSE;

    hidden = (w != ws_front);

    switch (ctrl[0])
    {
    case SHOW_CUR:
        vwk_hides(ctrl[6], w, FALSE, in[0] == 0);
        if (in[0] == 0)
            w->ws_nhide = 0;
        else if (w->ws_nhide > 0)
            w->ws_nhide--;
        return hidden;
    case HIDE_CUR:
        vwk_hides(ctrl[6], w, TRUE, FALSE);
        w->ws_nhide++;
        return hidden;
    }

    if (!hidden)
        return FALSE;

    if (((ctrl[0] == 14) || (ctrl[0] == 26)) && (w->ws_nplanes > 8))
        return FALSE;               /* no colours in the hardware */

    switch (ctrl[0])
    {
    case 14:                        /* vs_color() */
    case 26:                        /* vq_color() */
        pal = w->ws_palette;
        if (!pal)
            return FALSE;
        if ((in[0] < 0) || (in[0] >= w->ws_ncolors))
        {
            if (ctrl[0] == 26)
            {
                out[0] = -1;
                ctrl[4] = 4;
            }
            return TRUE;
        }
        pal += 3 * in[0];
        if (ctrl[0] == 14)
        {
            memcpy(pal, in + 1, 3 * sizeof(WORD));
            w->ws_newpal = TRUE;
        }
        else
        {
            out[0] = in[0];
            memcpy(out + 1, pal, 3 * sizeof(WORD));
            ctrl[4] = 4;
        }
        return TRUE;
    case SET_CUR_FORM:
        memcpy(&w->ws_mouse, in, sizeof(MFORM));
        return TRUE;
    case MOUSE_STATE:               /* no button is down there */
        out[0] = 0;
        ptsout[0] = xrat;
        ptsout[1] = yrat;
        ctrl[2] = 1;
        ctrl[4] = 1;
        return TRUE;
    case 128:                       /* vq_key_s() */
        out[0] = 0;
        ctrl[4] = 1;
        return TRUE;
    }

    return FALSE;
}


/* the colours of the workspace that is shown now */
static void get_colours(WORD *pal, WORD n)
{
    WORD i;

    for (i = 0; i < n; i++)
    {
        intin[0] = i;
        intin[1] = 0;
        vdi(26, 0, 2);
        memcpy(pal + 3 * i, intout + 1, 3 * sizeof(WORD));
    }
}

static void get_palette(WSPACE *w)
{
    if (w->ws_palette)
        get_colours(w->ws_palette, w->ws_ncolors);
}


/*
 * With 16 and 32 bits other colours are only seen in what is drawn after they have
 * been set.  A program that sets some for all (a control panel) sets them on the
 * workstation of graf_handle() and gives us all of the screen with FMD_FINISH.
 * TRUE if there are other ones than the last time; the desktop is told, as its icons
 * go with them.
 */
BOOL ws_newcolours(void)
{
    static WORD last[16][3];
    static WSPACE *whose;
    WORD i, msg[8];
    BOOL changed = (ws != whose);
    AESPD *p;

    if (gl_nplanes <= 8)
        return FALSE;
    whose = ws;
    for (i = 0; i < 16; i++)
    {
        intin[0] = i;
        intin[1] = 0;
        vdi(26, 0, 2);
        if (memcmp(last[i], intout + 1, sizeof(last[i])))
        {
            memcpy(last[i], intout + 1, sizeof(last[i]));
            changed = TRUE;
        }
    }
    p = changed ? ws_desktop(ws) : NULL;
    if (p)
    {
        bzero(msg, sizeof(msg));
        msg[0] = MS_COLOURS;
        msg[1] = from_whom();
        aq_post(p, msg);
    }

    return changed;
}


/* all of them if old is NULL, or has others.  With fewer planes than the hardware has several
 * pens of the ROM are one of ours, and each of these needs its colour */
static void set_palette(WSPACE *w, WSPACE *old)
{
    WORD i, n = w->ws_planes ? pl_pens(w) : w->ws_ncolors;

    if (!w->ws_palette)
        return;
    if (old && (!old->ws_palette || (old->ws_vmode != w->ws_vmode) || (old->ws_ncolors != w->ws_ncolors)))
        old = NULL;
    for (i = 0; i < n; i++)
    {
        WORD pen = w->ws_planes ? pl_pen(w, i) : i;
        WORD *pal = w->ws_palette + 3 * pen;

        if (old && memcmp(pal, old->ws_palette + 3 * pen, 3 * sizeof(WORD)) == 0)
            continue;
        intin[0] = i;
        memcpy(intin + 1, pal, 3 * sizeof(WORD));
        vdi(14, 0, 4);
    }
}


/* ---- resolutions ----------------------------------------------------------- */

#define SSHIFTMD    (*(volatile UBYTE *)0x44c)
#define TT_SHIFTER  (*(volatile UWORD *)0xffff8262L)
#define ST_SHIFTER  (*(volatile UBYTE *)0xffff8260L)

/* a mode of SpriNTtoMac: its screens are too big for ST-RAM, and can be anywhere */
static BOOL mac_mode(WORD mode)
{
    return HAS_VIDEL && (mode > 0) && ((mode & ~(0x07|MACVID_SIZES)) == MACVID_MODE);
}


static LONG screen_alloc(WORD mode, LONG size)
{
#if CONF_WITH_LAYERS
    /* SpriNTtoMac: memory beyond 2 GB is no good for a screen, as Setscreen() takes a "negative" address for
     * none.  It only comes from there while a program is loaded, which has all that is below: a moment later
     * there is enough */
    WORD i;

    for (i = 0; mac_mode(mode) && (i < 100); i++)
    {
        LONG a = (LONG)dos_alloc_anyram(size);

        if (a >= 0)
            return a;
        dos_free((void *)a);
        mint_nap();
    }
#endif
    return (LONG)(mac_mode(mode) ? dos_alloc_anyram(size) : dos_alloc_stram(size));
}


/* the monitor, and nothing else: Setscreen() would clear the screen */
static void set_mode(WORD mode)
{
    if (HAS_VIDEL)
    {
        VsetMode(mode);
        return;
    }
    if (HAS_TT_SHIFTER)
        TT_SHIFTER = (TT_SHIFTER & ~0x0700) | (mode << 8);  /* EsetShift() does more */
    else
        ST_SHIFTER = mode;
    SSHIFTMD = mode;
}


/* bytes for a screen, 0 if there is no such resolution on this monitor */
static LONG screen_size(WORD mode)
{
    if (HAS_VIDEL)
    {
        WORD mon = VgetMonitor();

        if (mac_mode(mode))
            return VgetSize(mode);
        if ((mode < 0) || ((mode & 0x07) > 4) || (mon == 0) || ((mon == 2) != ((mode & 0x10) != 0)))
            return 0;               /* ST monochrome: there is one only */
        return VgetSize(mode);
    }
    if (HAS_TT_SHIFTER)
    {
        if (gl_ws.ws_ncolors && (ws_first.ws_vmode == 6))
            return 0;               /* the large monochrome monitor */
        switch (mode)
        {
        case 0:
        case 1:
        case 2:
            return 32000L;
        case 4:
        case 7:
            return 153600L;
        }
        return 0;
    }
    if ((mode < 0) || (mode > 1) || (ws_first.ws_vmode == 2))
        return 0;

    return 32000L;
}


/*
 * Where the TOS has its variables: in front of the BIOS's stack area, and
 * from behind its buffers up to _membot.  TOS 4 and EmuTOS have some of what we
 * need far behind those of Line-A, and v_opnwk() changes more than that, so all
 * is compared, and put back.
 */
static UWORD *la;                   /* Line-A's variables */
#define LA(n)       ((UWORD *)((char *)la + (n)))
#define LOW1        ((UWORD *)0x880L)
#define LOW1_WORDS  0x38
#define LOW2        ((UWORD *)0x1300L)

static UWORD nwords;                 /* in both */
static UBYTE *map;                  /* one bit each: is in the table */
static VTABLE *table;
static WORD nsaved;                 /* words that are in the table */

#define IN_MAP(m,i) ((m)[(i) >> 3] & (0x80 >> ((i) & 7)))
#define word_at(i)  (((i) < LOW1_WORDS) ? LOW1 + (i) : LOW2 + ((i) - LOW1_WORDS))

/* in a loop over all of them, about 60000: on to the next 32, as none of these is in m.  Nearly all are
 * passed that way; one by one it took an ST 5 seconds until a new workspace was seen */
#define PASS_32(m,i) if (!((i) & 31) && !*(const ULONG *)((m) + ((i) >> 3))) { (i) += 31; in = FALSE; continue; }

static void get_words(UWORD *buf)
{
    memcpy(buf, LOW1, LOW1_WORDS * 2L);
    memcpy(buf + LOW1_WORDS, LOW2, (nwords - LOW1_WORDS) * 2L);
}

static void put_words(const UWORD *buf)
{
    memcpy(LOW1, buf, LOW1_WORDS * 2L);
    memcpy(LOW2, buf + LOW1_WORDS, (nwords - LOW1_WORDS) * 2L);
}

/* these belong to whatever is shown: the mouse and its pointer */
static BOOL not_ours(const UWORD *p)
{
    return ((p >= LA(-602)) && (p < LA(-594))) || ((p >= LA(-348)) && (p < LA(-338)));
}

/* the text cursor: each workspace needs one in any case */
static BOOL always(const UWORD *p)
{
    return (p >= LA(-46)) && (p < LA(4));
}


static WORD timer_rts(void)
{
    return 0;
}


/* the VDI that was there before us, and before any GDOS */
static void rom_vdi(void)
{
    ULONG entry = (ULONG)savetrap2;

    while (ULONG_AT(entry - 12) == 0x58425241UL)        /* XBRA */
        entry = ULONG_AT(entry - 4);
    ws_romvdi(entry, &vdipb);
}


/*
 * v_opnwk() in the given resolution, while the workstation is open: only
 * to see what changes.  The TOS's variables, the vectors and the monitor
 * must be put back afterwards, and no interrupt but the VBL may come.
 */
static void open_rom_vdi(WORD mode, LONG screen)
{
    WORD i;

    *(LONG *)0x400 = (LONG)timer_rts;       /* the VDI chains itself in there */
    V_BAS_AD = screen;
    Setscreen(-1L, -1L, HAS_VIDEL ? FALCON_REZ : mode, mode);
    bzero(contrl, sizeof(contrl));
    contrl[0] = OPEN_WORKSTATION;
    contrl[3] = 11;
    intin[0] = HAS_VIDEL ? 1 : mode + 2;
    for (i = 1; i < 10; i++)
        intin[i] = 1;
    intin[10] = 2;
    rom_vdi();
}


/*
 * The colour registers.  The VDI's values alone (ws_palette) are not enough:
 * programs use Setpalette() and the like, too.  From one that is not shown the
 * kernel puts them into vs_pal.
 */
static LONG hw_size(void)
{
    return HAS_VIDEL ? 1024 : HAS_TT_SHIFTER ? 512 : 32;
}

static void hw_copy(ULONG *from, ULONG *to)
{
    WORD n;

    for (n = hw_size() / 4; n > 0; n--)
        *to++ = *from++;
}

#define HW_PALETTE  ((ULONG *)(HAS_VIDEL ? 0xffff9800L : HAS_TT_SHIFTER ? 0xffff8400L : 0xffff8240L))


/*
 * The user's colours, which a new workspace gets: those of the first one while the desktop
 * is the active program there.  Some programs set others as long as theirs is the top window
 * (the themes of a terminal), so they are noted when another program takes over from it.
 */
static WORD sys_palette[3 * 256];   /* VDI values.  Not allocated: this runs in the name of any program, and */
static ULONG sys_hw[256];           /* what that allocates goes with it.  And the registers */
static BOOL sys_known;

void ws_syscolours(void)
{
    if ((ws != &ws_first) || (ws != ws_front) || (gl_nplanes > 8))
        return;
    if (sys_known && !memcmp(sys_hw, HW_PALETTE, hw_size()))
        return;
    hw_copy(HW_PALETTE, sys_hw);
    get_colours(sys_palette, 1 << gl_nplanes);
    sys_known = TRUE;
}


/* not Vsync(): the kernel would let others run meanwhile */
static void wait_vbl(void)
{
    LONG now = *(volatile LONG *)0x466;

    while (*(volatile LONG *)0x466 == now)
        ;
}


/*
 * Make workspace w know what it needs of the TOS's variables, and the kernel
 * which they are.  The workspace that is shown is the current one.
 */
static BOOL learn(WSPACE *w)
{
    WSPACE *q, *same = NULL;
    UWORD *base, *mine = NULL, *now = NULL, *from;
    UBYTE *newmap, *oldmap = map;
    VTABLE *newtable, *oldtable = table;
    UWORD **saves;
    WORD j, k, n, ranges, nq = 0;
    UWORD i, nmaps;                 /* EmuTOS has more than 32767 words */
    LONG buf, size, tmp = 0;
    BOOL in;

    la = linea();
    size = min(*(LONG *)0x432, 0x20000L) - (LONG)LOW2;  /* _membot */
    nwords = LOW1_WORDS + size / 2;
    nmaps = ((nwords + 31) / 32) * 4;

    for (q = &ws_first; q; q = q->ws_next)
    {
        nq++;
        if ((q->ws_vmode == w->ws_vmode) && !q->ws_vs.vs_tos)
            same = q;               /* not one that a program has for itself: its colours are the program's */
    }

    size = 2L * nwords;
    saves = NULL;
    newtable = NULL;
    newmap = dos_alloc_anyram(nmaps);
    buf = (LONG)dos_alloc_anyram(same ? size : 3 * size);
    base = (UWORD *)buf;
    if (!same)
        tmp = screen_alloc(ws_front->ws_vmode, screen_size(ws_front->ws_vmode) + 256);
    if (!newmap || !buf || (!same && !tmp))
        goto failed;

    get_words(base);
    if (oldmap)
        memcpy(newmap, oldmap, nmaps);
    else
        bzero(newmap, nmaps);

    if (!same)
    {
        volatile UBYTE *mfp = (volatile UBYTE *)0xfffffa00L;
        UBYTE imra, imrb;
        LONG etv = *(LONG *)0x400, screen = V_BAS_AD;
        ULONG one = 0;

        mine = base + nwords;
        now = mine + nwords;
        /* the monitor changes its mode twice: meanwhile it shows an empty screen */
        spr_vscreen(VS_BUSY, NULL);
        bzero((void *)w->ws_vs.vs_base, screen_size(w->ws_vmode));
        Setscreen(-1L, w->ws_vs.vs_base, -1, 0);
        Vsync();
        spr_vscreen(VS_BUSY, NULL);
        imra = mfp[0x13];
        imrb = mfp[0x15];
        mfp[0x13] = 0;
        /* the 200 Hz timer goes on if the kernel can do without the TOS for it: its clock does not
         * lose time, and threads that play music are not kept waiting */
        mfp[0x15] = (spr_vscreen(VS_ALONE, (void *)1L) == 0) ? (imrb & 0x20) : 0;
        get_words(base);            /* keys may have come meanwhile */

        open_rom_vdi(ws_front->ws_vmode, (tmp + 255) & ~255L);
        hw_copy(ws_front->ws_vs.vs_pal, HW_PALETTE);    /* what is on the screen keeps its colours */
        get_words(now);
        put_words(base);

        open_rom_vdi(w->ws_vmode, w->ws_vs.vs_base);
        if (HAS_VIDEL)
            one = HW_PALETTE[1];
        get_words(mine);
        w->ws_vs.vs_rez = Getrez();
        w->ws_vs.vs_mode = HAS_VIDEL ? w->ws_vmode : -1;
        put_words(base);
        wait_vbl();                 /* the BIOS sets some colours there */
        hw_copy(HW_PALETTE, w->ws_vs.vs_pal);
        if (HAS_VIDEL && !(w->ws_vmode & 0x07))     /* two colours: those of the other one again, with red */
            ((ULONG *)w->ws_vs.vs_pal)[1] = one;

        V_BAS_AD = screen;
        Setscreen(-1L, (ws_front->ws_vs.vs_tos && ws_front->ws_vs.vs_phys) ? ws_front->ws_vs.vs_phys : ws_front->ws_vs.vs_base, -1, 0);
        wait_vbl();
        set_mode(ws_front->ws_vmode);
        hw_copy(ws_front->ws_vs.vs_pal, HW_PALETTE);
        *(LONG *)0x400 = etv;
        spr_vscreen(VS_ALONE, NULL);
        mfp[0x13] = imra;
        mfp[0x15] = imrb;
        dos_free((void *)tmp);
        tmp = 0;
    }
    else
    {
        w->ws_vs.vs_rez = same->ws_vs.vs_rez;
        w->ws_vs.vs_mode = same->ws_vs.vs_mode;
        w->ws_vs.vs_devtab = *(ULONG *)LA(-692);
        if (same != ws_front)
            w->ws_vs.vs_devtab = same->ws_vs.vs_devtab;
        memcpy(w->ws_vs.vs_pal, same->ws_vs.vs_pal, hw_size());
    }

    /* which ones: they stay in for the others when a third resolution comes */
    for (i = 0; i < nwords; i++)
    {
        UWORD *p;

        if (!same && !(i & 1))          /* two at once: hardly any are different */
            while ((i < nwords - 2) && (*(ULONG *)(mine + i) == *(ULONG *)(now + i)))
                i += 2;
        if (same)
        {
            if (LA(-46) < LOW2)
                break;
            if (i < (LA(-46) - LOW2) + LOW1_WORDS)
                i = (LA(-46) - LOW2) + LOW1_WORDS;
            if ((i >= nwords) || (word_at(i) >= LA(4)))
                break;
        }
        p = word_at(i);
        if (!not_ours(p) && (always(p) || (!same && (mine[i] != now[i]))))
            newmap[i >> 3] |= 0x80 >> (i & 7);
    }
    if (!same && (LA(-46) >= LOW2))
        for (i = (LA(-46) - LOW2) + LOW1_WORDS; (i < nwords) && (word_at(i) < LA(4)); i++)
            newmap[i >> 3] |= 0x80 >> (i & 7);
    for (i = 0, n = 0, ranges = 0, in = FALSE; i < nwords; i++)
    {
        PASS_32(newmap, i)
        if (IN_MAP(newmap, i))
        {
            n++;
            if (!in || (i == LOW1_WORDS))
                ranges++;
        }
        in = IN_MAP(newmap, i) != 0;
    }

    newtable = dos_alloc_anyram(sizeof(VTABLE) + ranges * (LONG)sizeof(VRANGE));
    saves = dos_alloc_anyram((nq + 1) * (LONG)sizeof(UWORD *));
    if (!newtable || !saves)
        goto failed;
    for (j = 0; j <= nq; j++)
    {
        saves[j] = dos_alloc_anyram(n * 2L);
        if (!saves[j])
        {
            while (--j >= 0)
                dos_free(saves[j]);
            goto failed;
        }
    }

    newtable->devtab = (ULONG *)LA(-692);
    newtable->curflag = (UBYTE *)LA(-340);
    for (i = 0, k = -1, in = FALSE; i < nwords; i++)
    {
        PASS_32(newmap, i)
        if (IN_MAP(newmap, i))
        {
            if (!in || (i == LOW1_WORDS))
            {
                newtable->r[++k].addr = word_at(i);
                newtable->r[k].words = 0;
            }
            newtable->r[k].words++;
        }
        in = IN_MAP(newmap, i) != 0;
    }
    newtable->n = k + 1;

    /* the values for each; for the current one they are where they belong */
    for (q = &ws_first, j = 0; q; q = q->ws_next, j++)
    {
        from = q->ws_vs.vs_save;
        for (i = 0, n = 0, k = 0; i < nwords; i++)
        {
            BOOL was;

            PASS_32(newmap, i)
            was = oldmap && IN_MAP(oldmap, i);
            if (IN_MAP(newmap, i))
                saves[j][n++] = (was && (q != ws_front)) ? from[k] : base[i];
            if (was)
                k++;
        }
        if (same == q)
            memcpy(saves[nq], saves[j], n * 2L);
    }
    for (i = 0, n = 0; i < nwords; i++)
    {
        PASS_32(newmap, i)
        if (IN_MAP(newmap, i))
        {
            if (!same)
                saves[nq][n] = mine[i];
            else if (word_at(i) == LA(-34))     /* V_CUR_AD: top left */
                *(LONG *)&saves[nq][n] = w->ws_vs.vs_base;
            else if (word_at(i) == LA(-32))
                ;
            else if ((word_at(i) >= LA(-30)) && (word_at(i) <= LA(-26)))
                saves[nq][n] = 0;               /* V_CUR_OF, V_CUR_XY */
            n++;
        }
    }
    if (!same)
        w->ws_vs.vs_devtab = *(ULONG *)(mine + ((LA(-692) - LOW2) + LOW1_WORDS));

    disable_interrupts();
    for (q = &ws_first, j = 0; q; q = q->ws_next, j++)
    {
        from = q->ws_vs.vs_save;
        q->ws_vs.vs_save = saves[j];
        saves[j] = from;
    }
    w->ws_vs.vs_save = saves[nq];
    map = newmap;
    table = newtable;
    nsaved = n;
    spr_vscreen(VS_TABLE, table);
    enable_interrupts();

    for (j = 0; j < nq; j++)
        if (saves[j])
            dos_free(saves[j]);
    dos_free(saves);
    if (oldmap)
        dos_free(oldmap);
    if (oldtable)
        dos_free(oldtable);
    dos_free((void *)buf);

    return TRUE;

failed:
    if (newmap)
        dos_free(newmap);
    if (newtable)
        dos_free(newtable);
    if (saves)
        dos_free(saves);
    if (buf)
        dos_free((void *)buf);
    if (tmp)
        dos_free((void *)tmp);

    return FALSE;
}


/* ---- which one is shown --------------------------------------------------- */

/*
 * Show workspace w.  Not while a mouse button is down or a menu is open, or
 * somebody plays events: whoever waits for the end of that is in the one
 * that would go.
 */
/* to those who have asked for it: so a program need not wake up to see whether anybody looks */
static void ws_say(WSPACE *w, WORD shown)
{
    WORD i, msg[8];

    bzero(msg, sizeof(msg));
    msg[0] = MS_SHOWN;
    msg[1] = from_whom();
    msg[3] = shown;
    msg[5] = w->ws_num;
    for (i = 0; i < totpds; i++)
    {
        AESPD *p = pd_index(i);

        if ((p->p_mintpid >= 0) && (p->p_flags & AP_SHOWN) && (ws_of(p) == w) && (p != ws_launcher()))
            aq_post(p, msg);
    }
}


/* to the launcher: this one is shown now, and whether it has a desktop */
static BOOL ws_opening;             /* that is not known yet */

/* a desktop has been started there, but it is still being loaded */
static BOOL desk_comes(WSPACE *w)
{
    AESPD *p;
    WORD i;

    for (i = 0; i < totpds; i++)
    {
        p = pd_index(i);
        if ((p->p_mintpid >= 0) && (ws_of(p) == w) && (strncmp(p->p_name, "EMUDESK ", AP_NAMELEN) == 0))
            return TRUE;
    }

    return FALSE;
}

static void ws_launch(WSPACE *w)
{
    AESPD *p = w->ws_vs.vs_tos ? NULL : ws_launcher();
    WORD msg[8];

    if (!p)
        return;
#if !CONF_WITH_LAYERS
    if (w->ws_own)                  /* (SpriNTtoMac's has its dock everywhere) */
        return;
#endif
    bzero(msg, sizeof(msg));
    msg[0] = MS_SHOWN;
    msg[1] = from_whom();
    msg[5] = w->ws_num;
    msg[6] = (ws_desktop(w) != NULL) || desk_comes(w);
    aq_renew(p, msg);
}


/* there was a workspace with only the launcher, and somebody has started a desktop in it: the launcher
 * takes its own background away, or one would not see what the desktop has */
void ws_deskcame(void)
{
    AESPD *p = ws_launcher();

    if (p && (ws_of(p) == ws))
        ws_launch(ws);
}


#if !CONF_WITH_LAYERS
/*
 * The mouse goes there, too: who goes on pushing at the edge of the screen gets to the neighbour,
 * and the pointer comes in at its other side.  At the edge the VDI has nothing to tell us, so
 * we see each movement before it does.  At the top one has to push more: the menus are there.
 */
#define PUSH        70              /* dots beyond the edge */
#define PUSH_TOP    160

static BOOL push_on;                /* WSO_PUSH */
static WORD enter_x = -1, enter_y;  /* where the pointer is to come in; -1: where it was */

#define FAR(n, by)  (((n) == (by)) || ((n) == -(by)))

/* where: dx (high word) and dy, one of them 0; from the mouse, or (dx or dy 2) an arrow key */
static void ws_pushed(LONG where)
{
    WORD dx = HIWORD(where), dy = LOWORD(where);
    BOOL key = FAR(dx, 2) || FAR(dy, 2);
    WSPACE *w = ws_neighbour(ws_front, dx, dy, key);

    if (!w || button || ws_front->ws_ctmown || (!key && (w->ws_vmode != ws_front->ws_vmode)))
        return;
    /* the mouse stays in its block: who only wants to get to the menus is not to find himself elsewhere */
    if (!key && (!ws_front->ws_set || (w->ws_set != ws_front->ws_set)))
        return;
    if (!key)
    {
        enter_x = dy ? xrat : (dx > 0) ? 2 : w->ws_width - 3;
        enter_y = dx ? yrat : (dy > 0) ? w->ws_rfull.g_y + 2 : w->ws_height - 3;
    }
    ws_show(w);
    enter_x = -1;
}

/* in the interrupt: what the mouse has sent */
BOOL ws_mouse(const signed char *packet);
BOOL ws_mouse(const signed char *packet)
{
    static WORD pushed, last;
    static LONG arrow;                  /* when there was one of the arrow keys */
    WORD dx = packet[1], dy = packet[2], x = 0, y = 0, by = 0;

    /*
     * The TOS makes movements of the mouse out of the arrow keys with Alternate, 8 dots at a time.  With
     * Control, too, they are for the map.  While the key is held it is only one step.
     * Not Kbshift(): in an interrupt the BIOS may be called only with savptr moved.  It overwrites the
     * registers of a call that it has interrupted, which then comes back with our stack: bombs.
     */
    if (ws_first.ws_next && gl_setting[AIS_HOTKEYS] && !ws_front->ws_vs.vs_tos && ((gsx_kstate() & 0x0c) == 0x0c)
     && ((!dx && FAR(dy, 8)) || (!dy && FAR(dx, 8))))
    {
        LONG now = *(volatile LONG *)0x4baL;        /* _hz_200 */

        if (now - arrow > 60)
            forkq(ws_pushed, MAKE_ULONG((UWORD)(dx / 4), (UWORD)(dy / 4)));
        arrow = now;
        return TRUE;                    /* the pointer stays */
    }
    if (push_on && !button && !ws_front->ws_vs.vs_tos)
    {
        if ((xrat <= 0) && (dx < 0))
            x = -1, by = -dx;
        else if ((xrat >= ws_front->ws_width - 1) && (dx > 0))
            x = 1, by = dx;
        else if ((yrat <= 0) && (dy < 0))
            y = -1, by = -dy;
        else if ((yrat >= ws_front->ws_height - 1) && (dy > 0))
            y = 1, by = dy;
    }
    if (3 * x + y != last)
        pushed = 0;
    last = 3 * x + y;
    if (!last)
        return FALSE;
    pushed += by;
    if (pushed >= ((y < 0) ? PUSH_TOP : PUSH))
    {
        pushed = 0;
        forkq(ws_pushed, MAKE_ULONG((UWORD)x, (UWORD)y));
    }

    return FALSE;
}

/*
 * On an STE the picture slides from one workspace to the other, as they lie on the
 * map.  Each stays as it is, with its own screen.
 * Both are copied into one twice as wide or as high, over which the shifter then moves;
 * its memory is needed only for that long.  Without it one just sees the other one, as before.
 */
#define STE_BASE(r) (*(volatile UBYTE *)(0xffff8200L + (r)))

extern BOOL gl_ste;

static void ste_base(LONG adr)
{
    STE_BASE(0x01) = adr >> 16;
    STE_BASE(0x03) = adr >> 8;
    STE_BASE(0x0d) = adr;           /* last: the others clear it */
}

static void slide_one(WSPACE *old, WSPACE *w, BOOL down, BOOL back)
{
    /* how fast, in 20ths of the way for each picture: 13 of them */
    static const UBYTE step[] = { 1, 1, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 0 };
    LONG mem, base, by, unit;
    char *a, *b, *to;
    WORD i, line;

    if (HAS_VIDEL || HAS_TT_SHIFTER || !gl_ste || (old->ws_vmode != w->ws_vmode)
     || old->ws_vs.vs_tos || w->ws_vs.vs_tos)
        return;
    line = muls(old->ws_width / 8, old->ws_nplanes);
    if (muls(line, old->ws_height) != 32000)
        return;
    mem = (LONG)dos_alloc_stram(2 * 32000L + 2);
    if (!mem)
        return;
    base = (mem + 1) & ~1L;

    a = (char *)(back ? w : old)->ws_vs.vs_base;    /* at the left or above */
    b = (char *)(back ? old : w)->ws_vs.vs_base;
    to = (char *)base;
    if (down)
    {
        memcpy(to, a, 32000);
        memcpy(to + 32000, b, 32000);
        unit = 32000 / 20;
    }
    else
    {
        for (i = old->ws_height; i > 0; i--, a += line, b += line)
        {
            memcpy(to, a, line);
            memcpy(to + line, b, line);
            to += 2 * line;
        }
        unit = line / 20;
    }
    by = back ? -unit : unit;
    if (back)
        base += 20 * unit;

    /* the address is for the next picture, but the rest of each line for this one */
    wait_vbl();
    ste_base(base);
    wait_vbl();
    if (!down)
        STE_BASE(0x0f) = line / 2;
    for (i = 0; step[i]; i++)
    {
        base += muls(by, step[i]);
        ste_base(base);
        wait_vbl();
        if ((i == 6) && !w->ws_newpal)
            hw_copy(w->ws_vs.vs_pal, HW_PALETTE);
    }
    ste_base(w->ws_vs.vs_base);
    wait_vbl();
    STE_BASE(0x0f) = 0;
    dos_free((void *)mem);
}


/*
 * From one corner to the opposite one: all four lie in memory as they are meant, 1 and 2 above, 3 and
 * 4 below them, and the picture goes over that in a straight line.  FALSE: not possible
 */
static BOOL slide_across(WSPACE *old, WSPACE *w)
{
    static const UBYTE step[] = { 1, 1, 1, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 0 };
    LONG mem, base, by;
    WORD i, k, line, from = old->ws_part, num = w->ws_part;

    if (HAS_VIDEL || HAS_TT_SHIFTER || !gl_ste || (old->ws_vmode != w->ws_vmode)
     || old->ws_vs.vs_tos || w->ws_vs.vs_tos)
        return FALSE;
    line = muls(old->ws_width / 8, old->ws_nplanes);
    if (muls(line, old->ws_height) != 32000)
        return FALSE;
    mem = (LONG)dos_alloc_stram(4 * 32000L + 2);
    if (!mem)
        return FALSE;
    base = (mem + 1) & ~1L;
    for (k = 0; k < 4; k++)
    {
        WSPACE *q = ws_partof(old, k);
        char *a = (q && (q->ws_vmode == w->ws_vmode) && !q->ws_vs.vs_tos) ? (char *)q->ws_vs.vs_base : NULL;
        char *to = (char *)base + ((k & 2) ? 2 * 32000L : 0) + ((k & 1) ? line : 0);

        for (i = old->ws_height; i > 0; i--, to += 2 * line)
        {
            if (a)
            {
                memcpy(to, a, line);
                a += line;
            }
            else                        /* nobody is there */
                bzero(to, line);
        }
    }
    by = ((num & 1) ? line / 20 : -(line / 20)) + ((num & 2) ? 2 * 32000L / 20 : -(2 * 32000L / 20));
    base += ((from & 1) ? line : 0) + ((from & 2) ? 2 * 32000L : 0);

    wait_vbl();
    ste_base(base);
    wait_vbl();
    STE_BASE(0x0f) = line / 2;
    for (i = 0; step[i]; i++)
    {
        base += by * step[i];
        ste_base(base);
        wait_vbl();
        if ((i == 6) && !w->ws_newpal)
            hw_copy(w->ws_vs.vs_pal, HW_PALETTE);
    }
    ste_base(w->ws_vs.vs_base);
    wait_vbl();
    STE_BASE(0x0f) = 0;
    dos_free((void *)mem);

    return TRUE;
}


/* the picture goes the way that they lie on the map.  In a block from corner to corner it goes straight
 * across, or if there is no memory for that sideways first, then up or down */
static void ws_slide(WSPACE *old, WSPACE *w)
{
    WORD from = old->ws_part, num = w->ws_part;

    if (!old->ws_set || (old->ws_set != w->ws_set))
        slide_one(old, w, TRUE, ws_round ? (ws_round < 0) : (ws_place(w) < ws_place(old)));
    else if ((from ^ num) != 3)
        slide_one(old, w, (from ^ num) == 2, ws_round ? (ws_round < 0) : (num < from));
    else if (!slide_across(old, w))
    {
        WSPACE *by = ws_partof(old, from ^ 1);

        if (by && (by->ws_vmode == old->ws_vmode) && !by->ws_vs.vs_tos)
        {
            slide_one(old, by, FALSE, by->ws_part < from);
            old = by;
        }
        slide_one(old, w, TRUE, num < from);
    }
}
#endif


#if CONF_WITH_LAYERS
BOOL ws_jump;                   /* the next ws_show() comes from a picture of it: nothing is to wait */
#endif

static WSPACE *want_ws;         /* the one to show, once the menu has been put away */

BOOL ws_show(WSPACE *w)
{
    WSPACE *old = ws_front, *mine = ws;
    WORD i, x, y;

    if (!w || (w == old))
        return w != NULL;
    if (button || gl_play || gl_recd)
        return FALSE;
    if (old->ws_ctmown && (old->ws_mowner == old->ws_ctlpd))
        return FALSE;               /* a menu; an alert is no reason */

    direct = TRUE;
    spr_vscreen(VS_BUSY, NULL);
    ws_use(old);
    get_palette(old);
    hw_copy(HW_PALETTE, old->ws_vs.vs_pal);

    /* the pointer goes: the VDI counts how often it is switched off */
    if (old->ws_vs.vs_tos)          /* maybe with Line-A, where we do not count */
    {
        old->ws_rawhide = M_HID_CT;
        memcpy(old->ws_rawform, M_FORM, sizeof(old->ws_rawform));
        if (M_HID_CT == 0)
            vdi(HIDE_CUR, 0, 0);
        else
            M_HID_CT = 1;
    }
    else
    {
        for (i = old->ws_nhide; i > 1; i--)
        {
            intin[0] = 1;
            vdi(SHOW_CUR, 0, 1);
        }
        if (old->ws_nhide == 0)
            vdi(HIDE_CUR, 0, 0);
    }
    old->ws_leftx = x = xrat;
    old->ws_lefty = y = yrat;

#if CONF_WITH_LAYERS
    lay_slide(old, w, ws_jump);
    ws_jump = FALSE;
#else
    ws_slide(old, w);
#endif
    ws_round = 0;
    lay_small(w, 1);                /* before the screen changes */
    ws_front = w;
    if (w->ws_set)
    {
        WSPACE *q;

        for (q = &ws_first; q; q = q->ws_next)
            if (q->ws_set == w->ws_set)
                q->ws_last = (q == w);
    }
    if (w->ws_theme != old->ws_theme)
        lay_theme(w->ws_theme ? w->ws_theme - 1 : gl_setting[AIS_THEME]);
    spr_vscreen(VS_FRONT, &w->ws_vs);
    ws_use(w);
    if ((w->ws_vmode != old->ws_vmode) || old->ws_vs.vs_tos)
    {
        /*
         * The shifter takes the address at the next picture, but the resolution and the
         * colours at once: so these come after the VBL, and no picture is half the old one.
         */
        BOOL its = w->ws_vs.vs_tos && w->ws_vs.vs_phys;     /* a screen of its program */

        if (!HAS_VIDEL)
            Setscreen(-1L, its ? w->ws_vs.vs_phys : w->ws_vs.vs_base, -1, 0);
        Vsync();                    /* not while the pointer is being drawn */
        set_mode((its && !HAS_VIDEL && !HAS_TT_SHIFTER) ? w->ws_vs.vs_hwrez : w->ws_vmode);
        if (!HAS_VIDEL)
            hw_copy(w->ws_vs.vs_pal, HW_PALETTE);
        if (old->ws_vs.vs_tos && !w->ws_vs.vs_tos && (w->ws_leftx || w->ws_lefty))
        {
            x = w->ws_leftx;        /* where it was: nobody has seen it since */
            y = w->ws_lefty;
        }
        else                        /* the same place; not rounded down into the menu bar */
        {
            x = (muls(x, gl_width) + gl_width / 2) / old->ws_width;
            y = (muls(y, gl_height) + gl_height / 2) / old->ws_height;
        }
        gsx_setmousexy(x, y);
        xrat = x;
        yrat = y;
    }
#if !CONF_WITH_LAYERS
    if (enter_x >= 0)
    {
        gsx_setmousexy(enter_x, enter_y);
        xrat = enter_x;
        yrat = enter_y;
    }
#endif
    if (w->ws_vs.vs_tos && w->ws_vs.vs_phys)
    {
        Setscreen(-1L, w->ws_vs.vs_phys, -1, 0);
        if (!HAS_VIDEL && !HAS_TT_SHIFTER)
            set_mode(w->ws_vs.vs_hwrez);
    }
    else
        Setscreen(-1L, w->ws_vs.vs_base, -1, 0);

    set_palette(w, w->ws_newpal ? NULL : old);
    Vsync();                        /* the BIOS sets some of them there */
    if (w->ws_newpal)               /* what the hardware had there is out of date */
        hw_copy(HW_PALETTE, w->ws_vs.vs_pal);
    else
        hw_copy(w->ws_vs.vs_pal, HW_PALETTE);
    w->ws_newpal = FALSE;
    memcpy(intin, &w->ws_mouse, sizeof(MFORM));
    vdi(SET_CUR_FORM, 0, sizeof(MFORM)/sizeof(WORD));
    i = w->ws_nhide;
    if (w->ws_vs.vs_tos && w->ws_vs.vs_phys)
    {
        memcpy(M_FORM, w->ws_rawform, sizeof(w->ws_rawform));
        i = w->ws_rawhide;
    }
    if (i == 0)
    {
        intin[0] = 1;
        vdi(SHOW_CUR, 0, 1);
    }
    for ( ; i > 1; i--)
        vdi(HIDE_CUR, 0, 0);
    direct = FALSE;

    lay_small(old, 0);
    lay_rear(w);
    want_ws = NULL;

#if !CONF_WITH_LAYERS
    if (w->ws_vs.vs_tos)
        push_unhook();
    else
        push_hook();
#endif
    /* the pointer may be over something else now */
    mchange(MAKE_ULONG(xrat, yrat));
#if CONF_WITH_LAYERS
    mn_places();
#endif
    ws_use(mine);
    ws_say(old, 0);
    ws_say(w, 1);

    if (!ws_opening)
        ws_launch(w);

    return TRUE;
}


/*
 * A program has ended.  If it had changed the resolution by itself, SpriNT has put
 * that back, and the screen is empty: draw everything.
 */
void ws_again(void)
{
    WSPACE *mine = ws;
    WORD i;

    if (!gl_sprint || (spr_vscreen(VS_DIRTY, NULL) <= 0))
        return;
    ws_use(ws_front);
    direct = TRUE;
    set_palette(ws_front, NULL);
    memcpy(intin, &ws->ws_mouse, sizeof(MFORM));
    vdi(SET_CUR_FORM, 0, sizeof(MFORM)/sizeof(WORD));
    gsx_setmousexy(xrat, yrat);
    intin[0] = 0;                   /* the VDI has begun again to count */
    vdi(SHOW_CUR, 0, 1);
    for (i = ws->ws_nhide; i > 0; i--)
        vdi(HIDE_CUR, 0, 0);
    direct = FALSE;
    wm_again();
    mn_again();
    ws_use(mine);
}


/* the one after the one that is shown */

/* the next workspace, where a block is one.  If there is no other its screens come one after the other */
static WSPACE *after_front(void)
{
    WSPACE *w = ws_row(ws_front, TRUE);
    WORD i;

    ws_round = !w;                      /* the first one comes after the last one: the picture goes on the same way */
    if (!w)
    {
        w = &ws_first;                  /* the one above all: number 1 is always there */
        if (ws_place(w) == ws_place(ws_front))
        {
            for (i = 1; ws_group(ws_front) && (i < 4); i++)
                if ((w = ws_partof(ws_front, (ws_front->ws_part + i) & 3)) != NULL)
                    return w;
            return ws_front;
        }
    }

    return ws_grouped(w);
}

BOOL ws_next(void)
{
    return ws_show(after_front());
}


/* TRUE if there was a click on the gadget while a menu is down */
BOOL ws_leaving(void)
{
    return want_ws != NULL;
}


/* the screen manager has done with a menu */
void ws_menudone(void)
{
    if (want_ws && ws_show(want_ws))    /* (else it has another chance when the button comes up) */
        want_ws = NULL;
}


/* show w, also if a menu is down: the screen manager gets a click, which closes that */
static void ws_go(WSPACE *w)
{
    WSPACE *old = ws_front;

    if (ws_show(w) || button || !w || !old->ws_ctmown)
        return;
    want_ws = w;
    post_button(old->ws_ctlpd, 1, 1);
    post_button(old->ws_ctlpd, 0, 0);
}


/* TRUE if the mouse is in the menu bar, where there is no title, and no menu is down */
static BOOL ws_onbar(void)
{
    WSPACE *w = ws_front;
    WORD title;

    if ((yrat >= w->ws_hbox) || w->ws_mndown)
        return FALSE;
    if (!w->ws_mntree)
        return TRUE;
    title = ob_find(w->ws_mntree, THEACTIVE, 1, xrat, yrat);

    return (title == NIL) || (title == THEACTIVE);
}


#if !CONF_WITH_LAYERS
static WORD tile_num;           /* ws_tiles(): 0: they are where they belong */
static WSPACE *tile_ws;
static void tile_chosen(WORD wh);
#endif


static BOOL long_press;         /* the button went down on the gadget or the bar, and is still down */
static BOOL long_taken;         /* that was for the deck */

#if CONF_WITH_LAYERS
static LONG long_since;

#define LONG_PRESS  70L         /* 200ths of a second */

/* SpriNTtoMac: the screen manager sees how long it takes.  FALSE: there is no deck now */
static BOOL long_begins(WSPACE *w)
{
    WORD msg[8];

    if (!lay_there() || !ws_first.ws_next || (!mac_mode(w->ws_vmode) && !w->ws_small) || w->ws_vs.vs_tos
     || (w->ws_small && !lay_small(w, 3)) || w->ws_ctlpd->p_qindex
     || (w->ws_spb.sy_tas && (w->ws_spb.sy_owner != w->ws_ctlpd)))
        return FALSE;
    long_press = TRUE;
    long_since = *(volatile LONG *)0x4baL;
    bzero(msg, sizeof(msg));
    msg[0] = MS_DECK;
    aq_post(w->ws_ctlpd, msg);

    return TRUE;
}

/* for the screen manager: TRUE if it was long, and then the button does nothing else */
BOOL ws_long(void)
{
    while (long_press)
    {
        if (*(volatile LONG *)0x4baL - long_since >= LONG_PRESS)
            return long_taken = TRUE;
        ev_timer(20L);
    }

    return FALSE;
}
#endif


/*
 * A mouse button, before anybody gets it: a click on the gadget in the corner
 * shows the next workspace.  While a dialog is open the menu's title does the
 * same, as the menu itself cannot be used then.  Returns TRUE if it was for us.
 *
 * On its way to the gadget the mouse is likely to pull down a menu.  Then the
 * screen manager has to put that away first: it gets the click, too.
 */
BOOL ws_button(WORD new)
{
    static BOOL ours;
    static BOOL held;               /* nobody else gets this click */
    WSPACE *w = ws_front;
    GRECT t;

    if (new == 0)
        long_press = FALSE;

    /*
     * SpriNTtoMac: a click on a workspace that is seen in a window brings that to the front
     */
    if (held)
    {
        if (new == 0)
        {
            held = FALSE;
            if (want_ws && (want_ws != w))
                ws_go(want_ws);
        }
        return TRUE;
    }
    if (new && !button && ws_first.ws_next)
    {
        LONG where = lay_behind();

        if (where)
        {
            held = TRUE;            /* ('button' does not know of this one) */
            ws_go(ws_nth((WORD)where));
            return TRUE;
        }
    }

    if (ours)
    {
        if (new == 0)               /* it comes up again */
        {
            ours = FALSE;
            rc_copy(&w->ws_mcycle, &t);
            if (w->ws_ocnt && w->ws_mtitle.g_w)
            {
                t.g_w += t.g_x - w->ws_mtitle.g_x;
                t.g_x = w->ws_mtitle.g_x;
            }
            if (!long_taken && inside(xrat, yrat, &t) && ws_first.ws_next)
                ws_go(after_front());
        }
        return TRUE;
    }

#if !CONF_WITH_LAYERS
    if (new && !button && tile_num && (tile_ws == w) && !w->ws_mndown && (yrat >= w->ws_rmenu.g_h))
    {
        WSPACE *mine = ws;

        held = TRUE;
        ws_use(w);
        tile_chosen(wm_find(xrat, yrat));
        ws_use(mine);
        return TRUE;
    }
#endif
    if (new && !button && !w->ws_mndown && w->ws_mplaces.g_w && inside(xrat, yrat, &w->ws_mplaces))
    {
        held = mn_placehit(xrat, yrat, new);    /* a small program's place in the bar */
        if (held)
            return TRUE;
    }
    if ((new != 1) || button || !w->ws_mcycle.g_w)
        return FALSE;
    want_ws = NULL;
    long_taken = FALSE;
    if (w->ws_msmall.g_w && inside(xrat, yrat, &w->ws_msmall))
    {
        lay_small(w, 2);
        held = !w->ws_mndown;       /* else the click puts the menu away */
        return held;
    }
    ours = inside(xrat, yrat, &w->ws_mcycle)
        || (w->ws_ocnt && w->ws_mtitle.g_w && inside(xrat, yrat, &w->ws_mtitle));
#if CONF_WITH_LAYERS
    /* held for a moment, here or on a free place of the bar: the deck */
    if ((ours || (ws_first.ws_next && !inside(xrat, yrat, &w->ws_mtitle) && ws_onbar())) && long_begins(w) && !ours)
        return held = TRUE;
#endif

    return ours;
}


/* the desktop of workspace w, or NULL */
AESPD *ws_desktop(WSPACE *w)
{
    AESPD *p;
    WORD i;

    for (i = 0; i < totpds; i++)
    {
        p = pd_index(i);
        if ((ws_of(p) == w) && (p->p_flags & AP_OPEN) && ((i == 0) || (p->p_mintpid >= 0))
            && (strncmp(p->p_name, "EMUDESK ", AP_NAMELEN) == 0))
            return p;
    }

    return NULL;
}


#if CONF_WITH_LAYERS
static AESPD *dock_app;                 /* the launcher, while it has a dock */
#endif

/* the program that shows the installed applications, or NULL: WSO_LAUNCHER */
AESPD *ws_launcher(void)
{
    AESPD *p;
    WORD i;

    for (i = 0; i < totpds; i++)
    {
        p = pd_index(i);
        if ((p->p_flags & AP_LAUNCH) && (p->p_flags & AP_OPEN) && ((i == 0) || (p->p_mintpid >= 0)))
            return p;
    }

    return NULL;
}


/* all free memory, not the largest piece */
LONG ws_freemem(void)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  #0x1f5,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #2,sp"
         : "=r"(retval)
         :
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    /* 2 GB or more are not an error: those are numbers just below 0 */
    return ((retval > 0) || (retval < -65536L)) ? retval : dos_avail_anyram();
}


#if CONF_WITH_LAYERS
/* the number behind a word of that file, or -1 */
static LONG behind(const char *s, const char *word)
{
    WORD len = strlen(word);
    LONG n = 0;

    for ( ; *s; s++)
        if (!strncmp(s, word, len))
        {
            for (s += len; *s == ' '; s++)
                ;
            for ( ; (*s >= '0') && (*s <= '9'); s++)
                n = n * 10 + (*s - '0');
            return n;
        }

    return -1;
}


BOOL ws_twomems(LONG *old, LONG *own)
{
    char buf[200];
    LONG len;
    WORD fd = (WORD)dos_open("U:\\KERN\\meminfo", 0);

    if (fd < 0)
        return FALSE;
    len = dos_read(fd, sizeof(buf) - 1, buf);
    dos_close(fd);
    if (len <= 0)
        return FALSE;
    buf[len] = '\0';
    *old = behind(buf, "MemFree:");
    *own = behind(buf, "NativeFree:");

    return (*old >= 0) && (*own >= 0);
}
#endif


#if !CONF_WITH_LAYERS
/* ---- all windows, side by side ----------------------------------------------- */

#define TILES   16

static struct
{
    WORD    handle;
    AESPD   *owner;
    GRECT   before;
} tile[TILES];


/* its owner puts it there, as if the user had dragged it */
static void tile_put(WORD wh, const GRECT *pt)
{
    AESPD *p = gl_win[wh].w_owner;
    GRECT t;

    w_getsize(WS_CURR, wh, &t);
    if ((t.g_w != pt->g_w) || (t.g_h != pt->g_h))
        ct_msgup(WM_SIZED, p, wh, pt->g_x, pt->g_y, pt->g_w, pt->g_h);
    if ((t.g_x != pt->g_x) || (t.g_y != pt->g_y))       /* (some only take the size from the other one) */
        ct_msgup(WM_MOVED, p, wh, pt->g_x, pt->g_y, pt->g_w, pt->g_h);
}


/*
 * As on SpriNTtoMac, but with the windows themselves: all of this workspace are made small
 * enough to see all of them.  The next click chooses one (ws_button()), Esc none; then all go
 * back to where they were (ws_untile()).  In the screen manager's process
 */
void ws_tiles(void)
{
    WORD wh, n = 0, cols = 1, rows, i;
    GRECT t, cell;

    if (tile_num)
    {
        ws_untile(NIL);
        return;
    }
    for (wh = ws->ws_tree[ROOT].ob_head; (wh != NIL) && (wh != ROOT) && (n < TILES); wh = ws->ws_tree[wh].ob_next)
    {
        if ((wh == DESKWH) || !gl_win[wh].w_owner || (gl_win[wh].w_flags & (VF_ICON | VF_HIDDEN)) || !(gl_win[wh].w_kind & MOVER))
            continue;
        tile[n].handle = wh;
        tile[n].owner = gl_win[wh].w_owner;
        w_getsize(WS_CURR, wh, &tile[n].before);
        n++;
    }
    if (n < 2)
        return;
    while (cols * cols < n)
        cols++;
    rows = (n + cols - 1) / cols;
    cell.g_w = (gl_rfull.g_w / cols) & ~15;
    cell.g_h = gl_rfull.g_h / rows;
    for (i = 0; i < n; i++)             /* the one on top comes first */
    {
        wh = tile[n-1-i].handle;
        rc_copy(&tile[n-1-i].before, &t);
        cell.g_x = gl_rfull.g_x + (i % cols) * cell.g_w;
        cell.g_y = gl_rfull.g_y + (i / cols) * cell.g_h;
        if (gl_win[wh].w_kind & SIZER)
        {
            t.g_w = min(t.g_w, cell.g_w - 4);
            t.g_h = min(t.g_h, cell.g_h - 2);
        }
        t.g_x = min(cell.g_x, max(gl_rfull.g_x + gl_rfull.g_w - t.g_w, 0));
        t.g_y = min(cell.g_y, max(gl_rfull.g_y + gl_rfull.g_h - t.g_h, gl_rfull.g_y));
        tile_put(wh, &t);
    }
    tile_ws = ws;
    tile_num = n;
}


/* back to where they were; wh was chosen: returns it if it is still there */
WORD ws_untile(WORD wh)
{
    WORD i, n = tile_num, found = NIL;

    tile_num = 0;
    for (i = 0; i < n; i++)
    {
        WINDOW *pwin = &gl_win[tile[i].handle];

        if (!(pwin->w_flags & VF_ISOPEN) || (pwin->w_owner != tile[i].owner))
            continue;                   /* it was closed meanwhile */
        tile_put(tile[i].handle, &tile[i].before);
        if (tile[i].handle == wh)
            found = wh;
    }

    return found;
}


/* the user has clicked at x, y, or pressed Esc: the screen manager puts them back */
static void tile_chosen(WORD wh)
{
    WORD msg[8];

    if (tile_ws->ws_ctlpd->p_qindex)
        return;
    bzero(msg, sizeof(msg));
    msg[0] = MS_TILES;
    msg[3] = wh;
    aq_post(tile_ws->ws_ctlpd, msg);
}


/* ---- Alternate-Tab ---------------------------------------------------------- */

#define TASKS   10

static WORD task_num, task_step = -1;   /* how many; how far down, or -1: no list is there */


/* one more, unless it is there already or has nothing to show */
static WORD task_add(AESPD **task, WORD n, AESPD *p)
{
    WORD i;

    if (!p || (n == TASKS) || (p->p_pid == 1) || (p->p_flags & (AP_FOLLOW | AP_LAUNCH)))
        return n;
    for (i = 0; i < n; i++)
        if (task[i] == p)
            return n;
    if (!p->p_mntree && (wm_highest(p) == NIL))
        return n;
    task[n] = p;
    return n + 1;
}


/*
 * Alternate-Tab, in the screen manager's process: the names of this workspace's
 * programs, the one in front first.  Tab goes on while Alternate is held, with Shift
 * back; Esc: none.  If Alternate is up already it is the last one before this,
 * without a list.  NULL: nothing was chosen
 */
AESPD *ws_tasks(void)
{
    static OBJECT box[TASKS + 1];
    static char name[TASKS][22];
    AESPD *task[TASKS], *p;
    WORD i, n, wh, at, wide = 0;
    OBJECT *obj;
    GRECT r;

    n = task_add(task, 0, gl_mnppd);
    for (wh = ws->ws_tree[ROOT].ob_tail; (wh != NIL) && (wh != ROOT); wh = i)
    {
        n = task_add(task, n, gl_win[wh].w_owner);
        for (i = ws->ws_tree[ROOT].ob_head; (i != NIL) && (i != ROOT) && (i != wh); i = ws->ws_tree[i].ob_next)
            if (ws->ws_tree[i].ob_next == wh)
                break;
        if (i == wh)
            break;
    }
    for (i = 0; i < totpds; i++)
    {
        p = pd_index(i);
        if (((i < gl_poolfirst) || (p->p_mintpid >= 0)) && (ws_of(p) == ws) && !(p->p_flags & AP_ACC))
            n = task_add(task, n, p);
    }
    if (n < 2)
        return NULL;
    if (!(kstate & K_ALT))
        return task[1];

    bzero(box, sizeof(box));
    for (i = 0; i < n; i++)
    {
        obj = &box[i + 1];
        app_name(task[i], name[i], sizeof(name[i]) - 2);
        wide = max(wide, (WORD)strlen(name[i]));
        obj->ob_next = (i + 1 < n) ? i + 2 : ROOT;
        obj->ob_head = obj->ob_tail = NIL;
        obj->ob_type = G_STRING;
        obj->ob_spec = (LONG)name[i];
        obj->ob_y = i * gl_hchar;
        obj->ob_height = gl_hchar;
    }
    box[n].ob_flags = LASTOB;
    box->ob_next = NIL;
    box->ob_head = 1;
    box->ob_tail = n;
    box->ob_type = G_BOX;
    box->ob_spec = 0x00FE1100L;         /* a frame of two dots outside, white */
    box->ob_width = (wide + 1) * gl_wchar;
    box->ob_height = n * gl_hchar;
    box->ob_x = (gl_width - box->ob_width) / 2;
    box->ob_y = (gl_height - box->ob_height) / 2;
    for (i = 1; i <= n; i++)
    {
        while (strlen(name[i-1]) <= wide)
            strcat(name[i-1], " ");
        box[i].ob_width = box->ob_width;
    }
    r_set(&r, box->ob_x - 3, box->ob_y - 3, box->ob_width + 6, box->ob_height + 6);

    task_num = n;
    task_step = at = 1;
    box[2].ob_state = SELECTED;
    gsx_sclip(&gl_rscreen);
    bb_save(&r);
    ob_draw(box, ROOT, MAX_DEPTH);
    while (kstate & K_ALT)
    {
        ev_timer(20L);
        i = task_step % n;
        if (i != at)
        {
            gsx_sclip(&gl_rscreen);
            ob_change(box, at + 1, NORMAL, TRUE);
            ob_change(box, i + 1, SELECTED, TRUE);
            at = i;
        }
    }
    task_step = -1;
    gsx_sclip(&gl_rscreen);
    bb_restore(&r);

    p = task[at];
    for (i = 0; at && (i < totpds); i++)    /* it may have ended meanwhile */
        if ((pd_index(i) == p) && (p->p_flags & AP_OPEN) && (ws_of(p) == ws))
            return p;

    return NULL;
}
#endif


/*
 * A key, with the state of the shift keys, before a program gets it:
 * Control-Alternate and a digit shows that workspace, with Tab the next one.
 * This works also while a dialog is open.
 */
BOOL ws_key(WORD key, WORD shift)
{
    WORD scan = (key >> 8) & 0xff;
    WSPACE *w = NULL;

#if CONF_WITH_LAYERS
    /* Alternate-Tab: another program of this one, on SpriNTtoMac */
    if ((scan == 0x0f) && ((shift & 0x0c) == 0x08) && gl_setting[AIS_HOTKEYS] && !ws_front->ws_vs.vs_tos && lay_there())
    {
        WORD msg[8];

        bzero(msg, sizeof(msg));
        msg[0] = MS_TASKS;
        if (!ws_front->ws_ctlpd->p_qindex)      /* the key repeats: once is enough */
            aq_post(ws_front->ws_ctlpd, msg);
        return TRUE;
    }
#endif
#if !CONF_WITH_LAYERS
    if (tile_num && (tile_ws == ws_front) && (scan == 0x01))
    {
        tile_chosen(NIL);
        return TRUE;
    }
    /* Alternate-Tab, a small one for the ST: ws_tasks() */
    if (task_step >= 0)
    {
        if (scan == 0x0f)
            task_step += (shift & 0x03) ? task_num - 1 : 1;
        else if (scan == 0x01)
            task_step = 0;          /* where it was */
        return TRUE;
    }
    if ((scan == 0x0f) && ((shift & 0x0c) == 0x08) && gl_setting[AIS_HOTKEYS] && !ws_front->ws_vs.vs_tos)
    {
        WORD msg[8];

        /* a dialog has the screen: it gets the key */
        if (ws_front->ws_spb.sy_tas || ws_front->ws_ctlpd->p_qindex)
            return FALSE;
        bzero(msg, sizeof(msg));
        msg[0] = MS_TASKS;
        aq_post(ws_front->ws_ctlpd, msg);
        return TRUE;
    }
#endif
    if (!ws_first.ws_next || ((shift & 0x0c) != 0x0c))
        return FALSE;
    if (!gl_setting[AIS_HOTKEYS] && !ws_front->ws_vs.vs_tos)    /* there it is the only way out */
        return FALSE;
    if (scan == 0x0f)
    {
        ws_next();
        return TRUE;
    }
    /* the arrow keys: these two come as keys (with Control they have other codes), the others as movements
     * of the mouse, see ws_mouse(); one step for as long as a key is held */
    if ((scan == 0x73) || (scan == 0x74) || (scan == 0x4b) || (scan == 0x4d) || (scan == 0x48) || (scan == 0x50))
    {
        static LONG arrow;
        LONG now = *(volatile LONG *)0x4baL;

        if (now - arrow > 60)
        {
            w = ws_neighbour(ws_front, ((scan == 0x73) || (scan == 0x4b)) ? -1 : ((scan == 0x74) || (scan == 0x4d)) ? 1 : 0,
                            (scan == 0x48) ? -1 : (scan == 0x50) ? 1 : 0, TRUE);
            if (w)
                ws_go(w);
        }
        arrow = now;
        return TRUE;
    }
    if ((scan >= 0x78) && (scan <= 0x80))                   /* with Alternate */
        scan -= 0x78 - 0x02;
    if ((scan >= 0x02) && (scan <= 0x0a))
    {
        scan -= 0x02 - 1;
        /* in a block 1 to 4 are its screens; else the number that a workspace has in the menu */
        if (ws_group(ws_front) && (scan <= 4))
            w = ws_partof(ws_front, scan - 1);
        if (!w)
        {
            for (w = &ws_first; w && ((ws_label(w) != scan) || (w->ws_num != ws_place(w))); w = w->ws_next)
                ;
            if (w)
                w = ws_grouped(w);
        }
    }
    if (!w)
        return FALSE;
    ws_go(w);

    return TRUE;
}


/* the same from a TOS workspace, where the program gets all keys: the kernel
 * has kept this one for us */
void ws_hotkey(void)
{
    LONG key;

    if (several && ws_front->ws_vs.vs_tos)
    {
        key = spr_vscreen(VS_KEY, NULL);
        if (key > 0)
            ws_key((WORD)key, 0x0c);
    }
}


/*
 * May the AES take keys out of the TOS's buffer?  In a TOS workspace the
 * program expects to find them there, unless it waits in the AES.
 */
BOOL ws_wantskeys(WSPACE *w)
{
    return !w->ws_vs.vs_tos || ((w->ws_mowner != w->ws_ctlpd) && (w->ws_mowner->p_stat & WAITIN));
}


/* ---- opening and closing: in the screen manager's process ------------------ */

static void swap(void *a, void *b, LONG bytes)
{
    UWORD *p = a, *q = b, h;

    for (bytes /= 2; bytes > 0; bytes--)
    {
        h = *p;
        *p++ = *q;
        *q++ = h;
    }
}


/*
 * Workspaces 2 and up have the AES's dialogs for themselves.  They are made
 * as those of the first one were, in run_accs_and_desktop(), from the original,
 * for the size of the characters here, and exchanged with those then.
 * Nobody uses them meanwhile (open_one() has looked).
 */
static void copy_rsc(EXTRA *e)
{
    WORD i;
    OBJECT *obj;
    char *text = e->e_text;

    memcpy(e->e_ted, rs_tedinfo, sizeof(e->e_ted));
    memcpy(e->e_obj, rs_obj, sizeof(e->e_obj));

    gem_rsc_init();             /* (empties the texts, too: they are filled in when used) */
    gem_rsc_fixit();
    for (i = 0; i < 3; i++)
        e->e_ws.ws_rsc[i] = rs_trees[i];
    rs_trees[DESKTOP][ROOT].ob_height = gl_rscreen.g_h;
    aes_background();
    fs_start();

    swap(e->e_ted, rs_tedinfo, sizeof(e->e_ted));
    swap(e->e_obj, rs_obj, sizeof(e->e_obj));
    for (i = 0; i < RS_NTED; i++)
    {
        e->e_ted[i].te_ptext = text;
        text += e->e_ted[i].te_txtlen;
    }
    for (i = 0; i < RS_NOBS; i++)
    {
        obj = &e->e_obj[i];
        switch (obj->ob_type & 0xff)
        {
        case G_TEXT:
        case G_BOXTEXT:
        case G_FTEXT:
        case G_FBOXTEXT:
            obj->ob_spec += (LONG)e->e_ted - (LONG)rs_tedinfo;
            break;
        }
    }
    for (i = 0; i < 3; i++)
        e->e_ws.ws_rsc[i] = e->e_obj + (rs_trees[i] - rs_obj);

    /* the lines and buttons of an alert are filled in where they are */
    obj = e->e_ws.ws_rsc[DIALERT];
    for (i = 0; i < MAX_LINENUM; i++)
        obj[MSGOFF+i].ob_spec = (LONG)e->e_msg[i];
    for (i = 0; i < MAX_BUTNUM; i++)
        obj[BUTOFF+i].ob_spec = (LONG)e->e_but[i];
}


/* what a workspace has, except for its screen manager */
static void free_one(WSPACE *w)
{
    if (w->ws_vwk)
    {
        ws_use(w);
        direct = TRUE;
        vdi(CLOSE_VWORKSTATION, 0, 0);
        direct = FALSE;
        ws_use(ws_front == w ? &ws_first : ws_front);
    }
    lay_nodrag(w);
    if (want_ws == w)
        want_ws = NULL;
    lay_small(w, -1);
    lay_end(w->ws_vs.vs_base);
    spr_vscreen(VS_FORGET, &w->ws_vs);
    if (!ws_first.ws_next)
    {
        several = FALSE;
        spr_vscreen(VS_FRONT, NULL);
        ws_watch = 1;
        dos_free(table);
        dos_free(map);
        dos_free(ws_first.ws_vs.vs_save);
        table = NULL;
        map = NULL;
        ws_first.ws_vs.vs_save = NULL;
    }

    if (w->ws_vs.vs_save)
        dos_free(w->ws_vs.vs_save);
    if (w->ws_bigbuf)
        dos_free(w->ws_bigbuf);
    if (w->ws_savebuf)
        dos_free(w->ws_savebuf);
    if (w->ws_palette)
        dos_free(w->ws_palette);
    if (w->ws_vs.vs_pal)
        dos_free(w->ws_vs.vs_pal);
    if (w->ws_mem)
        dos_free(w->ws_mem);
    dos_free(w->ws_win);            /* and what comes with it: wm_room() */
    dos_free(w);                    /* it is the start of an EXTRA */
}


static BOOL new_palette(WSPACE *w)
{
    WORD ncol = w->ws_vdi.ws_ncolors;

    if ((ncol < 2) || (ncol > 256))
        ncol = 256;
    w->ws_palette = dos_alloc_anyram(3L * sizeof(WORD) * ncol);
    if (!w->ws_palette)
        return FALSE;
    w->ws_ncolors = ncol;

    return TRUE;
}


/* a workstation of the VDI for the AES, in the resolution of the current workspace */
static BOOL open_vwk(void)
{
    WORD i;

    for (i = 0; i < 10; i++)
        intin[i] = 1;
    intin[10] = 2;
    gl_handle = ws_first.ws_handle;
    i_intout((WORD *)&gl_ws);
    i_ptsout((WORD *)&gl_ws + 45);
    vdi(OPEN_VWORKSTATION, 0, 11);
    i_intout(intout);
    i_ptsout(ptsout);
    gl_handle = contrl[6];
    ws->ws_vwk = gl_handle != 0;

    return gl_handle != 0;
}


/* returns its number, 0 if there is no memory; -1: try again later */
static WORD open_one(WORD mode)
{
    WSPACE *w, *last;
    EXTRA *e;
    AESPD *p, *me = rlr;
    WSPACE *mine = ws, *q;
    WORD i, n, dummy;
    MGREVB *evb;
    LONG textlen;
    WORD planes = 0;

    /* fewer planes than there are: on the ST in low and medium only */
    if (!HAS_VIDEL && !HAS_TT_SHIFTER)
    {
        planes = mode / WSO_PLANES;
        mode &= WSO_PLANES - 1;
        if ((planes < 0) || (mode > 1) || (planes >= ((mode == 0) ? 4 : 2)))
            planes = 0;
        if (planes > 2)
            planes = 2;
    }

    if (!ws_info(&dummy, &dummy, &dummy, &n) || !n)
        return 0;
    if (ws_first.ws_ocnt)
        return -1;                  /* a dialog may be using what we copy */
    if (button)
        return -1;                  /* no interrupt must be missed */

    if (!screen_size(mode))
        for (q = &ws_first; ; q = q->ws_next)
        {
            if (!q)
                return 0;
            if (q->ws_vmode == mode)
                break;
        }

    if (!ws_first.ws_vs.vs_pal)
        ws_first.ws_vs.vs_pal = dos_alloc_anyram(hw_size());
    if (!ws_first.ws_vs.vs_pal || (!ws_first.ws_palette && !new_palette(&ws_first)))
        return 0;

    for (i = 0, textlen = 0; i < RS_NTED; i++)
        textlen += rs_tedinfo[i].te_txtlen;

    e = dos_alloc_anyram(sizeof(EXTRA) + textlen);
    if (!e)
        return 0;
    bzero(e, sizeof(EXTRA));
    w = &e->e_ws;
    w->ws_vmode = mode;
    w->ws_planes = planes;
    w->ws_num = n;

    for (evb = mgr_evb; evb && (evb->num != n); evb = evb->next)
        ;
    if (!evb && (evb = dos_alloc_anyram(sizeof(MGREVB))) != NULL)
    {
        ev_init(evb->evb, EVBS_PER_PD);
        evb->num = n;
        evb->next = mgr_evb;
        mgr_evb = evb;
    }
    i = 0;
    if (screen_size(mode))
        w->ws_mem = (void *)screen_alloc(mode, screen_size(mode) + 256);
    else                            /* ST high: there is only one */
        w->ws_mem = dos_alloc_stram(32000L + 256);
    w->ws_vs.vs_pal = dos_alloc_anyram(hw_size());
    if (!evb || !w->ws_mem || !w->ws_vs.vs_pal || !wm_room(w))
    {
        if (w->ws_vs.vs_pal)
            dos_free(w->ws_vs.vs_pal);
        if (w->ws_mem)
            dos_free(w->ws_mem);
        dos_free(e);
        return 0;
    }
    w->ws_vs.vs_base = ((LONG)w->ws_mem + 255) & ~255L;

    /*
     * the kernel must know them all, and the TOS's variables be those of the
     * one that is shown, before learn()
     */
    direct = TRUE;
    if (!several)
    {
        ws = &ws_first;
        get_palette(&ws_first);
        spr_vscreen(VS_FRONT, &ws_first.ws_vs);
        several = TRUE;
    }
    ws_use(ws_front);
    get_palette(ws_front);
    hw_copy(HW_PALETTE, ws_front->ws_vs.vs_pal);

    if (!learn(w))
    {
        direct = FALSE;
        ws_use(mine);
        free_one(w);
        return 0;
    }
    if (w->ws_vmode != ws_front->ws_vmode)
    {
        set_palette(ws_front, NULL);    /* v_opnwk() has set its own */
        Vsync();
        hw_copy(ws_front->ws_vs.vs_pal, HW_PALETTE);
    }

    ws_use(w);
    ws_watch = 2;                   /* gemplane.c has to see all calls from now on */
    if (!open_vwk() || !new_palette(w))
    {
        direct = FALSE;
        ws_use(mine);
        free_one(w);
        return 0;
    }
    gsx_start();
    gsx_malloc();
    init_3d();
    wm_colours(ws_first.ws_tcol, ws_first.ws_bcol);
    copy_rsc(e);
    if (w->ws_ncolors <= ws_first.ws_ncolors)
    {
        /* the colours the user has chosen */
        BOOL sys = sys_known && ws_first.ws_mnppd && (ws_first.ws_mnppd != ws_desktop(&ws_first));

        memcpy(w->ws_palette, sys ? sys_palette : ws_first.ws_palette, 3L * sizeof(WORD) * w->ws_ncolors);
        if (w->ws_ncolors < ws_first.ws_ncolors)
            w->ws_newpal = TRUE;        /* the registers have another order: from the VDI when it is shown */
        else
        {
            memcpy(w->ws_vs.vs_pal, sys ? sys_hw : ws_first.ws_vs.vs_pal, hw_size());
            if (w->ws_planes)
                pl_palette(w, TRUE);
        }
    }
    else
    {
        get_palette(w);
        if (w->ws_planes)
            pl_palette(w, FALSE);
    }
    direct = FALSE;
    if (!w->ws_savebuf)
    {
        ws_use(mine);
        free_one(w);
        return 0;
    }

    /* its screen manager */
    p = &e->e_pd;
    p->p_uda = &e->e_uda;
    p->p_cda = &e->e_cda;
    p->p_uda->u_spsuper = &p->p_uda->u_supstk;
    p->p_qaddr = p->p_queue;
    p->p_msg.action = -1;
    p->p_mintpid = -1;
    p->p_wake = 1;
    p->p_ws = w;
    p->p_pid = 1;                   /* in_sm(); not in pd_index() */
    p_nameit(p, "SCRENMGR");
    psetup(p, ctlmgr);

    for (last = &ws_first; last->ws_next; last = last->ws_next)
        ;
    last->ws_next = w;
    ws_watch = 2;

    /* the same start as for the first one: gem_main(), wm_start() */
    ws_use(w);
    w->ws_mowner = w->ws_cowner = w->ws_ctlpd = p;
    w->ws_mouse = w->ws_prevmouse = *mouse_cursor[ARROW];
    rlr = p;                        /* who owns the desktop until there is one */
    w->ws_said = open_other;
    w->ws_nolayers = gl_setting[AIS_LAYERS] ? open_other : !open_other;
    wm_init();
    rlr = me;

    /* an empty screen: the menu bar, the line below it, the background */
    vdi(CLEAR_WORKSTATION, 0, 0);
    gsx_sclip(&gl_rfull);
    w_drawdesk(&gl_rfull);
    gsx_sclip(&gl_rscreen);
    gsx_attr(FALSE, MD_REPLACE, BLACK);
    gsx_cline(0, gl_hbox - 1, gl_width - 1, gl_hbox - 1);
    ws_use(mine);

    p->p_link = drl;
    drl = p;

    return n;
}


static void close_one(WSPACE *w)
{
    WSPACE *q, *mine = ws;
    AESPD *p = w->ws_ctlpd, *me = rlr;

    if (mine == w)
        mine = &ws_first;

    /* its screen manager: as ap_cleanup() */
    ws_use(w);
    mint_forget(p);
    rlr = me;
    ws_use(mine);

    for (q = &ws_first; q->ws_next != w; q = q->ws_next)
        ;
    q->ws_next = w->ws_next;
    free_one(w);
    ws_use(mine);
}


/*
 * Called by the dispatcher in the screen manager's process, when it has
 * nothing else to do.  Returns TRUE if an AES process may have become ready.
 */
BOOL ws_service(void)
{
    WSPACE *w, *next;
    MGREVB *evb, **link;
    WORD n;
    BOOL done = FALSE;

    if (want_open)
    {
        n = open_one(open_mode);
        if (n >= 0)
        {
            want_open = FALSE;
            opened = n;
            done = TRUE;
        }
    }

    if (want_clean)
    {
        want_clean = FALSE;
        for (w = ws_first.ws_next; w; w = next)
        {
            next = w->ws_next;
            if (!w->ws_used || w->ws_stays || ws_programs(w))
                continue;
            if ((w == ws_front) && !ws_show(w->ws_back && ws_nth(w->ws_back) ?
                                            ws_nth(w->ws_back) : &ws_first))
            {
                want_clean = TRUE;  /* a button is down: the next time */
                continue;
            }
            /*
             * the dispatcher runs on the stack of the process that waited
             * last.  If that is the one that goes, have the first one wait
             * again, and come back.
             */
            if (((char *)&next > (char *)w) && ((char *)&next < (char *)w + sizeof(EXTRA)))
            {
                want_clean = TRUE;
                if (!ws_first.ws_ctlpd->p_cda->c_iiowait)
                    continue;       /* it is busy: the next time (and not at once, for ever) */
                post_keybd(ws_first.ws_ctlpd->p_cda, 0x0000);
            }
            else
                close_one(w);
            done = TRUE;
        }
    }

    for (link = &mgr_evb; (evb = *link) != NULL; )
        if (!ws_nth(evb->num) && ev_remove(evb->evb, EVBS_PER_PD))
        {
            *link = evb->next;
            dos_free(evb);
        }
        else
            link = &evb->next;

    return done;
}


/*
 * the program that the AES itself has started (the desktop, or one that comes
 * before it) has ended.  What is cleaned up now is that of the first workspace,
 * even if the program had moved to another one
 */
void ws_home(AESPD *p)
{
    WSPACE *w;

    ws_fullgone(p);
    w = ws_of(p);

    p->p_ws = NULL;
    ws_use(&ws_first);
    ws_ended(w);
}


/*
 * WSO_FULL: a program with windows has the machine for itself for a while, in a
 * workspace of its own, which is like one with WSO_TOS.  Its windows and its menu
 * bar stay where they are.  This is after the end of the program ...
 */
void ws_fullgone(AESPD *p)
{
    WSPACE *w = p->p_ws;

    if (!p->p_home)
        return;
    p->p_ws = p->p_home;
    p->p_home = NULL;
    ws_ended(w);
}


/* ... and this when the current one has had enough */
void ws_fullend(void)
{
    WSPACE *home = rlr->p_home;
    WORD i;

    if (!home)
        return;
    spr_vscreen(VS_GIVE, NULL);     /* the system has the machine again */
    for (i = 0; (ws_front == ws_of(rlr)) && !ws_show(home) && (i < 100); i++)
        mint_nap();                 /* a mouse button is down */
    ws_fullgone(rlr);
    ws_use(home);
}


static WORD ws_open(WORD mode);

static WORD ws_full(WORD mode)
{
    WSPACE *w, *mine = ws;
    WORD n, i;

    if (rlr->p_home || mine->ws_vs.vs_tos)
        return 0;
    n = ws_open(mode);
    w = ws_nth(n);
    if (!n || !w)
        return 0;
    if (!vex_addr[0])
        find_vex();
    w->ws_vs.vs_tos = TRUE;
    w->ws_back = mine->ws_num;
    w->ws_used = TRUE;
    rlr->p_home = mine;
    rlr->p_ws = w;
    ws_use(w);
    for (i = 0; !ws_show(w) && (i < 200); i++)
        mint_nap();                 /* the click on the menu is not over yet */
    if (ws_front != w)
    {
        ws_fullgone(rlr);
        ws_use(mine);
        return 0;
    }
    fq();                           /* repeats of the key that it was started with */
    spr_vscreen(VS_TAKE, &w->ws_vs);

    return n;
}


/* TRUE if ws_service() has something to do */
BOOL ws_waiting(void)
{
    return want_open || want_clean;
}


/* a program of workspace w has ended: it may have been the last one */
void ws_ended(WSPACE *w)
{
    if (w == &ws_first)
        return;
    want_clean = TRUE;
    mint_wakesm();
}


/* ---- for programs: shel_write(SHW_WORKSPACE) --------------------------------- */

/*
 * Open a workspace and start a program in it, if that is asked for.  One
 * that nothing is started in goes when the next program ends.
 */
static WORD ws_open(WORD mode)
{
    static WORD busy;               /* one at a time: MiNT process id */
    WORD i;

    for (i = 0; busy && mint_alive(busy) && (i < 500); i++)
        mint_nap();
    if (busy && mint_alive(busy))
        return 0;
    busy = mint_getpid();
    opened = 0;
    open_mode = mode;
    want_open = TRUE;
    for (i = 0; want_open && (i < 1000); i++)
    {
        mint_wakesm();
        mint_nap();
    }
    want_open = FALSE;
    busy = 0;

    return opened;
}


/*
 * ask all programs of workspace w to end.  FALSE, and nothing happens, if
 * one has not said that it understands AP_TERM
 */
static BOOL ws_close(WSPACE *w)
{
    WORD i, pass;
    AESPD *p;

    if (!w || (w == &ws_first))
        return FALSE;

    if (w->ws_vs.vs_tos)            /* it knows nothing of AP_TERM */
    {
        for (i = gl_poolfirst; i < totpds; i++)
        {
            p = pd_index(i);
            if ((p->p_mintpid >= 0) && (ws_of(p) == w))
                mint_term(p->p_mintpid);
        }
        return TRUE;
    }

    for (pass = 0; pass < 2; pass++)
        for (i = gl_poolfirst; i < totpds; i++)
        {
            p = pd_index(i);
            if ((p->p_mintpid < 0) || (ws_of(p) != w) || !(p->p_flags & AP_OPEN) || (p->p_flags & AP_ACC))
                continue;
            if (pass == 0)
            {
                if (!(p->p_flags & AP_APTERM))
                    return FALSE;
            }
            else
                aq_term(p, AP_TERM);
        }

    /* an accessory that has come with its window goes home when that is closed */
    for (i = 0; i < totpds; i++)
    {
        WSPACE *mine = ws;
        WORD wh, msg[8];

        p = pd_index(i);
        if ((ws_of(p) != w) || !(p->p_flags & AP_FOLLOW))
            continue;
        ws_use(w);
        wh = wm_highest(p);
        ws_use(mine);
        if ((wh == NIL) && !(p->p_flags & AP_LAUNCH))
            continue;
        bzero(msg, sizeof(msg));
        msg[0] = (p->p_flags & AP_LAUNCH) ? MS_LEAVE : WM_CLOSED;
        msg[1] = rlr->p_pid;
        msg[3] = wh;
        msg[5] = w->ws_num;
        aq_post(p, msg);
    }
    w->ws_used = TRUE;
    w->ws_stays = FALSE;
    ws_ended(w);

    return TRUE;
}


/*
 * WSO_OPEN:  open one, start 'pcmd' with 'ptail' there (NULL: another
 *            desktop, "": nothing) and show it: returns its number.
 *            n is WSO_MODE + the resolution (as for Setscreen(), on the Falcon
 *            VsetMode()), on the ST + WSO_PLANES or twice that for 1 or 2 planes in low
 *            and 1 in medium, or 0: that of the caller.  + WSO_TOS: 'pcmd' has it
 *            for itself and does what it likes to the machine; it stands still
 *            while another one is shown
 * WSO_SHOW:  show number n
 * WSO_CLOSE: ask the programs of number n to end; it goes with the last one
 * WSO_MOVE:  the caller, who has no window open, goes to number n
 * WSO_FULL:  the caller has the machine for itself, in a workspace of its own with
 *            the resolution n - WSO_MODE, as with WSO_TOS: returns its number.
 *            n = 0: this is over, and the workspace it came from is shown again
 * WSO_FOLLOW: n = 1: the caller, an accessory, gets AC_OPEN also if it has a window
 *            in another workspace.  Word 5 of the message is the number of the
 *            one that it is called from
 */
/* the workspace with this name; small and capital letters are the same */
static WSPACE *named(const char *name, WORD mode)
{
    WSPACE *w;
    WORD i;

    for (w = &ws_first; w; w = w->ws_next)
    {
        if (!w->ws_name[0])
            continue;
        for (i = 0; w->ws_name[i] && (toupper(w->ws_name[i]) == toupper(name[i])); i++)
            ;
        if (!w->ws_name[i] && (!name[i] || (i == sizeof(w->ws_name) - 1))
         && (!(mode & WSO_MODE) || (w->ws_vmode == (mode & ~(WSO_MODE|WSO_TOS|WSO_OTHER)))))
            return w;
    }

    return NULL;
}


/* shel_write() of a program: after WSO_NEXT it is started in that workspace */
WORD ws_exec(WORD doex, WORD isgem, WORD isover, const char *pcmd, const char *ptail)
{
    WSPACE *w, *mine = ws;
    WORD ret, mode = doex & 0xff;

    w = (rlr->p_next && ((mode == SHW_NOEXEC) || (mode == SHW_EXEC))) ? ws_nth(rlr->p_next) : NULL;
    if (!w)
        return sh_write(doex, isgem, isover, pcmd, ptail);

    rlr->p_next = 0;
    rlr->p_ws = w;                      /* mint_launch() starts it where we are */
    ws_use(w);
    ret = sh_write(doex, isgem, isover, pcmd, ptail);
    rlr->p_ws = mine;
    ws_use(mine);
    if (ret > 0)
    {
        w->ws_used = TRUE;
        ws_show(w);
    }

    return ret;
}


/* the SpIDE version of a program, if there is one: WSO_BEST */
static WORD ws_best(char *path)
{
    char other[128], *file, *p;

    if (!gl_setting[AIS_SPIDE] || !path || (strlen(path) > sizeof(other) - 8))
        return 0;
    for (file = p = path; *p; p++)
        if (*p == '\\')
            file = p + 1;
    if (file == path)
        return 0;
    strlcpy(other, path, file - path + 1);
    strcat(other, "SPIDE\\");
    strcat(other, file);
    if (dos_chmod(other, F_GETMOD, 0) < 0)
    {
        /* TASKMAN.APP can be TASKMAN.PRG there, or the other way round */
        p = other + strlen(other) - 4;
        if ((strlen(file) < 5) || (*p != '.'))
            return 0;
        if ((strcmp(p, ".APP") == 0) || (strcmp(p, ".app") == 0))
            strcpy(p, ".PRG");
        else if ((strcmp(p, ".PRG") == 0) || (strcmp(p, ".prg") == 0))
            strcpy(p, ".APP");
        else
            return 0;
        if (dos_chmod(other, F_GETMOD, 0) < 0)
            return 0;
    }
    strcpy(path, other);

    return 1;
}


/*
 * Recent documents, from all programs: WSO_DOCUMENT.  0: path has been opened or written by
 * the caller, or by the program with this file name; 1 to 10: the n-th one, the last one first
 */
#define DOCUMENTS   10
#define LEN_DOC     128
#define LEN_DOCAPP  13

typedef struct
{
    char path[LEN_DOC];
    char app[LEN_DOCAPP + 1];
} DOCUMENT;

static char launch_group[16];

static WORD ws_document(WORD n, char *path, char *app)
{
    static DOCUMENT docs[DOCUMENTS];    /* not allocated: that would go with the first program that names one */
    DOCUMENT one;
    AESPD *p;
    WORD i, msg[8];

    if (!path || (n < 0) || (n > DOCUMENTS))
        return 0;
    if (n > 0)
    {
        if (!docs[n-1].path[0])
            return 0;
        strcpy(path, docs[n-1].path);
        if (app)
            strcpy(app, docs[n-1].app);
        return 1;
    }

    if ((path[0] == '\0') || (path[1] != ':') || (strlen(path) >= LEN_DOC))
        return 0;
    bzero(&one, sizeof(one));
    strcpy(one.path, path);
    if (app && *app)
        strlcpy(one.app, app, sizeof(one.app));
    else
    {
        memcpy(one.app, rlr->p_name, AP_NAMELEN);
        for (i = AP_NAMELEN - 1; (i >= 0) && (one.app[i] == ' '); i--)
            one.app[i] = '\0';
    }
    for (i = 0; (i < DOCUMENTS - 1) && strcmp(docs[i].path, path); i++)
        ;
    if ((i == 0) && !strcmp(docs[0].path, path))
        return 1;                       /* it is the last one already */
    memmove(docs + 1, docs, i * (LONG)sizeof(DOCUMENT));
    docs[0] = one;

    p = ws_launcher();
    if (p && (p != rlr))
    {
        bzero(msg, sizeof(msg));
        msg[0] = MS_RECENT;
        msg[1] = rlr->p_pid;
        aq_post(p, msg);
    }

    return 1;
}


#if CONF_WITH_LAYERS
/*
 * A workspace with an ST's screen: the one that it lies on is shown, but of that one sees only
 * the windows that are for all workspaces, like the launcher's dock.  A click beside them goes back
 */
BOOL ws_stage(WSPACE *w)
{
    WSPACE *b = w->ws_small ? ws_nth(w->ws_small) : NULL;

    if (!b || (w != ws_front) || !b->ws_layers || !lay_small(w, 6))
        return FALSE;

    return ws_show(b);
}
#endif


static WORD ws_command(const char *cmd, char *buf);

/* with or without a menu bar: WSO_BARE */
static void ws_setbare(AESPD *p)
{
    WORD top = p ? 0 : gl_hbox;

    ws->ws_bare = p;
    r_set(&gl_rfull, 0, top, gl_width, gl_height - top);
    r_set(&gl_rmenu, 0, 0, p ? 0 : gl_width, top);
    mn_bare();
    wm_deskarea();
}


WORD ws_write(WORD op, WORD n, const char *pcmd, const char *ptail)
{
    WSPACE *w, *mine = ws;
    WORD ret, before, i, msg[8];

    switch (op)
    {
    case WSO_OPEN:
        open_other = (n & WSO_OTHER) != 0;
        n &= ~WSO_OTHER;
        ret = n & WSO_TOS;
        if (ret && (!pcmd || !*pcmd))
            return 0;
        n = ws_open((n & WSO_MODE) ? (n & ~(WSO_MODE|WSO_TOS)) : ws->ws_vmode + ws->ws_planes * WSO_PLANES);
        w = ws_nth(n);
        if (!n || !w)
            return 0;
        if (rlr->p_small || !mac_mode(w->ws_vmode))
        {
            w->ws_full = !rlr->p_small;
            rlr->p_small = FALSE;
            w->ws_small = (ws->ws_small && !mac_mode(ws->ws_vmode)) ? ws->ws_small : ws->ws_num;
            if (!lay_there() || (w->ws_width >= ws_nth(w->ws_small)->ws_width) || !lay_small(w, 0))
                w->ws_small = 0;
            else if (pcmd && *pcmd)     /* its program is the title */
            {
                const char *s, *leaf;

                for (s = leaf = pcmd; *s; s++)
                    if ((*s == '\\') || (*s == ':'))
                        leaf = s + 1;
                strlcpy(w->ws_name, leaf, sizeof(w->ws_name));
            }
        }
        if (ret)
        {
            if (!vex_addr[0])
                find_vex();
            w->ws_vs.vs_tos = TRUE;
        }
        if (!pcmd)
            pcmd = sh_desktop;
        w->ws_own = (rlr != ws_launcher()) && (rlr != ws_desktop(mine)) && (pcmd != sh_desktop);
        /* at once, before its program is loaded: the user has clicked, and wants to see something */
        ws_opening = TRUE;
        for (i = 0; !ws_show(w) && (i < 200); i++)
            mint_nap();             /* the click or the menu that has started this is not over yet */
        ws_opening = FALSE;
        if (*pcmd)
        {
            rlr->p_ws = w;          /* mint_launch() starts it where we are */
            ws_use(w);
            ret = sh_write(SHW_EXEC, TRUE, 0, pcmd, ptail ? ptail : "");
            rlr->p_ws = mine;
            ws_use(mine);
            w->ws_used = TRUE;
            if (ret <= 0)
            {
                if (ws_front == w)
                    ws_show(mine);
                ws_ended(w);
                return 0;
            }
        }
#if CONF_WITH_LAYERS
        if (ws_front == w)              /* the dock is also beside a desktop */
#else
        if ((ws_front == w) && (pcmd != sh_desktop))
#endif
            ws_launch(w);
        return n;
    case WSO_SHOW:
        w = ws_nth(n);
        return (w && ws_show(w)) ? 1 : 0;
    case WSO_CLOSE:
        return ws_close(ws_nth(n)) ? 1 : 0;
    case WSO_FOLLOW:
        if (n)
            rlr->p_flags |= AP_FOLLOW;
        else
            rlr->p_flags &= ~AP_FOLLOW;
        return 1;
    case WSO_LAUNCHER:
        if (n == 4)                     /* it asks which group */
        {
            strcpy((char *)pcmd, launch_group);
            return 1;
        }
        if (n == 3)
        {
            AESPD *p = ws_launcher();

            if (!p)
                return 0;
            strlcpy(launch_group, pcmd ? pcmd : "", sizeof(launch_group));
            bzero(msg, sizeof(msg));
            msg[0] = AC_OPEN;
            msg[1] = rlr->p_pid;
            msg[5] = ws->ws_num;
            msg[6] = ws_desktop(ws) != NULL;
            msg[7] = launch_group[0] != '\0';
            return aq_post(p, msg);
        }
#if CONF_WITH_LAYERS
        if ((n >= 5) && (n <= 7))       /* its dock has the groups: 5: from now on, 6: no longer, 7: has it? */
        {
            if (n < 7)
                dock_app = (n == 5) ? rlr : NULL;
            return ws->ws_layers && dock_app && (ws_launcher() == dock_app);
        }
#endif
        rlr->p_flags &= ~AP_LAUNCH;
        if (n)
            rlr->p_flags |= AP_LAUNCH;
        if (n == 2)                     /* and this workspace is there without programs, too */
            ws->ws_stays = TRUE;
        return 1;
    case WSO_SETTING:
        ret = (n >> 8) & 0xff;
        if (ret >= AIS_COUNT)
            return 0;
        before = gl_setting[ret];
        if ((ret == AIS_MENUS) || (ret == AIS_BOXES) || (ret == AIS_WINDOWS) || (ret == AIS_DESK) || (ret == AIS_BACKDROP))
        {
            if (((n & 0xff) >= 10) && ((n & 0xff) <= 100))
                gl_setting[ret] = n & 0xff;
#if CONF_WITH_LAYERS
            if ((ret == AIS_BACKDROP) && (gl_setting[ret] != before))
                w_drawdesk(&gl_rfull);
#endif
        }
        else if ((n & 0xff) <= ((ret == AIS_THEME) ? 9 : (ret == AIS_LETTERS) ? 2 : 1))
        {
            gl_setting[ret] = n & 0xff;
            if (ret == AIS_LAYERS)
                for (w = &ws_first; w; w = w->ws_next)
                {
                    if (w->ws_said || w->ws_vs.vs_tos)
                        continue;
                    ws_use(w);
                    if (!wm_layers(gl_setting[AIS_LAYERS]))
                        w->ws_nolayers = !gl_setting[AIS_LAYERS];
                    ws_use(mine);
                }
            if (ret == AIS_THEME)
                lay_theme(ws_front->ws_theme ? ws_front->ws_theme - 1 : n & 0xff);
            if (ret == AIS_LETTERS)
                lay_letters(n & 0xff);
            if ((ret == AIS_GADGETS) || (ret == AIS_THEME) || (ret == AIS_LETTERS))
                for (w = &ws_first; w; w = w->ws_next)
                {
                    if (w->ws_vs.vs_tos)
                        continue;
                    ws_use(w);
                    lay_sync();
                    wm_resized(NIL);
                    wm_borders();
                    if ((ret != AIS_GADGETS) && (gl_setting[ret] != before))
                    {
                        wm_allagain();  /* the icons have other colours, or all text is another */
                        mn_again();
                    }
                    ws_use(mine);
                }
        }
        if (((ret == AIS_THEME) || (ret == AIS_WINDOWS) || (ret == AIS_DESK)) && (gl_setting[ret] != before))
        {
            bzero(msg, sizeof(msg));
            msg[0] = MS_THEME;
            sh_tellall(msg, NULL);
        }
        /* a program asks how it shall look: as its workspace */
        return 0x100 | (((ret == AIS_THEME) && ((n & 0xff) == 0xff)) ? ws_look() : gl_setting[ret]);
    case WSO_PICTURE:
        return 1;
    case WSO_COMMAND:
        return ws_command(pcmd, (char *)ptail);
    case WSO_THEME:
        if (n == 0xfe)
            return 0x100 | gl_setting[AIS_THEME];
        if ((n >= 0) && (n <= 10) && (n != ws->ws_theme))
        {
            before = ws_look();
            ws->ws_theme = n;
            if (ws_look() != before)
            {
                if (ws_shown())
                    lay_theme(ws_look());
                lay_sync();
                wm_resized(NIL);
                wm_borders();
                wm_allagain();
                mn_again();
                bzero(msg, sizeof(msg));
                msg[0] = MS_THEME;
                sh_tellall(msg, NULL);
            }
        }
        return 0x100 | ws->ws_theme;
#if !CONF_WITH_LAYERS
    case WSO_PUSH:
        ret = 0x100 | push_on;
        if ((n & 0xff) != 0xff)
            push_on = (n != 0);
        return ret;
#endif
    case WSO_BARE:
        if (n ? (ws->ws_bare != NULL) : (ws->ws_bare != rlr))
            return ws->ws_bare == rlr;
        ws_setbare(n ? rlr : NULL);
        return 1;
#if CONF_WITH_LAYERS
    case WSO_STAGE:
        w = ws->ws_layers ? ws_nth(lay_staged()) : NULL;
        if (!w)
            return 0;
        if (n)
            ws_show(w);
        return w->ws_num;
    case WSO_VIEW:
        {
            WSPACE *to = NULL;
            AESPD *p;

            if (!pcmd || !ws->ws_layers || !lay_spread(TRUE, NULL, (const GRECT *)pcmd, &to, &p, &ret) || !to)
                return 0;
            ws_jump = TRUE;
            ws_show(to);
            ws_jump = FALSE;
            return to->ws_num;
        }
    case WSO_WALL:                      /* also for one that is not open yet */
        {
        char *wall;

        ret = (n & 0x3fff) ? (n & 0x3fff) : ws->ws_num;
        wall = wall_of(ret);
        if (!pcmd || !wall)
            return 0;
        if (!(n & 0x4000))
            strcpy((char *)pcmd, wall);
        else if (strcmp(wall, pcmd))
        {
            strlcpy(wall, pcmd, LEN_WALL);
            bzero(msg, sizeof(msg));
            msg[0] = MS_PICTURE;
            msg[1] = from_whom();
            msg[5] = ret;
            w = ws_nth(ret);
            if (w && ws_desktop(w))
                aq_post(ws_desktop(w), msg);
            if (ws_launcher())
                aq_post(ws_launcher(), msg);
        }
        return 0x4000 | ret;
        }
#endif
    case WSO_NAME:
        w = n ? ws_nth(n) : ws;
        if (!w || !pcmd)
            return 0;
        strlcpy(w->ws_name, pcmd, sizeof(w->ws_name));
        ws_use(w);
        mn_again();
        ws_use(mine);
        return 1;
    case WSO_GROUP:
        for (ret = 1; ret < MAX_WS; ret++)          /* a number that nobody has */
        {
            for (w = &ws_first; w && (w->ws_set != ret); w = w->ws_next)
                ;
            if (!w)
                break;
        }
        for (before = 0, i = 0; before < (n ? 16 : 4); before++)
        {
            w = ws_nth(n ? before + 1 : ptail ? ((const WORD *)ptail)[before] : 0);
            if (!w || (n && !((n >> before) & 1)) || (i > 3))
                continue;
            w->ws_last = (i == 0);
            w->ws_set = ret;
            w->ws_part = i++;
            strlcpy(w->ws_name, pcmd ? pcmd : "", sizeof(w->ws_name));
        }
        for (w = &ws_first; w; w = w->ws_next)
        {
            ws_use(w);
            mn_again();
        }
        ws_use(mine);
        return i;
    case WSO_FINE:
        rlr->p_coarse = !n;
        return 1;
    case WSO_SMALL:
        rlr->p_small = n && lay_can();
        return rlr->p_small;
    case WSO_SVG:
#if CONF_WITH_LAYERS
        if (lay_can())
        {
            rlr->p_svg = (LONG *)pcmd;
            rlr->p_svgs = pcmd ? n : 0;
            return 1;
        }
#endif
        return 0;
    case WSO_BEST:
        return ws_best((char *)pcmd);
    case WSO_DOCUMENT:
        return ws_document(n, (char *)pcmd, (char *)ptail);
    case WSO_PLACE:
        return mn_place(n, (const ULONG *)pcmd);
    case WSO_FIND:
        w = pcmd ? named(pcmd, n) : NULL;
        return w ? w->ws_num : 0;
    case WSO_NEXT:
        w = ws_nth(n);
        if (!w || w->ws_vs.vs_tos)
            return 0;
        /*
         * if a desktop is being started there, first that one: else it would be
         * in front of the program.  It is there when it has a menu bar.
         */
        if (!w->ws_mntree && w->ws_used)
            for (ret = 0; (ret < 100) && (w = ws_nth(n)) && !w->ws_mntree; ret++)
                ev_timer(50L);
        rlr->p_next = n;
        return ws_nth(n) != NULL;
    case WSO_LAYERS:
        w = (n >> 8) ? ws_nth(n >> 8) : ws;
        if (!w || w->ws_vs.vs_tos)
            return 0;
        ws_use(w);
        ret = lay_can();
        if (ret && ((n & 0xff) <= 1))
        {
            ret = wm_layers(n & 1);
            if (ret)
                w->ws_said = TRUE;
        }
        if (ret)
            ret = 0x100 | (w->ws_layers != 0);
        ws_use(mine);
        return ret;
    case WSO_FULL:
        if (n)
            return ws_full(n & ~(WSO_MODE|WSO_TOS));
        if (!rlr->p_home)
            return 0;
        ws_fullend();
        return 1;
    case WSO_MOVE:
        /* not with windows or a menu bar: they are part of the old one */
        w = ws_nth(n);
        if (!w || (wm_highest(rlr) != NIL) || rlr->p_mntree)
            return 0;
        if (w == ws)
            return 1;
        rlr->p_ws = w;
        ws_use(w);
        w->ws_used = TRUE;
        ws_ended(mine);
        return 1;
    }

    return 0;
}


#if CONF_WITH_LAYERS
/*
 * A window's number is unique in all workspaces with layers, so that a program can go to
 * another one with its windows
 */
BOOL ws_wintaken(WORD wh)
{
    WSPACE *w;

    if (!ws->ws_layers)
        return FALSE;
    for (w = &ws_first; w; w = w->ws_next)
        if ((w != ws) && w->ws_layers && (wh < w->ws_nwin) && (w->ws_win[wh].w_flags & VF_INUSE))
            return TRUE;

    return FALSE;
}


/* can p go to w?  Its VDI workstation must fit, and its numbers be free there */
static BOOL can_travel(AESPD *p, WSPACE *w)
{
    WSPACE *old = ws_of(p);
    WORD i;

    if (!w || (w == old) || !w->ws_layers || !old->ws_layers || w->ws_vs.vs_tos || old->ws_vs.vs_tos || p->p_home
     || (w->ws_nplanes != old->ws_nplanes) || (w->ws_hchar != old->ws_hchar) || (w->ws_nwin != old->ws_nwin)
     || (p->p_mintpid < 0) || (p->p_flags & (AP_FOLLOW | AP_LAUNCH)))
        return FALSE;
    for (i = 1; i < old->ws_nwin; i++)
        if ((old->ws_win[i].w_flags & VF_INUSE) && (old->ws_win[i].w_owner == p) && (w->ws_win[i].w_flags & VF_INUSE))
            return FALSE;

    return TRUE;
}


/*
 * The current program goes where the user has sent it (p_goto), with its windows and its
 * menu bar.  It does that itself, at the beginning of its next call; it does not notice it,
 * but for the redraws and maybe another look.
 */
void ws_travel(void)
{
    WSPACE *w = rlr->p_goto, *old = ws;
    OBJECT *tree = rlr->p_mntree;
    struct { WINDOW win; GRECT at; WORD wh; BOOL open; } *list;
    WORD n = 0, i, k, msg[8];

    if (gl_ndlg || (wind_spb.sy_owner == rlr) || ml_ocnt)      /* not now */
        return;
    rlr->p_goto = NULL;
    if (!can_travel(rlr, w))
        return;
    for (i = 1; i < gl_nwin; i++)
        if ((gl_win[i].w_flags & VF_INUSE) && (gl_win[i].w_owner == rlr))
            n++;
    list = dos_alloc_anyram((n + 1L) * sizeof(*list));
    if (!list)
        return;

    /* the lowest first, then those that are not open */
    n = 0;
    for (i = gl_wtree[ROOT].ob_head; (i != NIL) && (i != ROOT); i = gl_wtree[i].ob_next)
        if (gl_win[i].w_owner == rlr)
            list[n++].wh = i;
    for (i = 1; i < gl_nwin; i++)
        if ((gl_win[i].w_flags & VF_INUSE) && (gl_win[i].w_owner == rlr))
        {
            for (k = 0; (k < n) && (list[k].wh != i); k++)
                ;
            if (k == n)
                list[n++].wh = i;
        }
    for (k = 0; k < n; k++)
    {
        i = list[k].wh;
        list[k].open = (gl_win[i].w_flags & (VF_ISOPEN | VF_HIDDEN)) != 0;
        if (gl_win[i].w_flags & VF_ICON)
            wm_uniconify(i, NULL);
        list[k].win = gl_win[i];
        w_getsize(WS_CURR, i, &list[k].at);
    }
    for (k = n - 1; k >= 0; k--)
        wm_delete(list[k].wh);
    if (tree)
        mn_bar(NULL, FALSE);

    rlr->p_ws = w;
    ws_use(w);
    w->ws_used = TRUE;
    if (tree)
        mn_bar(tree, TRUE);
    for (k = 0; k < n; k++)
        wm_arrive(list[k].wh, &list[k].win, list[k].open ? &list[k].at : NULL);
    dos_free(list);
    bzero(msg, sizeof(msg));
    msg[0] = MS_THEME;                  /* that may be another one here */
    aq_post(rlr, msg);
    ws_ended(old);
}
#endif


/* ---- commands for scripts -------------------------------------------------
 *
 * The AES has a port for STREX, AES.1, so that scripts can use and test programs
 * that have none: ADDRESS 'AES.1'; 'MENU File Open'.  The messages are those of
 * STREX's SDK (rexxst.h, MIT licence).  There is no process behind the port:
 * the command is executed at once, on the caller's account, when its message is
 * written.  So it works while a dialog is open, too.
 *
 * The commands are for the workspace that is shown.  They do what the user would
 * have done: the program gets the same message, or the same click.
 */
#define RXS_FIRST       0x5258
#define RXS_LOOKUP      0x525c
#define RXS_PORT        0x525d
#define RXS_COMMAND     0x525e
#define RXS_REPLY       0x525f
#define RXS_FREE        0x5260
#define RXS_MAGIC       0x5258534dL
#define RXS_WANTRES     1

#define RC_OK           0
#define RC_WARN         5               /* not possible now */
#define RC_ERROR        10              /* there is no such thing */
#define RC_FATAL        20              /* unknown command */

typedef struct
{
    LONG    magic;
    WORD    version;
    WORD    flags;
    WORD    client;
    WORD    pad;
    LONG    rc;
    char    *result;
    LONG    reslen;
    LONG    cmdlen;
    char    cmd[2];
} RXSMSG;

#define RES_SIZE        6000            /* a result is not longer than this */
#define MAX_ARG         6
#define LEN_ARG         64


static SPB script_spb;                  /* one command at a time */
static char *res, *resend, *resbuf;              /* where the result is written */

static void put(const char *s)
{
    while (*s && (res < resend))
        *res++ = *s++;
    *res = '\0';
}

static void put_num(WORD n, char after)
{
    char buf[10];

    sprintf(buf, "%d%c", n, after);
    put(buf);
}

static void put_rect(const GRECT *pt)
{
    put_num(pt->g_x, ' ');
    put_num(pt->g_y, ' ');
    put_num(pt->g_w, ' ');
    put_num(pt->g_h, ' ');
}

/* a text without the blanks around it, on one line */
static void put_text(const char *s)
{
    char *start, one[2];

    while (*s == ' ')
        s++;
    start = res;
    one[1] = '\0';
    for ( ; *s; s++)
    {
        one[0] = ((UBYTE)*s < ' ') ? ' ' : *s;
        put(one);
    }
    while ((res > start) && (res[-1] == ' '))
        res--;
    *res = '\0';
}

static void put_line(void)
{
    put("\n");
}


/* split it into words; one in quotes may have blanks */
static WORD split(const char *s, char arg[MAX_ARG][LEN_ARG])
{
    WORD n, i;
    char q;

    for (n = 0; n < MAX_ARG; n++)
    {
        while (*s == ' ')
            s++;
        if (!*s)
            break;
        q = ' ';
        if ((*s == '"') || (*s == '\''))
            q = *s++;
        for (i = 0; *s && (*s != q); s++)
            if (i < LEN_ARG - 1)
                arg[n][i++] = *s;
        arg[n][i] = '\0';
        if (*s)
            s++;
    }

    return n;
}

static WORD number(const char *s)
{
    WORD n = 0;
    BOOL neg = (*s == '-');

    if (neg)
        s++;
    if (!*s)
        return -32767;
    for ( ; *s; s++)
    {
        if ((*s < '0') || (*s > '9'))
            return -32767;
        n = n * 10 + (*s - '0');
    }

    return neg ? -n : n;
}

static BOOL is(const char *a, const char *b)
{
    for ( ; *a && (toupper(*a) == toupper(*b)); a++, b++)
        ;

    return !*a && !*b;
}

/* 2: it is that text; 1: it starts with it, as "Open" for "Open...  ^O" */
static WORD like(const char *text, const char *arg)
{
    if (!*arg)
        return 0;
    while (*text == ' ')
        text++;
    for ( ; *arg; arg++, text++)
        if (toupper(*text) != toupper(*arg))
            return 0;
    if (!*text || (*text == '.'))
        return 2;
    if ((text[0] == ' ') && (!text[1] || (text[1] == ' ')))
        return 2;

    return 1;
}


/* the name of a program is 8 characters without an end */
static BOOL is_app(AESPD *p, const char *arg)
{
    char name[AP_NAMELEN+1];

    memcpy(name, p->p_name, AP_NAMELEN);
    name[AP_NAMELEN] = '\0';

    return like(name, arg) == 2;
}


static const char *ob_text(OBJECT *tree, WORD obj)
{
    OBJECT *o = tree + obj;
    LONG spec = o->ob_spec;

    if (o->ob_flags & INDIRECT)
        spec = *(LONG *)spec;
    switch (o->ob_type & 0xff)
    {
    case G_BUTTON:
    case G_STRING:
    case G_TITLE:
        return (const char *)spec;
    case G_TEXT:
    case G_BOXTEXT:
    case G_FTEXT:
    case G_FBOXTEXT:
        return ((TEDINFO *)spec)->te_ptext;
    }

    return NULL;
}


/* the state of an object: D disabled, C checked, S selected, or - */
static void put_state(UWORD state)
{
    put((state & DISABLED) ? "D " : (state & CHECKED) ? "C " : (state & SELECTED) ? "S " : "- ");
}


/* make p the active program, as in the Desk menu */
static LONG to_front(AESPD *p)
{
    WORD wh, msg[8];

    if (ws_of(p) != ws)
    {
        ws_show(ws_of(p));
        ws_use(ws_of(p));
    }
    if (!p->p_mntree)
        return RC_WARN;
    wm_update(BEG_UPDATE);
    mn_switchto(p);
    fm_front(p, FALSE);
    wh = wm_highest(p);
    if (wh == NIL)
        wm_sleep();
    wm_update(END_UPDATE);
    if ((wh != NIL) && !fm_waits(p))
    {
        bzero(msg, sizeof(msg));
        msg[0] = WM_TOPPED;
        msg[1] = rlr->p_pid;
        msg[3] = wh;
        aq_post(p, msg);
    }

    return RC_OK;
}


/* MENU: a list of all, or choose one: title, item (numbers or texts) */
static LONG do_menu(WORD argc, char arg[MAX_ARG][LEN_ARG])
{
    OBJECT *tree = mn_shown();
    WORD title, box, item, n, best = 0, btitle = 0, bitem = 0;
    WORD msg[8];
    const char *text;

    if (!tree || !gl_mnppd)
        return RC_WARN;

    box = tree[THESCREEN].ob_tail;      /* the boxes with the items */
    box = tree[box].ob_head;
    for (title = tree[THEACTIVE].ob_head; (title != THEACTIVE) && (title != NIL);
         title = tree[title].ob_next, box = tree[box].ob_next)
    {
        text = ob_text(tree, title);
        if (argc > 1)
        {
            if ((number(arg[1]) != title) && (!text || !like(text, arg[1])))
                continue;
        }
        for (item = tree[box].ob_head; (item != box) && (item != NIL); item = tree[item].ob_next)
        {
            if (argc < 3)
            {
                put_num(title, ' ');
                put_num(item, ' ');
                put_state(tree[item].ob_state);
                if (text)
                    put_text(text);
                put("|");
                if (ob_text(tree, item))
                    put_text(ob_text(tree, item));
                put_line();
                continue;
            }
            n = (number(arg[2]) == item) ? 3 : ob_text(tree, item) ? like(ob_text(tree, item), arg[2]) : 0;
            if (n > best)
            {
                best = n;
                btitle = title;
                bitem = item;
            }
        }
    }
    if (argc < 3)
        return (res == resbuf) ? RC_ERROR : RC_OK;
    if (!best)
        return RC_ERROR;
    if ((tree[bitem].ob_state & DISABLED) || (tree[btitle].ob_state & DISABLED))
        return RC_WARN;

    if ((btitle == THEDESK) && (bitem >= mn_dafirst()))
    {
        /* a program or an accessory */
        AESPD *owner;
        BOOL isapp;

        n = bitem - mn_dafirst();
        owner = mn_deskapp(&n, &isapp);
        if (isapp)
            return owner ? to_front(owner) : RC_WARN;
        mn_getownid(&owner, &n, n);
        if (ws_of(owner) != ws)
        {
            /* as in hctl_rect() */
            WSPACE *mine = ws;

            ws = ws_of(owner);
            if (wm_highest(owner) == NIL)
                owner->p_ws = mine;
            ws = mine;
        }
        bzero(msg, sizeof(msg));
        msg[0] = AC_OPEN;
        msg[1] = rlr->p_pid;
        msg[3] = btitle;
        msg[4] = n;
        if (owner->p_flags & AP_FOLLOW)
        {
            msg[5] = ws->ws_num;
            msg[6] = ws_desktop(ws) != NULL;
        }
        return aq_post(owner, msg) ? RC_OK : RC_WARN;
    }

    if (fm_waits(gl_mnppd))
        return RC_WARN;
    if (tree == ws->ws_bar)                 /* ours, for a program without one: it only has Quit */
    {
        if (!(gl_mnppd->p_flags & AP_APTERM))
            return RC_WARN;
        aq_term(gl_mnppd, AP_TERM);
        return RC_OK;
    }

    wm_update(BEG_UPDATE);
    do_chg(tree, btitle, SELECTED, TRUE, TRUE, TRUE);
    wm_update(END_UPDATE);
    msg[0] = MN_SELECTED;
    msg[1] = rlr->p_pid;
    msg[2] = 0;
    msg[3] = btitle;
    msg[4] = bitem;
    msg[5] = HIWORD((LONG)tree);
    msg[6] = LOWORD((LONG)tree);
    msg[7] = get_par(tree, bitem);

    return aq_post(gl_mnppd, msg) ? RC_OK : RC_WARN;
}


/* a click as if the user had done it */
static void click(WORD x, WORD y)
{
    gsx_setmousexy(x, y);
    forkq_safe(mchange, MAKE_ULONG(x, y));
    forkq_safe(bchange, MAKE_ULONG(1, 1));
    dsptch();
    forkq_safe(bchange, MAKE_ULONG(0, 1));
    dsptch();
}


/* DIALOG: what is in the one on top; PRESS: click on something in it */
static LONG do_dialog(WORD argc, char arg[MAX_ARG][LEN_ARG], BOOL press)
{
    DLG *d = NULL;
    OBJECT *tree;
    GRECT t;
    WORD obj, i, n, best = 0, bobj = 0;
    const char *text;

    for (i = gl_ndlg - 1; (i >= 0) && !d; i--)
        if (gl_dlg[i].d_tree)
            d = &gl_dlg[i];
    if (!d || (press && (argc < 2)))
        return RC_WARN;
    tree = d->d_tree;

    if (!press)
    {
        put_num(d->d_owner->p_pid, ' ');
        put_rect(&d->d_r);
        put_line();
    }
    for (obj = 0; ; obj++)
    {
        WORD up = obj;

        /* an alert has some that it does not use: they are not in the tree */
        if ((obj != ROOT) && (tree[obj].ob_next < 0))
        {
            if (tree[obj].ob_flags & LASTOB)
                break;
            continue;
        }

        /* not if it is in something hidden */
        while ((up != ROOT) && !(tree[up].ob_flags & HIDETREE))
            up = get_par(tree, up);
        text = ob_text(tree, obj);
        if (!(tree[up].ob_flags & HIDETREE))
        {
            ob_actxywh(tree, obj, &t);
            if (!press)
            {
                if ((obj != ROOT) && ((text && *text) || (tree[obj].ob_flags & (SELECTABLE|EDITABLE))))
                {
                    put_num(obj, ' ');
                    put_num(tree[obj].ob_type & 0xff, ' ');
                    put_state(tree[obj].ob_state);
                    put_num(t.g_x + t.g_w / 2, ' ');
                    put_num(t.g_y + t.g_h / 2, ' ');
                    if (text)
                        put_text(text);
                    put_line();
                }
            }
            else
            {
                n = (number(arg[1]) == obj) ? 4 : text ? like(text, arg[1]) : 0;
                if (n && (n < 4) && (tree[obj].ob_flags & (SELECTABLE|EXIT|TOUCHEXIT)))
                    n++;
                if (n > best)
                {
                    best = n;
                    bobj = obj;
                }
            }
        }
        if (tree[obj].ob_flags & LASTOB)
            break;
    }
    if (!press)
        return RC_OK;
    if (!best)
        return RC_ERROR;
    if (tree[bobj].ob_state & DISABLED)
        return RC_WARN;
    ob_actxywh(tree, bobj, &t);
    click(t.g_x + t.g_w / 2, t.g_y + t.g_h / 2);

    return RC_OK;
}


/* WINDOWS, WINDOW handle what ... */
static LONG do_window(WORD argc, char arg[MAX_ARG][LEN_ARG])
{
    WINDOW *pw;
    WORD msg[8], wh;
    GRECT t;

    if (is(arg[0], "WINDOWS"))
    {
        /* from the top */
        WORD last = NIL, i;

        while (last != gl_wtree[ROOT].ob_head)
        {
            wh = NIL;
            for (i = gl_wtree[ROOT].ob_head; (i != NIL) && (i != ROOT) && (i != last); i = gl_wtree[i].ob_next)
                wh = i;
            if (wh == NIL)
                break;
            last = wh;
            pw = &gl_win[wh];
            put_num(wh, ' ');
            put_num(pw->w_owner->p_pid, ' ');
            w_getsize(WS_CURR, wh, &t);
            put_rect(&t);
            put((pw->w_flags & VF_ICON) ? "I " : (wh == gl_wtop) ? "A " : "- ");
            put_text(pw->w_pname ? pw->w_pname : "");
            put_line();
        }
        return RC_OK;
    }

    if (argc < 3)
        return RC_ERROR;
    wh = is(arg[1], "TOP") ? gl_wtop : number(arg[1]);
    if ((wh <= 0) || (wh >= gl_nwin) || !(gl_win[wh].w_flags & VF_ISOPEN))
        return RC_ERROR;
    pw = &gl_win[wh];
    w_getsize(WS_CURR, wh, &t);
    msg[0] = 0;
    if (is(arg[2], "FRONT"))
    {
        if (pw->w_flags & VF_ICON)
            wm_uniconify(wh, NULL);
        else
            msg[0] = WM_TOPPED;
    }
    else if (is(arg[2], "BACK"))
    {
        wm_update(BEG_UPDATE);
        wm_depth(wh);
        wm_update(END_UPDATE);
    }
    else if (is(arg[2], "ICONIFY"))
    {
        t.g_w = 0;
        return wm_iconify(wh, &t, TRUE) ? RC_OK : RC_WARN;
    }
    else if (is(arg[2], "OPEN"))
        return wm_uniconify(wh, NULL) ? RC_OK : RC_WARN;
    else if (is(arg[2], "CLOSE"))
        msg[0] = WM_CLOSED;
    else if (is(arg[2], "FULL"))
        msg[0] = WM_FULLED;
    else if (is(arg[2], "GLASS") && (argc > 3))     /* so opaque, and all of it, not only the background */
    {
        WORD g[4];

        g[0] = number(arg[3]);
        g[1] = (argc > 4) && is(arg[4], "ALL") ? 3 : 5;     /* 5: the colour that there is most of */
        g[2] = g[3] = 0;
        return wm_set(wh, WF_GLASS, g) ? RC_OK : RC_WARN;
    }
    else if (is(arg[2], "MOVE") && (argc == 5))
    {
        msg[0] = WM_MOVED;
        t.g_x = number(arg[3]);
        t.g_y = max(number(arg[4]), gl_hbox);
    }
    else if (is(arg[2], "SIZE") && (argc == 5))
    {
        msg[0] = WM_SIZED;
        t.g_w = max(number(arg[3]), 4 * gl_wbox);
        t.g_h = max(number(arg[4]), 4 * gl_hbox);
    }
    else
        return RC_ERROR;

    if (msg[0])
    {
        if (fm_waits(pw->w_owner))
            return RC_WARN;
        msg[1] = rlr->p_pid;
        msg[2] = 0;
        msg[3] = wh;
        rc_copy(&t, (GRECT *)&msg[4]);
        return aq_post(pw->w_owner, msg) ? RC_OK : RC_WARN;
    }

    return RC_OK;
}


static WSPACE *script_home;     /* the workspace of the program that has sent the command */

/* LOW, MEDIUM, HIGH: the resolution of an ST, whatever this machine is; or a number */
static WORD resolution(const char *s)
{
    WORD rez = is(s, "LOW") ? 0 : is(s, "MEDIUM") ? 1 : is(s, "HIGH") ? 2 : -1;
    WORD now, mode;

    if (rez < 0)
        return number(s);
    if (!HAS_VIDEL)
    {
        now = Getrez();
        return ((now == 2) || (now == 6)) ? now : (rez == 2) ? -1 : rez;
    }
    now = VsetMode(-1);
    if (now & MACVID_MODE)
        now = (VgetMonitor() == MON_VGA) ? VIDEL_VGA : 0;
    mode = VIDEL_COMPAT | (now & (VIDEL_VGA|VIDEL_PAL));
    mode |= (rez == 0) ? VIDEL_4BPP : VIDEL_80COL | ((rez == 1) ? VIDEL_2BPP : VIDEL_1BPP);
    if ((rez == 2) == !(now & VIDEL_VGA))
        mode |= VIDEL_VERTICAL;

    return mode;
}


static LONG do_workspace(WORD argc, char arg[MAX_ARG][LEN_ARG])
{
    WSPACE *w;
    WORD i, n;

    if (is(arg[0], "WORKSPACES"))
    {
        for (n = ws_most(), i = 1; i <= n; i++)
        {
            w = ws_nth(i);
            if (!w)
                continue;
            put_num(w->ws_num, ' ');
            put((w == ws_front) ? "A " : w->ws_vs.vs_tos ? "T " : "- ");
            put_num(w->ws_width, ' ');
            put_num(w->ws_height, ' ');
            put_num(w->ws_vdi.ws_ncolors, ' ');
            put_text(w->ws_name);
            put_line();
        }
        return RC_OK;
    }
    if (argc < 2)
    {
        put_num(ws_front->ws_num, '\0');
        return RC_OK;
    }
    if (is(arg[1], "NEW"))
    {
        n = (argc > 2) ? resolution(arg[2]) : 0;
        if ((argc > 2) && (n < 0))
            return RC_ERROR;
        if (argc > 3)                       /* SMALL: in a window here; FULL: as large as the picture */
            rlr->p_small = is(arg[3], "SMALL");
        n = ws_write(WSO_OPEN, (argc > 2) ? (n | WSO_MODE) : 0, NULL, NULL);
        if (n)
            put_num(n, '\0');
        return n ? RC_OK : RC_WARN;
    }
    if (is(arg[1], "SIZE") && (argc > 2))   /* one like that: in its window, or large */
    {
        WSPICK pick;

        bzero(&pick, sizeof(pick));
        pick.op = WSM_SMALL;
        pick.num = number(arg[2]);
        ws_chosen(&pick);
        return RC_OK;
    }
    if (is(arg[1], "CLOSE") && (argc > 2))
    {
        /* while the command is executed the caller counts as one of the workspace that is
         * shown: it is not to be ended with that */
        rlr->p_ws = script_home;
        ws_use(script_home);
        return ws_write(WSO_CLOSE, number(arg[2]), NULL, NULL) ? RC_OK : RC_WARN;
    }

    return ws_write(WSO_SHOW, number(arg[1]), NULL, NULL) ? RC_OK : RC_ERROR;
}


static LONG do_apps(void)
{
    AESPD *p;
    WORD i;
    char name[AP_NAMELEN+1];

    for (i = 0; i < totpds; i++)
    {
        p = pd_index(i);
        if (((i >= gl_poolfirst) && (p->p_mintpid < 0)) || (p->p_pid == 1))
            continue;
        memcpy(name, p->p_name, AP_NAMELEN);
        name[AP_NAMELEN] = '\0';
        put_num(p->p_pid, ' ');
        put_num(ws_of(p)->ws_num, ' ');
        put((p == ws_of(p)->ws_mnppd) ? "A " : p->p_mntree ? "- " : "N ");
        put_text(name);
        put_line();
    }

    return RC_OK;
}


/*
 * PROGRAMS: those of this workspace: our number, MiNT's, A: active, - or N: without a menu
 * bar, how many windows, whether it can go to another workspace, its name
 */
static LONG do_programs(void)
{
    AESPD *p;
    WORD i, k, n;
    BOOL floats;
    char name[AP_NAMELEN+1];

    for (i = gl_poolfirst; i < totpds; i++)
    {
        p = pd_index(i);
        if ((p->p_mintpid < 0) || (p->p_pid == 1) || (ws_of(p) != ws))
            continue;
        for (k = 1, n = floats = 0; k < gl_nwin; k++)
            if ((gl_win[k].w_flags & VF_INUSE) && (gl_win[k].w_owner == p))
            {
                n++;
                if (gl_win[k].w_tab[0] & 8)
                    floats = TRUE;      /* a dock, a helper: it belongs where it is */
            }
        memcpy(name, p->p_name, AP_NAMELEN);
        name[AP_NAMELEN] = '\0';
        put_num(p->p_pid, ' ');
        put_num(p->p_mintpid, ' ');
        put((p == gl_mnppd) ? "A " : p->p_mntree ? "- " : "N ");
        put_num(n, ' ');
#if CONF_WITH_LAYERS
        put((ws->ws_layers && !floats && !(p->p_flags & (AP_FOLLOW | AP_LAUNCH)) && !p->p_home) ? "1 " : "0 ");
#else
        put("0 ");
#endif
        put_text(name);
        put_line();
    }

    return RC_OK;
}


/* APP id or name: make it the active one, as in the Desk menu */
static LONG do_app(const char *what, const char *to)
{
    AESPD *p = NULL;
    WORD i;

    for (i = 0; i < totpds; i++)
    {
        p = pd_index(i);
        if (((i >= gl_poolfirst) && (p->p_mintpid < 0)) || (p->p_pid == 1) || (!to && (ws_of(p) != ws)))
            continue;
        if ((number(what) == p->p_pid) || is_app(p, what))
            break;
    }
    if (i == totpds)
        return RC_ERROR;

#if CONF_WITH_LAYERS
    if (to)                             /* it goes to that workspace */
    {
        WORD msg[8];

        if (!can_travel(p, ws_nth(number(to))))
            return RC_WARN;
        p->p_goto = ws_nth(number(to));
        bzero(msg, sizeof(msg));        /* it may be waiting: it does it itself */
        msg[0] = MS_THEME;
        return aq_post(p, msg) ? RC_OK : RC_WARN;
    }
#endif

    return to_front(p);
}


/* a character with the key that it is on, and Shift: emulators look at those */
static ULONG typed(UBYTE c)
{
    const UBYTE **table = (const UBYTE **)Keytbl(-1L, -1L, -1L);
    WORD i, k;

    for (i = 0; i < 2; i++)
        for (k = 1; k < 128; k++)
            if (table[i][k] == c)
                return MAKE_ULONG((k << 8) | c, i ? K_LSHIFT : 0);

    return MAKE_ULONG(c, 0);
}


/* TYPE text; KEY scancode and character in hex, state of the shift keys */
static LONG do_keys(const char *cmd, WORD argc, char arg[MAX_ARG][LEN_ARG])
{
    WORD n;
    UWORD key;
    const char *s;

    if (is(arg[0], "KEY"))
    {
        if (argc < 2)
            return RC_ERROR;
        for (key = 0, s = arg[1]; *s; s++)
        {
            n = toupper(*s);
            key = (key << 4) | ((n >= 'A') ? (n - 'A' + 10) & 15 : n & 15);
        }
        forkq_safe(kchange, MAKE_ULONG(key, (argc > 2) ? number(arg[2]) : 0));
        dsptch();
        return RC_OK;
    }
    for (s = cmd + 4; *s; s++)
    {
        if ((s == cmd + 4) && (*s == ' '))
            continue;
        /* the program has room for 8 */
        for (n = 0; (gl_mowner->p_cda->c_q.c_cnt >= KBD_SIZE - 1) && (n < 200); n++)
            ev_timer(20L);
        forkq_safe(kchange, typed((UBYTE)*s));
        dsptch();
    }

    return RC_OK;
}


/* what the script's hand still has to do */
static void robot_done(void)
{
    WORD i;

    for (i = 0; (lay_robot(0, 0L, 0L, 0L) > 0) && (i < 3000); i++)
        ev_timer(20L);
}


static void robot_to(WORD x, WORD y, LONG ms)
{
    WSPACE *w = ws_front->ws_small ? ws_nth(ws_front->ws_small) : ws_front;

    if (!w)
        w = ws_front;
    lay_robot(1, (((LONG)x << 16) + 0x8000L) / w->ws_width, (((LONG)y << 16) + 0x8000L) / w->ws_height, ms);
}


/*
 * SpriNTtoMac: a hand for scripts, that does what the Mac's mouse does.
 * MOUSE x y [ms]           it glides there
 * BUTTON DOWN|UP [RIGHT]
 * TAP [times [RIGHT]]      a click where it is
 * HOLD scan ms [scan]      a key, or two, that stay down so long; the scan codes are hexadecimal
 */
static WORD scan_of(const char *s)
{
    WORD n = 0, c;

    for ( ; *s; s++)
    {
        c = toupper(*s);
        n = (n << 4) | ((c >= 'A') ? (c - 'A' + 10) & 15 : c & 15);
    }

    return n;
}


static LONG do_robot(WORD argc, char arg[MAX_ARG][LEN_ARG])
{
    WORD n;
    LONG b;

    if (lay_robot(0, 0L, 0L, 0L) < 0)
        return RC_WARN;
    if (is(arg[0], "MOUSE"))
    {
        if (argc < 3)
            return RC_ERROR;
        robot_to(number(arg[1]), number(arg[2]), (argc > 3) ? number(arg[3]) : 400);
    }
    else if (is(arg[0], "HOLD"))
    {
        if (argc < 3)
            return RC_ERROR;
        lay_robot(4, scan_of(arg[1]), (argc > 3) ? scan_of(arg[3]) : 0L, number(arg[2]));
    }
    else if (is(arg[0], "BUTTON"))
    {
        if (argc < 2)
            return RC_ERROR;
        lay_robot(2, (argc > 2) && is(arg[2], "RIGHT"), is(arg[1], "DOWN"), 0L);
    }
    else
    {
        b = (argc > 2) && is(arg[2], "RIGHT");
        for (n = (argc > 1) ? number(arg[1]) : 1; n > 0; n--)
        {
            lay_robot(2, b, 1L, 0L);
            lay_robot(2, b, 0L, 0L);
        }
    }
    robot_done();

    return RC_OK;
}


/*
 * EXPOSE ALL|WORKSPACES|program [x y]: side by side, for a moment.  With x and y the
 * hand goes there and clicks, else it ends with Esc
 */
static LONG do_expose(WORD argc, char arg[MAX_ARG][LEN_ARG])
{
    WSPICK pick;
    AESPD *p;
    WORD i;

#if !CONF_WITH_LAYERS
    ws_tiles();                         /* the next click chooses one, or the next EXPOSE none */
    return RC_OK;
#endif
    if (lay_robot(0, 0L, 0L, 0L) < 0)
        return RC_WARN;
    bzero(&pick, sizeof(pick));
    pick.op = WSM_ALLWIN;
    if ((argc > 1) && is(arg[1], "WORKSPACES"))
        pick.op = WSM_ALLWS;
    else if ((argc > 1) && !is(arg[1], "ALL"))
    {
        pick.op = WSM_ITSWIN;
        for (i = 0; i < totpds; i++)
        {
            p = pd_index(i);
            if (((i >= gl_poolfirst) && (p->p_mintpid < 0)) || (p->p_pid == 1))
                continue;
            if ((number(arg[1]) == p->p_pid) || is_app(p, arg[1]))
                pick.app = p;
        }
        if (!pick.app)
            return RC_ERROR;
    }
    lay_robot(3, 1200L, 0L, 0L);
    if (argc > 3)
    {
        robot_to(number(arg[2]), number(arg[3]), 900L);
        lay_robot(3, 700L, 0L, 0L);
        lay_robot(2, 0L, 1L, 0L);
        lay_robot(2, 0L, 0L, 0L);
    }
    else
    {
        lay_robot(3, 1200L, 0L, 0L);
        lay_robot(4, 0x01L, 0L, 0L);
    }
    ws_chosen(&pick);
    robot_done();

    return RC_OK;
}


/*
 * COLOURS: the registers of the screen, in hexadecimal, as many as the workspace that is
 * shown has colours.  A script can see whether they are the same again when it comes back
 */
static ULONG script_reg[16];
extern BOOL gl_ste;

static LONG read_regs(void)
{
    WORD i;

    for (i = 0; i < 16; i++)
        script_reg[i] = HAS_VIDEL ? HW_PALETTE[i] & 0xfcfc00fcUL
                      : ((volatile UWORD *)HW_PALETTE)[i] & ((gl_ste || HAS_TT_SHIFTER) ? 0x0fff : 0x0777);    /* an ST has no fourth bit: it reads as anything */

    return 0;
}


static LONG do_colours(void)
{
    WORD i, n = ws_front->ws_vdi.ws_ncolors;
    char buf[12];

    if (lay_robot(0, 0L, 0L, 0L) >= 0)
        return RC_WARN;                     /* a Mac has others */
    Supexec((LONG)read_regs);
    if ((ws_front->ws_vmode == 2) && !HAS_VIDEL && !HAS_TT_SHIFTER)   /* high resolution: one bit says which way round, nothing else counts */
    {
        script_reg[0] &= 1;
        n = 1;
    }
    for (i = 0; (i < n) && (i < 16); i++)
    {
        sprintf(buf, "%lx ", script_reg[i]);
        put(buf);
    }

    return RC_OK;
}


/* SETTING name [value]: returns the value that it had */
static LONG do_setting(WORD argc, char arg[MAX_ARG][LEN_ARG])
{
    static const char *const name[AIS_COUNT] =
        { "GADGETS", "BLOCKING", "HOTKEYS", "LAYERS", "MENUS", "DIALOGS", "DRAGGING", "THEME", "WINDOWS", "HIDING",
          "SNAP", "GROWING", "SOLID", "SIZING", "SCROLLING",
          "SPIDE", "DESKTOP", "LETTERS", "BACKDROP" };
    WORD i, was, now;

    for (i = 0; (i < AIS_COUNT) && (argc > 1); i++)
        if (is(arg[1], name[i]))
        {
            was = ws_write(WSO_SETTING, (i << 8) | 0xff, NULL, NULL);
            put_num(was & 0xff, '\0');
            if (argc < 3)
                return RC_OK;
            now = number(arg[2]);
            if ((now < 0) || (now > 100))
                return RC_ERROR;
            now = ws_write(WSO_SETTING, (i << 8) | now, NULL, NULL);
            return ((now & 0xff) == number(arg[2])) ? RC_OK : RC_WARN;
        }

    return RC_ERROR;
}


/* BAR: what is at the right of the menu bar, and where */
static LONG do_bar(void)
{
    static const char *const name[] = { "METER ", "TITLE ", "SIZE ", "NEXT " };
    const GRECT *r[4];
    WORD i;

    r[0] = &ws->ws_mplaces;
    r[1] = &ws->ws_mtitle;
    r[2] = &ws->ws_msmall;
    r[3] = &ws->ws_mcycle;
    for (i = 0; i < 4; i++)
        if (r[i]->g_w)
        {
            put(name[i]);
            put_rect(r[i]);
            put_line();
        }
#if CONF_WITH_LAYERS
    for (i = 0; i < 8; i++)             /* PLACE program x y w h: the small pictures, one each */
    {
        GRECT t;
        AESPD *p = mn_whose(i, &t);

        if (p)
        {
            put("PLACE ");
            put_num(p->p_pid, ' ');
            put_rect(&t);
            put_line();
        }
    }
#endif

    return RC_OK;
}


#if CONF_WITH_LAYERS
/* START [IN n] [COARSE] program [arguments]: in workspace n; COARSE: no finer text for it */
static LONG do_start(const char *cmd, WORD argc, char arg[MAX_ARG][LEN_ARG])
{
    char tail[CMDTAILSIZE];
    WORD i, n, skip = 1;

    if ((argc > 3) && is(arg[1], "IN"))
    {
        if (!ws_write(WSO_NEXT, number(arg[2]), NULL, NULL))
            return RC_WARN;
        skip = 3;
    }
    if ((argc > skip + 1) && is(arg[skip], "COARSE"))
    {
        ws_write(WSO_FINE, 0, NULL, NULL);
        skip++;
    }
    if ((argc <= skip) || !arg[skip][0])
        return RC_ERROR;
    /* what comes after the name, as it is */
    for (i = 0; i <= skip; i++)
    {
        while (*cmd == ' ')
            cmd++;
        while (*cmd && (*cmd != ' '))
            cmd++;
    }
    while (*cmd == ' ')
        cmd++;
    n = strlcpy(tail + 1, cmd, sizeof(tail) - 2);
    n = min(n, (WORD)sizeof(tail) - 3);
    tail[0] = n;
    tail[n + 1] = '\0';
    n = ws_exec(SHW_NOEXEC, TRUE, 0, arg[skip], tail);
    put_num(n, '\0');

    return (n > 0) ? RC_OK : RC_WARN;
}
#endif


/* the call WSO_COMMAND: the same without a port, for one program after the other */
static LONG command(const char *cmd);

static WORD ws_command(const char *cmd, char *buf)
{
    LONG size, rc;

    if (!cmd || !buf)
        return 0;
    size = *(LONG *)buf;
    if (size < 16)
        return 0;
    if (!tak_flag(&script_spb))
        ev_block(MU_MUTEX, (LONG)&script_spb);
    res = resbuf = buf;
    resend = buf + size - 1;
    *resend = '\0';
    *res = '\0';
    script_home = ws;
    rc = command(cmd);
    if ((res > buf) && (res[-1] == '\n'))
        *--res = '\0';
    unsync(&script_spb);

    return 0x100 | (WORD)rc;
}


static LONG run_command(const char *cmd)
{
    char arg[MAX_ARG][LEN_ARG];
    WORD argc = split(cmd, arg);

    if (!argc)
        return RC_FATAL;
    if (is(arg[0], "VERSION"))
    {
        sprintf(res, "AES %x.%02x", AES_VERSION >> 8, AES_VERSION & 0xff);
        res += strlen(res);
        return RC_OK;
    }
    if (is(arg[0], "QUIT") && (argc > 1))       /* AP_TERM; 5: it doesn't know that */
    {
        AESPD *p;
        WORD i;

        for (i = gl_poolfirst; i < totpds; i++)
        {
            p = pd_index(i);
            if ((p->p_mintpid < 0) || (p->p_flags & AP_ACC) || ((number(arg[1]) != p->p_pid) && !is_app(p, arg[1])))
                continue;
            if (p->p_home)                      /* it has the whole screen, and reads no messages: SIGTERM */
                mint_term(p->p_mintpid);
            else if (p->p_flags & AP_APTERM)
                aq_term(p, AP_TERM);
            else
                return RC_WARN;
            return RC_OK;
        }
        return RC_ERROR;
    }
    if (is(arg[0], "MOUSE") || is(arg[0], "BUTTON") || is(arg[0], "TAP") || is(arg[0], "HOLD"))
        return do_robot(argc, arg);
    if (is(arg[0], "COLOURS"))              /* those that the screen really has now, up to 16 of them */
        return do_colours();
    if (is(arg[0], "DOCK"))        /* as "Programs..." in the menu at the right */
    {
        WSPICK pick;

        bzero(&pick, sizeof(pick));
        pick.op = WSM_LAUNCH;
        ws_chosen(&pick);
        return RC_OK;
    }
    if (is(arg[0], "EXPOSE"))
        return do_expose(argc, arg);
    if (is(arg[0], "HIDE") && (argc > 1))       /* as the menu at the right does */
    {
        WSPICK pick;

        bzero(&pick, sizeof(pick));
        pick.app = gl_mnppd;
        pick.op = is(arg[1], "OTHERS") ? WSM_OTHERS : is(arg[1], "ALL") ? WSM_HIDEALL
                    : is(arg[1], "NONE") ? WSM_SHOWALL : is(arg[1], "DESK") ? WSM_DESK : 0;
        if (argc > 2)                           /* all but this one, whoever is active */
        {
            WORD i;

            for (i = gl_poolfirst, pick.app = NULL; i < totpds; i++)
            {
                AESPD *p = pd_index(i);

                if ((p->p_mintpid >= 0) && ((number(arg[2]) == p->p_pid) || is_app(p, arg[2])))
                    pick.app = p;
            }
        }
        if (!pick.op || !pick.app)
            return pick.op ? RC_WARN : RC_ERROR;
        ws_chosen(&pick);
        return RC_OK;
    }
    if (is(arg[0], "FOCUS"))                    /* FOCUS [ON|OFF]: says what it was */
    {
        BOOL was = ws->ws_focus;

        put_num(was, '\0');
        if ((argc > 1) && (is(arg[1], "ON") != was))
        {
            WSPICK pick;

            bzero(&pick, sizeof(pick));
            pick.app = gl_mnppd;
            pick.op = WSM_FOCUS;
            if (pick.app)
                ws_chosen(&pick);
        }
        return RC_OK;
    }
    if (is(arg[0], "SETTING"))
        return do_setting(argc, arg);
    if (is(arg[0], "LOOK"))                 /* the theme of this workspace; "-": the one of all */
    {
        WORD was = ws_write(WSO_THEME, 0xff, NULL, NULL) & 0xff;

        if (was)
            put_num(was - 1, '\0');
        else
            put("-");
        if (argc > 1)
            ws_write(WSO_THEME, (arg[1][0] == '-') ? 0 : number(arg[1]) + 1, NULL, NULL);
        return RC_OK;
    }
#if CONF_WITH_LAYERS
    if (is(arg[0], "PICTURE"))              /* behind this workspace; "-": the usual one */
    {
        char name[LEN_WALL], *d;

        ws_write(WSO_WALL, 0, name, NULL);
        put(name[0] ? name : "-");
        if (argc > 1)
        {
            while (*cmd == ' ')
                cmd++;
            for (cmd += 7; *cmd == ' '; cmd++)
                ;
            strlcpy(name, (*cmd == '-') ? "" : cmd, LEN_WALL);
            for (d = name + strlen(name); (d > name) && (d[-1] <= ' '); )
                *--d = '\0';
            ws_write(WSO_WALL, 0x4000, name, NULL);
        }
        return RC_OK;
    }
#endif
    if (is(arg[0], "BAR"))
        return do_bar();
    if (is(arg[0], "CAPTION"))              /* corner title|line|line...; nothing: it goes */
    {
        LONG n;

        while (*cmd == ' ')
            cmd++;
        n = lay_caption((argc > 1) ? cmd + 8 : NULL);
        return (n == 1) ? RC_OK : (n == 2) ? RC_WARN : RC_ERROR;
    }
    if (is(arg[0], "MENU"))
        return do_menu(argc, arg);
    if (is(arg[0], "DIALOG"))
        return do_dialog(argc, arg, FALSE);
    if (is(arg[0], "PRESS"))
        return do_dialog(argc, arg, TRUE);
    if (is(arg[0], "WINDOWS") || is(arg[0], "WINDOW"))
        return do_window(argc, arg);
    if (is(arg[0], "WORKSPACES") || is(arg[0], "WORKSPACE"))
        return do_workspace(argc, arg);
#if CONF_WITH_LAYERS
    if (is(arg[0], "START") && (argc > 1))
        return do_start(cmd, argc, arg);
#endif
    if (is(arg[0], "APPS"))
        return do_apps();
    if (is(arg[0], "APP") && (argc > 1))        /* APP id GOTO n: it goes there with its windows */
        return do_app(arg[1], ((argc > 3) && is(arg[2], "GOTO")) ? arg[3] : NULL);
    if (is(arg[0], "PROGRAMS"))
        return do_programs();
    if (is(arg[0], "TYPE") || is(arg[0], "KEY"))
        return do_keys(cmd, argc, arg);
    if (is(arg[0], "CLICK") && (argc > 2))
    {
        click(number(arg[1]), number(arg[2]));
        return RC_OK;
    }

    return RC_FATAL;
}


/* IN n command: for workspace n.  Not from within run_command(): our stacks are small */
static LONG command(const char *cmd)
{
    WSPACE *w, *mine = rlr->p_ws, *now = ws;
    LONG ret;
    WORD n;

    while (*cmd == ' ')
        cmd++;
    if (((cmd[0] | 0x20) != 'i') || ((cmd[1] | 0x20) != 'n') || (cmd[2] != ' '))
        return run_command(cmd);
    for (cmd += 2; *cmd == ' '; cmd++)
        ;
    for (n = 0; (*cmd >= '0') && (*cmd <= '9'); cmd++)
        n = n * 10 + (*cmd - '0');
    w = ws_nth(n);
    if (!w)
        return RC_ERROR;
    rlr->p_ws = w;
    ws_use(w);
    ret = run_command(cmd);
    rlr->p_ws = mine;
    ws_use(now);

    return ret;
}


void ws_scriptgone(AESPD *p)
{
    if (p->p_ws && (p->p_ws->ws_bare == p))
    {
        WSPACE *mine = ws;

        ws_use(p->p_ws);
        ws_setbare(NULL);
        ws_use(mine);
    }
    while (script_spb.sy_owner == p)
        unsync(&script_spb);
}


/* a message to p is written: TRUE if it was for the port */
BOOL ws_script(AESPD *p, WORD *msg)
{
    static const char name[] = "AES.1";
    RXSMSG *m;
    WSPACE *mine;
    AESPD *caller = rlr;
    WORD ans[8];
    char *buf;

    if ((msg[0] == RXS_LOOKUP) && (memcmp(&msg[3], name, sizeof(name)) == 0))
    {
        memcpy(ans, msg, sizeof(ans));
        ans[0] = RXS_PORT;
        ans[1] = 1;
        ans[2] = 0;
        ans[3] = 1;
        memcpy(&ans[4], &msg[3], 8);
        aq_post(caller, ans);
        return TRUE;
    }
    if (p->p_pid != 1)
        return FALSE;

    if (msg[0] == RXS_FREE)
        dos_free((void *)MAKE_ULONG(msg[3], msg[4]));
    if (msg[0] != RXS_COMMAND)
        return TRUE;

    m = (RXSMSG *)MAKE_ULONG(msg[3], msg[4]);
    if (m->magic != RXS_MAGIC)
        return TRUE;
    m->result = NULL;
    m->reslen = 0;
    if (!tak_flag(&script_spb))
        ev_block(MU_MUTEX, (LONG)&script_spb);
    buf = dos_alloc_anyram(RES_SIZE);
    if (!buf)
        m->rc = RC_FATAL;
    else
    {
        res = resbuf = buf;
        resend = buf + RES_SIZE - 1;
        *resend = '\0';
        *res = '\0';
        /* in the workspace that is shown, also after the command had to wait */
        mine = script_home = ws_of(caller);
        caller->p_ws = ws_front;
        ws_use(ws_front);
        m->rc = command(m->cmd);
        caller->p_ws = mine;
        ws_use(mine);
        if ((res > buf) && (res[-1] == '\n'))
            *--res = '\0';
        if ((m->rc == RC_OK) && (m->flags & RXS_WANTRES))
        {
            m->result = buf;
            m->reslen = strlen(buf);
        }
        else
            dos_free(buf);
    }
    unsync(&script_spb);
    memset(ans, 0, sizeof(ans));
    ans[0] = RXS_REPLY;
    ans[1] = 1;
    ans[3] = msg[3];
    ans[4] = msg[4];
    aq_post(caller, ans);

    return TRUE;
}

#endif /* CONF_WITH_WORKSPACES */
