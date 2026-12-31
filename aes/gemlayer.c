/*
 * gemlayer.c - windows that are layers (SpriNTtoMac)
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * On a screen of SpriNTtoMac with 32 bits each window has a picture of its own
 * on the Mac, which puts them together (its host/layer.c).  We tell it which
 * windows there are.  Then nothing is ever covered for a program: the rectangle
 * list of a window is all of it, and no window has to be drawn again because
 * another one was above it.
 */

#include "emutos.h"

#if CONF_WITH_LAYERS

#include "struct.h"
#include "obdefs.h"
#include "aesdefs.h"
#include "aesvars.h"
#include "gemlib.h"
#include "gempd.h"
#include "geminit.h"
#include "gemws.h"
#include "gemmnlib.h"
#include "gemwmlib.h"
#include "gemmint.h"
#include "gemevlib.h"
#include "geminput.h"
#include "gemlayer.h"
#include "biosbind.h"
#include "string.h"
#include "gemdos.h"

#define MV_LAYERS   32
#define MV_AIM      33
#define MV_WALK     34
#define MV_OVER     35
#define MV_HOLD     36
#define MV_DRAG     38
#define MV_GLASSES  39
#define MV_FINEFOR  44
#define MV_SMALL    46
#define MV_SPREAD   47
#define MV_ROBOT    51
#define MV_CAPTION  52
#define MV_MOVE     48
#define MV_FLY      53
#define MV_BORN     58
#define MV_LIFT     60
#define MV_FRAME    63
#define MV_SLIDE    109
#define MV_SMOOTH   103
#define MV_BEHIND   107
#define MV_THEME    101             /* 64 to 100 are taken */

#define ENTRY       24          /* words for each window: see host/layer.c */

static LONG feature;            /* the native feature SPRINTTOMAC, -1: none */

LONG lay_nfid(const char *name);
LONG lay_nf(LONG what, ...);

__asm__(
    ".text\n"
    "_lay_nfid:\n"
    "       .word   0x7300\n"
    "       rts\n"
    "_lay_nf:\n"
    "       .word   0x7301\n"
    "       rts\n"
);


static BOOL there(void)
{
    ULONG *jar;

    if (!feature)
    {
        feature = -1;
        jar = (ULONG *)Setexc(0x5a0/4, -1L);
        for ( ; jar && jar[0]; jar += 2)
            if (jar[0] == 0x5f5f4e46UL)     /* __NF */
                feature = lay_nfid("SPRINTTOMAC");
        if (!feature)
            feature = -1;
        else if (feature > 0)
            lay_nf(feature + MV_SMOOTH, (LONG)gl_setting[AIS_LETTERS]);
    }

    return feature > 0;
}


/* the screen that we draw on */
#define BASE    (ws->ws_layers)

/* the list for the Mac: memory that stays, for all windows of a workspace */
static WORD *laylist;

BOOL lay_room(void)
{
    if (!laylist && there())
        laylist = dos_alloc_anyram((MORE_WIN + NUM_DLG) * (LONG)ENTRY * sizeof(WORD));

    return laylist != NULL;
}


void lay_sync(void)
{
    WORD *const list = laylist;
    WORD *p = list, wh, i;
    GRECT t, desk;

    if (!gl_layers || !list)
        return;

    for (wh = ws->ws_tree[ROOT].ob_head; (wh != NIL) && (wh != ROOT); wh = ws->ws_tree[wh].ob_next)
    {
        if (gl_win[wh].w_flags & VF_HIDDEN)
            continue;
        w_getsize(WS_TRUE, wh, &t);
        if (!t.g_w || !t.g_h)
            continue;
        *p++ = wh;
        *p++ = gl_win[wh].w_owner ? gl_win[wh].w_owner->p_mintpid : -1;
        memcpy(p, &t, sizeof(GRECT));
        w_getsize(WS_WORK, wh, &t);
        memcpy(p + 4, gl_win[wh].w_glass, 4 * sizeof(WORD));
        memcpy(p + 8, &t, sizeof(GRECT));
        /* the title bar, for WF_TAB */
        p[12] = (gl_win[wh].w_kind & NAME) ? wm_tab(wh) : 0;
        if (p[12] >= p[2] - DROP_SHADOW_SIZE)   /* over all of it: the shadow beside it, too */
            p[12] = p[2];
        p[13] = (gl_win[wh].w_kind & (NAME|MOVER|CLOSER|FULLER)) ? wm_titleheight() : 0;
        gl_win[wh].w_tabtop = (wh == gl_wtop);
        p[14] = (wh == gl_wtop) ? gl_win[wh].w_tab[1] : 0;
        p[15] = p[14] ? gl_win[wh].w_tab[2] : 0;
        p[16] = wm_gadgets(wh, &p[17]) | ((wh == gl_wtop) ? 0x100 : 0)
              | ((gl_win[wh].w_tab[0] & 4) ? 0x200 : 0) | ((gl_win[wh].w_tab[0] & 16) ? 0x400 : 0) | (wm_pressed(wh) << 11);
        p += ENTRY - 2;
    }
    for (i = 0; i < gl_ndlg; i++)
    {
        *p++ = gl_dlg[i].d_id;
        *p++ = gl_dlg[i].d_owner->p_mintpid;
        memcpy(p, &gl_dlg[i].d_r, sizeof(GRECT));
        t = gl_dlg[i].d_r;
        p[4] = ((t.g_w >= gl_width - 8) && (t.g_h >= gl_rfull.g_h - 8)) ? 100 : gl_setting[AIS_BOXES];
        p[5] = GLASS_BLUR | GLASS_MOST;
        memcpy(p + 8, &t, sizeof(GRECT));
        bzero(p + 12, (ENTRY - 14) * sizeof(WORD));
        p += ENTRY - 2;
    }
    desk = gl_rfull;
    if (!lay_nf(feature + MV_LAYERS, BASE, list, (LONG)((p - list) / ENTRY), &desk))
        gl_layers = 0;
}


BOOL lay_can(void)
{
    return gl_mint && (gl_nplanes == 32) && there();
}


BOOL lay_there(void)
{
    return gl_mint && there();
}


void lay_init(void)
{
    GRECT desk = gl_rfull;
    WORD nothing = 0;
    LONG base = ws_base();

    if (!there() || !gl_mint)
        return;
    lay_nf(feature + MV_LAYERS, gl_layers, 0L, -1L, 0L);
    gl_layers = 0;
    if (!ws->ws_nolayers && lay_can() && lay_nf(feature + MV_LAYERS, base, &nothing, 0L, &desk))
        gl_layers = base;
}


void lay_end(LONG base)
{
    if (there() && base)
        lay_nf(feature + MV_LAYERS, base, 0L, -1L, 0L);
}


WORD lay_aim(WORD id)
{
    return gl_layers ? (WORD)lay_nf(feature + MV_AIM, BASE, (LONG)id) : LAY_NONE;
}


void lay_walk(WORD id)
{
    if (gl_layers)
        lay_nf(feature + MV_WALK, BASE, (LONG)id);
}


/* the Mac keeps the list, by screen and window: also while windows are no layers */
BOOL lay_glasses(WORD wh, const WORD *list, WORD count)
{
    if (!there())
        return FALSE;
    if ((count < 0) || (count > 200) || !lay_nf(feature + MV_GLASSES, ws_base(), (LONG)wh, list, (LONG)count))
        return FALSE;

    return gl_layers != 0;
}


void lay_over(GRECT *pt, BOOL open)
{
    LONG id = (((LONG)pt->g_x * 37 + pt->g_y) & 0x7fff) + 1;

    if (gl_layers)
        lay_nf(feature + MV_OVER, BASE, id, MAKE_ULONG(pt->g_x, pt->g_y),
               open ? MAKE_ULONG(pt->g_w, pt->g_h) : 0UL, (LONG)gl_setting[AIS_MENUS]);
}


/* XGDOS asks the Mac when a program draws text */
void lay_fine(WORD pid, BOOL on)
{
    if (there())
        lay_nf(feature + MV_FINEFOR, (LONG)pid, (LONG)on);
}


void lay_hold(BOOL on)
{
    if (gl_layers)
        lay_nf(feature + MV_HOLD, BASE, (LONG)on, (LONG)(rlr->p_pid == 0));
}


/*
 * The window is shown there, while it is dragged; for its program it stays where it
 * is until it has WM_MOVED.  'last': the button is up
 */
void lay_move(WORD wh, WORD x, WORD y, BOOL last)
{
    lay_nf(feature + MV_MOVE, BASE, (LONG)wh, MAKE_ULONG(x, y), (LONG)last);
}


/* the window is hidden with its program, or shown again: that is to be seen */
void lay_fly(WORD wh, BOOL back, BOOL edge)
{
    if (gl_layers && gl_setting[AIS_FLY])
        lay_nf(feature + MV_FLY, BASE, (LONG)wh, (LONG)((back ? 1 : 0) | (edge ? 2 : 0)));
}


/* a program has been started: its first window grows from where the mouse was */
void lay_born(WORD pid)
{
    if (there())
        lay_nf(feature + MV_BORN, (LONG)pid,
               (gl_layers && gl_setting[AIS_FLY]) ? MAKE_ULONG(xrat, yrat) : 0xffffffffUL);
}


/* the theme that the user has chosen: icons take their colours from it */
void lay_theme(WORD n)
{
    if (there())
        lay_nf(feature + MV_THEME, (LONG)n);
}


/* the system font: 0 as it is, 1 with finer letters, 2 and bold */
void lay_letters(WORD n)
{
    if (there())
        lay_nf(feature + MV_SMOOTH, (LONG)n);
}


/* a picture (with 32 bits, as the screen) behind what is in that part of the screen */
void lay_through(const FDB *src, WORD x, WORD y, const GRECT *t, WORD solid)
{
    if (there())
        lay_nf(feature + MV_BEHIND, (LONG)src->fd_addr, (LONG)src->fd_wdwidth * 2 * 32, MAKE_ULONG(x, y),
               BASE, MAKE_ULONG(t->g_x, t->g_y), MAKE_ULONG(t->g_w, t->g_h), (LONG)solid,
               MAKE_ULONG(gl_width, gl_height));
}


/* where the parts of a window's frame are: 11 times x, y, w, h */
void lay_frame(WORD wh, const WORD *where)
{
    lay_nf(feature + MV_FRAME, BASE, (LONG)wh, where);
}


/* the icon of a program that is started rises until there is a window; text NULL: no longer */
void lay_lift(const GRECT *t, const char *text, LONG len)
{
    if (there() && gl_setting[AIS_FLY])
        lay_nf(feature + MV_LIFT, (LONG)t->g_x, (LONG)t->g_y, text ? (LONG)t->g_w : 0L, (LONG)text, len);
}


/* ---- which one is shown ---- */

static LONG drag(LONG what, WSPACE *w)
{
    return there() ? lay_nf(feature + MV_DRAG, what, w->ws_vs.vs_base, (LONG)w->ws_width,
                            (LONG)w->ws_height, (LONG)w->ws_nplanes, (LONG)w->ws_num) : 0;
}


/* a workspace in a window: what is seen is the one below it */
static WSPACE *seen(WSPACE *w)
{
    return (w->ws_small && !lay_small(w, 3)) ? ws_nth(w->ws_small) : w;
}


/* from old to w: the picture glides over the map, as on an STE.  jump: it only changes; but always the old
 * one stays until the new one is ready.  Across it passes over the other two screens of a block */
void lay_slide(WSPACE *old, WSPACE *w, BOOL jump)
{
    WSPACE *q;
    WORD dx = 0, dy;
    LONG beside = 0, below = 0;

    if (!there() || (seen(old) == seen(w)))
        return;
    if (ws_group(old) && (old->ws_set == w->ws_set))
    {
        dx = (w->ws_part & 1) - (old->ws_part & 1);
        dy = (w->ws_part >> 1) - (old->ws_part >> 1);
        q = ws_partof(old, old->ws_part ^ 1);
        if (dx && dy && q && (q->ws_nplanes == 32) && (q->ws_vmode == w->ws_vmode))
            beside = q->ws_vs.vs_base;
        q = ws_partof(old, old->ws_part ^ 2);
        if (dx && dy && q && (q->ws_nplanes == 32) && (q->ws_vmode == w->ws_vmode))
            below = q->ws_vs.vs_base;
    }
    else
        dy = (ws_place(w) < ws_place(old)) ? -1 : 1;
    if (ws_round && !dx)
        dy = ws_round;
    if (jump || !gl_setting[AIS_FLY])
        dx = dy = 0;
    lay_nf(feature + MV_SLIDE, (LONG)w->ws_num, (LONG)dx, (LONG)dy, beside, below, MAKE_ULONG(w->ws_width, w->ws_height));
}


/* this one is shown now */
void lay_rear(WSPACE *w)
{
    drag(3L, w);
}


/*
 * what 1: glide to a, b (65536: the right and lower edge); 2: button a goes down or up (b);
 * 3: wait a ms; 4: key with scan code a; 5: forget all of it; 0: TRUE if there is still something to do
 */
LONG lay_robot(WORD what, LONG a, LONG b, LONG ms)
{
    return there() ? lay_nf(feature + MV_ROBOT, (LONG)what, a, b, ms) : -1L;
}


LONG lay_caption(const char *text)
{
    return there() ? lay_nf(feature + MV_CAPTION, text) : 0;
}


void lay_nodrag(WSPACE *w)
{
    if (there())
        lay_nf(feature + MV_DRAG, 0L, w->ws_vs.vs_base, (LONG)w->ws_num);
}


/* 0, or 0x10000 | the number of the workspace that the click is for (see lay_small()) */
LONG lay_behind(void)
{
    return there() ? lay_nf(feature + MV_DRAG, 2L) : 0;
}


/*
 * Workspace w is shown in a window on top of another one.  front: it is the one that
 * is shown now (1) or not (0); -1: it goes; 2: in the window or as large as the
 * picture, the other way than now; 3: TRUE if it is that large;
 * 6: it fills the picture and stays there, while the other one is shown next: of that one only
 * the windows which are for all workspaces are seen; 7: the number of the one like that, or 0;
 * 5: its menu bar is dragged; 4: the gadget for it is in the menu bar
 */
LONG lay_font(void);
__asm__(
    ".text\n"
    "_lay_font:\n"                 /* the header of the 8x16 font */
    "       move.l  a2,-(sp)\n"
    "       move.l  d2,-(sp)\n"
    "       .word   0xa000\n"
    "       move.l  8(a1),d0\n"
    "       move.l  (sp)+,d2\n"
    "       move.l  (sp)+,a2\n"
    "       rts\n"
);

WORD lay_small(WSPACE *w, WORD front)
{
    WSPACE *b;

    if (!w->ws_small || !there())
        return FALSE;
    b = ws_nth(w->ws_small);
    if (!b || (front < 0))
    {
        lay_nf(feature + MV_SMALL, (LONG)w->ws_num, 0L, -1L, 0L, 0L, 0L, 0L, 0L, 0L, 0L, 0L, 0L);
        return FALSE;
    }

    return (WORD)lay_nf(feature + MV_SMALL, (LONG)w->ws_num, (LONG)(w->ws_small | (w->ws_vs.vs_tos ? 0x10000L : 0) | (w->ws_full ? 0x20000L : 0)),
                  (LONG)front, b->ws_vs.vs_base, MAKE_ULONG(b->ws_width, b->ws_height), (LONG)b->ws_nplanes,
                  w->ws_name, w->ws_nplanes >= 16 ? w->ws_vs.vs_base : 0L, lay_font(),
                  w->ws_vs.vs_base, MAKE_ULONG(w->ws_width, w->ws_height), (LONG)w->ws_nplanes);
}

/* the number of the one that is seen below what is for all workspaces, or 0 */
WORD lay_staged(void)
{
    return there() ? (WORD)lay_nf(feature + MV_SMALL, 0L, 0L, 7L, 0L, 0L, 0L, 0L, 0L, 0L, 0L, 0L, 0L) : 0;
}

/* ---- all windows, or all workspaces, side by side ---- */

typedef struct
{
    LONG number, id;            /* workspace; window, or -1: all of it */
    LONG base;
    LONG size;                  /* of its screen */
    LONG planes;
    const char *name;
    LONG at, extent;            /* the window */
} TILE;

#define TILES   10000
#define LABEL   96

static LONG tiles;                  /* lay_spread(): room for so many, and after them their names */

/* its number or name, and the programs in it */
static TILE *spread_ws(TILE *t, TILE *end, WSPACE *w)
{
    AESPD *p;
    char *d;
    WORD i, k, n = 0;

    if (t == end)
        return t;
    d = (char *)(end + 1) + (t - (end - tiles)) * LABEL;    /* see lay_spread() */
    if (w->ws_name[0])
    {
        strlcpy(d, w->ws_name, LABEL - 4);
        if (ws_group(w))                /* which one of them it is */
        {
            k = strlen(d);
            d[k++] = ' ';
            d[k++] = '1' + w->ws_part;
            d[k] = '\0';
        }
    }
    else
    {
        strcpy(d, "Workspace ");
        mn_number(d + 10, ws_label(w));
    }
    for (i = 0; i < totpds; i++)
    {
        p = pd_index(i);
        if (((i >= gl_poolfirst) && (p->p_mintpid < 0)) || (p->p_pid <= 1) || (ws_of(p) != w)
         || (p->p_flags & (AP_FOLLOW | AP_LAUNCH | AP_ACC)) || (p == ws_desktop(w)) || !p->p_mntree)
            continue;
        k = strlen(d);
        if (k + 12 > LABEL)
            break;
        strcpy(d + k, n++ ? ", " : ": ");
        k += 2;
        memcpy(d + k, p->p_name, AP_NAMELEN);
        for (k += AP_NAMELEN; d[k-1] == ' '; k--)
            ;
        d[k] = '\0';
    }
    bzero(t, sizeof(TILE));
    t->number = w->ws_num;
    t->id = -1;
    t->base = w->ws_vs.vs_base;
    t->size = MAKE_ULONG(w->ws_width, w->ws_height);
    t->planes = w->ws_nplanes;
    t->name = d;
    if (ws_group(w))                /* one card of the deck for all of them, each at its place */
    {
        t->at = MAKE_ULONG(w->ws_set, w->ws_part);
        t->extent = MAKE_ULONG(w->ws_last ? 1 : 0, 0);
    }

    return t + 1;
}


#define TASKS   24

static AESPD *task[TASKS];          /* whose the tiles are, for lay_tasks() */


/* that program, with its highest window that one can see */
static TILE *spread_task(TILE *t, TILE *list, AESPD *p)
{
    static char name[TASKS][20];
    WORD wh, best = NIL, i = t - list;
    char *s;
    GRECT r;

    if (!p || (i == TASKS) || (p->p_pid == 1) || (p->p_flags & (AP_FOLLOW | AP_LAUNCH)))
        return t;
    while (--i >= 0)
        if (task[i] == p)
            return t;
    for (wh = ws->ws_tree[ROOT].ob_head; (wh != NIL) && (wh != ROOT); wh = ws->ws_tree[wh].ob_next)
        if ((gl_win[wh].w_owner == p) && !(gl_win[wh].w_flags & VF_HIDDEN) && !(gl_win[wh].w_tab[0] & 8))
            best = wh;
    if ((best == NIL) && !p->p_mntree)
        return t;

    i = t - list;
    task[i] = p;
    bzero(t, sizeof(TILE));
    t->number = ws->ws_num;
    t->id = -2;                     /* only its name */
    t->base = ws->ws_vs.vs_base;
    t->size = MAKE_ULONG(ws->ws_width, ws->ws_height);
    t->planes = ws->ws_nplanes;
    app_name(p, name[i], sizeof(name[i]) - 1);
    for (s = name[i]; *s == ' '; s++)
        ;
    t->name = s;
    t->extent = t->size;
    if (best != NIL)
    {
        w_getsize(WS_TRUE, best, &r);
        t->at = MAKE_ULONG(r.g_x, r.g_y);
        t->extent = MAKE_ULONG(r.g_w, r.g_h);
        if (ws->ws_layers)
            t->id = best;
    }

    return t + 1;
}


/*
 * Alternate-Tab: the programs of this workspace, the one in front first.  As long as Alternate
 * is held the Mac has the keys; NULL: nothing was chosen
 */
AESPD *lay_tasks(void)
{
    static TILE list[TASKS];
    TILE *t = list;
    WORD wh, i;
    LONG ret;

    if (!there())
        return NULL;
    t = spread_task(t, list, gl_mnppd);
    for (wh = ws->ws_tree[ROOT].ob_tail; (wh != NIL) && (wh != ROOT); wh = i)
    {
        t = spread_task(t, list, gl_win[wh].w_owner);
        for (i = ws->ws_tree[ROOT].ob_head; (i != NIL) && (i != ROOT) && (i != wh); i = ws->ws_tree[i].ob_next)
            if (ws->ws_tree[i].ob_next == wh)
                break;
        if (i == wh)
            break;
    }
    for (i = 0; i < totpds; i++)
        if (((i < gl_poolfirst) || (pd_index(i)->p_mintpid >= 0)) && (ws_of(pd_index(i)) == ws)
         && !(pd_index(i)->p_flags & AP_ACC))
            t = spread_task(t, list, pd_index(i));
    if ((t - list < 2) || !lay_nf(feature + MV_SPREAD, 1L, list, (LONG)(t - list), lay_font(), 0L, 0L, -1L, -1L))
        return NULL;
    do
    {
        ev_timer(20L);
        ret = lay_nf(feature + MV_SPREAD, 2L);
    } while (!ret);
    if (ret < 0)
        return NULL;
    for (i = 0; i < totpds; i++)    /* it may have ended meanwhile */
        if ((pd_index(i) == task[ret-1]) && (pd_index(i)->p_flags & AP_OPEN) && (ws_of(pd_index(i)) == ws))
            return task[ret-1];

    return NULL;
}


/*
 * 'only': the windows of this program, or NULL; returns FALSE if nothing was chosen.
 * icon: not all of the display, but a panel that comes out of there
 */
BOOL lay_spread(BOOL spaces, AESPD *only, const GRECT *icon, WSPACE **pw, AESPD **owner, WORD *window)
{
    TILE *list, *t, *end;
    WSPACE *w, *mine = ws;
    WORD num, wh, most = ws_most();
    LONG ret;
    GRECT r;

    if (!there())
        return FALSE;
    /* so many can there be at most */
    for (num = 1, tiles = 1; num <= most; num++)
    {
        w = ws_nth(num);
        if (!w)
            continue;
        tiles++;
        if (!spaces && w->ws_layers)
            for (wh = 1; wh < w->ws_nwin; wh++)
                if (w->ws_win[wh].w_flags & VF_INUSE)
                    tiles++;
    }
    if (tiles > TILES)
        tiles = TILES;
    list = dos_alloc_anyram((tiles + 1) * (LONG)sizeof(TILE) + tiles * LABEL);
    if (!list)
        return FALSE;
    t = list;
    end = list + tiles;
    for (num = 1; num <= most; num++)
    {
        w = ws_nth(num);
        if (!w)
            continue;
        if (spaces || !w->ws_layers)
        {
            if (!only)
                t = spread_ws(t, end, w);
            continue;
        }
        ws_use(w);
        for (wh = ws->ws_tree[ROOT].ob_head; (wh != NIL) && (wh != ROOT); wh = ws->ws_tree[wh].ob_next)
        {
            if ((gl_win[wh].w_flags & VF_HIDDEN) || (only && (gl_win[wh].w_owner != only)) || (t == end)
             || (gl_win[wh].w_tab[0] & 8))     /* a dock, a helper */
                continue;
            w_getsize(WS_TRUE, wh, &r);
            if (!r.g_w || !r.g_h)
                continue;
            spread_ws(t, end, w);
            t->id = wh;
            t->name = ((gl_win[wh].w_kind & NAME) && gl_win[wh].w_pname) ? gl_win[wh].w_pname : "";
            t->at = MAKE_ULONG(r.g_x, r.g_y);
            t->extent = MAKE_ULONG(r.g_w, r.g_h);
            t++;
        }
        ws_use(mine);
    }
    ret = (t == list) ? 0 : lay_nf(feature + MV_SPREAD, 1L, list, (LONG)(t - list), lay_font(),
                                icon ? (LONG)icon->g_x : 0L, icon ? (LONG)icon->g_y : 0L, icon ? (LONG)icon->g_w : 0L, icon ? (LONG)icon->g_h : 0L);
    if (ret)
        do
        {
            ev_timer(20L);
            ret = lay_nf(feature + MV_SPREAD, 2L);
        } while (!ret);
    if (ret > 0)
    {
        num = list[ret-1].number;
        wh = list[ret-1].id;
    }
    dos_free(list);
    if (ret <= 0)
        return FALSE;

    w = ws_nth(num);
    *pw = w;
    *owner = NULL;
    *window = wh;
    if (w && (wh >= 0))
    {
        ws_use(w);                  /* it may have been closed meanwhile */
        if (gl_win[wh].w_flags & VF_INUSE)
            *owner = gl_win[wh].w_owner;
        ws_use(mine);
    }

    return w != NULL;
}

#endif /* CONF_WITH_WORKSPACES */
