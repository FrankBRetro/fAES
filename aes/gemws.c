/*
 * gemws.c - workspaces: several screens, each with programs of its own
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

#define MAX_WS          9           /* one digit in the Desk menu, one key */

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
static EVB *mgr_evb[MAX_WS];

/* for ws_service() */
static BOOL want_open;              /* somebody waits for a new one */
static WORD open_mode;              /* its resolution */
static WORD opened;                 /* its number */
static BOOL want_clean;             /* there may be an empty one */


/* SpriNT, 0x1f4: see sched.c there */
#define VS_TABLE    0
#define VS_USE      1
#define VS_FRONT    2
#define VS_FORGET   3
#define VS_NOW      4
#define VS_ROMMEM   5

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
         : "g"(op), "r"(arg)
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
    bzero(mgr_evb, sizeof(mgr_evb));
}


static void *linea(void)
{
    register void *a0 __asm__("a0");

    __asm__ volatile (".word 0xa000" : "=r"(a0) : : "d0", "d1", "d2", "a1", "a2", "memory", "cc");
    return a0;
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
void ws_stop(void)
{
    ws_watch = 0;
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


WSPACE *ws_nth(WORD n)
{
    WSPACE *w;

    for (w = &ws_first; w; w = w->ws_next)
        if (w->ws_num == n)
            break;

    return w;
}


/* AES processes that programs of workspace w have */
static WORD ws_programs(WSPACE *w)
{
    AESPD *p;
    WORD i, n = 0;

    for (i = gl_poolfirst; i < totpds; i++)
    {
        p = pd_index(i);
        if ((p->p_mintpid != -1) && (ws_of(p) == w))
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
    WORD n;

    *count = 0;
    for (w = &ws_first; w; w = w->ws_next)
        (*count)++;
    *mine = ws->ws_num;
    *front = ws_front->ws_num;
    for (n = 1; (n <= MAX_WS) && ws_nth(n); n++)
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
static struct
{
    WORD pid;                       /* 0: free */
    WORD handle;
} vwks[NUM_VWKS];

extern ULONG savetrap2;                         /* gemdosif.S */
void ws_romvdi(ULONG entry, VDIPB *pb);         /* gemdosif.S: trap #2 */

static void open_or_close(WORD **pb)
{
    WORD op = pb[0][0], h = pb[0][6], i;

    spr_vscreen(VS_ROMMEM, (void *)1L);
    ws_romvdi((ULONG)savetrap2, (VDIPB *)pb);
    spr_vscreen(VS_ROMMEM, NULL);

    if (op == OPEN_VWORKSTATION)
        h = pb[0][6];
    if (!h)
        return;
    for (i = 0; i < NUM_VWKS; i++)
        if (vwks[i].pid && (vwks[i].handle == h))
            vwks[i].pid = 0;
    if (op != OPEN_VWORKSTATION)
        return;
    for (i = 0; i < NUM_VWKS; i++)
        if (!vwks[i].pid)
        {
            vwks[i].pid = mint_getpid();
            vwks[i].handle = h;
            return;
        }
}


/* close those of programs that have ended (from mint_reap()) */
void ws_vwks(void)
{
    WORD i;

    for (i = 0; i < NUM_VWKS; i++)
        if (vwks[i].pid && !mint_alive(vwks[i].pid))
        {
            contrl[0] = CLOSE_VWORKSTATION;
            contrl[1] = 0;
            contrl[3] = 0;
            contrl[6] = vwks[i].handle;
            open_or_close((WORD **)&vdipb);
            vwks[i].pid = 0;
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

    if (direct)
        return FALSE;

    w = ws_caller();
    hidden = (w != ws_front);

    switch (ctrl[0])
    {
    case SHOW_CUR:
        if (in[0] == 0)
            w->ws_nhide = 0;
        else if (w->ws_nhide > 0)
            w->ws_nhide--;
        return hidden;
    case HIDE_CUR:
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
            memcpy(pal, in + 1, 3 * sizeof(WORD));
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
static void get_palette(WSPACE *w)
{
    WORD i;

    if (!w->ws_palette)
        return;
    for (i = 0; i < w->ws_ncolors; i++)
    {
        intin[0] = i;
        intin[1] = 0;
        vdi(26, 0, 2);
        memcpy(w->ws_palette + 3 * i, intout + 1, 3 * sizeof(WORD));
    }
}


/* all of them if old is NULL, or has others */
static void set_palette(WSPACE *w, WSPACE *old)
{
    WORD i;

    if (!w->ws_palette)
        return;
    if (old && (!old->ws_palette || (old->ws_vmode != w->ws_vmode)))
        old = NULL;
    for (i = 0; i < w->ws_ncolors; i++)
    {
        WORD *pal = w->ws_palette + 3 * i;

        if (old && memcmp(pal, old->ws_palette + 3 * i, 3 * sizeof(WORD)) == 0)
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
    nmaps = (nwords + 7) / 8;

    for (q = &ws_first; q; q = q->ws_next)
    {
        nq++;
        if (q->ws_vmode == w->ws_vmode)
            same = q;
    }

    size = 2L * nwords;
    saves = NULL;
    newtable = NULL;
    newmap = dos_alloc_anyram(nmaps);
    buf = (LONG)dos_alloc_anyram(same ? size : 3 * size);
    base = (UWORD *)buf;
    if (!same)
        tmp = (LONG)dos_alloc_stram(screen_size(ws_front->ws_vmode) + 256);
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

        mine = base + nwords;
        now = mine + nwords;
        Vsync();
        imra = mfp[0x13];
        imrb = mfp[0x15];
        mfp[0x13] = mfp[0x15] = 0;

        open_rom_vdi(ws_front->ws_vmode, (tmp + 255) & ~255L);
        get_words(now);
        put_words(base);

        open_rom_vdi(w->ws_vmode, w->ws_vs.vs_base);
        get_words(mine);
        w->ws_vs.vs_rez = Getrez();
        w->ws_vs.vs_mode = HAS_VIDEL ? w->ws_vmode : -1;
        Vsync();                    /* the BIOS sets some colours there */
        hw_copy(HW_PALETTE, w->ws_vs.vs_pal);
        put_words(base);

        V_BAS_AD = screen;
        set_mode(ws_front->ws_vmode);
        *(LONG *)0x400 = etv;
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
    for (i = 0, n = 0, ranges = 0, in = FALSE; i < nwords; i++)
    {
        UWORD *p = word_at(i);

        if (!IN_MAP(newmap, i) && !not_ours(p) && (always(p) || (!same && (mine[i] != now[i]))))
            newmap[i >> 3] |= 0x80 >> (i & 7);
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
            BOOL was = oldmap && IN_MAP(oldmap, i);

            if (IN_MAP(newmap, i))
                saves[j][n++] = (was && (q != ws_front)) ? from[k] : base[i];
            if (was)
                k++;
        }
        if (same == q)
            memcpy(saves[nq], saves[j], n * 2L);
    }
    for (i = 0, n = 0; i < nwords; i++)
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
    ws_use(old);
    get_palette(old);
    hw_copy(HW_PALETTE, old->ws_vs.vs_pal);

    /* the pointer goes: the VDI counts how often it is switched off */
    for (i = old->ws_nhide; i > 1; i--)
    {
        intin[0] = 1;
        vdi(SHOW_CUR, 0, 1);
    }
    if (old->ws_nhide == 0)
        vdi(HIDE_CUR, 0, 0);
    x = xrat;
    y = yrat;

    ws_front = w;
    spr_vscreen(VS_FRONT, &w->ws_vs);
    ws_use(w);
    if (w->ws_vmode != old->ws_vmode)
    {
        Vsync();                    /* not while the pointer is being drawn */
        set_mode(w->ws_vmode);
        x = muls(x, gl_width) / old->ws_width;      /* the same place */
        y = muls(y, gl_height) / old->ws_height;
        gsx_setmousexy(x, y);
        xrat = x;
        yrat = y;
    }
    Setscreen(-1L, w->ws_vs.vs_base, -1, 0);

    set_palette(w, old);
    Vsync();                        /* the BIOS sets some of them there */
    hw_copy(w->ws_vs.vs_pal, HW_PALETTE);
    memcpy(intin, &w->ws_mouse, sizeof(MFORM));
    vdi(SET_CUR_FORM, 0, sizeof(MFORM)/sizeof(WORD));
    if (w->ws_nhide == 0)
    {
        intin[0] = 1;
        vdi(SHOW_CUR, 0, 1);
    }
    for (i = w->ws_nhide; i > 1; i--)
        vdi(HIDE_CUR, 0, 0);
    direct = FALSE;

    /* the pointer may be over something else now */
    mchange(MAKE_ULONG(xrat, yrat));
    ws_use(mine);

    return TRUE;
}


/* the one after the one that is shown */
static BOOL want_next;              /* as soon as the menu has gone */

BOOL ws_next(void)
{
    return ws_show(ws_front->ws_next ? ws_front->ws_next : &ws_first);
}


/* TRUE if there was a click on the gadget while a menu is down */
BOOL ws_leaving(void)
{
    return want_next;
}


/* the screen manager has done with a menu */
void ws_menudone(void)
{
    if (want_next)
    {
        want_next = FALSE;
        ws_next();
    }
}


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
    WSPACE *w = ws_front;
    GRECT t;

    if (ours)
    {
        if (new == 0)               /* it comes up again */
        {
            ours = FALSE;
            rc_copy(&w->ws_mcycle, &t);
            if (w->ws_ocnt && w->ws_mtitle.g_w)
            {
                t.g_x -= w->ws_mtitle.g_w;
                t.g_w += w->ws_mtitle.g_w;
            }
            if (inside(xrat, yrat, &t) && ws_first.ws_next && !ws_next())
            {
                want_next = TRUE;
                post_button(w->ws_ctlpd, 1, 1);
                post_button(w->ws_ctlpd, 0, 0);
            }
        }
        return TRUE;
    }

    if ((new != 1) || button || !w->ws_mcycle.g_w)
        return FALSE;
    want_next = FALSE;
    ours = inside(xrat, yrat, &w->ws_mcycle)
        || (w->ws_ocnt && w->ws_mtitle.g_w && inside(xrat, yrat, &w->ws_mtitle));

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
    return (retval > 0) ? retval : dos_avail_anyram();
}


/*
 * A key, with the state of the shift keys, before a program gets it:
 * Control-Alternate and a digit shows that workspace, with Tab the next one.
 * This works also while a dialog is open.
 */
BOOL ws_key(WORD key, WORD shift)
{
    WORD scan = (key >> 8) & 0xff;
    WSPACE *w = NULL;

    if (!ws_first.ws_next || ((shift & 0x0c) != 0x0c))
        return FALSE;
    if (scan == 0x0f)
    {
        ws_next();
        return TRUE;
    }
    else if ((scan >= 0x78) && (scan < 0x78 + MAX_WS))      /* with Alternate */
        w = ws_nth(scan - 0x78 + 1);
    else if ((scan >= 0x02) && (scan < 0x02 + MAX_WS))
        w = ws_nth(scan - 0x02 + 1);
    if (!w)
        return FALSE;
    ws_show(w);

    return TRUE;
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
    LONG textlen;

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
    w->ws_num = n;

    if (!mgr_evb[n-1])
    {
        mgr_evb[n-1] = dos_alloc_anyram(EVBS_PER_PD * sizeof(EVB));
        if (mgr_evb[n-1])
            ev_init(mgr_evb[n-1], EVBS_PER_PD);
    }
    i = 0;
    if (screen_size(mode))
        w->ws_mem = dos_alloc_stram(screen_size(mode) + 256);
    else                            /* ST high: there is only one */
        w->ws_mem = dos_alloc_stram(32000L + 256);
    w->ws_vs.vs_pal = dos_alloc_anyram(hw_size());
    if (!mgr_evb[n-1] || !w->ws_mem || !w->ws_vs.vs_pal)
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
    memcpy(gl_wtcolor, ws_first.ws_tcol, sizeof(gl_wtcolor));
    memcpy(gl_wbcolor, ws_first.ws_bcol, sizeof(gl_wbcolor));
    copy_rsc(e);
    if (w->ws_ncolors == ws_first.ws_ncolors)
    {
        /* the colours the user has chosen */
        memcpy(w->ws_palette, ws_first.ws_palette, 3L * sizeof(WORD) * w->ws_ncolors);
        memcpy(w->ws_vs.vs_pal, ws_first.ws_vs.vs_pal, hw_size());
    }
    else
        get_palette(w);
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
            if (!w->ws_used || ws_programs(w))
                continue;
            if ((w == ws_front) && !ws_show(&ws_first))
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
                post_keybd(ws_first.ws_ctlpd->p_cda, 0x0000);
                want_clean = TRUE;
            }
            else
                close_one(w);
            done = TRUE;
        }
    }

    for (n = 0; n < MAX_WS; n++)
        if (mgr_evb[n] && !ws_nth(n+1) && ev_remove(mgr_evb[n], EVBS_PER_PD))
        {
            dos_free(mgr_evb[n]);
            mgr_evb[n] = NULL;
        }

    return done;
}


/*
 * the program that the AES itself has started (the desktop, or one that comes
 * before it) has ended.  What is cleaned up now is that of the first workspace,
 * even if the program had moved to another one
 */
void ws_home(AESPD *p)
{
    WSPACE *w = ws_of(p);

    p->p_ws = NULL;
    ws_use(&ws_first);
    ws_ended(w);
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
    w->ws_used = TRUE;
    ws_ended(w);

    return TRUE;
}


/*
 * WSO_OPEN:  open one, start 'pcmd' with 'ptail' there (NULL: another
 *            desktop, "": nothing) and show it: returns its number.
 *            n is WSO_MODE + the resolution (as for Setscreen(), on the Falcon
 *            VsetMode()), or 0: that of the caller
 * WSO_SHOW:  show number n
 * WSO_CLOSE: ask the programs of number n to end; it goes with the last one
 * WSO_MOVE:  the caller, who has no window open, goes to number n
 * WSO_FOLLOW: n = 1: the caller, an accessory, gets AC_OPEN also if it has a window
 *            in another workspace.  Word 5 of the message is the number of the
 *            one that it is called from
 */
WORD ws_write(WORD op, WORD n, const char *pcmd, const char *ptail)
{
    WSPACE *w, *mine = ws;
    WORD ret;

    switch (op)
    {
    case WSO_OPEN:
        n = ws_open((n & WSO_MODE) ? (n & ~WSO_MODE) : ws->ws_vmode);
        w = ws_nth(n);
        if (!n || !w)
            return 0;
        if (!pcmd)
            pcmd = DISK_DESKTOP;    /* found as the first one is */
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
                ws_ended(w);
                return 0;
            }
        }
        ws_show(w);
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

#endif /* CONF_WITH_WORKSPACES */
