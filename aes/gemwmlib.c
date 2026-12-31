/*      GEMWMLIB.C      4/23/84 - 07/11/85      Lee Lorenzen            */
/*      merge High C vers. w. 2.2               8/24/87         mdf     */
/*      fix wm_delete bug                       10/8/87         mdf     */

/*
*       Copyright 1999, Caldera Thin Clients, Inc.
*                 2002-2025 The EmuTOS development team
*
*       This software is licenced under the GNU Public License.
*       Please see LICENSE.TXT for further information.
*
*                  Historical Copyright
*       -------------------------------------------------------------
*       GEM Application Environment Services              Version 2.3
*       Serial No.  XXXX-0000-654321              All Rights Reserved
*       Copyright (C) 1987                      Digital Research Inc.
*       -------------------------------------------------------------
*/

#include "emutos.h"
#include "struct.h"
#include "aesdefs.h"
#include "aesext.h"
#include "aesvars.h"
#include "obdefs.h"
#include "gemlib.h"

#include "gemaplib.h"
#include "gemflag.h"
#include "gemoblib.h"
#include "gemwrect.h"
#include "geminit.h"
#include "gemfmlib.h"
#include "gemevlib.h"
#include "gemwmlib.h"
#include "gemqueue.h"
#include "gemmnlib.h"
#include "gemmint.h"
#include "gemgsxif.h"
#include "gemobjop.h"
#include "gemgraf.h"
#include "gemctrl.h"
#include "gem_rsc.h"
#include "rectfunc.h"

#include "string.h"
#include "gemdos.h"
#include "intmath.h"
#include "asm.h"
#include "gemlayer.h"

/*
 *  defines
 */


/*
 * MiNT mode, as in MultiTOS: the active program (the one whose menu bar is
 * shown) may have no window open while others do.  The highest window is
 * then not active: gl_wtop is NIL, and that window is in w_idle.  Else
 * w_idle is NIL.
 */
#define w_late      (ws->ws_late)

#define gl_newdesk  (ws->ws_newdesk)
#define gl_newroot  (ws->ws_newroot)

#define W_TREE      (ws->ws_tree)
#define W_ACTIVE    (ws->ws_active)


static const WORD gl_watype[NUM_ELEM] =
{
    G_IBOX,         /* W_BOX        */
    G_BOX,          /* W_TITLE      */
    G_BOXCHAR,      /* W_CLOSER     */
    G_BOXTEXT,      /* W_NAME       */
    G_BOXCHAR,      /* W_FULLER     */
    G_BOXTEXT,      /* W_INFO       */
    G_IBOX,         /* W_DATA       */
    G_IBOX,         /* W_WORK       */
    G_BOXCHAR,      /* W_SIZER      */
    G_BOX,          /* W_VBAR       */
    G_BOXCHAR,      /* W_UPARROW    */
    G_BOXCHAR,      /* W_DNARROW    */
    G_BOX,          /* W_VSLIDE     */
    G_BOX,          /* W_VELEV      */
    G_BOX,          /* W_HBAR       */
    G_BOXCHAR,      /* W_LFARROW    */
    G_BOXCHAR,      /* W_RTARROW    */
    G_BOX,          /* W_HSLIDE     */
    G_BOX,          /* W_HELEV      */
    G_BOXCHAR,      /* W_SMALLER    */
    G_BOXCHAR       /* W_BOTTOMER   */
};

static const LONG gl_waspec[NUM_ELEM] =
{
    0x00011101L,    /* W_BOX        */
    0x00011101L,    /* W_TITLE      */
    0x05011101L,    /* W_CLOSER     */
    0x0L,           /* W_NAME       */
    0x07011101L,    /* W_FULLER     */
    0x0L,           /* W_INFO       */
    0x00001101L,    /* W_DATA       */
    0x00001101L,    /* W_WORK       */
    0x06011101L,    /* W_SIZER      */
    0x00011101L,    /* W_VBAR       */
    0x01011101L,    /* W_UPARROW    */
    0x02011101L,    /* W_DNARROW    */
    0x00011111L,    /* W_VSLIDE     */
    0x00011101L,    /* W_VELEV      */
    0x00011101L,    /* W_HBAR       */
    0x04011101L,    /* W_LFARROW    */
    0x03011101L,    /* W_RTARROW    */
    0x00011111L,    /* W_HSLIDE     */
    0x00011101L,    /* W_HELEV      */
    0x7f011101L,    /* W_SMALLER: the same character as in MultiTOS */
    0x00011101L | ((LONG)SYM_DEPTH << 24)       /* W_BOTTOMER: see just_draw() */
};

#if CONF_WITH_3D_OBJECTS
static const WORD gl_3dflags[NUM_ELEM] =
{
    FL3DNONE,       /* W_BOX        */
    FL3DNONE,       /* W_TITLE      */
    FL3DACT,        /* W_CLOSER     */
    FL3DNONE,       /* W_NAME - may be altered by w_bldactive() */
    FL3DACT,        /* W_FULLER     */
    FL3DNONE,       /* W_INFO       */
    FL3DNONE,       /* W_DATA       */
    FL3DNONE,       /* W_WORK       */
    FL3DACT,        /* W_SIZER      */
    FL3DNONE,       /* W_VBAR       */
    FL3DACT,        /* W_UPARROW    */
    FL3DACT,        /* W_DNARROW    */
    FL3DNONE,       /* W_VSLIDE     */
    FL3DACT,        /* W_VELEV      */
    FL3DNONE,       /* W_HBAR       */
    FL3DACT,        /* W_LFARROW    */
    FL3DACT,        /* W_RTARROW    */
    FL3DNONE,       /* W_HSLIDE     */
    FL3DACT,        /* W_HELEV      */
    FL3DACT,        /* W_SMALLER    */
    FL3DACT         /* W_BOTTOMER   */
};

static const char empty_name[] = "";
#endif

#if CONF_WITH_WINDOW_COLOURS && !CONF_WITH_WORKSPACES
/*
 * default TEDINFO colour words for window gadgets
 */
static WORD gl_wtcolor[NUM_ELEM];   /* when window is topped */
static WORD gl_wbcolor[NUM_ELEM];   /* when window is untopped */
#endif

#define gl_aname    (ws->ws_aname)
#define gl_ainfo    (ws->ws_ainfo)

/*
 * te_color defines for topped/untopped window names
 *
 * for both, border colour = 1, text colour = 1
 */
#define TOPPED_COLOR    0x11a1      /* opaque, fill pattern 2, fill colour 1 */
#define UNTOPPED_COLOR  0x1100      /* transparent, hollow, fill colour 0 */

/* initialisation values for gl_aname, gl_ainfo */
static const TEDINFO gl_asamp =
{
    NULL, NULL, NULL, IBM, 0, TE_LEFT, UNTOPPED_COLOR, 0, 1, 80, 80
};

#define wind_msg    (ws->ws_windmsg)


static void wm_mktop(WORD w_handle);


static void icon_size(GRECT *pt);


#if CONF_WITH_3D_OBJECTS && !CONF_WITH_WORKSPACES
/*
 * adjusted width & height of window elements
 */
static WORD adj_wbox;
static WORD adj_hbox;
#endif


static void w_nilit(WORD num, OBJECT olist[])
{
    while(num--)
    {
        olist[num].ob_next = olist[num].ob_head = olist[num].ob_tail = NIL;
    }
}


/*
 *  Routine to add a child object to a parent object.  The child
 *  is added at the end of the parent's current sibling list.
 *  It is also initialized.
 */
static void w_obadd(OBJECT olist[], WORD parent, WORD child)
{
    WORD lastkid;

    if ((parent != NIL) && (child != NIL))
    {
        olist[child].ob_next = parent;

        lastkid = olist[parent].ob_tail;
        if (lastkid == NIL)
            olist[parent].ob_head = child;
        else
            olist[lastkid].ob_next = child;

        olist[parent].ob_tail = child;
    }
}


#if CONF_WITH_WORKSPACES
/* so far from the dock is a window that has to keep clear of it */
#define CLEAR_OF    4

/* WF_TAB + 8, where windows are layers: it is above all others, and never the active one */
static BOOL w_floats(WORD wh)
{
    return gl_layers && (gl_win[wh].w_tab[0] & 8);
}


/* the highest one that can be active, or NIL */
static WORD w_tail(void)
{
    WORD wh, top = NIL;

    for (wh = W_TREE[ROOT].ob_head; (wh != NIL) && (wh != ROOT); wh = W_TREE[wh].ob_next)
        if (!w_floats(wh))
            top = wh;

    return top;
}


/* another one has come to the top: those that float go above it again, in their order */
static void w_floatup(void)
{
    WORD wh, next, top = w_tail();

    if (!gl_layers || (top == NIL) || (gl_win[top].w_tab[0] & 32))     /* (it wants to cover them, too) */
        return;
    for (wh = W_TREE[ROOT].ob_head; wh != top; wh = next)
    {
        next = W_TREE[wh].ob_next;
        if (w_floats(wh))
            ob_order(gl_wtree, wh, NIL);
    }
}
#else
# define w_floats(wh)   FALSE
# define w_tail()       (W_TREE[ROOT].ob_tail)
# define w_floatup()
#endif


static void w_setup(AESPD *ppd, WORD w_handle, WORD kind)
{
    WINDOW *pwin;
    WORD i;
    MAYBE_UNUSED(i);

    pwin = &gl_win[w_handle];
    pwin->w_owner = ppd;
    pwin->w_flags = VF_INUSE;
    pwin->w_kind = kind;
    pwin->w_pname = "";
    pwin->w_pinfo = "";
    pwin->w_hslide = pwin->w_vslide = 0;    /* slider at left/top   */
    pwin->w_hslsiz = pwin->w_vslsiz = -1;   /* use default size     */
    pwin->w_tools = NULL;
    pwin->w_glass[0] = 100;                 /* one does not see through it */
    pwin->w_glass[1] = pwin->w_glass[2] = pwin->w_glass[3] = 0;
    pwin->w_tab[0] = pwin->w_tab[1] = pwin->w_tab[2] = 0;

#if CONF_WITH_WINDOW_COLOURS
    /* set default window object colours */
    for (i = 0; i < NUM_ELEM; i++)
    {
        pwin->w_tcolor[i] = gl_wtcolor[i];
        pwin->w_bcolor[i] = gl_wbcolor[i];
    }
#endif
}


static GRECT *w_getxptr(WORD which, WORD w_handle)
{
    /* FIXME: Probably remove the GRECT typecasts in this function */
    WINDOW *pwin = &gl_win[w_handle];

    switch(which)
    {
    case WS_CURR:
    case WS_TRUE:
        return (GRECT *)&W_TREE[w_handle].ob_x;
    case WS_PREV:
        return &pwin->w_prev;
    case WS_WORK:
        return &pwin->w_work;
    case WS_FULL:
        return &pwin->w_full;
    }

    return NULL;
}


/* Get the size (x,y,w,h) of the window */
void w_getsize(WORD which, WORD w_handle, GRECT *pt)
{
    rc_copy(w_getxptr(which, w_handle), pt);
    if ((which == WS_TRUE) && pt->g_w && pt->g_h)
    {
        pt->g_w += DROP_SHADOW_SIZE;
        pt->g_h += DROP_SHADOW_SIZE;
    }
}


static void w_setsize(WORD which, WORD w_handle, GRECT *pt)
{
    rc_copy(pt, w_getxptr(which, w_handle));
}


#if CONF_WITH_WORKSPACES
/* the area for windows is another one: WSO_BARE */
void wm_deskarea(void)
{
    w_setsize(WS_FULL, DESKWH, &gl_rfull);
    w_setsize(WS_WORK, DESKWH, &gl_rfull);
    wm_again();
}
#endif


static void w_adjust( WORD parent, WORD obj, WORD x, WORD y,  WORD w, WORD h)
{
    W_ACTIVE[obj].ob_x = x;
    W_ACTIVE[obj].ob_y = y;
    W_ACTIVE[obj].ob_width = w;
    W_ACTIVE[obj].ob_height = h;

    W_ACTIVE[obj].ob_head = W_ACTIVE[obj].ob_tail = NIL;
    w_obadd(W_ACTIVE, parent, obj);
}


/*
 *  Walk the list and draw the parts of the window tree owned by this window
 */
static void do_walk(WORD wh, OBJECT *tree, WORD obj, WORD depth, GRECT *pc)
{
    ORECT   *po;
    GRECT   t;
    WORD    aim;

    if (wh == NIL)
        return;

    /* clip to screen */
    if (pc)
        rc_intersect(&gl_rfull, pc);
    else
        pc = &gl_rfull;

    /* walk owner rectangle list */
    aim = lay_aim(wh);
    for (po = gl_win[wh].w_rlist; po; po = po->o_link)
    {
        rc_copy(&po->o_gr, &t);
        /* intersect owner rectangle with clip rectangles */
        if (rc_intersect(pc, &t))
        {
            /* set clip and draw */
            gsx_sclip(&t);
            ob_draw(tree, obj, depth);
        }
    }
    lay_aim(aim);
}


static WORD w_top(void)
{
    return (gl_wtop != NIL) ? gl_wtop : DESKWH;
}


void w_setactive(void)
{
    GRECT   d;
    WORD    wh;
    AESPD   *ppd;

    wh = w_top();
    w_getsize(WS_WORK, wh, &d);
    ppd = gl_win[wh].w_owner;

    if (gl_win[wh].w_flags & VF_ICON)   /* clicks in it are for us */
        rc_copy(&gl_rzero, &d);

    if (w_idle != NIL)      /* the keyboard is the active program's, */
    {                       /* the mouse whoever's it is over        */
        rc_copy(&gl_rzero, &d);
        ppd = gl_mnppd;
    }

    if (fm_focus() != NULL)
    {
        ppd = fm_focus()->d_owner;
        rc_copy(&fm_focus()->d_r, &d);
    }

    if (fm_modal())         /* not before the dialog is over */
    {
        if (ppd != NULL)
            fm_setown(ppd, &d);
        return;
    }

    /* BUGFIX 2.1: don't chg own if null */
    if (ppd != NULL)
        ct_chgown(ppd, &d);
}


#if CONF_WITH_WORKSPACES
/*
 * a program has taken its background away (WF_NEWDESK with NULL), or has ended: the
 * one of the desktop is there again, and gets its clicks.  FALSE: there is none
 */
static BOOL wm_olddesk(void)
{
    AESPD *p = gl_mint ? ws_desktop(ws) : NULL;

    if (!p || (p == rlr) || !p->p_newdesk)
        return FALSE;
    gl_newdesk = p->p_newdesk;
    gl_newroot = p->p_newroot;
    gl_win[DESKWH].w_owner = p;

    return TRUE;
}

/* p (rlr) has ended */
void wm_nodesk(AESPD *p)
{
    BOOL was = p->p_newdesk && (gl_newdesk == p->p_newdesk) && (gl_win[DESKWH].w_owner == p);

    p->p_newdesk = NULL;
    if (!was)
        return;
    gl_newdesk = NULL;                  /* its memory is not there any more */
    wm_olddesk();
    w_drawdesk(&gl_rfull);
}
#endif


/*
 *  Draw the desktop background pattern underneath the current set of windows
 */
void w_drawdesk(GRECT *pc)
{
    OBJECT  *tree;
    WORD    depth;
    WORD    root;

    if (gl_newdesk)
    {
        tree = gl_newdesk;
        depth = MAX_DEPTH;
        root = gl_newroot;
    }
    else
    {
        tree = gl_wtree;
        depth = 0;
        root = ROOT;
    }

    do_walk(DESKWH, tree, root, depth, pc);
}


#if CONF_WITH_3D_OBJECTS
static BOOL no_vslide, no_hslide;       /* see w_bldvbar() */
#endif

static void w_cpwalk(WORD wh, WORD obj, WORD depth, BOOL usetrue)
{
    GRECT   c;

    if (w_floats(wh))                   /* it has no border, and no shadow */
        return;

    if (wh == NIL)          /* no window is active */
        return;

    /* start with window's true size as clip */
    if (usetrue)
        w_getsize(WS_TRUE, wh, &c);
    else
    {
        gsx_gclip(&c);      /* use global clip */
        c.g_w += DROP_SHADOW_SIZE;  /* add in drop shadow   */
        c.g_h += DROP_SHADOW_SIZE;
    }

    w_bldactive(wh);
#if CONF_WITH_3D_OBJECTS
    if (((obj == W_VSLIDE) && no_vslide) || ((obj == W_HSLIDE) && no_hslide))
        return;                         /* there is no room for it */
#endif
    do_walk(wh, gl_awind, obj, depth, &c);
}


/* The title of a window that is not the active one: with few colours it is drawn with a
 * pattern of white dots; else in grey, which w_setcolor() sees to */
static WORD name_state(BOOL istop)
{
    return (istop || (gl_nplanes >= 4)) ? NORMAL : DISABLED;
}


static void w_setcolor(WINDOW *pw, WORD gadget, BOOL istop)
{
#if CONF_WITH_WINDOW_COLOURS
    WORD color;
    OBJECT *obj;

    color = istop ? pw->w_tcolor[gadget] : pw->w_bcolor[gadget];

    /* chosen for 16 colours or more, and this workspace has 2 or 4: as at the start */
    if ((gl_nplanes < 4) && ((color & 0xc00c) != 0))
    {
        color = 0x1101;
        if ((gadget == W_NAME) && istop)
            color |= 0xa0;
        else if ((gadget == W_VSLIDE) || (gadget == W_HSLIDE))
            color |= 0x10;
    }

    if ((gl_nplanes >= 4) && !istop && ((color & 0xff00) == 0x1100))
        color = (color & 0x00ff) | 0x9900;      /* nobody has chosen: dark grey */

    obj = &W_ACTIVE[gadget];
    if ((obj->ob_type&0xff) == G_BOXTEXT)
        ((TEDINFO *)(obj->ob_spec))->te_color = color;
    else
        obj->ob_spec = (obj->ob_spec & 0xffff0000L) | (UWORD)color;
#endif
}


#if CONF_WITH_3D_OBJECTS
/*
 * main routines to build a window with 3D objects
 */
/*
 * In a window that is not high (or wide) enough for both arrows and a slider there is
 * no slider, only a bar behind the arrows, and they share what room there is.  Else they
 * would be drawn over each other.
 */
#define LEAST(box)  (3 * (box))

/* how wide the vertical one is and how high the other: with the edges, and without them */
static WORD bar_w, bar_h, bar_iw, bar_ih;
static BOOL bar_pairs;                  /* two arrows at each end, as BeOS has them, */
static BOOL bar_end;                    /* or both together at the end */

/* as in Atari's AES 4: the track of a slider has a line of its own before the arrow */
#if CONF_WITH_LAYERS
#define TRACK_END 0
#else
#define TRACK_END 1
#endif

/* how long the slider is in a track of that length, with its two edges */
static WORD elev_size(WORD track, WORD least, WORD box, WORD permille)
{
#if CONF_WITH_LAYERS
    return (permille == -1) ? least : max(least, mul_div(track, permille, 1000));
#else
    /* to the dot what Atari's AES 4 has */
    return 1 + ((permille == -1) ? box : max(box, mul_div(track - 1, permille, 1000)));
#endif
}

static void w_bldvbar(UWORD kind, BOOL istop, WINDOW *pw, WORD x, WORD y, WORD w, WORD h)
{
    WORD size, posn, arrow = bar_ih, step = bar_h;

    w_setcolor(pw, W_VBAR, istop);
    w_adjust(W_DATA, W_VBAR, x, y, bar_w, h);

    y = 0;
    no_vslide = (kind & UPARROW) && (kind & DNARROW) && (h < LEAST(bar_h));
    if (no_vslide && (h < 2 * bar_h + 1))
    {
        step = h / 2;
        arrow = step - (bar_h - bar_ih);
        if (arrow < 4)
            return;
    }
    else if (bar_pairs && (kind & UPARROW) && (kind & DNARROW) && (h > 7 * bar_h))
    {
        step = 2 * bar_h;
        arrow = step - (bar_h - bar_ih);
    }

    if (bar_end && (kind & UPARROW) && (kind & DNARROW) && !no_vslide)
    {
        h -= 2 * step;
        w_setcolor(pw, W_UPARROW, istop);
        w_adjust(W_VBAR, W_UPARROW, ADJ3DSTD, h+ADJ3DSTD-1, bar_iw, arrow);
        w_setcolor(pw, W_DNARROW, istop);
        w_adjust(W_VBAR, W_DNARROW, ADJ3DSTD, h+step+ADJ3DSTD-1, bar_iw, arrow);
        kind &= ~(UPARROW | DNARROW);
    }

    if (kind & UPARROW)
    {
        w_setcolor(pw, W_UPARROW, istop);
        w_adjust(W_VBAR, W_UPARROW, ADJ3DSTD, y+ADJ3DSTD, bar_iw, arrow);
        y += step;          /* adjust y for VSLIDE */
        h -= step;          /* adjust h for VSLIDE */
    }

    if (kind & DNARROW)
    {
        h -= step;          /* adjust h for DNARROW, VSLIDE */
        w_setcolor(pw, W_DNARROW, istop);
        w_adjust(W_VBAR, W_DNARROW, ADJ3DSTD, y+h+ADJ3DSTD-1, bar_iw, arrow);
    }

    if ((kind & VSLIDE) && !no_vslide)
    {
        w_setcolor(pw, W_VSLIDE, istop);
        w_adjust(W_VBAR, W_VSLIDE, 0, y, bar_w, h - TRACK_END);
        size = elev_size(h, bar_ih, gl_hbox, pw->w_vslsiz);
        posn = mul_div(h-size, pw->w_vslide, 1000);
        w_setcolor(pw, W_VELEV, istop);
        w_adjust(W_VSLIDE, W_VELEV, ADJ3DSTD, posn+ADJ3DSTD, bar_iw, size-2*ADJ3DSTD-1);
    }
}


static void w_bldhbar(UWORD kind, BOOL istop, WINDOW *pw, WORD x, WORD y, WORD w, WORD h)
{
    WORD size, posn, arrow = bar_iw, step = bar_w;

    w_setcolor(pw, W_HBAR, istop);
    w_adjust(W_DATA, W_HBAR, x, y, w, bar_h);

    x = 0;
    no_hslide = (kind & LFARROW) && (kind & RTARROW) && (w < LEAST(bar_w));
    if (no_hslide && (w < 2 * bar_w + 1))
    {
        step = w / 2;
        arrow = step - (bar_w - bar_iw);
        if (arrow < 4)
            return;
    }
    else if (bar_pairs && (kind & LFARROW) && (kind & RTARROW) && (w > 7 * bar_w))
    {
        step = 2 * bar_w;
        arrow = step - (bar_w - bar_iw);
    }

    if (bar_end && (kind & LFARROW) && (kind & RTARROW) && !no_hslide)
    {
        w -= 2 * step;
        w_setcolor(pw, W_LFARROW, istop);
        w_adjust(W_HBAR, W_LFARROW, w+ADJ3DSTD-1, ADJ3DSTD, arrow, bar_ih);
        w_setcolor(pw, W_RTARROW, istop);
        w_adjust(W_HBAR, W_RTARROW, w+step+ADJ3DSTD-1, ADJ3DSTD, arrow, bar_ih);
        kind &= ~(LFARROW | RTARROW);
    }

    if (kind & LFARROW)
    {
        w_setcolor(pw, W_LFARROW, istop);
        w_adjust(W_HBAR, W_LFARROW, x+ADJ3DSTD, ADJ3DSTD, arrow, bar_ih);
        x += step;          /* adjust x for HSLIDE */
        w -= step;          /* adjust w for HSLIDE */
    }

    if (kind & RTARROW)
    {
        w -= step;          /* adjust w for RTARROW, HSLIDE */
        w_setcolor(pw, W_RTARROW, istop);
        w_adjust(W_HBAR, W_RTARROW, x+w-1+ADJ3DSTD, ADJ3DSTD, arrow, bar_ih);
    }

    if ((kind & HSLIDE) && !no_hslide)
    {
        w_setcolor(pw, W_HSLIDE, istop);
        w_adjust(W_HBAR, W_HSLIDE, x, 0, w - TRACK_END, bar_h);
        size = elev_size(w, bar_iw, gl_wbox, pw->w_hslsiz);
        posn = mul_div(w-size, pw->w_hslide, 1000);
        w_setcolor(pw, W_HELEV, istop);
        w_adjust(W_HSLIDE, W_HELEV, posn+ADJ3DSTD, ADJ3DSTD, size-2*ADJ3DSTD-1, bar_ih);
    }
}


#if CONF_WITH_WORKSPACES
/*
 * The title bars can look as those of other systems (AIS_THEME, WF_TAB): the Mac draws
 * them so (host/theme.c), and we put the gadgets where that system has them.
 */
#define TH_HAIKU    1
#define TH_AMIGA1   3
#define TH_AMIGA3   4
#define TH_PLATINUM 6
#define TH_AQUA     7
#define TH_NEXT     8
#define THEMES      10
enum { TG_NONE = -1, TG_CLOSER, TG_FULLER, TG_ICON, TG_DEPTH };

static const struct
{
    SBYTE left[3];                   /* from the left edge on */
    SBYTE right[4];                  /* from the right edge on */
    SBYTE just;                      /* the name: TE_LEFT, or in the middle */
} looks[THEMES] =
{
    { { TG_CLOSER, TG_NONE, TG_NONE }, { TG_FULLER, TG_ICON, TG_DEPTH, TG_NONE }, TE_CNTR },    /* GEM */
    { { TG_CLOSER, TG_NONE, TG_NONE }, { TG_FULLER, TG_ICON, TG_NONE, TG_NONE }, TE_CNTR },     /* BeOS, Haiku */
    { { TG_DEPTH, TG_NONE, TG_NONE }, { TG_CLOSER, TG_FULLER, TG_ICON, TG_NONE }, TE_LEFT },    /* Windows 95 */
    { { TG_CLOSER, TG_NONE, TG_NONE }, { TG_DEPTH, TG_FULLER, TG_NONE, TG_NONE }, TE_LEFT },    /* Amiga 1.3 */
    { { TG_CLOSER, TG_NONE, TG_NONE }, { TG_DEPTH, TG_FULLER, TG_NONE, TG_NONE }, TE_LEFT },    /* Amiga 3 */
    { { TG_CLOSER, TG_NONE, TG_NONE }, { TG_ICON, TG_FULLER, TG_DEPTH, TG_NONE }, TE_CNTR },    /* Classic Mac */
    { { TG_CLOSER, TG_NONE, TG_NONE }, { TG_ICON, TG_FULLER, TG_DEPTH, TG_NONE }, TE_CNTR },    /* Platinum */
    { { TG_CLOSER, TG_ICON, TG_FULLER }, { TG_DEPTH, TG_NONE, TG_NONE, TG_NONE }, TE_CNTR },    /* Aqua */
    { { TG_ICON, TG_NONE, TG_NONE }, { TG_CLOSER, TG_FULLER, TG_DEPTH, TG_NONE }, TE_CNTR },    /* NeXTSTEP */
    { { TG_DEPTH, TG_CLOSER, TG_NONE }, { TG_FULLER, TG_ICON, TG_NONE, TG_NONE }, TE_CNTR }     /* RISC OS */
};


/*
 * How wide the place of a gadget in the title bar is.  On the Amiga they were wider than high,
 * but for the closer of 3; 1.3 had two for the depth: to the back, and to the front.  The Mac
 * has the same numbers: theme_wide() of host/theme.c
 */
static WORD title_wide(WORD theme, WORD tg)
{
    WORD cell;

    if ((theme != TH_AMIGA1) && (theme != TH_AMIGA3))
        return adj_wbox;
    cell = mul_div(adj_hbox, (theme == TH_AMIGA1) ? 24 : 22, 20);
    if (theme == TH_AMIGA1)
        return (tg == TG_CLOSER) ? cell + 4 : (tg == TG_DEPTH) ? 2 * cell + 5 : cell;

    return (tg == TG_CLOSER) ? cell * 3 / 4 : cell;
}


/* the theme of a window: what its program wants, else what the user has chosen */
static WORD theme_of(WORD wh)
{
    WINDOW *pw = &gl_win[wh];
    WORD n;

    if (!gl_layers || (pw->w_flags & VF_ICON) || !(pw->w_kind & (NAME | MOVER)))
        return 0;
    n = (pw->w_tab[0] >> 8) & 0xff;
    if (n)
        n--;
    else if (pw->w_tab[0] & 2)
        n = TH_HAIKU;
    else
        n = ws_look();

    return (n < THEMES) ? n : 0;
}


/* so wide are the scroll bars of a theme, as they were in that system; 0: as our gadgets are */
static WORD theme_bar(WORD theme)
{
    static const UBYTE wide[THEMES] = { 0, 15, 17, 17, 19, 17, 17, 16, 20, 0 };

    return wide[theme];
}


/* a size box without any bars: it is at the right then, but on the Amiga 3 below */
static BOOL sizer_low(WORD theme, UWORD kind)
{
    return (theme == TH_AMIGA3) && (kind & SIZER) && !(kind & (VGADGETS | HGADGETS));
}


/*
 * Many have a frame around the work area and the bars: how wide it is at the left, the top, the
 * right and the bottom.  Only BeOS has it below the title, too; on the Amiga the bars are in it
 */
static WORD theme_edge(WORD theme, UWORD kind, GRECT *pt)
{
    static const UBYTE wide[THEMES] = { 0, 5, 4, 4, 4, 0, 6, 0, 0, 0 };
    WORD n = wide[theme];

    r_set(pt, n, (theme == TH_HAIKU) ? n : 0, n, n);
    if ((theme == TH_AMIGA1) || (theme == TH_AMIGA3))
    {
        BOOL low = sizer_low(theme, kind);

        if ((kind & VGADGETS) || ((kind & SIZER) && !(kind & HGADGETS) && !low))
            pt->g_w = 0;
        if ((kind & HGADGETS) || low)
            pt->g_h = 0;
    }

    return n;
}


/* where the arrows are: at both ends, there with the other one beside it, or both at the end */
enum { ARROWS_APART, ARROWS_PAIRS, ARROWS_END };

static WORD theme_arrows(WORD theme)
{
    return (theme == TH_HAIKU) ? ARROWS_PAIRS
         : ((theme == TH_AMIGA3) || (theme == TH_PLATINUM) || (theme == TH_AQUA) || (theme == TH_NEXT)) ? ARROWS_END : ARROWS_APART;
}


/* does the window have such a frame?  It is moved by that, too */
BOOL wm_hasedge(WORD wh)
{
    GRECT t;

    return theme_edge(theme_of(wh), 0, &t) != 0;
}


/* has it one gadget to the back and another one to the front, side by side? */
BOOL wm_twodepths(WORD wh)
{
    return theme_of(wh) == TH_AMIGA1;
}


/*
 * The gadget that is pressed at the moment, for a theme: 1 closer, 2 fuller, 3 iconifier, 4 depth,
 * 5 the second one of these, 6 to 9 the arrows up, down, left and right.  gadget 0: none
 */
static WORD press_wh, press_what;

WORD wm_pressed(WORD wh)
{
    return (wh == press_wh) ? press_what : 0;
}


void wm_press(WORD wh, WORD gadget)
{
    static const UBYTE known[10] = { 0, W_CLOSER, W_FULLER, W_SMALLER, W_BOTTOMER, 0, W_UPARROW, W_DNARROW, W_LFARROW, W_RTARROW };
    WORD i, what = 0, where[5];

    if (!gl_layers)
        return;
    for (i = 1; gadget && (i < 10); i++)
        if (known[i] == gadget)
            what = i;
    if ((what == 4) && wm_twodepths(wh))
    {
        wm_gadgets(wh, where);
        if (W_ACTIVE[W_BOTTOMER].ob_x >= where[4] + where[0])
            what = 5;
    }
    if ((wm_pressed(wh) != what) && theme_of(wh))
    {
        press_wh = wh;
        press_what = what;
        lay_sync();
    }
}


/* one without a gadget to iconify it: with Control that is the one for the depth */
BOOL wm_noicon(WORD wh)
{
    WORD theme = theme_of(wh);

    return (theme == TH_AMIGA1) || (theme == TH_AMIGA3);
}


BOOL wm_haspairs(WORD wh)
{
    return theme_arrows(theme_of(wh)) == ARROWS_PAIRS;
}


/* is its title bar only as wide as what is in it? */
static BOOL is_tab(WORD wh)
{
    return gl_layers && ((gl_win[wh].w_tab[0] & 1) || (theme_of(wh) == TH_HAIKU))
        && (gl_win[wh].w_kind & NAME) && !(gl_win[wh].w_flags & VF_ICON);
}


/* which gadgets it has: bits, by TG_xxx */
static WORD has_gadgets(WORD wh, WORD width)
{
    WINDOW *pw = &gl_win[wh];
    WORD n = 0, k;

    if (pw->w_kind & CLOSER)
    {
        n |= 1 << TG_CLOSER;
        width -= adj_wbox;
    }
    if (pw->w_kind & FULLER)
    {
        n |= 1 << TG_FULLER;
        width -= adj_wbox;
    }
    /*
     * MiNT mode: next to it, on each window that has a title and is wide
     * enough: iconify, and depth.  There is one gadget for the depth, as
     * on the Amiga: the window goes behind the others, or, if it is not
     * the active one, to the front.
     */
    if (gl_mint && gl_setting[AIS_GADGETS] && (pw->w_kind & (NAME | MOVER)) && !(pw->w_flags & VF_ICON)
     && ((width >= 7 * adj_wbox) || is_tab(wh)))
    {
        k = theme_of(wh);
        if (k != TH_HAIKU)              /* BeOS had none */
            n |= 1 << TG_DEPTH;
        if ((k != TH_AMIGA1) && (k != TH_AMIGA3))       /* there: Control and the depth */
            n |= 1 << TG_ICON;
    }

    return n;
}


/* the width of the title bar of a window */
WORD wm_tab(WORD wh)
{
    WINDOW *pw = &gl_win[wh];
    GRECT cur;
    WORD w, i, n;

    w_getsize(WS_CURR, wh, &cur);
    if (!is_tab(wh))
        return cur.g_w;

    w = (strlen(pw->w_pname) + 1) * gl_wchar + 6 * ADJ3DSTD;
    n = has_gadgets(wh, cur.g_w);
    for (i = 0; i < 4; i++)
        if (n & (1 << i))
            w += title_wide(theme_of(wh), i);

    return min(w, cur.g_w);
}


/*
 * where its gadgets are, for the Mac: the width of one, then the closer, the fuller,
 * the iconifier and the depth, -1: there is none.  Returns the theme.
 */
WORD wm_gadgets(WORD wh, WORD *where)
{
    WORD i, k, n = theme_of(wh), width = wm_tab(wh), has = has_gadgets(wh, width), x;

    where[0] = title_wide(n, TG_FULLER);
    for (i = 0; i < 4; i++)
        where[1 + i] = -1;
    for (i = 0, x = 0; i < 3; i++)
    {
        k = looks[n].left[i];
        if ((k != TG_NONE) && (has & (1 << k)))
        {
            where[1 + k] = x;
            x += title_wide(n, k);
        }
    }
    for (i = 0, x = width; i < 4; i++)
    {
        k = looks[n].right[i];
        if ((k != TG_NONE) && (has & (1 << k)))
        {
            x -= title_wide(n, k);
            where[1 + k] = x;
        }
    }

    return n;
}


/* is x, y beside the tab of the window, where one sees what is behind it? */
static BOOL beside_tab(WORD wh, WORD x, WORD y)
{
    GRECT t;

    if ((wh <= 0) || !is_tab(wh))
        return FALSE;

    w_getsize(WS_CURR, wh, &t);

    return (y < t.g_y + adj_hbox) && (x >= t.g_x + wm_tab(wh));
}


#if CONF_WITH_LAYERS
/*
 * In a theme the Mac draws the whole frame (host/theme.c), and has to know where the line for
 * information, the bars, their arrows and sliders and the size box are: x, y, w, h of each, from
 * the corner of the window.  W_ACTIVE has them now
 */
static void tell_frame(WORD wh)
{
    static const UBYTE part[11] = { W_INFO, W_VBAR, W_UPARROW, W_DNARROW, W_VELEV, W_HBAR, W_LFARROW, W_RTARROW, W_HELEV, W_SIZER, W_DATA };
    WORD where[44], *p = where, i, x, y;

    for (i = 0; i < 11; i++, p += 4)
    {
        const OBJECT *ob = &W_ACTIVE[part[i]];

        p[0] = p[1] = p[2] = p[3] = 0;
        if ((ob->ob_next == NIL) || ((part[i] == W_VELEV) && no_vslide) || ((part[i] == W_HELEV) && no_hslide)
         || ((part[i] == W_SIZER) && !(gl_win[wh].w_kind & SIZER)))
            continue;
        ob_offset(W_ACTIVE, part[i], &x, &y);
        p[0] = x - W_ACTIVE[W_BOX].ob_x;
        p[1] = y - W_ACTIVE[W_BOX].ob_y;
        p[2] = ob->ob_width;
        p[3] = ob->ob_height;
    }
    lay_frame(wh, where);
}
#endif


WORD wm_titleheight(void)
{
    return adj_hbox;
}
#endif

void w_bldactive(WORD w_handle)
{
    BOOL    istop, havevbar, havehbar;
    WORD    kind;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wuninitialized"
    WORD    corner_x, corner_y;
#pragma GCC diagnostic pop
    GRECT   t;
    WORD    tempw;
#if CONF_WITH_WORKSPACES
    WORD    where[5], i, look;
    GRECT   edge;
#endif
    WINDOW  *pw;

    if (w_handle == NIL)
        return;

    pw = &gl_win[w_handle];

    istop = (gl_wtop == w_handle);  /* set if it is on top */
    kind = pw->w_kind;              /* get the kind of window */
    bar_w = adj_wbox;
    bar_h = adj_hbox;
#if CONF_WITH_WORKSPACES
    i = theme_bar(theme_of(w_handle));
    if (i)
        bar_w = bar_h = i;
    bar_pairs = theme_arrows(theme_of(w_handle)) == ARROWS_PAIRS;
    bar_end = theme_arrows(theme_of(w_handle)) == ARROWS_END;
#endif
    bar_iw = bar_w - (adj_wbox - gl_wbox);
    bar_ih = bar_h - (adj_hbox - gl_hbox);
#if CONF_WITH_WORKSPACES
    if ((pw->w_tab[1] || theme_of(w_handle)) && (pw->w_tabtop != istop))
        lay_sync();                 /* its title bar has another colour now */
#endif
    w_nilit(NUM_ELEM, W_ACTIVE);

    /* start adding pieces & adjusting sizes */
    gl_aname.te_ptext = (kind & NAME) ? pw->w_pname : (char *)empty_name;
    gl_ainfo.te_ptext = pw->w_pinfo;
    gl_aname.te_just = TE_CNTR;

    w_getsize(WS_CURR, w_handle, &t);
    W_ACTIVE[W_BOX].ob_x = t.g_x;
    W_ACTIVE[W_BOX].ob_y = t.g_y;
    W_ACTIVE[W_BOX].ob_width = t.g_w;
    W_ACTIVE[W_BOX].ob_height = t.g_h;
    w_setcolor(pw, W_BOX, istop);

    /* do title area */
    t.g_x = t.g_y = 0;
    if (kind & TGADGETS)
    {
        w_setcolor(pw, W_TITLE, istop);
#if CONF_WITH_WORKSPACES
        t.g_w = wm_tab(w_handle);
#endif
        w_adjust(W_BOX, W_TITLE, t.g_x, t.g_y, t.g_w, adj_hbox);
        tempw = t.g_w;
#if CONF_WITH_WORKSPACES
        look = wm_gadgets(w_handle, where);
        for (i = 0; i < 4; i++)
        {
            static const UBYTE object[4] = { W_CLOSER, W_FULLER, W_SMALLER, W_BOTTOMER };

            if (where[1 + i] < 0)
                continue;
            w_setcolor(pw, object[i], istop);
            tempw -= title_wide(look, i);
            w_adjust(W_TITLE, object[i], where[1 + i] + ADJ3DSTD, t.g_y + ADJ3DSTD,
                     gl_wbox + title_wide(look, i) - adj_wbox, gl_hbox);
            /* the name begins after those on the left */
            if (where[1 + i] == t.g_x)
                t.g_x += title_wide(look, i);
        }
        for (i = 0; i < 4; i++)         /* (they are not in this order) */
            if ((where[1 + i] >= 0) && (where[1 + i] == t.g_x) && (t.g_x < W_ACTIVE[W_TITLE].ob_width / 2))
                t.g_x += title_wide(look, i);
        gl_aname.te_just = looks[look].just;
        if (gl_aname.te_just == TE_LEFT)
        {
            i = (look == TH_AMIGA3) ? gl_wchar : gl_wchar / 2;  /* not right at the edge, or at a gadget */
            t.g_x += i;
            tempw -= i;
        }
#else
        if (kind & CLOSER)
        {
            w_setcolor(pw, W_CLOSER, istop);
            w_adjust(W_TITLE, W_CLOSER, t.g_x+ADJ3DSTD, t.g_y+ADJ3DSTD, gl_wbox, gl_hbox);
            t.g_x += adj_wbox;
            tempw -= adj_wbox;
        }
        if (kind & FULLER)
        {
            w_setcolor(pw, W_FULLER, istop);
            tempw -= adj_wbox;
            w_adjust(W_TITLE, W_FULLER, t.g_x+tempw+ADJ3DSTD, t.g_y+ADJ3DSTD, gl_wbox, gl_hbox);
        }
        /*
         * MiNT mode: next to it, on each window that has a title and is wide
         * enough: iconify, and depth.  There is one gadget for the depth, as
         * on the Amiga: the window goes behind the others, or, if it is not
         * the active one, to the front.
         */
        if (gl_mint && gl_setting[AIS_GADGETS] && (kind & (NAME | MOVER)) && !(pw->w_flags & VF_ICON)
         && (tempw >= 7 * adj_wbox))
        {
            w_setcolor(pw, W_SMALLER, istop);
            tempw -= adj_wbox;
            w_adjust(W_TITLE, W_SMALLER, t.g_x+tempw+ADJ3DSTD, t.g_y+ADJ3DSTD, gl_wbox, gl_hbox);
            w_setcolor(pw, W_BOTTOMER, istop);
            tempw -= adj_wbox;
            w_adjust(W_TITLE, W_BOTTOMER, t.g_x+tempw+ADJ3DSTD, t.g_y+ADJ3DSTD, gl_wbox, gl_hbox);
        }
#endif
        if (kind & NAME)
        {
            w_setcolor(pw, W_NAME, istop);
            tempw -= 2 * ADJ3DSTD;
            w_adjust(W_TITLE, W_NAME, t.g_x+ADJ3DSTD, t.g_y+ADJ3DSTD, tempw, gl_hbox);
            W_ACTIVE[W_NAME].ob_state = name_state(istop);
#if !CONF_WITH_WINDOW_COLOURS
            gl_aname.te_color = istop ? TOPPED_COLOR : UNTOPPED_COLOR;
#endif
        }
        else if (kind & MOVER)
        {
            /*
             * in TOS4, you may specify a MOVER gadget with no NAME gadget
             */
            tempw -= 2 * ADJ3DSTD;
            w_adjust(W_TITLE, W_NAME, t.g_x+ADJ3DSTD, t.g_y+ADJ3DSTD, tempw, gl_hbox);
            W_ACTIVE[W_NAME].ob_state = name_state(istop);
            gl_aname.te_color = 0;
        }

        W_ACTIVE[W_NAME].ob_flags = (kind & NAME) ? FL3DACT : FL3DNONE;

        t.g_x = 0;
        t.g_y += adj_hbox;
        t.g_h -= adj_hbox;
        t.g_w = W_ACTIVE[W_BOX].ob_width;
    }

#if CONF_WITH_WORKSPACES
    /* the frame of some themes */
    theme_edge(theme_of(w_handle), kind, &edge);
    t.g_x += edge.g_x;
    t.g_y += edge.g_y;
    t.g_w -= edge.g_x + edge.g_w;
    t.g_h -= edge.g_y + edge.g_h;
#endif

    /* do info area */
    if (kind & INFO)
    {
        w_setcolor(pw, W_INFO, istop);
        w_adjust(W_BOX, W_INFO, t.g_x, t.g_y, t.g_w, gl_hbox);
        t.g_y += gl_hbox;
        t.g_h -= gl_hbox;
    }

    /* do data area */
    w_adjust(W_BOX, W_DATA, t.g_x, t.g_y, t.g_w, t.g_h);

    /* determine whether we should display sizer & vertical/horizontal bars */
    havevbar = (kind & VGADGETS) ? TRUE : FALSE;
    havehbar = (kind & HGADGETS) ? TRUE : FALSE;

    /*
     * If we have a SIZER, we must draw a vertical bar and/or a horizontal
     * bar.  Atari TOS versions 1-3 always drew both, but TOS4 only draws
     * the one(s) containing other window elements.  If no other window
     * elements are present, it draws a vertical bar.  We do the same.
     */

    /* if we have both bars or a SIZER, we draw a corner element */
    corner_x = -1;          /* assume no corner (SIZER or dummy) */
    if ((havehbar && havevbar) || (kind & SIZER))
    {
        /* in line with the arrows: in low resolution the bars are a dot narrower */
        corner_x = t.g_w - bar_w + ADJ3DSTD;
        corner_y = t.g_h - bar_h + ADJ3DSTD;
    }
    /* if we have a SIZER but no bars, we draw a vertical bar */
    if ((!havevbar && !havehbar) && (kind & SIZER))
    {
#if CONF_WITH_WORKSPACES
        if (sizer_low(theme_of(w_handle), kind))
            havehbar = TRUE;
        else
#endif
        havevbar = TRUE;
    }

    /* do work area */
    t.g_x = t.g_y = 1;      /* allow a 1-pixel border */
    t.g_w -= 2;
    t.g_h -= 2;
    if (havevbar || (kind & SIZER))
        t.g_w -= (bar_w - 1);
    if (havehbar || (kind & SIZER))
        t.g_h -= (bar_h - 1);

    w_adjust(W_DATA, W_WORK, t.g_x, t.g_y, t.g_w, t.g_h);

    /* do vertical bar area */
    if (havevbar)
    {
        t.g_x += t.g_w;
        w_bldvbar(kind, istop, pw, t.g_x, 0, t.g_w+2, t.g_h+2);
    }

    /* do horizontal bar area */
    if (havehbar)
    {
        t.g_y += t.g_h;
        w_bldhbar(kind, istop, pw, 0, t.g_y, t.g_w+2, t.g_h+2);
    }

    /* do sizer area */
    if (corner_x >= 0)
    {
        w_setcolor(pw, W_SIZER, istop);
        w_adjust(W_DATA, W_SIZER, corner_x, corner_y, bar_iw, bar_ih);
        /* we only display the sizer indicator if we're really a SIZER */
        W_ACTIVE[W_SIZER].ob_spec &= 0x00ffffffL;   /* remove gadget char */
        if (kind & SIZER)
            W_ACTIVE[W_SIZER].ob_spec |= 0x06000000L;
    }
#if CONF_WITH_LAYERS
    if (gl_layers && (pw->w_flags & VF_ISOPEN) && theme_of(w_handle))
        tell_frame(w_handle);
#endif
}
#else
/*
 * main routines to build a window with old-style (non-3D) objects
 */
static void w_bldvbar(UWORD kind, BOOL istop, WINDOW *pw, WORD x, WORD y, WORD w, WORD h)
{
    WORD size, posn;

    /* set window widget colours according to topped/untopped status */
    w_setcolor(pw, W_VBAR, istop);
    w_setcolor(pw, W_UPARROW, istop);
    w_setcolor(pw, W_DNARROW, istop);
    w_setcolor(pw, W_VSLIDE, istop);
    w_setcolor(pw, W_VELEV, istop);

    w_adjust(W_DATA, W_VBAR, x, y, gl_wbox, h);
    x = y = 0;
    if (istop)
    {
        if (kind & UPARROW)
        {
            w_adjust(W_VBAR, W_UPARROW, x, y, gl_wbox, gl_hbox);
            y += (gl_hbox - 1);
            h -= (gl_hbox - 1);
        }
        if (kind & DNARROW)
        {
            w -= (gl_wbox - 1);
            h -= (gl_hbox - 1);
            w_adjust(W_VBAR, W_DNARROW, x, y + h - 1, gl_wbox, gl_hbox);
        }
        if (kind & VSLIDE)
        {
            w_adjust(W_VBAR, W_VSLIDE, x, y, gl_wbox, h);

            if (pw->w_vslsiz == -1)
                size = gl_hbox;
            else size = max(gl_hbox, mul_div_round(h, pw->w_vslsiz, 1000));
            posn = mul_div_round(h-size, pw->w_vslide, 1000);
            w_adjust(W_VSLIDE, W_VELEV, 0, posn, gl_wbox, size);
        }
    }
}


static void w_bldhbar(UWORD kind, BOOL istop, WINDOW *pw, WORD x, WORD y, WORD w, WORD h)
{
    WORD size, posn;

    /* set window widget colours according to topped/untopped status */
    w_setcolor(pw, W_HBAR, istop);
    w_setcolor(pw, W_LFARROW, istop);
    w_setcolor(pw, W_RTARROW, istop);
    w_setcolor(pw, W_HSLIDE, istop);
    w_setcolor(pw, W_HELEV, istop);

    w_adjust(W_DATA, W_HBAR, x, y, w, gl_hbox);
    x = y = 0;
    if (istop)
    {
        if (kind & LFARROW)
        {
            w_adjust(W_HBAR, W_LFARROW, x, y, gl_wbox, gl_hbox);
            x += (gl_wbox - 1);
            w -= (gl_wbox - 1);
        }
        if (kind & RTARROW)
        {
            w -= (gl_wbox - 1);
            h -= (gl_hbox - 1);
            w_adjust(W_HBAR, W_RTARROW, x + w - 1, y, gl_wbox, gl_hbox);
        }
        if (kind & HSLIDE)
        {
            w_adjust(W_HBAR, W_HSLIDE, x, y, w, gl_hbox);

            if (pw->w_hslsiz == -1)
                size = gl_wbox;
            else size = max(gl_wbox, mul_div_round(w, pw->w_hslsiz, 1000));
            posn = mul_div_round(w-size, pw->w_hslide, 1000);
            w_adjust(W_HSLIDE, W_HELEV, posn, 0, size, gl_hbox);
        }
    }
}


void w_bldactive(WORD w_handle)
{
    BOOL    istop;
    WORD    kind;
    WORD    havevbar;
    WORD    havehbar;
    WORD    sizer_x, sizer_y;
    GRECT   t;
    WORD    tempw;
    WINDOW  *pw;

    if (w_handle == NIL)
        return;

    pw = &gl_win[w_handle];

    istop = (gl_wtop == w_handle);  /* set if it is on top */
    kind = pw->w_kind;              /* get the kind of window */
    w_nilit(NUM_ELEM, W_ACTIVE);

    /* start adding pieces & adjusting sizes */
    gl_aname.te_ptext = pw->w_pname;
    gl_ainfo.te_ptext = pw->w_pinfo;
    gl_aname.te_just = TE_CNTR;

    w_getsize(WS_CURR, w_handle, &t);
    W_ACTIVE[W_BOX].ob_x = t.g_x;
    W_ACTIVE[W_BOX].ob_y = t.g_y;
    W_ACTIVE[W_BOX].ob_width = t.g_w;
    W_ACTIVE[W_BOX].ob_height = t.g_h;
    w_setcolor(pw, W_BOX, istop);

    /* do title area */
    t.g_x = t.g_y = 0;
    if (kind & (NAME|CLOSER|FULLER))
    {
        w_setcolor(pw, W_TITLE, istop);
        w_adjust(W_BOX, W_TITLE, t.g_x, t.g_y, t.g_w, gl_hbox);
        tempw = t.g_w;
        if (kind & CLOSER)
        {
            w_setcolor(pw, W_CLOSER, istop);
            if (istop)
            {
                w_adjust(W_TITLE, W_CLOSER, t.g_x, t.g_y, gl_wbox, gl_hbox);
                t.g_x += gl_wbox;
                tempw -= gl_wbox;
            }
        }
        if (kind & FULLER)
        {
            w_setcolor(pw, W_FULLER, istop);
            if (istop)
            {
                tempw -= gl_wbox;
                w_adjust(W_TITLE, W_FULLER, t.g_x+tempw, t.g_y, gl_wbox, gl_hbox);
            }
        }
        if (kind & NAME)
        {
            w_setcolor(pw, W_NAME, istop);
            w_adjust(W_TITLE, W_NAME, t.g_x, t.g_y, tempw, gl_hbox);
            W_ACTIVE[W_NAME].ob_state = name_state(istop);
#if !CONF_WITH_WINDOW_COLOURS
            gl_aname.te_color = istop ? TOPPED_COLOR : UNTOPPED_COLOR;
#endif
        }
        t.g_x = 0;
        t.g_y += (gl_hbox - 1);
        t.g_h -= (gl_hbox - 1);
    }

    /* do info area */
    if (kind & INFO)
    {
        w_setcolor(pw, W_INFO, istop);
        w_adjust(W_BOX, W_INFO, t.g_x, t.g_y, t.g_w, gl_hbox);
        t.g_y += (gl_hbox - 1);
        t.g_h -= (gl_hbox - 1);
    }

    /* do data area */
    w_adjust(W_BOX, W_DATA, t.g_x, t.g_y, t.g_w, t.g_h);

    /* determine whether we should display sizer & vertical/horizontal bars */
    havevbar = kind & (UPARROW | DNARROW | VSLIDE | SIZER);
    havehbar = kind & (LFARROW | RTARROW | HSLIDE | SIZER);

    /* remember sizer area (if needed) */
    sizer_x = -1;           /* assume no sizer */
    if (havevbar && havehbar)
    {
        sizer_x = t.g_w - gl_wbox;
        sizer_y = t.g_h - gl_hbox;
    }

    /* do work area */
    t.g_x = t.g_y = 1;      /* allow a 1-pixel border */
    t.g_w -= 2;
    t.g_h -= 2;
    if (havevbar)
        t.g_w -= (gl_wbox - 1);
    if (havehbar)
        t.g_h -= (gl_hbox - 1);

    w_adjust(W_DATA, W_WORK, t.g_x, t.g_y, t.g_w, t.g_h);

    /* do vertical bar area */
    if (havevbar)
    {
        t.g_x += t.g_w;
        w_bldvbar(kind, istop, pw, t.g_x, 0, t.g_w+2, t.g_h+2);
    }

    /* do horizontal bar area */
    if (havehbar)
    {
        t.g_y += t.g_h;
        w_bldhbar(kind, istop, pw, 0, t.g_y, t.g_w+2, t.g_h+2);
    }

    /* do sizer area */
    if (sizer_x >= 0)
    {
        w_setcolor(pw, W_SIZER, istop);
        w_adjust(W_DATA, W_SIZER, sizer_x, sizer_y, gl_wbox, gl_hbox);
        /* we only display the sizer indicator if we're topped */
        W_ACTIVE[W_SIZER].ob_spec &= 0x00ffffffL;   /* remove gadget char */
        if (istop && (kind & SIZER))
            W_ACTIVE[W_SIZER].ob_spec |= 0x06000000L;
    }
}
#endif


void ap_sendmsg(WORD ap_msg[], WORD type, AESPD *towhom,
                WORD w3, WORD w4, WORD w5, WORD w6, WORD w7)
{
    ap_msg[0] = type;
    ap_msg[1] = rlr->p_pid;
    ap_msg[2] = 0;
    ap_msg[3] = w3;
    ap_msg[4] = w4;
    ap_msg[5] = w5;
    ap_msg[6] = w6;
    ap_msg[7] = w7;
    ap_rdwr(MU_SDMSG, towhom, 16, ap_msg);
}


/*
 *  Walk down ORECT list and accumulate the union of all the owner rectangles
 */
static WORD w_union(ORECT *po, GRECT *pt)
{
    if (!po)
        return FALSE;

    rc_copy(&po->o_gr, pt);

    po = po->o_link;
    while (po)
    {
        rc_union(&po->o_gr, pt);
        po = po->o_link;
    }

    return TRUE;
}


/*
 * MiNT mode: send a redraw message without waiting.  We hold the screen,
 * and the owner of the window may be waiting for it, with a full queue:
 * the area is then kept until there is room (wm_lost()).
 */
static void post_redraw(AESPD *ppd, WORD wh, const GRECT *pt)
{
    WORD msg[8];
    WINDOW *pwin = &gl_win[wh];

    if (!ppd)
        return;

    msg[0] = WM_REDRAW;
    msg[1] = rlr->p_pid;
    msg[2] = 0;
    msg[3] = wh;
    rc_copy(pt, (GRECT *)&msg[4]);
    if (aq_post(ppd, msg))
        return;

    if (pwin->w_lost.g_w)
        rc_union(pt, &pwin->w_lost);
    else
        rc_copy(pt, &pwin->w_lost);
    ppd->p_flags |= AP_LOST;
}


/* process p has read a message: send it what had no room */
void wm_lost(AESPD *p)
{
    WORD wh;
    GRECT t;

    p->p_flags &= ~AP_LOST;
    for (wh = 0; wh < gl_nwin; wh++)
    {
        if ((gl_win[wh].w_owner != p) || !gl_win[wh].w_lost.g_w)
            continue;
        rc_copy(&gl_win[wh].w_lost, &t);
        gl_win[wh].w_lost.g_w = 0;
        post_redraw(p, wh, &t);
    }
}


/*
 * Iconified windows.  A program that asks for the gadget (SMALLER, AES 4.1) is
 * sent WM_ICONIFY and does the rest itself.  Most know nothing of it: their
 * windows are made small by us.  The owner does not see that: wind_get() returns
 * the size the window had, the rectangle list is empty, and there are no redraw
 * messages.  When the window is opened again it is drawn completely.
 */
#define ICON_W      (9 * gl_wchar + 6)
#define ICON_H      (3 * gl_hchar + gl_hchar / 2)

static void draw_icon(WORD wh, GRECT *pt)
{
    ORECT   *po;
    GRECT   t, w, c;
    AESPD   *p = gl_win[wh].w_owner;
    char    name[AP_NAMELEN+1];
    WORD    i, aim = lay_aim(wh);

    memcpy(name, p->p_name, AP_NAMELEN);
    for (i = AP_NAMELEN; (i > 0) && (name[i-1] <= ' '); i--)
        ;
    name[i] = '\0';

    w_getsize(WS_WORK, wh, &w);
    for (po = gl_win[wh].w_rlist; po; po = po->o_link)
    {
        rc_copy(&po->o_gr, &c);
        if (!rc_intersect(pt, &c) || !rc_intersect(&w, &c))
            continue;
        gsx_sclip(&c);
        gr_rect(WHITE, IP_SOLID, &w);
        /* a small window */
        r_set(&t, w.g_x + (w.g_w - 26) / 2, w.g_y + gl_hchar / 4, 26, 2 * gl_hchar - 2);
        gr_rect(BLACK, IP_SOLID, &t);
        t.g_x += 1;
        t.g_w -= 2;
        t.g_y += max(gl_hchar / 4, 2) + 1;
        t.g_h -= max(gl_hchar / 4, 2) + 2;
        gr_rect(WHITE, IP_SOLID, &t);
        r_set(&t, w.g_x, w.g_y + w.g_h - gl_hchar - 1, w.g_w, gl_hchar);
        gsx_attr(TRUE, MD_TRANS, BLACK);
        gr_gtext(TE_CNTR, IBM, name, &t);
    }
    lay_aim(aim);
}


/*
 * AES 4.1: a tool bar is a tree of the program's between the info line and the
 * work area.  The AES keeps it in its place, draws it, and sends WM_TOOLBAR for
 * a click.  Returns where it is, or NULL if there is none to be seen.
 */
static void calc_work(WORD wh, UWORD kind, const GRECT *pt, WORD *px, WORD *py, WORD *pw, WORD *ph);

static void draw_change(WORD w_handle, GRECT *pt);

static void calc(WORD theme, WORD wtype, UWORD kind, WORD x, WORD y, WORD w, WORD h,
                 WORD *px, WORD *py, WORD *pw, WORD *ph);

GRECT *wm_toolrect(WORD wh, GRECT *pt)
{
    WINDOW *pwin = &gl_win[wh];
    GRECT c;
    WORD h;

    if (!pwin->w_tools || (pwin->w_flags & VF_ICON))
        return NULL;
    w_getsize(WS_CURR, wh, pt);
    rc_copy(pt, &c);
    calc_work(wh, pwin->w_kind, &c, &pt->g_x, &pt->g_y, &pt->g_w, &pt->g_h);
    h = pwin->w_tools->ob_height;
    if (pt->g_h > h)
        pt->g_h = h;

    return pt;
}


/* the work area is what the elements and the tool bar leave */
static void set_work(WORD wh)
{
    WINDOW *pwin = &gl_win[wh];
    GRECT *pw = &pwin->w_work, c, t;

    w_getsize(WS_CURR, wh, &c);
    calc_work(wh, pwin->w_kind, &c,
            &pw->g_x, &pw->g_y, &pw->g_w, &pw->g_h);
    if (wm_toolrect(wh, &t))
    {
        pw->g_y += t.g_h;
        pw->g_h -= t.g_h;
        pwin->w_tools->ob_x = t.g_x;
        pwin->w_tools->ob_y = t.g_y;
        pwin->w_tools->ob_width = t.g_w;
    }
}


static void draw_tools(WORD wh, GRECT *pt)
{
    ORECT *po;
    GRECT t, c;
    WORD aim;

    if (!wm_toolrect(wh, &t) || !rc_intersect(pt, &t))
        return;
    aim = lay_aim(wh);
    for (po = gl_win[wh].w_rlist; po; po = po->o_link)
    {
        rc_copy(&po->o_gr, &c);
        if (rc_intersect(&t, &c))
        {
            gsx_sclip(&c);
            ob_draw(gl_win[wh].w_tools, ROOT, MAX_DEPTH);
        }
    }
    lay_aim(aim);
}


static void w_redraw(WORD w_handle, GRECT *pt)
{
    GRECT   t, d;
    AESPD   *ppd;

    if (gl_win[w_handle].w_flags & VF_AUTOICON)
    {
        draw_icon(w_handle, pt);
        return;
    }
    draw_tools(w_handle, pt);

    ppd = gl_win[w_handle].w_owner;

    /* make sure work rect and word rect intersect */
    rc_copy(pt, &t);
    w_getsize(WS_WORK, w_handle, &d);
    if (rc_intersect(&t, &d))
    {
        /* make sure window owns a rectangle */
        if (w_union(gl_win[w_handle].w_rlist, &d))
        {
            /* intersect redraw rect with union of owner rects */
            if (!rc_intersect(&d, &t))
                return;
            if (gl_mint)
                post_redraw(ppd, w_handle, &t);
            else
                ap_sendmsg(wind_msg, WM_REDRAW, ppd, w_handle, t.g_x, t.g_y, t.g_w, t.g_h);
        }
    }
}


/* a part of the top window that was not there to be copied */
static void w_strip(WORD wh, WORD x, WORD y, WORD x2, WORD y2)
{
    GRECT t;

    if ((x >= x2) || (y >= y2))
        return;
    r_set(&t, x, y, x2 - x, y2 - y);
    if (!rc_intersect(&gl_rfull, &t))
        return;
    gsx_sclip(&t);
    w_cpwalk(wh, 0, MAX_DEPTH, FALSE);
    w_redraw(wh, &t);
}


/*
 *  Call to move top window.  What can be seen of it is copied; what was beyond an edge
 *  of the screen, or has not been drawn yet, is drawn in the new place.  All uncovered
 *  portions of the desktop are redrawn by later calling w_update.
 */
static BOOL w_move(WORD w_handle, WORD *pstop, GRECT *prc)
{
    GRECT   s;      /* source */
    GRECT   d;      /* destination */
    GRECT   f;      /* what is copied: where to */
    GRECT   t;
    WORD    dx, dy;

    w_getsize(WS_PREV, w_handle, &s);
    s.g_w += DROP_SHADOW_SIZE;
    s.g_h += DROP_SHADOW_SIZE;
    w_getsize(WS_TRUE, w_handle, &d);
    d.g_w = s.g_w;
    d.g_h = s.g_h;
    dx = d.g_x - s.g_x;
    dy = d.g_y - s.g_y;
    *pstop = w_handle;

    rc_intersect(&gl_rfull, &s);
    rc_copy(&s, &f);
    f.g_x += dx;
    f.g_y += dy;
    gsx_moff();
    if (!rc_intersect(&gl_rfull, &f))
    {
        r_set(&f, 0, 0, 0, 0);
        w_strip(w_handle, d.g_x, d.g_y, d.g_x + d.g_w, d.g_y + d.g_h);
    }
    else
    {
        gsx_sclip(&gl_rfull);
        bb_screen(f.g_x - dx, f.g_y - dy, f.g_x, f.g_y, f.g_w, f.g_h);
        w_strip(w_handle, d.g_x, d.g_y, d.g_x + d.g_w, f.g_y);
        w_strip(w_handle, d.g_x, f.g_y + f.g_h, d.g_x + d.g_w, d.g_y + d.g_h);
        w_strip(w_handle, d.g_x, f.g_y, f.g_x, f.g_y + f.g_h);
        w_strip(w_handle, f.g_x + f.g_w, f.g_y, d.g_x + d.g_w, f.g_y + f.g_h);
        /* its program has not drawn all of it before this */
        if (gl_mint && aq_redraws(gl_win[w_handle].w_owner, w_handle, &t))
        {
            t.g_x += dx;
            t.g_y += dy;
            if (rc_intersect(&d, &t) && rc_intersect(&gl_rfull, &t))
                w_redraw(w_handle, &t);
        }
    }
    gsx_mon();

    /* the rest is where it was */
    rc_copy(&s, prc);

    return TRUE;
}


/*
 *  What has been uncovered of a window is mostly its inside, when another one is moved
 *  over it.  There its frame need not be looked at: it gets the white background that
 *  w_cpwalk() would give it.  Only where the frame comes into sight that is drawn.
 *  FALSE: nothing has been done, this window is not one of those.
 */
static BOOL w_blank(WORD wh, const GRECT *pt)
{
    WINDOW *pw = &gl_win[wh];
    ORECT *po;
    GRECT w, t, u;
    WORD c;
    BOOL frame = FALSE;

    if (gl_layers || !gl_mint || (pw->w_flags & (VF_ICON | VF_AUTOICON)) || pw->w_tools)
        return FALSE;
    c = (wh == gl_wtop) ? pw->w_tcolor[W_BOX] : pw->w_bcolor[W_BOX];
    if ((c & 0x70) && ((c & 0x7f) != 0x70))     /* another colour, or a pattern: hollow is white */
        return FALSE;
    w_getsize(WS_WORK, wh, &w);
    rc_copy(pt, &u);                    /* with the shadow, as w_cpwalk() does it */
    u.g_w += DROP_SHADOW_SIZE;
    u.g_h += DROP_SHADOW_SIZE;
    rc_intersect(&gl_rfull, &u);
    for (po = pw->w_rlist; po; po = po->o_link)
    {
        rc_copy(&po->o_gr, &t);
        if (!rc_intersect(&u, &t))
            continue;
        if ((t.g_x >= w.g_x) && (t.g_y >= w.g_y)
         && (t.g_x + t.g_w <= w.g_x + w.g_w) && (t.g_y + t.g_h <= w.g_y + w.g_h))
            gr_rect(WHITE, IP_HOLLOW, &t);
        else
            frame = TRUE;
    }
    if (!frame)
        return TRUE;

    w_bldactive(wh);
    for (po = pw->w_rlist; po; po = po->o_link)
    {
        rc_copy(&po->o_gr, &t);
        if (!rc_intersect(&u, &t))
            continue;
        if ((t.g_x >= w.g_x) && (t.g_y >= w.g_y)
         && (t.g_x + t.g_w <= w.g_x + w.g_w) && (t.g_y + t.g_h <= w.g_y + w.g_h))
            continue;
        gsx_sclip(&t);
        ob_draw(gl_awind, ROOT, MAX_DEPTH);
    }

    return TRUE;
}


/*
 *  Draw windows from top to bottom.  If top is 0, then start at the topmost
 *  window.  If bottom is 0, then start at the bottomost window.  For the
 *  first window drawn, just do the insides, since DRAW_CHANGE has already
 *  drawn the outside borders.
 */
void w_update(WORD bottom, GRECT *pt, WORD top, BOOL moved)
{
    WORD   i, ni;
    BOOL   done;

    /* limit to screen */
    rc_intersect(&gl_rfull, pt);
    gsx_moff();

    /* update windows from top to bottom */
    if (bottom == DESKWH)
        bottom = W_TREE[ROOT].ob_head;

    /* if there are windows */
    if (bottom != NIL)
    {
        /* start at the top */
        if (top == DESKWH)
            top = W_TREE[ROOT].ob_tail;
        /* draw windows from top to bottom */
        do {
            if (!(moved && (top == gl_wtop)))
            {
                /* set clip and draw a window's border  */
                gsx_sclip(pt);
                if (!w_blank(top, pt))
                    w_cpwalk(top, 0, MAX_DEPTH, FALSE); /* let appl. draw inside*/
                w_redraw(top, pt);
            }
            /* scan to find prev */
            i = bottom;
            done = (i == top);
            while (i != top)
            {
                ni = W_TREE[i].ob_next;
                if (ni == top)
                    top = i;
                else
                    i = ni;
            }
        }
        while(!done);
    }

    gsx_mon();
}


/*
 * the highest open window of process p, or NIL
 */
WORD wm_highest(AESPD *p)
{
    WORD wh, best = NIL;

    for (wh = W_TREE[ROOT].ob_head; (wh != NIL) && (wh != ROOT); wh = W_TREE[wh].ob_next)
        if (gl_win[wh].w_owner == p)
            best = wh;

    return best;
}


/* what the user has chosen, for all workspaces: see WSO_SETTING */
UBYTE gl_setting[AIS_COUNT] = { 1, 1, 1, 1, 85, 85, 1, 0, 100, 1, 1, 1, 0, CONF_WITH_LAYERS, CONF_WITH_LAYERS, 1, 70, CONF_WITH_LAYERS, 100 };

/*
 * A slider that the user has got hold of goes with the mouse.  What its program says
 * about it, often rounded to a line of text, is only kept for when he lets go: else it
 * would tremble.
 */
static WORD held_wh, held_field, held_value;

/* where it is, 0 to 1000; -1: he has let go */
void wm_hold(WORD wh, BOOL isvert, WORD value)
{
    WORD w[4], field = isvert ? WF_VSLIDE : WF_HSLIDE;

    if (held_wh != wh)
        held_value = -1;
    if (value < 0)
    {
        value = held_value;
        held_value = -1;
    }
    held_wh = NIL;                      /* for this one */
    if ((value >= 0) && (gl_win[wh].w_flags & VF_ISOPEN))
    {
        w[0] = value;
        w[1] = w[2] = w[3] = 0;
        wm_set(wh, field, w);
    }
    held_field = field;
    held_wh = wh;
}

void wm_letgo(WORD wh, BOOL isvert)
{
    wm_hold(wh, isvert, -1);
    held_wh = NIL;
}


/*
 * On a screen with 8 planes or fewer the inside of a window that the user moves is put
 * on whole bytes: SpIDE's library has the same rule for its own windows.
 */
void wm_snap(WORD wh, GRECT *pt)
{
    GRECT t;
    WORD shift, x;

    if (!gl_mint || (wh < 0) || !gl_setting[AIS_SNAP] || (gl_nplanes > 8))
        return;
    if ((pt->g_x >= 0) && (pt->g_x < 4))    /* flush with the edge of the screen: that is wanted more often */
    {
        pt->g_x = 0;
        return;
    }
    calc_work(wh, gl_win[wh].w_kind, pt, &t.g_x, &t.g_y, &t.g_w, &t.g_h);
    shift = ((t.g_x + 4) & ~7) - t.g_x;
    x = pt->g_x + shift;
    if ((x < 0) && (pt->g_x >= 0))
        shift += 8;
    else if ((x + pt->g_w > gl_width) && (pt->g_x + pt->g_w <= gl_width))
        shift -= 8;
    x = pt->g_x + shift;
    if (((x < 0) && (pt->g_x >= 0)) || ((x + pt->g_w > gl_width) && (pt->g_x + pt->g_w <= gl_width)))
        return;
    pt->g_x = x;
}


/* the elements of one window */
void wm_border(WORD wh)
{
    wm_update(BEG_UPDATE);
    if (gl_win[wh].w_flags & VF_ISOPEN)
        w_cpwalk(wh, 0, MAX_DEPTH, TRUE);
    wm_update(END_UPDATE);
}


/* the user has moved a window to there: see AIS_SNAP */
void wm_asked(WORD wh, WORD x, WORD y)
{
    gl_win[wh].w_asked = TRUE;
    gl_win[wh].w_askx = x;
    gl_win[wh].w_asky = y;
}


#if CONF_WITH_WORKSPACES
/*
 * This window, or all of them (NIL), may have another theme now, with another frame and other
 * scroll bars.  The work area stays where it is, with its size, and the borders grow or shrink
 * around it: programs with a window of a fixed size could not do anything else, and many only
 * look for their work area again when the window itself has changed.  Only where the screen ends
 * the work area has to move or to shrink: then the program hears of it
 */
void wm_resized(WORD which)
{
    GRECT was, c, t;
    WORD wh, n, high, msg[8];

    if (!gl_mint)
        return;
    for (wh = 1; wh < gl_nwin; wh++)
    {
        WINDOW *pwin = &gl_win[wh];

        if (((which != NIL) && (wh != which)) || !(pwin->w_flags & VF_ISOPEN) || (pwin->w_flags & VF_ICON))
            continue;
        rc_copy(&pwin->w_work, &was);
        w_getsize(WS_CURR, wh, &c);
        calc_work(wh, pwin->w_kind, &c, &t.g_x, &t.g_y, &t.g_w, &t.g_h);
        high = pwin->w_tools ? min(t.g_h, pwin->w_tools->ob_height) : 0;
        t.g_y += high;
        t.g_h -= high;
        if (rc_equal(&was, &t))
            continue;
        if ((c.g_w < gl_rfull.g_w) || (c.g_h < gl_rfull.g_h))   /* as large as the screen: stays so */
        {
            /* what the borders are now: more than before by the differences */
            t.g_x -= was.g_x;
            t.g_y -= was.g_y;
            t.g_w -= was.g_w;
            t.g_h -= was.g_h;
            n = c.g_x + c.g_w;
            c.g_x -= t.g_x;
            c.g_y -= t.g_y;
            c.g_w -= t.g_w;
            c.g_h -= t.g_h;
            if (c.g_y < gl_rfull.g_y)
                c.g_y = gl_rfull.g_y;
            if ((c.g_x < gl_rfull.g_x) && (was.g_x >= gl_rfull.g_x))
                c.g_x = gl_rfull.g_x;
            if ((c.g_x + c.g_w > gl_rfull.g_x + gl_rfull.g_w) && (n <= gl_rfull.g_x + gl_rfull.g_w))
                c.g_x = max(gl_rfull.g_x, gl_rfull.g_x + gl_rfull.g_w - c.g_w);
            c.g_w = min(c.g_w, gl_rfull.g_w);
            c.g_h = min(c.g_h, gl_rfull.g_h);
        }
        draw_change(wh, &c);
        if (rc_equal(&was, &pwin->w_work))
            continue;
        bzero(msg, sizeof(msg));
        msg[1] = rlr->p_pid;
        msg[3] = wh;
        rc_copy(&c, (GRECT *)&msg[4]);
        msg[0] = WM_MOVED;
        aq_post(pwin->w_owner, msg);
        msg[0] = WM_SIZED;
        aq_post(pwin->w_owner, msg);
        w_getsize(WS_TRUE, wh, &t);
        w_redraw(wh, &t);
    }
}
#endif


#if CONF_WITH_LAYERS
/* everything that programs have drawn */
void wm_allagain(void)
{
    GRECT t;
    WORD wh;

    if (!gl_layers)
        return;
    wm_update(BEG_UPDATE);
    w_drawdesk(&gl_rfull);
    for (wh = W_TREE[ROOT].ob_head; (wh != NIL) && (wh != ROOT); wh = W_TREE[wh].ob_next)
    {
        w_getsize(WS_TRUE, wh, &t);
        w_redraw(wh, &t);
    }
    wm_update(END_UPDATE);
}
#endif


/* draw the borders of all windows */
void wm_borders(void)
{
    WORD wh;

    wm_update(BEG_UPDATE);
    for (wh = W_TREE[ROOT].ob_head; (wh != NIL) && (wh != ROOT); wh = W_TREE[wh].ob_next)
        w_cpwalk(wh, 0, MAX_DEPTH, TRUE);
    wm_update(END_UPDATE);
}


/* the highest window has become active or inactive: not over a dialog */
static void draw_top(WORD wh)
{
    if (fm_modal())
        w_late = TRUE;
    else
        w_cpwalk(wh, 0, MAX_DEPTH, TRUE);
}


/*
 * MiNT mode: the active program has changed, and has no window: the
 * highest window is not active any more.  Returns its handle if it was,
 * else NIL.
 */
WORD wm_sleep(void)
{
    WORD wh = gl_wtop;

    if (wh != NIL)
    {
        gl_wtop = NIL;
        w_idle = wh;
        draw_top(wh);
    }
    w_setactive();

    return wh;
}


/* MiNT mode: make the highest window the active one again */
void wm_wake(void)
{
    if (w_idle == NIL)
        return;

    gl_wtop = w_idle;
    w_idle = NIL;
    w_setactive();
    draw_top(gl_wtop);
}


/* MiNT mode: a dialog is over (fm_own()) */
void wm_catchup(void)
{
    if (!w_late)
        return;

    w_late = FALSE;
    w_cpwalk((w_idle != NIL) ? w_idle : gl_wtop, 0, MAX_DEPTH, TRUE);
}


/*
 *  Draw the tree of windows given a major change in some window.  It
 *  may have been sized, moved, fulled, topped, or closed.  An attempt
 *  should be made to minimize the amount of redrawing of other windows
 *  that has to occur.  W_REDRAW() will actually issue window redraw
 *  requests based on the rectangle that needs to be cleaned up.
 */
#if CONF_WITH_WORKSPACES
/*
 *  The same when the windows are layers: c is the old size.  Only a window that is
 *  new, that has got another size or that comes from outside of the screen has to be
 *  drawn; and the borders of the one that was active, and of the one that is now.
 */
static void layer_change(WORD w_handle, GRECT *pt, GRECT *c, WORD oldtop)
{
    WORD newtop = (gl_wtop != NIL) ? gl_wtop : NIL;
    GRECT t, s;

    if ((oldtop != newtop) && (oldtop != NIL) && (oldtop != w_handle)
     && (gl_win[oldtop].w_flags & VF_ISOPEN))
        w_cpwalk(oldtop, 0, MAX_DEPTH, TRUE);
    if (pt->g_w && pt->g_h)
    {
        /* was all of it on the screen? */
        rc_copy(c, &t);
        rc_copy(c, &s);
        rc_intersect(&gl_rfull, &t);
        if ((pt->g_w != c->g_w) || (pt->g_h != c->g_h) || !rc_equal(&t, &s))
        {
            w_getsize(WS_TRUE, w_handle, &t);
            w_cpwalk(w_handle, 0, MAX_DEPTH, TRUE);
            w_redraw(w_handle, &t);
        }
        else if ((oldtop != newtop) && ((w_handle == newtop) || (w_handle == oldtop)))
            w_cpwalk(w_handle, 0, MAX_DEPTH, TRUE);
    }
    if ((oldtop != newtop) && (newtop != NIL) && (newtop != w_handle))
        w_cpwalk(newtop, 0, MAX_DEPTH, TRUE);
}
#endif


static void draw_change(WORD w_handle, GRECT *pt)
{
    GRECT   c, pprev;
    WORD    start, stop;
    BOOL    moved;
    WORD    oldtop, clrold, wasclr;

    wasclr = !(gl_win[w_handle].w_flags & VF_BROKEN);

    /* save old size */
    w_getsize(WS_CURR, w_handle, &c);
    w_setsize(WS_PREV, w_handle, &c);

    /* set new sizes */
    w_setsize(WS_CURR, w_handle, pt);
    set_work(w_handle);

    /*
     * if this window isn't open, we're done (we must not attempt
     * to redraw the window tree).  this situation can occur when
     * a wind_set(WF_CURRXYWH) is done for a window that has been
     * created but not yet opened.
     */
    if ((gl_win[w_handle].w_flags & VF_ISOPEN) == 0)
        return;

    /* update rectangle lists */
    allrects();

    /* remember oldtop & set new one */
    oldtop = gl_wtop;
    gl_wtop = w_tail();
    if (gl_wtop == w_idle)
        gl_wtop = NIL;
    else
        w_idle = NIL;

    /* MiNT mode: the menu bar follows the owner of the top window */
    if (gl_mint && (gl_wtop != oldtop))
        mn_followtop();

    /* set ctrl rect and mouse owner */
    w_setactive();
#if CONF_WITH_WORKSPACES
    if (gl_layers)
    {
        layer_change(w_handle, pt, &c, oldtop);
        return;
    }
#endif
    start = w_handle;       /* init. starting window */
    stop = DESKWH;          /* stop at the top */

    /* set flag to say we haven't moved the top window */
    moved = FALSE;

    /*
     * if same upper left corner, and not a zero size window,
     * then it's a size or top request; otherwise it's a move,
     * grow, open or close
     */
    if ((!rc_equal(&gl_rzero, pt)) && (pt->g_x == c.g_x) && (pt->g_y == c.g_y))
    {
        /* size or top request */
        if ((pt->g_w == c.g_w) && (pt->g_h == c.g_h))
        {
            /* handle top request (sizes of prev and current are the same) */
            /* return if this isn't a top request */
            if ((w_handle != w_tail()) || (w_handle == oldtop))
                return;

            /* draw oldtop covered with deactivated borders */
            if (oldtop != NIL)
            {
                w_cpwalk(oldtop, 0, MAX_DEPTH, TRUE);
                clrold = !(gl_win[oldtop].w_flags & VF_BROKEN);
            }
            else
                clrold = TRUE;

            /*
             * if oldtop isn't overlapped and new top was clear,
             * then just draw activated borders
             */
            if (clrold && wasclr)
            {
                w_cpwalk(gl_wtop, 0, MAX_DEPTH, TRUE);
                return;
            }
        }
        else
        {   /* handle size request */

            /* stop before current window if shrink was a pure subset */
            if ((pt->g_w <= c.g_w) && (pt->g_h <= c.g_h))
            {
                stop = w_handle;
                w_cpwalk(gl_wtop, 0, MAX_DEPTH, TRUE);
                moved = TRUE;
            }

            /* start at bottom if a shrink occurred */
            if ((pt->g_w < c.g_w) || (pt->g_h < c.g_h))
                start = DESKWH;

            /* update rect. is the union of two sizes + the drop shadow */
            c.g_w = max(pt->g_w, c.g_w) + DROP_SHADOW_SIZE;
            c.g_h = max(pt->g_h, c.g_h) + DROP_SHADOW_SIZE;
        }
    }
    else
    {
        /* move or grow or open or close */
        if (!(c.g_w && c.g_h) ||
            ((pt->g_x <= c.g_x) &&
             (pt->g_y <= c.g_y) &&
             (pt->g_x+pt->g_w >= c.g_x+c.g_w) &&
             (pt->g_y+pt->g_h >= c.g_y+c.g_h)) )
        {
            /* a grow that is a superset or an open */
            rc_copy(pt, &c);
        }
        else
        {
            /* move, close or shrink */

            /* do a move of top guy */
            if ((pt->g_w == c.g_w) && (pt->g_h == c.g_h) && (gl_wtop == w_handle)
             && !gl_ndlg)       /* it might take a part of a dialog with it */
            {
                moved = w_move(w_handle, &stop, &c);
                start = DESKWH;
            }

            /* check for a close */
            if (!(pt->g_w && pt->g_h))
                start = DESKWH;

            /* handle other moves and shrinks */
            if (start != DESKWH)
            {
                rc_union(pt, &c);
                if (!rc_equal(pt, &c))
                    start = DESKWH;
            }
        }
    }

    /* update gl_wtop after close, or open */
    if (oldtop != w_tail())
    {
        if (gl_wtop != NIL)
        {
            /* open or close with other windows open */
            w_getsize(WS_CURR, gl_wtop, pt);
            rc_union(pt, &c);
            /* if it was an open, then draw the old top guy covered */
            if ((oldtop != NIL) && (oldtop != w_handle))
            {
                /* only an open if prev size was zero */
                w_getsize(WS_PREV, gl_wtop, &pprev);
                if (rc_equal(&pprev, &gl_rzero))
                    w_cpwalk(oldtop, 0, MAX_DEPTH, TRUE);
            }
        }
    }

    /* account for drop shadow (BUGFIX in 2.1) */
    c.g_w += DROP_SHADOW_SIZE;
    c.g_h += DROP_SHADOW_SIZE;

    /* update the desktop background */
    if (start == DESKWH)
        w_drawdesk(&c);

    /* start the redrawing  */
    w_update(start, &c, stop, moved);
}


/*
 *  Walk down ORECT list looking for the next rect that still has
 *  size when clipped with the passed in clip rectangle
 */
static void w_owns(WINDOW *pwin, ORECT *po, GRECT *pt, GRECT *poutwds)
{
    /*
     * Only what is on the screen.  A program clips to what it gets here, and the VDI of
     * the ROM cuts such a rectangle off at the last line without looking at the first: a
     * character then has a height below 0, and the blitter goes through all of the memory.
     * (A layer has the whole window, also what is not on the screen.)
     */
    if (!gl_layers)
        rc_intersect(&gl_rfull, pt);

    while (po)
    {
        rc_copy(&po->o_gr, poutwds);
        pwin->w_rnext = po = po->o_link;
        if (rc_intersect(pt, poutwds))
            return;
    }

    poutwds->g_w = poutwds->g_h = 0;
}


/*
 * room for the windows of the workspace: on SpriNTtoMac there may be as many as
 * anybody wants.  FALSE: no memory
 */
#if CONF_WITH_WORKSPACES
BOOL wm_room(WSPACE *w)
{
    static void *more;              /* of the first one: it stays */
    WORD n = lay_room() ? MORE_WIN : NUM_WIN;
    LONG size = n * (LONG)(sizeof(OBJECT) + sizeof(WINDOW)) + ORECTS((LONG)n) * sizeof(ORECT);
    char *p;

    p = (w->ws_num == 1) ? more : NULL;
    if (!p)
        p = dos_alloc_anyram(size);
    if (!p)
        return FALSE;
    if (w->ws_num == 1)
        more = p;
    bzero(p, size);
    w->ws_nwin = n;
    w->ws_win = (WINDOW *)p;
    p += n * (LONG)sizeof(WINDOW);
    w->ws_tree = (OBJECT *)p;
    p += n * (LONG)sizeof(OBJECT);
    w->ws_olist = (ORECT *)p;

    return TRUE;
}
#endif


/*
 *  (Re)initialize window manager internal variables, excluding window colours
 */
void wm_init(void)
{
    WORD    i;
    ORECT   *po;
    OBJECT  *tree;
    AESPD   *ppd;

    held_wh = NIL;

    /* init default owner to be current process */
    ppd = rlr;

    /* the memory for them; an additional workspace has it already */
#if CONF_WITH_WORKSPACES
    if (!ws->ws_win && ((ws->ws_num != 1) || !gl_mint || !lay_room() || !wm_room(ws)))
#endif
    {
        static OBJECT tree1[NUM_WIN];
        static WINDOW win1[NUM_WIN];
        static ORECT olist1[ORECTS(NUM_WIN)];

        ws->ws_nwin = NUM_WIN;
        ws->ws_tree = tree1;
        ws->ws_win = win1;
        ws->ws_olist = olist1;
    }

    /* init owner rectangles */
    or_start();

    /* init window extent objects */
    bzero(W_TREE, gl_nwin * sizeof(OBJECT));
    w_nilit(gl_nwin, W_TREE);
    for (i = 0; i < gl_nwin; i++)
    {
        gl_win[i].w_flags = 0x0;
        gl_win[i].w_rlist = NULL;
        W_TREE[i].ob_type = G_IBOX;
    }
    W_TREE[ROOT].ob_type = G_BOX;
    tree = ws_rsctree(DESKTOP);
    W_TREE[ROOT].ob_spec = tree->ob_spec;

    /* init window element objects */
    bzero(W_ACTIVE, NUM_ELEM * sizeof(OBJECT));
    w_nilit(NUM_ELEM, W_ACTIVE);
    for (i = 0; i < NUM_ELEM; i++)
    {
        W_ACTIVE[i].ob_type = gl_watype[i];
        W_ACTIVE[i].ob_spec = gl_waspec[i];
#if CONF_WITH_3D_OBJECTS
        W_ACTIVE[i].ob_flags = gl_3dflags[i];
#endif
    }
    W_ACTIVE[ROOT].ob_state = SHADOWED;

    /* init rectangle list */
    gl_win[0].w_rlist = po = get_orect();
    po->o_link = NULL;
    rc_copy(&gl_rfull, &po->o_gr);
    w_setup(ppd, DESKWH, NONE);
    w_setsize(WS_CURR, DESKWH, &gl_rscreen);
    w_setsize(WS_PREV, DESKWH, &gl_rscreen);
    w_setsize(WS_FULL, DESKWH, &gl_rfull);
    w_setsize(WS_WORK, DESKWH, &gl_rfull);

    /* init global variables */
    gl_wtop = NIL;
    w_idle = NIL;
    w_late = FALSE;
    gl_newdesk = NULL;

    /* init tedinfo parts of title and info lines */
    gl_aname = gl_asamp;
    gl_ainfo = gl_asamp;
    gl_aname.te_just = TE_CNTR;
    W_ACTIVE[W_NAME].ob_spec = (LONG)&gl_aname;
    W_ACTIVE[W_INFO].ob_spec = (LONG)&gl_ainfo;

#if CONF_WITH_3D_OBJECTS
    /* set up box width & height for window building */
    adj_wbox = gl_wbox + 2 * ADJ3DSTD;
    adj_hbox = gl_hbox + 2 * ADJ3DSTD;

    /*
     * the following mimics TOS4 behaviour and ensures that the work area
     * of a full-screen window is the same as TOS4.  this is necessary to
     * allow 4 columns of icons in a full-screen window in ST Low.
     */
    if (gl_width < 640)
    {
        adj_wbox--;
        if (gl_height >= 400)   /* e.g. 320 x 400 */
            adj_wbox--;
    }
#endif

    lay_init();         /* from here on they may be layers */
}


/*
 *  Start the window manager up by initializing all internal variables
 */
#if CONF_WITH_WINDOW_COLOURS
static void flat_colours(void)
{
    WORD i;

    /*
    * Initialise default window gadget colours, as follows:
    *  W_NAME (topped)     0x11a1 (border black, text black, fill opaque, pattern 2)
    *  W_VSLIDE (topped)   0x1111 (border black, text black, fill transparent, pattern 1)
    *  W_HSLIDE (topped)   0x1111 (border black, text black, fill transparent, pattern 1)
    * For 3D object support only:
    *  W_VSLIDE (untopped) 0x1111 (border black, text black, fill transparent, pattern 1)
    *  W_HSLIDE (untopped) 0x1111 (border black, text black, fill transparent, pattern 1)
    * All others:          0x1101 (border black, text black, fill transparent, pattern 0)
    */
    for (i = 0; i < NUM_ELEM; i++)
    {
        gl_wtcolor[i] = gl_wbcolor[i] = 0x1101;
    }

    gl_wtcolor[W_NAME] |= 0xa0;
    gl_wtcolor[W_VSLIDE] |= 0x10;
    gl_wtcolor[W_HSLIDE] |= 0x10;
#if CONF_WITH_3D_OBJECTS
    gl_wbcolor[W_VSLIDE] |= 0x10;
    gl_wbcolor[W_HSLIDE] |= 0x10;
#endif
}


#if CONF_WITH_WORKSPACES
/*
 * The colours of the windows of a workspace that has just been made (it is the current one):
 * those of the first one.  But if that has another number of colours, and nobody has chosen any,
 * they are what suits this one: grey for the 3D look with 16 colours or more, as the control
 * panel (WINDOW.CPX) does it when the machine starts with those; white with less.
 */
void wm_colours(const WORD *tcol, const WORD *bcol)
{
    WORD i;
    BOOL chosen = FALSE, fits = TRUE;

    flat_colours();
    for (i = 0; i < NUM_ELEM; i++)
    {
        if ((tcol[i] != gl_wtcolor[i]) || (bcol[i] != gl_wbcolor[i]))
            chosen = TRUE;
        if ((max(tcol[i] & 15, (tcol[i] >> 12) & 15) >= gl_ws.ws_ncolors)
         || (max(bcol[i] & 15, (bcol[i] >> 12) & 15) >= gl_ws.ws_ncolors))
            fits = FALSE;
    }
    if (chosen && fits)
    {
        memcpy(gl_wtcolor, tcol, sizeof(gl_wtcolor));
        memcpy(gl_wbcolor, bcol, sizeof(gl_wbcolor));
    }
    else if (!chosen && (gl_ws.ws_ncolors > LBLACK))
    {
        for (i = 0; i < NUM_ELEM; i++)
        {
            gl_wtcolor[i] = 0x1178;
            gl_wbcolor[i] = 0x9978;     /* the others: dark grey letters and lines */
        }
        gl_wtcolor[W_WORK] = gl_wbcolor[W_WORK] = 0x8068;
        gl_wtcolor[W_VSLIDE] = gl_wtcolor[W_HSLIDE] = 0x1179;
        gl_wbcolor[W_VSLIDE] = gl_wbcolor[W_HSLIDE] = 0x9979;
    }
}
#endif
#endif


void wm_start(void)
{
#if CONF_WITH_WINDOW_COLOURS
    flat_colours();
#endif

    wm_init();          /* initialise the remaining variables */
}


/*
 *  Allocates a window for the calling application of the appropriate
 *  size and returns a window handle
 */
WORD wm_create(WORD kind, GRECT *pt)
{
    WORD i;

    for (i = 0; (i < gl_nwin) && ((gl_win[i].w_flags & VF_INUSE) || ws_wintaken(i)); i++)
        ;
    if (i < gl_nwin)
    {
        w_setup(rlr, i, kind);
#if CONF_WITH_WORKSPACES
        lay_glasses(i, NULL, 0);        /* it may have been another one's number */
#endif
        w_setsize(WS_CURR, i, &gl_rzero);
        w_setsize(WS_PREV, i, &gl_rzero);
        w_setsize(WS_FULL, i, pt);
        return i;
    }

    return -1;
}


#if CONF_WITH_LAYERS
/*
 * The current program goes to another workspace (ws_travel()), and this window with it.
 * It keeps its number, which the program knows.  'was' is a copy of what it was there.
 */
void wm_arrive(WORD wh, const WINDOW *was, const GRECT *pt)
{
    WINDOW *pwin = &gl_win[wh];
    GRECT t;

    w_setup(rlr, wh, was->w_kind);
    lay_glasses(wh, NULL, 0);
    pwin->w_pname = was->w_pname;
    pwin->w_pinfo = was->w_pinfo;
    pwin->w_hslide = was->w_hslide;
    pwin->w_vslide = was->w_vslide;
    pwin->w_hslsiz = was->w_hslsiz;
    pwin->w_vslsiz = was->w_vslsiz;
    pwin->w_tools = was->w_tools;
    pwin->w_flags |= was->w_flags & VF_BEVENT;
    memcpy(pwin->w_glass, was->w_glass, sizeof(pwin->w_glass));
    memcpy(pwin->w_tab, was->w_tab, sizeof(pwin->w_tab));
    w_setsize(WS_CURR, wh, &gl_rzero);
    w_setsize(WS_PREV, wh, &gl_rzero);
    w_setsize(WS_FULL, wh, &was->w_full);
    if (!pt)                            /* it was not open */
        return;
    rc_copy(pt, &t);
    t.g_x = min(t.g_x, gl_width - 3 * gl_wbox);     /* one can get at it */
    t.g_y = max(min(t.g_y, gl_height - 2 * gl_hbox), gl_hbox);
    wm_open(wh, &t);
}
#endif


/*
 *  Return pointer to AES window structure for created window
 */
static WINDOW *get_pwin(WORD w_handle)
{
    WINDOW *pwin;

    if ((w_handle < 0) || (w_handle >= gl_nwin))
        return NULL;

    pwin = &gl_win[w_handle];

    if (!(pwin->w_flags & VF_INUSE))
        return NULL;

    return pwin;
}


/*
 * MiNT mode, as Atari's AES 4: tell the owner of an open window that it
 * is not on top any more because another one was opened or topped
 * (WM_UNTOPPED), or that it is on top now because the one above it has
 * gone (WM_ONTOP).  This must not wait: it is often the program's own
 * window, and its message queue may be full.
 */
static void tell_top(WORD type, WORD wh)
{
    WORD msg[8];

    if (!gl_mint || (wh == NIL) || !gl_win[wh].w_owner)
        return;

    memset(msg, 0, sizeof(msg));
    msg[0] = type;
    msg[1] = rlr->p_pid;
    msg[3] = wh;
    aq_post(gl_win[wh].w_owner, msg);
}


#if CONF_WITH_LAYERS
/*
 * A program has its size from wind_calc(), which knows nothing of windows, only of the theme that
 * the user has chosen.  If this one has another title bar (WF_TAB) its frame is another one, too:
 * the work area gets what the program meant
 */
static void own_frame(WORD wh, GRECT *pt)
{
    WINDOW *pwin = &gl_win[wh];
    GRECT w;
    WORD own = theme_of(wh), kind = pwin->w_kind, all = 0;

    if ((kind & (NAME | MOVER)) && (ws_look() < THEMES))
        all = ws_look();
    if (!gl_layers || (own == all) || !pt->g_w || !pt->g_h)
        return;
    calc(all, WC_WORK, kind, pt->g_x, pt->g_y, pt->g_w, pt->g_h, &w.g_x, &w.g_y, &w.g_w, &w.g_h);
    calc(own, WC_BORDER, kind, w.g_x, w.g_y, w.g_w, w.g_h, &w.g_x, &w.g_y, &w.g_w, &w.g_h);
    w.g_w = min(w.g_w, max(gl_rfull.g_w, pt->g_w));
    w.g_h = min(w.g_h, max(gl_rfull.g_h, pt->g_h));
    /* not further over an edge of the screen than it was to be */
    if (pt->g_x + pt->g_w <= gl_rfull.g_x + gl_rfull.g_w)
        w.g_x = min(w.g_x, gl_rfull.g_x + gl_rfull.g_w - w.g_w);
    if (pt->g_y + pt->g_h <= gl_rfull.g_y + gl_rfull.g_h)
        w.g_y = min(w.g_y, gl_rfull.g_y + gl_rfull.g_h - w.g_h);
    if (pt->g_x >= gl_rfull.g_x)
        w.g_x = max(w.g_x, gl_rfull.g_x);
    w.g_y = max(w.g_y, gl_rfull.g_y);
    rc_copy(&w, pt);
}
#endif


/*
 *  Opens a window from a created but closed state
 */
#if CONF_WITH_LAYERS
/*
 * A window that has just been opened does not stay below the dock (WF_TAB + 64), if there is
 * room beside it.  Its program is asked to do that, as if the user had moved it: some only
 * know where their window is from what they have opened, and from these messages
 */
static void keep_clear(WORD wh)
{
    WINDOW *pw = &gl_win[wh];
    GRECT t, d;
    WORD i, left, right, msg[8];

    if (!gl_layers || !(pw->w_kind & MOVER) || w_floats(wh) || (pw->w_tab[0] & 32))
        return;
    for (i = W_TREE[ROOT].ob_head; (i != NIL) && (i != ROOT); i = W_TREE[i].ob_next)
        if ((gl_win[i].w_tab[0] & 64) && !(gl_win[i].w_flags & VF_HIDDEN))
            break;
    if ((i == NIL) || (i == ROOT))
        return;

    w_getsize(WS_CURR, i, &d);
    w_getsize(WS_CURR, wh, &t);
    if ((t.g_x >= d.g_x + d.g_w) || (t.g_x + t.g_w <= d.g_x) || (t.g_y >= d.g_y + d.g_h) || (t.g_y + t.g_h <= d.g_y))
        return;
    /* the side of it that has more room */
    left = gl_rfull.g_x;
    right = gl_rfull.g_x + gl_rfull.g_w;
    if (d.g_x - left >= right - d.g_x - d.g_w)
        right = d.g_x - CLEAR_OF;
    else
        left = d.g_x + d.g_w + CLEAR_OF;
    if (right - left < gl_rfull.g_w / 2)
        return;

    bzero(msg, sizeof(msg));
    msg[0] = WM_MOVED;
    if (t.g_w > right - left)
    {
        if (pw->w_kind & SIZER)
        {
            t.g_w = right - left;
            msg[0] = WM_SIZED;
        }
        else if (t.g_x == left)
            return;                 /* it is as far away as it can be */
    }
    t.g_x = max(left, min(t.g_x, right - t.g_w));
    msg[1] = rlr->p_pid;
    msg[3] = wh;
    rc_copy(&t, (GRECT *)&msg[4]);
    aq_post(pw->w_owner, msg);
}
#endif


BOOL wm_open(WORD w_handle, GRECT *pt)
{
    WINDOW *pwin;
    GRECT   t;
    WORD    oldtop;

    pwin = get_pwin(w_handle);
    if (!pwin)                      /* window doesn't exist */
        return FALSE;
    if (pwin->w_flags & (VF_ISOPEN | VF_HIDDEN))    /* window is already open */
        return FALSE;

    rc_copy(pt, &t);
#if CONF_WITH_LAYERS
    own_frame(w_handle, &t);
#endif
    wm_update(BEG_UPDATE);

    oldtop = gl_wtop;
    pwin->w_flags |= VF_ISOPEN;
#if CONF_WITH_LAYERS
    pwin->w_owner->p_window = TRUE;
#endif
    w_obadd(W_TREE, ROOT, w_handle);
    w_floatup();
    draw_change(w_handle, &t);
    if (!w_floats(w_handle))
        tell_top(WM_UNTOPPED, oldtop);
    w_setsize(WS_PREV, w_handle, &t);
#if CONF_WITH_LAYERS
    keep_clear(w_handle);
#endif

    wm_update(END_UPDATE);

    return TRUE;
}


/* does window 'wh' belong to another program than p, one with a menu bar? */
static BOOL other_app(WORD wh, AESPD *p)
{
    AESPD *q;

    if (wh == NIL)
        return FALSE;
    q = gl_win[wh].w_owner;

    return q && (q != p) && q->p_mntree;
}


/* the open window below window 'wh': the desktop (0) if it is the lowest */
static WORD window_below(WORD wh)
{
    WORD i, prev = DESKWH;

    if (wh == DESKWH)
        return NIL;
    for (i = W_TREE[ROOT].ob_head; (i != NIL) && (i != ROOT); prev = i, i = W_TREE[i].ob_next)
        if (i == wh)
            return prev;

    return NIL;
}


/* the open window above window 'wh', or NIL */
static WORD window_above(WORD wh)
{
    WORD next;

    if (wh == DESKWH)
        return W_TREE[ROOT].ob_head;
    if (!(gl_win[wh].w_flags & VF_ISOPEN))
        return NIL;
    next = W_TREE[wh].ob_next;

    return (next == ROOT) ? NIL : next;
}


/*
 *  Closes a window from an open state
 */
BOOL wm_close(WORD w_handle)
{
    WINDOW *pwin;
    WORD    next, oldtop;
    GRECT   t;

    pwin = get_pwin(w_handle);
    if (!pwin)                          /* window doesn't exist */
        return FALSE;
    if (pwin->w_flags & VF_HIDDEN)      /* nobody sees it go */
    {
        if (pwin->w_flags & VF_ICON)
            pwin->w_kind = pwin->w_nkind;
        pwin->w_flags &= ~(VF_HIDDEN | VF_ICON | VF_AUTOICON);
        return TRUE;
    }
    if (!(pwin->w_flags & VF_ISOPEN))   /* window isn't open */
        return FALSE;

    rc_copy(&gl_rzero, &t);
    wm_update(BEG_UPDATE);

    ob_delete(gl_wtree, w_handle);

    /*
     * MiNT mode, as in MultiTOS: the program stays the active one if the
     * window below belongs to another program with a menu bar.  Its own
     * next window comes to the front instead; if it has no more windows,
     * no window is active.  (A program without a menu bar just gets the
     * active window, like an accessory.)
     */
    if (gl_mint)
    {
        if (w_handle == w_idle)
            w_idle = w_tail();
        else if ((w_handle == gl_wtop) && other_app(w_tail(), pwin->w_owner))
        {
            next = wm_highest(pwin->w_owner);
            if (next != NIL)
            {
                ob_order(gl_wtree, next, NIL);
                w_floatup();
            }
            else if (pwin->w_owner && (pwin->w_owner == gl_mnppd) && gl_mnppd->p_mntree)
                w_idle = w_tail();
        }
    }

    oldtop = gl_wtop;
    draw_change(w_handle, &t);
    if (pwin->w_flags & VF_ICON)
        pwin->w_kind = pwin->w_nkind;
    pwin->w_flags &= ~(VF_ISOPEN | VF_ICON | VF_AUTOICON);
    if (w_handle == oldtop)
        tell_top(WM_ONTOP, gl_wtop);

    wm_update(END_UPDATE);

    return TRUE;
}


/*
 *  Frees a window and its handle up for use by another application
 *  or by the same application
 */
BOOL wm_delete(WORD w_handle)
{
    WINDOW *pwin;

    pwin = get_pwin(w_handle);
    if (!pwin)                      /* window doesn't exist */
        return FALSE;
    if (pwin->w_flags & VF_ISOPEN)  /* window is open      */
        wm_close(w_handle);         /* - so close it first */

    newrect(gl_wtree, w_handle);      /* give back recs. */
    w_setsize(WS_CURR, w_handle, &gl_rscreen);
    w_setsize(WS_PREV, w_handle, &gl_rscreen);
    w_setsize(WS_FULL, w_handle, &gl_rfull);
    w_setsize(WS_WORK, w_handle, &gl_rfull);
    pwin->w_flags = 0;
    pwin->w_owner = NULL;
    pwin->w_lost.g_w = 0;

    return TRUE;
}


/*
 * Hide a program: its windows go from the screen, but it does not know.  They
 * keep their size and place and come back in the same order.  A window that it
 * opens, moves or closes meanwhile is no trouble; if it tops one of them, all
 * come back.
 */
BOOL wm_ishidden(AESPD *p)
{
    WORD wh;

    for (wh = 1; wh < gl_nwin; wh++)
        if ((gl_win[wh].w_flags & VF_HIDDEN) && (gl_win[wh].w_owner == p))
            return TRUE;

    return FALSE;
}


void wm_hideapp(AESPD *p, BOOL edge)
{
    static WORD order;
    WINDOW *pwin;
    GRECT t, none;
    WORD wh, next;

    wm_update(BEG_UPDATE);
    for (wh = W_TREE[ROOT].ob_head; (wh != NIL) && (wh != ROOT); wh = next)
    {
        next = W_TREE[wh].ob_next;      /* upwards */
        pwin = &gl_win[wh];
        if ((wh == DESKWH) || (pwin->w_owner != p))
            continue;
        w_getsize(WS_CURR, wh, &t);
        lay_fly(wh, FALSE, edge);
        ob_delete(gl_wtree, wh);
        if (wh == w_idle)
            w_idle = NIL;
        rc_copy(&gl_rzero, &none);      /* draw_change() uses it for itself */
        draw_change(wh, &none);
        pwin->w_flags = (pwin->w_flags & ~VF_ISOPEN) | VF_HIDDEN;
        pwin->w_hidden = ++order;
        pwin->w_bare = edge;
        draw_change(wh, &t);            /* no more than its size: it is not open */
    }
    wm_update(END_UPDATE);
}


void wm_showapp(AESPD *p, BOOL edge)
{
    WINDOW *pwin;
    GRECT t, r;
    WORD wh, best;

    wm_update(BEG_UPDATE);
    for (;;)
    {
        best = NIL;
        for (wh = 1; wh < gl_nwin; wh++)
            if ((gl_win[wh].w_flags & VF_HIDDEN) && (gl_win[wh].w_owner == p)
             && ((best == NIL) || (gl_win[wh].w_hidden - gl_win[best].w_hidden < 0)))
                best = wh;
        if (best == NIL)
            break;
        pwin = &gl_win[best];
        lay_fly(best, TRUE, edge);
        w_getsize(WS_CURR, best, &t);
        w_setsize(WS_CURR, best, &gl_rzero);
        pwin->w_flags = (pwin->w_flags & ~VF_HIDDEN) | VF_ISOPEN;
        w_obadd(W_TREE, ROOT, best);
        w_floatup();
        r = t;
        draw_change(best, &r);
        w_setsize(WS_PREV, best, &t);
    }
    wm_update(END_UPDATE);
}


/* are there windows that wm_bare() has put away? */
BOOL wm_isbare(void)
{
    WORD wh;

    for (wh = 1; wh < gl_nwin; wh++)
        if ((gl_win[wh].w_flags & VF_HIDDEN) && gl_win[wh].w_bare)
            return TRUE;

    return FALSE;
}


/* "Show desktop": all windows go, also those of the desktop; again: they are back */
void wm_bare(void)
{
    AESPD *p;
    WORD wh, best;

    if (!wm_isbare())
    {
        for (wh = W_TREE[ROOT].ob_head; (wh != NIL) && (wh != ROOT); )
        {
            p = gl_win[wh].w_owner;
            if ((wh == DESKWH) || !p || fm_waits(p))
            {
                wh = W_TREE[wh].ob_next;
                continue;
            }
            wm_hideapp(p, TRUE);
            wh = W_TREE[ROOT].ob_head;  /* there are fewer now */
        }
        return;
    }
    for (;;)
    {
        best = NIL;
        for (wh = 1; wh < gl_nwin; wh++)
            if ((gl_win[wh].w_flags & VF_HIDDEN) && gl_win[wh].w_bare
             && ((best == NIL) || (gl_win[wh].w_hidden - gl_win[best].w_hidden < 0)))
                best = wh;
        if (best == NIL)
            break;
        wm_showapp(gl_win[best].w_owner, TRUE);
    }
}


/* all windows in a cascade, as far as their owners like it; those below first */
void wm_tidy(void)
{
    WORD wh, n = 0, x, y, step = gl_hbox + 2;
    GRECT t;

    for (wh = W_TREE[ROOT].ob_head; (wh != NIL) && (wh != ROOT); wh = W_TREE[wh].ob_next)
    {
        if ((wh == DESKWH) || (gl_win[wh].w_flags & VF_ICON) || !gl_win[wh].w_owner
         || !(gl_win[wh].w_kind & MOVER))
            continue;
        w_getsize(WS_CURR, wh, &t);
        x = gl_rfull.g_x + n * 16;
        y = gl_rfull.g_y + n * step;
        /* one that is too large for that goes as far as it can */
        if (x + t.g_w > gl_width)
            x = max(gl_width - t.g_w, 0) & ~15;
        if (y + t.g_h > gl_height)
            y = max(gl_height - t.g_h, gl_rfull.g_y);
        if ((x != t.g_x) || (y != t.g_y))
            ct_msgup(WM_MOVED, gl_win[wh].w_owner, wh, x, y, t.g_w, t.g_h);
        if (gl_rfull.g_y + ++n * step > gl_height / 2)
            n = 0;
    }
}


/* the size of an iconified window */
static void icon_size(GRECT *pt)
{
    wm_calc(WC_BORDER, NAME | MOVER, 0, 0, ICON_W, ICON_H,
            &pt->g_x, &pt->g_y, &pt->g_w, &pt->g_h);
}


/* a free place for one more, along the lower edge of the screen */
void wm_iconplace(GRECT *pt)
{
    WORD wh, col, row, cols;

    icon_size(pt);
    cols = gl_rscreen.g_w / (pt->g_w + 4);
    for (row = 1; row <= 3; row++)
    {
        pt->g_y = gl_rscreen.g_y + gl_rscreen.g_h - row * (pt->g_h + 4);
        for (col = 1; col < cols - 1; col++)    /* not over the trash can */
        {
            pt->g_x = col * (pt->g_w + 4);
            for (wh = 1; wh < gl_nwin; wh++)
                if ((gl_win[wh].w_flags & VF_ICON) && (W_TREE[wh].ob_x == pt->g_x)
                 && (W_TREE[wh].ob_y == pt->g_y))
                    break;
            if (wh == gl_nwin)
                return;
        }
    }
}


/* make a window small; 'ours' if its owner does not know */
BOOL wm_iconify(WORD wh, GRECT *pt, BOOL ours)
{
    WINDOW *pwin = &gl_win[wh];
    GRECT t;

    if (!(pwin->w_flags & VF_ISOPEN) || (pwin->w_flags & VF_ICON))
        return FALSE;

    wm_update(BEG_UPDATE);
    if (pt->g_w <= 0)
        wm_iconplace(&t);
    else
        rc_copy(pt, &t);
    w_getsize(WS_CURR, wh, &pwin->w_norm);
    pwin->w_nkind = pwin->w_kind;
    pwin->w_kind = NAME | MOVER;
    pwin->w_flags |= ours ? (VF_ICON | VF_AUTOICON) : VF_ICON;
    pwin->w_lost.g_w = 0;
    draw_change(wh, &t);
    wm_depth(wh);                       /* let the next one be active */
    wm_update(END_UPDATE);

    return TRUE;
}


/* the user has moved one of ours */
void wm_iconmove(WORD wh, GRECT *pt)
{
    draw_change(wh, pt);
}


/* and as it was before, or where the program wants it */
BOOL wm_uniconify(WORD wh, GRECT *pt)
{
    WINDOW *pwin = &gl_win[wh];
    GRECT t;

    if (!(pwin->w_flags & VF_ICON))
        return FALSE;

    wm_update(BEG_UPDATE);
    rc_copy((pt && (pt->g_w > 0)) ? pt : &pwin->w_norm, &t);
    pwin->w_kind = pwin->w_nkind;
    pwin->w_flags &= ~(VF_ICON | VF_AUTOICON);
    draw_change(wh, &t);
    if (wh != gl_wtop)
        wm_mktop(wh);
    wm_update(END_UPDATE);

    return TRUE;
}


/*
 *  Gives information about the current window to the application that owns it
 *
 *  Note 1: the WF_COLOR and WF_DCOLOR modes were introduced in AES 3.30, and are
 *  not well-documented, so I'll add the documentation here:
 *
 *  wind_get(handle, WF_COLOR/WF_DCOLOR, &parm1, &parm2, &parm3, &parm4)
 *      input:  handle is the window handle (ignored for WF_DCOLOR)
 *              mode is WF_COLOR or WF_DCOLOR
 *              parm1 contains the number of the gadget (W_BOX etc)
 *      output: parm2 contains the obspec colour word when the window is topped
 *              parm3 contains the obspec colour word when the window is untopped
 *
 *  Note 2: the application program binding for wind_get(WF_COLOR/WF_DCOLOR) is
 *  a special case since there are three intin[] values, rather than the two
 *  used for all other wind_get() functions.
 */
BOOL wm_get(WORD w_handle, WORD w_field, WORD *poutwds, WORD *pinwds)
{
    WORD    which, gadget;
    GRECT   t;
    ORECT   *po;
    WINDOW  *pwin;
    MAYBE_UNUSED(gadget);

    pwin = get_pwin(w_handle);
    poutwds[0] = poutwds[1] = poutwds[2] = poutwds[3] = 0;

    switch(w_field)
    {
    case WF_TOP:                    /* these don't require a valid handle */
    case WF_SCREEN:
    case WF_DCOLOR:
        break;
    default:
        if (!pwin)                  /* window doesn't exist */
            return FALSE;
    }

    which = -1;
    switch(w_field)
    {
    case WF_WXYWH:
        which = WS_WORK;
        break;
    case WF_CXYWH:
        which = WS_CURR;
        break;
    case WF_PXYWH:
        which = WS_PREV;
        break;
    case WF_FXYWH:
        which = WS_FULL;
        break;
    case WF_HSLIDE:
        poutwds[0] = pwin->w_hslide;
        break;
    case WF_VSLIDE:
        poutwds[0] = pwin->w_vslide;
        break;
    case WF_HSLSIZ:
        poutwds[0] = pwin->w_hslsiz;
        break;
    case WF_VSLSIZ:
        poutwds[0] = pwin->w_vslsiz;
        break;
    case WF_TOP:
        poutwds[0] = w_top();
#if AES_VERSION >= 0x330
        if (gl_mint)    /* AES 4.0: and its owner, and the window below */
        {
            poutwds[1] = gl_win[poutwds[0]].w_owner->p_pid;
            poutwds[2] = (w_idle != NIL) ? w_idle : window_below(poutwds[0]);
        }
#endif
        break;
    case WF_FIRSTXYWH:
    case WF_NEXTXYWH:
        if (w_field == WF_FIRSTXYWH)
            lay_walk(w_handle);
        if (pwin->w_flags & (VF_AUTOICON | VF_HIDDEN))  /* nothing of it can be seen */
            break;
        w_getsize(WS_WORK, w_handle, &t);
        po = (w_field == WF_FIRSTXYWH) ? pwin->w_rlist : pwin->w_rnext;
        /* FIXME: GRECT typecasting again */
        w_owns(pwin, po, &t, (GRECT *)poutwds);
        break;
    case WF_SCREEN:
        gsx_mret((LONG *)poutwds, (LONG *)(poutwds+2));
        break;
#if AES_VERSION >= 0x330
    case WF_NEWDESK:
        *(OBJECT **)poutwds = gl_newdesk;
        poutwds[2] = gl_newroot;
        break;
    case WF_TOOLBAR:
        *(OBJECT **)poutwds = pwin->w_tools;
        break;
    case WF_FTOOLBAR:
    case WF_NTOOLBAR:
        if (wm_toolrect(w_handle, &t))
            w_owns(pwin, (w_field == WF_FTOOLBAR) ? pwin->w_rlist : pwin->w_rnext,
                   &t, (GRECT *)poutwds);
        break;
#endif
#if CONF_WITH_WINDOW_COLOURS
    case WF_COLOR:
        gadget = pinwds[0];
        poutwds[1] = pwin->w_tcolor[gadget];
        poutwds[2] = pwin->w_bcolor[gadget];
        break;
    case WF_DCOLOR:
        gadget = pinwds[0];
        poutwds[1] = gl_wtcolor[gadget];
        poutwds[2] = gl_wbcolor[gadget];
        break;
#endif
#if AES_VERSION >= 0x330
    case WF_OWNER:
        poutwds[0] = pwin->w_owner->p_pid;
        poutwds[1] = (w_handle == DESKWH) || (pwin->w_flags & VF_ISOPEN);
        poutwds[2] = window_above(w_handle);
        poutwds[3] = window_below(w_handle);
        break;
    case WF_TAB:
        memcpy(poutwds, pwin->w_tab, sizeof(pwin->w_tab));
        break;
    case WF_GLASS:
        memcpy(poutwds, pwin->w_glass, sizeof(pwin->w_glass));
        break;
    case WF_TITLE:
        poutwds[0] = pwin->w_owner ? pwin->w_owner->p_pid : -1;
        strlcpy(*(char **)pinwds, (pwin->w_kind & NAME) && pwin->w_pname ? pwin->w_pname : "", 80);
        break;
    case WF_BEVENT:
        poutwds[0] = (pwin->w_flags & VF_BEVENT) != 0;
        break;
    case WF_BOTTOM:
        poutwds[0] = W_TREE[ROOT].ob_head;
        break;
#endif
#if AES_VERSION >= 0x330
    case WF_ICONIFY:
        if (!gl_mint)
            return FALSE;
        poutwds[0] = (pwin->w_flags & VF_ICON) != 0;
        icon_size(&t);
        poutwds[1] = t.g_w;
        poutwds[2] = t.g_h;
        break;
    case WF_UNICONIFY:
        if (!gl_mint)
            return FALSE;
        if (pwin->w_flags & VF_ICON)
            rc_copy(&pwin->w_norm, (GRECT *)poutwds);
        else
            which = WS_CURR;
        break;
#endif
    default:
        return FALSE;
    }

    if (which != -1)
        w_getsize(which, w_handle, (GRECT *)poutwds);
    if ((pwin->w_flags & VF_AUTOICON) && (which != -1))
    {
        if (which == WS_CURR)
            rc_copy(&pwin->w_norm, (GRECT *)poutwds);
        else if (which == WS_WORK)
            calc_work(w_handle, pwin->w_nkind, &pwin->w_norm,
                    &poutwds[0], &poutwds[1], &poutwds[2], &poutwds[3]);
        if (pwin->w_tools && (which == WS_WORK))
        {
            poutwds[1] += pwin->w_tools->ob_height;
            poutwds[3] -= pwin->w_tools->ob_height;
        }
    }

    return TRUE;
}


/*
 *  Routine to top a window and then make the right redraws happen
 */
static void wm_mktop(WORD w_handle)
{
    GRECT   t, p;
    WORD    oldtop = gl_wtop;

    if (w_floats(w_handle))
        return;
    w_idle = NIL;
    ob_order(gl_wtree, w_handle, NIL);
    w_floatup();
    w_getsize(WS_PREV, w_handle, &p);
    w_getsize(WS_CURR, w_handle, &t);
    draw_change(w_handle, &t);
    w_setsize(WS_PREV, w_handle, &p);
    if (oldtop != w_handle)
        tell_top(WM_UNTOPPED, oldtop);
}


/*
 *  Put a window below all the others (WF_BOTTOM)
 */
static void wm_mkbottom(WORD w_handle)
{
    GRECT   t;
    WORD    oldtop = gl_wtop;

    if (W_TREE[ROOT].ob_head == w_handle)       /* already there */
        return;

    ob_order(gl_wtree, w_handle, 0);
    allrects();

    if (w_idle != NIL)                          /* no window is active */
        w_idle = w_tail();
    else
        gl_wtop = w_tail();
    if (gl_mint && (gl_wtop != oldtop))
        mn_followtop();
    w_setactive();

    if (gl_wtop != oldtop)
        w_cpwalk(gl_wtop, 0, MAX_DEPTH, TRUE);
    if (gl_layers)
    {
        if ((gl_wtop != oldtop) && (oldtop != NIL))
            w_cpwalk(oldtop, 0, MAX_DEPTH, TRUE);
    }
    else
    {
        w_getsize(WS_CURR, w_handle, &t);
        t.g_w += DROP_SHADOW_SIZE;
        t.g_h += DROP_SHADOW_SIZE;
        w_update(DESKWH, &t, DESKWH, FALSE);
    }

    if (gl_wtop != oldtop)
        tell_top(WM_ONTOP, gl_wtop);
}


#if CONF_WITH_WORKSPACES
/* the desktop and all windows */
static void draw_all(void)
{
    GRECT t;
    WORD wh;

    rc_copy(&gl_rfull, &t);
    w_drawdesk(&t);
    for (wh = W_TREE[ROOT].ob_head; (wh != NIL) && (wh != ROOT); wh = W_TREE[wh].ob_next)
    {
        if (gl_win[wh].w_flags & VF_HIDDEN)
            continue;
        w_getsize(WS_TRUE, wh, &t);
        w_cpwalk(wh, 0, MAX_DEPTH, TRUE);
        w_redraw(wh, &t);
    }
}


/*
 *  This workspace is to have its windows as layers, or not: draw everything the
 *  other way.  FALSE: not now, as there is a dialog.
 */
BOOL wm_layers(BOOL on)
{
    if (!lay_can())
        return FALSE;
    if (on == (gl_layers != 0))
        return TRUE;
    if (gl_ndlg || ws->ws_ocnt)
        return FALSE;
    wm_update(BEG_UPDATE);
    ws->ws_nolayers = !on;
    lay_init();
    allrects();
    draw_all();
    wm_update(END_UPDATE);

    return TRUE;
}


/* the screen has been lost */
void wm_again(void)
{
    wm_update(BEG_UPDATE);
    draw_all();
    wm_update(END_UPDATE);
}
#endif


/* the gadget for the depth, on the active window */
void wm_depth(WORD wh)
{
    WORD oldtop = gl_wtop;

    wm_mkbottom(wh);
    if ((wh == oldtop) && (gl_wtop != oldtop))
        tell_top(WM_UNTOPPED, wh);
}


/*
 *  Allows application to set the attributes of one of the windows that
 *  it currently owns.  Some of the information includes the name, and
 *  the scroll bar elevator positions.
 */

BOOL wm_set(WORD w_handle, WORD w_field, WORD *pinwds)
{
    BOOL    do_cpwalk = FALSE;
    BOOL    ret = TRUE;
    BOOL    light = FALSE;
    WORD    gadget = -1;
    WINDOW  *pwin;

    pwin = get_pwin(w_handle);

    if (w_field != WF_DCOLOR)   /* WF_DCOLOR doesn't require a valid handle */
    {
        if (!pwin)
            return FALSE;
    }

    /*
     * where windows are layers these change nothing for others: no need to wait until a
     * menu is closed, or a window has been dragged (a program may change its title often)
     */
    if (gl_layers && ((w_field == WF_NAME) || (w_field == WF_INFO) || (w_field == WF_HSLIDE) || (w_field == WF_VSLIDE)
     || (w_field == WF_HSLSIZ) || (w_field == WF_VSLSIZ) || (w_field == WF_GLASS) || (w_field == WF_GLASSES)
     || (w_field == WF_TAB)))
        light = TRUE;
    if (!light)
        wm_update(BEG_UPDATE);  /* grab the window sync */

    /*
     * validate input
     */
    switch(w_field)
    {
    case WF_HSLSIZ:
    case WF_VSLSIZ:
        if (pinwds[0] == -1)    /* means "use default size" */
            break;
        FALLTHROUGH;
    case WF_HSLIDE:
    case WF_VSLIDE:
        if (pinwds[0] < 0)
            pinwds[0] = 0;
        else if (pinwds[0] > 1000)
            pinwds[0] = 1000;
    }

    switch(w_field)
    {
    case WF_NAME:
        gl_aname.te_ptext = pwin->w_pname = *(char **)pinwds;
        if (pwin->w_flags & VF_ISOPEN)
        {
            gadget = W_NAME;
#if CONF_WITH_WORKSPACES
            if (is_tab(w_handle))
            {
                gadget = W_TITLE;       /* it has another width now */
                lay_sync();
            }
#endif
            do_cpwalk = TRUE;   /* update name applies to all open windows */
        }
        break;
    case WF_INFO:
        gl_ainfo.te_ptext = pwin->w_pinfo = *(char **)pinwds;
        if (pwin->w_flags & VF_ISOPEN)
        {
            gadget = W_INFO;
            do_cpwalk = TRUE;   /* update info line applies to all open windows */
        }
        break;
    case WF_CXYWH:
        if (pwin->w_flags & VF_AUTOICON)    /* for later */
            rc_copy((GRECT *)pinwds, &pwin->w_norm);
        else
        {
            GRECT to = *(GRECT *)pinwds, is;
            WORD dx, dy;

            /* the program has moved it to the next 8 or 16 pixels: not if the user does not like that */
            if (gl_mint && pwin->w_asked)
            {
                pwin->w_asked = FALSE;
                w_getsize(WS_CURR, w_handle, &is);
                dx = to.g_x - pwin->w_askx;
                dy = to.g_y - pwin->w_asky;
                if (!gl_setting[AIS_SNAP] && (to.g_w == is.g_w) && (to.g_h == is.g_h)
                 && (dx > -16) && (dx < 16) && (dy > -16) && (dy < 16))
                {
                    to.g_x = pwin->w_askx;
                    to.g_y = pwin->w_asky;
                }
            }
            draw_change(w_handle, &to);
        }
        break;
#if AES_VERSION >= 0x330
    case WF_ICONIFY:
        ret = gl_mint && wm_iconify(w_handle, (GRECT *)pinwds, FALSE);
        break;
    case WF_UNICONIFY:
        ret = gl_mint && wm_uniconify(w_handle, (GRECT *)pinwds);
        break;
    case WF_UNICONIFYXYWH:
        if (gl_mint)
            rc_copy((GRECT *)pinwds, &pwin->w_norm);
        else
            ret = FALSE;
        break;
#endif
#if AES_VERSION >= 0x330
    case WF_TOOLBAR:
        if (w_handle == DESKWH)
        {
            ret = FALSE;
            break;
        }
        pwin->w_tools = *(OBJECT **)pinwds;
        set_work(w_handle);
        if ((pwin->w_flags & (VF_ISOPEN | VF_ICON)) == VF_ISOPEN)
        {
            GRECT t;
            WORD msg[8];

            /* the work area has another size now */
            w_setactive();
            w_getsize(WS_CURR, w_handle, &t);
            msg[0] = WM_SIZED;
            msg[1] = rlr->p_pid;
            msg[2] = 0;
            msg[3] = w_handle;
            rc_copy(&t, (GRECT *)&msg[4]);
            aq_post(pwin->w_owner, msg);
            w_redraw(w_handle, &t);
        }
        break;
#endif
    case WF_TOP:
        if (pwin->w_flags & VF_HIDDEN)      /* the same, for the whole program */
            wm_showapp(pwin->w_owner, FALSE);
        if (pwin->w_flags & VF_AUTOICON)    /* it wants to be seen */
            wm_uniconify(w_handle, NULL);
        if (w_handle != gl_wtop)
        {
            wm_mktop(w_handle);
        }
        break;
    case WF_BOTTOM:
        if ((w_handle != DESKWH) && (pwin->w_flags & VF_ISOPEN))
            wm_mkbottom(w_handle);
        break;
    case WF_TAB:
        memcpy(pwin->w_tab, pinwds, sizeof(pwin->w_tab));
        if (pwin->w_flags & VF_ISOPEN)
            wm_resized(w_handle);
        else
            set_work(w_handle);
        lay_sync();
        if (gl_layers && (pwin->w_flags & VF_ISOPEN))
        {
            gadget = W_TITLE;
            do_cpwalk = TRUE;
        }
        ret = gl_layers != 0;
        break;
    case WF_GLASS:
        memcpy(pwin->w_glass, pinwds, sizeof(pwin->w_glass));
        pwin->w_glass[0] = max(0, min(100, pwin->w_glass[0]));
        lay_sync();
        ret = gl_layers != 0;
        break;
    case WF_GLASSES:
        ret = lay_glasses(w_handle, *(WORD **)pinwds, pinwds[2]);
        break;
    case WF_BEVENT:
        if (pinwds[0] & 1)
            pwin->w_flags |= VF_BEVENT;
        else
            pwin->w_flags &= ~VF_BEVENT;
        break;
    case WF_NEWDESK:
#if CONF_WITH_LAYERS
        /* the desktop has another picture, say, while a program shows its own background: later */
        if (gl_layers && *(OBJECT **)pinwds && gl_newdesk && (pwin->w_owner != rlr) && (rlr == ws_desktop(ws)))
        {
            BOOL first = !rlr->p_newdesk;

            rlr->p_newdesk = *(OBJECT **)pinwds;
            rlr->p_newroot = pinwds[2];
            if (first)
                ws_deskcame();
            w_drawdesk(&gl_rfull);
            break;
        }
#endif
        pwin->w_owner = rlr;
        gl_newdesk = *(OBJECT **) pinwds;
        gl_newroot = pinwds[2];
#if CONF_WITH_WORKSPACES
        {
            BOOL first = gl_newdesk && !rlr->p_newdesk && (rlr == ws_desktop(ws));

            rlr->p_newdesk = gl_newdesk;
            rlr->p_newroot = gl_newroot;
            if (first)
                ws_deskcame();
        }
        if (!gl_newdesk && wm_olddesk() && gl_layers)
            w_drawdesk(&gl_rfull);    /* form_dial() does not do it where windows are layers */
#endif
        break;
    case WF_HSLSIZ:
        if (pwin->w_hslsiz != pinwds[0])    /* size changed? */
        {
            pwin->w_hslsiz = pinwds[0];     /* yes, save new size */
            gadget = W_HSLIDE;              /* & redraw slider    */
        }
        break;
    case WF_VSLSIZ:
        if (pwin->w_vslsiz != pinwds[0])    /* size changed? */
        {
            pwin->w_vslsiz = pinwds[0];     /* yes, save new size */
            gadget = W_VSLIDE;              /* & redraw slider    */
        }
        break;
    case WF_HSLIDE:
        if ((held_wh == w_handle) && (held_field == w_field))
        {
            held_value = pinwds[0];
            break;
        }
        if (pwin->w_hslide != pinwds[0])    /* position changed? */
        {
            pwin->w_hslide = pinwds[0];     /* yes, save new posn */
            gadget = W_HSLIDE;              /* & redraw slider    */
        }
        break;
    case WF_VSLIDE:
        if ((held_wh == w_handle) && (held_field == w_field))
        {
            held_value = pinwds[0];
            break;
        }
        if (pwin->w_vslide != pinwds[0])    /* position changed? */
        {
            pwin->w_vslide = pinwds[0];     /* yes, save new posn */
            gadget = W_VSLIDE;              /* & redraw slider    */
        }
        break;
#if CONF_WITH_WINDOW_COLOURS
    case WF_COLOR:
        gadget = pinwds[0];
        if (pinwds[1] != -1)
            pwin->w_tcolor[gadget] = pinwds[1];
        if (pinwds[2] != -1)
            pwin->w_bcolor[gadget] = pinwds[2];
        do_cpwalk = TRUE;
        break;
    case WF_DCOLOR:
        gadget = pinwds[0];
        if (pinwds[1] != -1)
            gl_wtcolor[gadget] = pinwds[1];
        if (pinwds[2] != -1)
            gl_wbcolor[gadget] = pinwds[2];
        gadget = -1;            /* do not call w_cpwalk() in this case */
        break;
#endif
    default:
        ret = FALSE;
    }

    /*
     * if we've changed slider gadgets and they are visible, we must
     * update the window.  slider gadgets are always visible when 3D
     * object support is enabled; otherwise they are only visible if
     * the window is topped.
     */
#if !CONF_WITH_3D_OBJECTS
    if (w_handle == gl_wtop)
#endif
    {
        if ((gadget == W_HSLIDE) || (gadget == W_VSLIDE))
            do_cpwalk = TRUE;
    }

    if (pwin && (pwin->w_flags & VF_ICON) && (gadget != W_NAME))
        do_cpwalk = FALSE;              /* it has nothing else now */

    if (do_cpwalk)
        w_cpwalk(w_handle, gadget, MAX_DEPTH, TRUE);

    if (!light)
        wm_update(END_UPDATE);  /* give up the sync */

    return ret;
}


/*
 *  Given an x and y location, will figure out which window the mouse is in
 */

#if CONF_WITH_WORKSPACES
/* is a window there that floats?  They are the highest ones */
BOOL wm_floating(WORD x, WORD y)
{
    WORD top = W_TREE[ROOT].ob_tail;

    if (!gl_layers || (top == NIL) || !w_floats(top))
        return FALSE;
    top = wm_find(x, y);

    return (top > 0) && w_floats(top);
}
#endif


WORD wm_find(WORD x, WORD y)
{
#if CONF_WITH_WORKSPACES
    WORD i, wh = ob_find(gl_wtree, 0, 2, x, y);
    GRECT t;

    if (!beside_tab(wh, x, y))
        return wh;
    /* the highest of the others that is there: the lowest comes first */
    for (i = W_TREE[ROOT].ob_head, wh = DESKWH; (i != NIL) && (i != ROOT); i = W_TREE[i].ob_next)
    {
        w_getsize(WS_TRUE, i, &t);
        if (inside(x, y, &t) && !beside_tab(i, x, y))
            wh = i;
    }

    return wh;
#else
    return ob_find(gl_wtree, 0, 2, x, y);
#endif
}


/*
 *  Locks or unlocks the current state of the window tree while an application
 *  is responding to a window update message in its message pipe, or is making
 *  some other direct screen update based on its current rectangle list.
 */
void wm_update(WORD beg_update)
{

    if (beg_update < 2)
    {
        if (beg_update)
        {
            if (!tak_flag(&wind_spb))
                ev_block(MU_MUTEX, (LONG)&wind_spb);
            if (gl_layers && (wind_spb.sy_tas == 1) && !rlr->p_update)
                lay_hold(TRUE);
        }
        else
        {
            if (gl_layers && (wind_spb.sy_tas == 1) && !rlr->p_update)
                lay_hold(FALSE);
            unsync(&wind_spb);
        }
    }
    else
    {
        beg_update -= 2;
        fm_own(beg_update);
    }
}


/*
 *  Given a width and height of a Work Area and the Kind of window desired,
 *  calculate the required window size including the Border Area.
 *  OR
 *  Given the width and height of a window including the Border Area and the
 *  Kind of window desired, calculate the result size of the window Work Area.
 */
static void calc(WORD theme, WORD wtype, UWORD kind, WORD x, WORD y, WORD w, WORD h,
                 WORD *px, WORD *py, WORD *pw, WORD *ph)
{
    WORD tb, bb, lb, rb;
#if CONF_WITH_WORKSPACES
    GRECT edge;
#endif
#if CONF_WITH_3D_OBJECTS
    WORD havevbar, havehbar;
    WORD bw = adj_wbox, bh = adj_hbox;

# if CONF_WITH_WORKSPACES
    if (theme_bar(theme))
        bw = bh = theme_bar(theme);
    theme_edge(theme, kind, &edge);
# endif
#endif

    tb = bb = rb = lb = 1;
#if CONF_WITH_WORKSPACES && CONF_WITH_3D_OBJECTS
    lb += edge.g_x;                     /* the frame of its theme */
    tb += edge.g_y;
    rb += edge.g_w;
    bb += edge.g_h;
#endif

#if CONF_WITH_3D_OBJECTS
    if (kind & TGADGETS)
        tb += (adj_hbox - 1);

    if (kind & INFO)
        tb += gl_hbox;

    /* determine how sizer & vertical/horizontal bars affect boundary */
    havevbar = kind & (VGADGETS|SIZER);
    havehbar = kind & (HGADGETS|SIZER);
    if (havevbar && havehbar)
    {
        /* the same as we do in w_bldactive() */
        havevbar &= ~SIZER;
        havehbar &= ~SIZER;
        if (!havevbar && !havehbar)
        {
# if CONF_WITH_WORKSPACES
            if (sizer_low(theme, kind))
                havehbar |= SIZER;
            else
# endif
            havevbar |= SIZER;
        }
    }

    if (havevbar)
        rb += (bw - 1);

    if (havehbar)
        bb += (bh - 1);
#else
    if (kind & (NAME|CLOSER|FULLER))
        tb += (gl_hbox - 1);

    if (kind & INFO)
        tb += (gl_hbox - 1);

    if (kind & (UPARROW|DNARROW|VSLIDE|SIZER))
        rb += (gl_wbox - 1);

    if (kind & (LFARROW|RTARROW|HSLIDE|SIZER))
        bb += (gl_hbox - 1);
#endif

    /* negate values to calc Border Area */
    if (wtype == WC_BORDER)
    {
        lb = -lb;
        tb = -tb;
        rb = -rb;
        bb = -bb;
    }

    *px = x + lb;
    *py = y + tb;
    *pw = w - lb - rb;
    *ph = h - tb - bb;
}


/* for a window that is there already */
static void calc_work(WORD wh, UWORD kind, const GRECT *pt, WORD *px, WORD *py, WORD *pw, WORD *ph)
{
#if CONF_WITH_WORKSPACES
    calc(theme_of(wh), WC_WORK, kind, pt->g_x, pt->g_y, pt->g_w, pt->g_h, px, py, pw, ph);
#else
    calc(0, WC_WORK, kind, pt->g_x, pt->g_y, pt->g_w, pt->g_h, px, py, pw, ph);
#endif
}


void wm_calc(WORD wtype, UWORD kind, WORD x, WORD y, WORD w, WORD h,
             WORD *px, WORD *py, WORD *pw, WORD *ph)
{
    WORD theme = 0;

#if CONF_WITH_WORKSPACES
    if (gl_layers && (kind & (NAME | MOVER)) && (ws_look() < THEMES))
        theme = ws_look();
#endif
    calc(theme, wtype, kind, x, y, w, h, px, py, pw, ph);
}


/*
 *  This function deletes _ALL_ windows and clears all locks that have been
 *  done with wind_update()
 */
void wm_new(void)
{
    int wh;

    /* MiNT mode: the windows of the other programs that run are not ours */
    if (gl_mint && mint_poolcount())
    {
        while (rlr->p_update)
            fm_end();
        if (ml_ocnt && (wind_spb.sy_owner == rlr))
            while (ml_ocnt > 0)
                wm_update(END_MCTRL);
        while (wind_spb.sy_tas && (wind_spb.sy_owner == rlr))
            wm_update(END_UPDATE);
        for (wh = 1; wh < gl_nwin; wh++)
        {
            if (!(gl_win[wh].w_flags & VF_INUSE) || (gl_win[wh].w_owner != rlr))
                continue;
            if (gl_win[wh].w_flags & VF_ISOPEN)
                wm_close(wh);
            wm_delete(wh);
        }
        return;
    }

    /* Remove locks: */
    while(ml_ocnt > 0)
        wm_update(END_MCTRL);
    while(wind_spb.sy_tas > 0)
        wm_update(END_UPDATE);

    /* Delete windows: */
    for (wh = 1; wh < gl_nwin; wh++)
    {
        if (gl_win[wh].w_flags & VF_ISOPEN)
            wm_close(wh);
        if (gl_win[wh].w_flags & VF_INUSE)
            wm_delete(wh);
    }
}


#if CONF_WITH_3D_OBJECTS
/*
 * redraw selected portion of desktop
 *
 * this is used by the control manager to animate 3D objects
 */
void w_redraw_desktop(GRECT *pt)
{
    GRECT t, c;
    OBJECT *tree;
    WORD root;
    WORD curr[4];   /* current rectangle */

    t = *pt;

    if (gl_newdesk)
    {
        tree = gl_newdesk;
        root = gl_newroot;
    }
    else
    {
        tree = ws_rsctree(DESKTOP);
        root = ROOT;
    }

    /* prevent interference */
    gsx_moff();
    wm_update(BEG_UPDATE);

    wm_get(DESKWH, WF_FIRSTXYWH, curr, NULL);

    /* process until rectangle list is done */
    while(curr[2] && curr[3])
    {
        r_set(&c, curr[0], curr[1], curr[2], curr[3]);
        if (rc_intersect(&t, &c))
        {
            gsx_sclip(&c);
            ob_draw(tree, root, MAX_DEPTH);
        }
        wm_get(DESKWH, WF_NEXTXYWH, curr, NULL);
    }

    /* back to normal */
    wm_update(END_UPDATE);
    gsx_mon();
}
#endif
