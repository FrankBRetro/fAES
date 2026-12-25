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
 *  - The VDI and the BIOS draw to the address in _v_bas_ad.  The kernel,
 *    SpriNT, keeps one for each process (GEMDOS 0x1f2, spr_screen()), which
 *    a child inherits.  So the address says which workspace a process
 *    is in, also for one that has not called the AES yet.
 *  - The mouse pointer, the palette and the keyboard are there once.  The
 *    AES has trap #2 anyway, so it sees the VDI calls: those for the mouse
 *    pointer and the colours are remembered for a workspace that is not
 *    shown, and done when it is (ws_vdi(), ws_show()).
 *  - Each workspace has a screen manager (ctlmgr()) of its own, an AES
 *    process like the first one.  They all run in the SCRENMGR process, and
 *    so does ws_service(): the memory must belong to a process that stays.
 *
 * All workspaces have the resolution of the first one for now.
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
static WORD opened;                 /* its number */
static BOOL want_clean;             /* there may be an empty one */


/* SpriNT, 0x1f2: each process has a _v_bas_ad of its own; 'front' is shown */
static LONG spr_screen(LONG front)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.l  %1,-(sp)\n\t"
        "move.w  #0x1f2,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #6,sp"
         : "=r"(retval)
         : "r"(front)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}


/* called from gem_main(), before there is any AES process */
void ws_init(void)
{
    ws = ws_front = &ws_first;
    bzero(&ws_first, sizeof(WSPACE));
    ws_first.ws_num = 1;
    ws_watch = 0;
    can_do = FALSE;
    direct = FALSE;
    want_open = want_clean = FALSE;
    bzero(mgr_evb, sizeof(mgr_evb));
}


/* the VDI workstation is open: the screen has its final address */
void ws_start(void)
{
    WORD i;

    ws_first.ws_screen = V_BAS_AD;
    for (i = 0; i < 3; i++)
        ws_first.ws_rsc[i] = rs_trees[i];
    if (gl_sprint && (spr_screen(0L) >= 0))     /* an older one: EINVFN */
    {
        can_do = TRUE;
        ws_watch = 1;
    }
}


/* the AES ends: all others have gone */
void ws_stop(void)
{
    ws_watch = 0;
    if (can_do)
        spr_screen(0L);
}


/* make w the current workspace: whoever draws now draws there */
void ws_use(WSPACE *w)
{
    ws = w;
    if (ws_first.ws_next)
        V_BAS_AD = w->ws_screen;
}


/* the workspace of AES process p */
WSPACE *ws_of(AESPD *p)
{
    return p->p_ws ? p->p_ws : &ws_first;
}


/* the workspace a process is in that the AES does not know yet */
WSPACE *ws_caller(void)
{
    WSPACE *w;

    for (w = ws_first.ws_next; w; w = w->ws_next)
        if (w->ws_screen == V_BAS_AD)
            return w;

    return &ws_first;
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
 * A VDI call, before the VDI gets it (gemdosif.S).  While there is one
 * workspace only those for the mouse pointer come here, to be counted.
 * Returns TRUE if the VDI must not see it: it is for something that is there
 * once, from a workspace that is not shown.
 */
BOOL ws_vdi(WORD **pb)
{
    WORD *ctrl = pb[0], *in = pb[1], *out = pb[3], *ptsout = pb[4];
    WSPACE *w;
    BOOL hidden;
    WORD *pal;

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


static void set_palette(WSPACE *w, WSPACE *old)
{
    WORD i;

    if (!w->ws_palette || !old->ws_palette)
        return;
    for (i = 0; i < w->ws_ncolors; i++)
    {
        WORD *pal = w->ws_palette + 3 * i;

        if (memcmp(pal, old->ws_palette + 3 * i, 3 * sizeof(WORD)) == 0)
            continue;
        intin[0] = i;
        memcpy(intin + 1, pal, 3 * sizeof(WORD));
        vdi(14, 0, 4);
    }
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
    WORD i;

    if (!w || (w == old))
        return w != NULL;
    if (button || gl_play || gl_recd)
        return FALSE;
    if (old->ws_ctmown && (old->ws_mowner == old->ws_ctlpd))
        return FALSE;               /* a menu; an alert is no reason */

    direct = TRUE;
    V_BAS_AD = old->ws_screen;
    get_palette(old);

    /* the pointer goes: the VDI counts how often it is switched off */
    for (i = old->ws_nhide; i > 1; i--)
    {
        intin[0] = 1;
        vdi(SHOW_CUR, 0, 1);
    }
    if (old->ws_nhide == 0)
        vdi(HIDE_CUR, 0, 0);

    ws_front = w;
    Setscreen(-1L, w->ws_screen, -1, 0);
    spr_screen(w->ws_screen);
    V_BAS_AD = w->ws_screen;

    set_palette(w, old);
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
    ws = w;
    mchange(MAKE_ULONG(xrat, yrat));
    ws_use(mine);

    return TRUE;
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
        w = ws_front->ws_next ? ws_front->ws_next : &ws_first;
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

static LONG screen_size(void)
{
    if (HAS_VIDEL)
        return VgetSize(VsetMode(-1));

    return muls((gl_width + 15) / 16 * 2 * gl_nplanes, gl_height);
}


/* workspaces 2 and up have a copy of the AES's dialogs */
static void copy_rsc(EXTRA *e)
{
    WORD i, n;
    TEDINFO *ted;
    OBJECT *obj;
    char *text = e->e_text;

    memcpy(e->e_ted, rs_tedinfo, sizeof(e->e_ted));
    for (i = 0; i < RS_NTED; i++)
    {
        ted = &e->e_ted[i];
        n = rs_tedinfo[i].te_txtlen;
        memcpy(text, rs_tedinfo[i].te_ptext, n);
        ted->te_ptext = text;
        text += n;
    }

    memcpy(e->e_obj, rs_obj, sizeof(e->e_obj));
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


/* returns its number, 0 if there is no memory; -1: try again later */
static WORD open_one(void)
{
    WSPACE *w, *last;
    EXTRA *e;
    AESPD *p, *me = rlr;
    WSPACE *mine = ws;
    WORD i, n, ncol, dummy;
    LONG textlen, palsize;
    UBYTE *mem;

    if (!ws_info(&dummy, &dummy, &dummy, &n) || !n)
        return 0;
    if (ws_first.ws_ocnt)
        return -1;                  /* a dialog may be using what we copy */

    ncol = gl_ws.ws_ncolors;
    if ((ncol < 2) || (ncol > 256))
        ncol = 256;
    palsize = 3L * sizeof(WORD) * ncol;
    if (!ws_first.ws_palette)
    {
        ws_first.ws_palette = dos_alloc_anyram(palsize);
        if (!ws_first.ws_palette)
            return 0;
        ws_first.ws_ncolors = ncol;
    }

    for (i = 0, textlen = 0; i < RS_NTED; i++)
        textlen += rs_tedinfo[i].te_txtlen;

    e = dos_alloc_anyram(sizeof(EXTRA) + textlen);
    if (!e)
        return 0;
    bzero(e, sizeof(EXTRA));
    w = &e->e_ws;
    mem = dos_alloc_stram(screen_size() + 256);
    w->ws_palette = dos_alloc_anyram(palsize);
    w->ws_savebuf = dos_alloc_anyram(gsx_savesize());
    if (!mgr_evb[n-1])
    {
        mgr_evb[n-1] = dos_alloc_anyram(EVBS_PER_PD * sizeof(EVB));
        if (mgr_evb[n-1])
            ev_init(mgr_evb[n-1], EVBS_PER_PD);
    }
    if (!mgr_evb[n-1] || !mem || !w->ws_palette || !w->ws_savebuf)
    {
        if (mem)
            dos_free(mem);
        if (w->ws_palette)
            dos_free(w->ws_palette);
        if (w->ws_savebuf)
            dos_free(w->ws_savebuf);
        dos_free(e);
        return 0;
    }
    w->ws_mem = mem;
    w->ws_screen = ((LONG)mem + 255) & ~255L;
    w->ws_num = n;
    w->ws_ncolors = ncol;
    copy_rsc(e);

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

    if (!ws_first.ws_next)
    {
        direct = TRUE;
        V_BAS_AD = ws_first.ws_screen;
        get_palette(&ws_first);
        direct = FALSE;
        spr_screen(ws_first.ws_screen);
    }
    memcpy(w->ws_palette, ws_first.ws_palette, palsize);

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
    if (!ws_first.ws_next)
    {
        spr_screen(0L);
        ws_watch = 1;
    }

    if (w->ws_bigbuf)
        dos_free(w->ws_bigbuf);
    dos_free(w->ws_savebuf);
    dos_free(w->ws_palette);
    dos_free(w->ws_mem);
    dos_free(w);                    /* it is the start of an EXTRA */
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
        n = open_one();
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
static WORD ws_open(void)
{
    static WORD busy;               /* one at a time: MiNT process id */
    WORD i;

    for (i = 0; busy && mint_alive(busy) && (i < 500); i++)
        mint_nap();
    if (busy && mint_alive(busy))
        return 0;
    busy = mint_getpid();
    opened = 0;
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
 *            desktop, "": nothing) and show it: returns its number
 * WSO_SHOW:  show number n
 * WSO_CLOSE: ask the programs of number n to end; it goes with the last one
 */
WORD ws_write(WORD op, WORD n, const char *pcmd, const char *ptail)
{
    WSPACE *w, *mine = ws;
    WORD ret;

    switch (op)
    {
    case WSO_OPEN:
        n = ws_open();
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
    }

    return 0;
}

#endif /* CONF_WITH_WORKSPACES */
