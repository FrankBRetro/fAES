/*
 * gemmnext.c - support for AES 3.30 menu library extensions
 *
 * Copyright (C) 2021-2022 The EmuTOS development team
 *
 * Authors:
 *  RFB    Roger Burrows
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

/*
 * this module provides the menu library functions of AES 3.30:
 * menu_popup(), menu_attach(), menu_istart(), menu_settings()
 *
 * menus that are open are levels: 0 is the popup, or the menu of the menu
 * bar, and each submenu is one more.  menu_track() follows the mouse
 * through them.
 */

/* #define ENABLE_KDEBUG */

#include "emutos.h"

#if CONF_WITH_MENU_EXTENSION

#include "struct.h"
#include "obdefs.h"
#include "aesdefs.h"

#include "aesext.h"
#include "aesvars.h"
#include "gemdos.h"
#include "gemlib.h"
#include "gemmint.h"
#include "gemevlib.h"
#include "gemgrlib.h"
#include "gemgsxif.h"
#include "geminput.h"
#include "gemmnlib.h"
#include "gemmnext.h"
#include "gemoblib.h"
#include "gemwmlib.h"
#include "rectfunc.h"

#include "intmath.h"
#include "string.h"
#include "gemlayer.h"

/* globals */
GLOBAL SMIB *gl_submenu;            /* ptr to array of submenu info blocks */
GLOBAL SMIB *gl_submenu_hwm;        /* high water mark of gl_submenu[] */


/* submenu identification */
#define SUBMENU_MARKER          0x03        /* right arrow */
#define SUBMENU_MARKER_OFFSET   2           /* from end of string */

#define keystate    (ws->ws_keystate)

/*
 * values for 'settings' below
 */
#define INIT_DISPLAY_VALUE  200
#define INIT_DRAG_VALUE     10000
#define INIT_DELAY_VALUE    250
#define INIT_SPEED_VALUE    0
#define INIT_HEIGHT_VALUE   16
#define MIN_HEIGHT_VALUE    5

static MN_SET settings;

/*
 * clamp the range of values for menu height
 */
static WORD clamp_height(WORD height)
{
    WORD max_height;

    if (height < MIN_HEIGHT_VALUE)
        return MIN_HEIGHT_VALUE;

    max_height = gl_rfull.g_h / gl_hchar;
    if (height > max_height)
        return max_height;

    return height;
}

/*
 * initialise menu library extension variables
 *
 * this must be called after workstation initialisation, since
 * clamp_height() uses gl_rfull which isn't set until that point
 */
void mnext_init(void)
{
    settings.display = INIT_DISPLAY_VALUE;
    settings.drag = INIT_DRAG_VALUE;
    settings.delay = INIT_DELAY_VALUE;
    settings.speed = INIT_SPEED_VALUE;
    settings.height = clamp_height(INIT_HEIGHT_VALUE);

    /*
     * MiNT mode: the table is for all programs, so it must not belong to the
     * first one that attaches a submenu, but to the process of the AES, now
     */
    if (gl_mint)
    {
        gl_submenu = dos_alloc_anyram(NUM_SMIBS*sizeof(SMIB));
        if (gl_submenu)
            bzero(gl_submenu, NUM_SMIBS*sizeof(SMIB));
        gl_submenu_hwm = gl_submenu;
    }
}

/* MiNT mode: the current process ends: forget its submenus */
void mn_detachall(void)
{
    SMIB *submenu;

    for (submenu = gl_submenu; submenu < gl_submenu_hwm; submenu++)
        if (submenu->s_owner == rlr)
        {
            submenu->s_usage = 0;
            submenu->s_tree = NULL;
            submenu->s_owner = NULL;
        }
}

#define MAX_LEVELS  5       /* a popup or menu, and up to four submenus */

typedef struct
{
    OBJECT  *tree;
    WORD    box;            /* object that contains the items */
    WORD    cur;            /* selected item, or NIL */
    void    *save;          /* screen contents below it */
    GRECT   r;              /*   and where that is */
    WORD    *orig;          /* scrolling: ob_y and ob_flags of all items */
    WORD    height;         /*   and the height of the box */
    WORD    count;          /* number of items */
    WORD    fixed;          /* number of items above those that scroll */
    WORD    rows;           /* number of rows that scroll */
    WORD    top;            /* first item seen in them */
} MLEVEL;

/* results of menu_track() */
#define TRACK_LEFT  0       /* the mouse is somewhere else in the menu bar */
#define TRACK_PICK  1
#define TRACK_OUT   2       /* click beside the menus */

#define SCROLL_TICK 40      /* fastest scrolling, ms per line */

static WORD menu_track(MLEVEL *lev, BOOL bar);
static SMIB *find_submenu_from_obtype(WORD ob_type);

/*
 * save or restore the screen underneath a menu
 */
static BOOL menu_blit(MLEVEL *l, BOOL save)
{
    WORD pxyarray[8], *pts1, *pts2;
    FDB bufMFDB, screenMFDB, *psrc, *pdst;
    GRECT *pt = &l->r;

    if (save)
    {
        ob_actxywh(l->tree, l->box, pt);
        pt->g_x -= MENU_THICKNESS;
        pt->g_y -= MENU_THICKNESS;
        pt->g_w += 2 * MENU_THICKNESS + ADJ3DSTD;
        pt->g_h += 2 * MENU_THICKNESS + ADJ3DSTD;
        rc_intersect(&gl_rfull, pt);
        if (gl_layers)
        {
            lay_over(pt, TRUE);
            l->save = NULL;
            return TRUE;
        }
        l->save = dos_alloc_stram(((pt->g_w + 15L) / 16L) * sizeof(WORD) * pt->g_h * gl_nplanes);
    }
    if (gl_layers)
    {
        lay_over(pt, FALSE);
        return TRUE;
    }
    if (!l->save)
        return FALSE;

    gsx_sclip(pt);

    /* set up the memory buffer MFDB */
    bufMFDB.fd_addr = l->save;
    bufMFDB.fd_w = pt->g_w;
    bufMFDB.fd_h = pt->g_h;
    bufMFDB.fd_wdwidth = (pt->g_w + 15L) / 16L;
    bufMFDB.fd_stand = 0;
    bufMFDB.fd_nplanes = gl_nplanes;
    bufMFDB.fd_r1 = bufMFDB.fd_r2 = bufMFDB.fd_r3 = 0;

    /* set up the screen MFDB */
    gsx_fix_screen(&screenMFDB);

    if (save)
    {
        psrc = &screenMFDB;
        pdst = &bufMFDB;
        pts1 = pxyarray;
        pts2 = pxyarray + 4;
    }
    else
    {
        psrc = &bufMFDB;
        pdst = &screenMFDB;
        pts1 = pxyarray + 4;
        pts2 = pxyarray;
    }

    pts1[0] = pt->g_x;
    pts1[1] = pt->g_y;
    pts1[2] = pt->g_x + pt->g_w - 1;
    pts1[3] = pt->g_y + pt->g_h - 1;
    pts2[0] = 0;
    pts2[1] = 0;
    pts2[2] = pt->g_w - 1;
    pts2[3] = pt->g_h - 1 ;

    gsx_moff();
    vro_cpyfm(S_ONLY, pxyarray, psrc, pdst);
    gsx_mon();

    gsx_sclip(&gl_rscreen);
    if (!save)
    {
        dos_free(l->save);
        l->save = NULL;
    }

    return TRUE;
}

/*
 * scrolling: put the items that are to be seen in their rows, hide the others.
 * The first and the last row show an arrow if there is more.
 */
static void scroll_layout(MLEVEL *l)
{
    OBJECT *tree = l->tree;
    WORD obj, i, row;

    for (obj = tree[l->box].ob_head, i = 0; i < l->count; obj = tree[obj].ob_next, i++)
    {
        tree[obj].ob_flags = l->orig[2*i+1];
        if (i < l->fixed)
            continue;
        row = i - l->fixed - l->top;
        if ((row < 0) || (row >= l->rows)
         || ((row == 0) && (l->top > 0))
         || ((row == l->rows - 1) && (i < l->count - 1)))
            tree[obj].ob_flags |= HIDETREE;
        else
            tree[obj].ob_y = l->orig[0] + (l->fixed + row) * gl_hchar;
    }
}

/* rectangle of a row that scrolls */
static void scroll_row(MLEVEL *l, WORD row, GRECT *pt)
{
    ob_actxywh(l->tree, l->box, pt);
    pt->g_y += l->orig[0] + (l->fixed + row) * gl_hchar;
    pt->g_h = gl_hchar;
}

/* is the mouse on an arrow? returns -1 (up), 1 (down) or 0 */
static WORD scroll_arrow(MLEVEL *l, WORD mx, WORD my, GRECT *pt)
{
    if (!l->orig)
        return 0;
    scroll_row(l, 0, pt);
    if ((l->top > 0) && inside(mx, my, pt))
        return -1;
    scroll_row(l, l->rows - 1, pt);
    if ((l->fixed + l->top + l->rows < l->count) && inside(mx, my, pt))
        return 1;

    return 0;
}

static void draw_menu(MLEVEL *l)
{
    GRECT t;
    WORD i, dir, c;

    gsx_sclip(&gl_rfull);
    ob_draw(l->tree, l->box, MAX_DEPTH);
    if (!l->orig)
        return;
    for (i = 0; i < 2; i++)
    {
        scroll_row(l, i ? l->rows - 1 : 0, &t);
        dir = scroll_arrow(l, t.g_x, t.g_y, &t);
        if (!dir)
            continue;
        c = (dir < 0) ? 0x01 : 0x02;        /* arrow up, arrow down */
        gsx_attr(TRUE, MD_TRANS, BLACK);
        intin[0] = c;
        gsx_tblt(IBM, t.g_x + (t.g_w - gl_wchar) / 2, t.g_y, 1);
    }
}

static void menu_scroll(MLEVEL *l, WORD dir)
{
    l->top += dir;
    scroll_layout(l);
    draw_menu(l);
}

/*
 * open a menu; its 'start' item will be at ypos
 */
static BOOL menu_open(MLEVEL *l, OBJECT *tree, WORD box, WORD start, WORD scroll, WORD xpos, WORD ypos)
{
    OBJECT *b = tree + box;
    WORD obj, i, n, h, rows, first, istart, dx, dy;

    l->tree = tree;
    l->box = box;
    l->cur = NIL;
    l->orig = NULL;

    n = first = istart = 0;
    for (obj = b->ob_head; (obj != NIL) && (obj != box); obj = tree[obj].ob_next, n++)
    {
        if (obj == start)
            istart = n;
        if (obj == scroll)
            first = n;
    }
    l->count = n;

    /*
     * mn_scroll is 0 (no), or the first item that scrolls, or 1 or -1 (all).
     * One that is higher than the screen has to scroll anyway.
     */
    h = settings.height;
    if (n * gl_hchar + 2 * MENU_THICKNESS > gl_rfull.g_h)
    {
        if (!scroll)
            h = gl_rfull.g_h / gl_hchar - 1;
        scroll = -1;
    }
    rows = h - first;
    if (scroll && (n > h) && (rows >= 3))
        l->orig = dos_alloc_anyram(n * 2 * (LONG)sizeof(WORD));
    if (l->orig)
    {
        for (obj = b->ob_head, i = 0; i < n; obj = tree[obj].ob_next, i++)
        {
            l->orig[2*i] = tree[obj].ob_y;
            l->orig[2*i+1] = tree[obj].ob_flags;
        }
        l->height = b->ob_height;
        l->fixed = first;
        l->rows = rows;
        l->top = min(max(istart - first - rows / 2, 0), n - h);
        b->ob_height = h * gl_hchar + 2 * l->orig[0];
        scroll_layout(l);
    }

    /* positions are relative to the parent */
    ob_offset(tree, box, &dx, &dy);
    dx -= b->ob_x;
    dy -= b->ob_y;

    if (xpos + b->ob_width + MENU_THICKNESS > gl_width)
        xpos = gl_width - b->ob_width - MENU_THICKNESS;
    if (xpos < 0)
        xpos = 0;
    ypos -= tree[start].ob_y;
    while (ypos > gl_rscreen.g_h - b->ob_height)
        ypos -= gl_hchar;
    while (ypos < gl_rfull.g_y)     /* it mustn't extend into the menu bar */
        ypos += gl_hchar;
    b->ob_x = xpos - dx;
    b->ob_y = ypos - dy;

    return menu_blit(l, TRUE);
}

static void menu_close(MLEVEL *l)
{
    OBJECT *tree = l->tree;
    WORD obj, i;

    if (l->cur != NIL)
        tree[l->cur].ob_state &= ~SELECTED;
    if (l->save || gl_layers)
        menu_blit(l, FALSE);
    if (l->orig)
    {
        for (obj = tree[l->box].ob_head, i = 0; i < l->count; obj = tree[obj].ob_next, i++)
        {
            tree[obj].ob_y = l->orig[2*i];
            tree[obj].ob_flags = l->orig[2*i+1];
        }
        tree[l->box].ob_height = l->height;
        dos_free(l->orig);
        l->orig = NULL;
    }
}

/* open the submenu of the item that is selected in l */
static BOOL sub_open(MLEVEL *l)
{
    SMIB *sub;
    GRECT t;
    WORD x, w;

    if ((l->cur == NIL) || !(l->tree[l->cur].ob_flags & SUBMENU)
     || (l->tree[l->cur].ob_state & DISABLED))
        return FALSE;
    sub = find_submenu_from_obtype(l->tree[l->cur].ob_type);
    if (!sub || !sub->s_tree)
        return FALSE;

    /*
     * on the right of the item, touching the "submenu arrow", or, if there
     * is no room for it, on the left
     */
    ob_actxywh(l->tree, l->cur, &t);
    x = t.g_x + t.g_w - gl_wchar;
    w = sub->s_tree[sub->s_menu].ob_width;
    if ((x + w + MENU_THICKNESS > gl_width) && (t.g_x >= w))
        x = t.g_x - w;
    if (!menu_open(l + 1, sub->s_tree, sub->s_menu, sub->s_start, sub->s_scroll, x, t.g_y))
    {
        menu_close(l + 1);
        return FALSE;
    }
    draw_menu(l + 1);

    return TRUE;
}

static void sub_select(MLEVEL *l, WORD obj)
{
    if (l->cur == obj)
        return;
    gsx_sclip(&gl_rfull);
    if (l->cur != NIL)
        do_chg(l->tree, l->cur, SELECTED, FALSE, TRUE, FALSE);
    l->cur = NIL;
    if (obj != NIL)
    {
        do_chg(l->tree, obj, SELECTED, TRUE, TRUE, TRUE);
        l->cur = obj;
    }
}

/*
 * follow the mouse, until there is a click, or, in the menu bar, it moves
 * to another part of that.
 *
 * lev[0] is open.  When we return, all submenus are closed; what was picked
 * is in lev[0] if the result is TRACK_PICK.
 */
static WORD menu_track(MLEVEL *lev, BOOL bar)
{
    MOBLK m;
    GRECT t;
    MLEVEL *l;
    WORD rets[6], mx, my, dummy, top = 0, at, obj, events, arrow, held, moved = FALSE;
    WORD ret = TRACK_LEFT, i, lastarrow = 0;
    LONG delay, waited = 0;
    BOOL opened = FALSE;        /* the submenu of the current item was opened (or cannot be) */

    gr_mkstate(&mx, &my, &held, &dummy);
    held &= 1;

    while(1)
    {
        /* where is it? */
        obj = NIL;
        for (at = top; at >= 0; at--)
        {
            obj = ob_find(lev[at].tree, lev[at].box, 1, mx, my);
            if (obj != NIL)
                break;
        }
        l = &lev[max(at, 0)];
        delay = 0;
        arrow = (at >= 0) ? scroll_arrow(l, mx, my, &t) : 0;
        if ((obj != NIL) && (obj == l->box))    /* between items, or on an arrow */
            obj = NIL;

        if (bar && ((my < gl_rfull.g_y) || ((at == 0) && (obj != NIL) && (obj != l->cur))))
        {
            /* on its way to the submenu it may touch other items for a moment */
            if ((my < gl_rfull.g_y) || !top || (waited >= settings.delay))
                break;
            delay = settings.delay - waited;
        }
        else if (at < 0)
        {
            sub_select(&lev[top], (bar && !top) ? lev[0].cur : NIL);
        }
        else if (obj != l->cur)
        {
            if ((at < top) && (waited < settings.delay))
                delay = settings.delay - waited;
            else
            {
                while (top > at)
                    menu_close(&lev[top--]);
                sub_select(l, obj);
                opened = FALSE;
                waited = 0;
            }
        }
        else if (at < top)              /* back on the item that has the submenu */
            sub_select(&lev[top], NIL);

        if (arrow != lastarrow)
            waited = 0;
        lastarrow = arrow;
        if (arrow)
            delay = max(waited ? settings.speed : settings.delay, SCROLL_TICK);
        else if (!delay && (at == top) && (l->cur != NIL) && !opened && (top < MAX_LEVELS - 1)
              && (l->tree[l->cur].ob_flags & SUBMENU))
        {
            if (waited >= settings.display)
            {
                if (sub_open(l))
                    top++;
                opened = (top == at);
                waited = 0;
                continue;
            }
            delay = settings.display - waited;
        }

        /* wait until it leaves the item, or else for any movement */
        m.m_out = TRUE;
        if (!arrow && (obj != NIL) && (obj == l->cur) && !(l->tree[obj].ob_flags & HIDETREE))
            ob_actxywh(l->tree, obj, &m.m_gr);
        else if (arrow)
            rc_copy(&t, &m.m_gr);
        else
            r_set(&m.m_gr, mx, my, 1, 1);

        events = ev_multi(MU_M1 | MU_BUTTON | (delay ? MU_TIMER : 0), &m, NULL, NULL, max(delay, 1L),
                          held ? 0x00010100L : 0x00010101L, NULL, rets);
        mx = rets[0];
        my = rets[1];
        keystate = rets[3];

        if (events & MU_BUTTON)
        {
            if (held && !bar && !moved)     /* the click that has opened the popup */
            {
                held = FALSE;
                continue;
            }
            if (arrow)
            {
                held = !held;
                if (held)
                    menu_scroll(l, arrow);
                continue;
            }
            /* the item that it is on; beside the lines or a disabled one: nothing chosen */
            ret = TRACK_OUT;
            for (at = top; at >= 0; at--)
            {
                obj = ob_find(lev[at].tree, lev[at].box, 1, mx, my);
                if (obj != NIL)
                    break;
            }
            if ((obj != NIL) && (obj != lev[at].box) && !(lev[at].tree[obj].ob_state & DISABLED))
                ret = TRACK_PICK;
            else if (held && !bar)      /* released beside it: stay, as in other menus */
            {
                held = FALSE;
                continue;
            }
            break;
        }
        if (events & MU_M1)
        {
            moved = TRUE;
            /* while it moves over other items, the time runs on */
            if (!((at >= 0) && (at < top) && (obj != NIL) && (obj != l->cur)))
                waited = 0;
            else
                waited += 10;
        }
        else if (events & MU_TIMER)
        {
            waited += delay;
            if (arrow)
                menu_scroll(l, arrow);
        }
    }

    for (i = top; i > 0; i--)
        menu_close(&lev[i]);
    if (ret == TRACK_PICK)
    {
        i = lev[0].cur;
        if (!bar)
            menu_close(&lev[0]);
        if (at || (obj != i) || !bar)
        {
            lev[0].tree = lev[at].tree;
            lev[0].box = lev[at].box;
            lev[0].cur = obj;
        }
    }
    else if (!bar)
        menu_close(&lev[0]);

    return ret;
}

/*
 * mn_popup: implements the menu_popup() function call
 */
WORD mn_popup(MENU *menu, WORD xpos, WORD ypos, MENU *mdata)
{
    MLEVEL lev[MAX_LEVELS];
    WORD rets[6];
    WORD rc = FALSE;

    wm_update(BEG_MCTRL);       /* take over the mouse */

    if (menu_open(&lev[0], menu->mn_tree, menu->mn_menu, menu->mn_item, menu->mn_scroll, xpos, ypos))
    {
        /* initially, the start item is selected */
        if (!(menu->mn_tree[menu->mn_item].ob_state & DISABLED))
        {
            menu->mn_tree[menu->mn_item].ob_state |= SELECTED;
            lev[0].cur = menu->mn_item;
        }
        draw_menu(&lev[0]);
        rc = (menu_track(lev, FALSE) == TRACK_PICK);    /* sets 'keystate' */
    }
    else
        menu_close(&lev[0]);

    if (rc)
    {
        mdata->mn_tree = lev[0].tree;
        mdata->mn_menu = lev[0].box;
        mdata->mn_item = lev[0].cur;
        mdata->mn_scroll = menu->mn_scroll;
        mdata->mn_keystate = keystate;
    }
    else
        mdata->mn_keystate = 0;     /* TOS always sets mn_keystate */

    ev_button(1, 0x00ff, 0x0000, rets); /* wait for button up */

    wm_update(END_MCTRL);       /* give back the mouse */

    return rc;
}

/*
 * the mouse is on an item of a menu in the menu bar.  If that has a submenu,
 * open it, and follow the mouse until it leaves both.
 *
 * returns SUB_NONE   nothing done, or it has left: go on as usual
 *         SUB_PICK   *ptree and *pobj are what was chosen
 *         SUB_OUT    click elsewhere
 */
WORD mn_submenu(OBJECT **ptree, WORD box, WORD *pobj)
{
    MLEVEL lev[MAX_LEVELS];
    WORD ret;

    if (!((*ptree)[*pobj].ob_flags & SUBMENU))
        return SUB_NONE;

    bzero(lev, sizeof(lev));
    lev[0].tree = *ptree;
    lev[0].box = box;
    lev[0].cur = *pobj;
    ret = menu_track(lev, TRUE);
    gsx_sclip(&gl_rscreen);
    if (ret == TRACK_PICK)
    {
        *ptree = lev[0].tree;
        *pobj = lev[0].cur;
        return SUB_PICK;
    }

    return (ret == TRACK_OUT) ? SUB_OUT : SUB_NONE;
}

/*
 * return ptr to submenu info, given ob_type field from main menu
 */
static SMIB *find_submenu_from_obtype(WORD ob_type)
{
    WORD n;

    if (!gl_submenu)        /* any submenus yet? */
        return NULL;

    /* obtain index */
    n = ((ob_type >> 8) & 0x00ff) - 128;
    if ((n < 0)
     || (n >= (gl_submenu_hwm - gl_submenu)))
        return NULL;

    return &gl_submenu[n];
}

/*
 * return ptr to submenu info, given submenu tree address
 */
static SMIB *find_submenu_from_tree(OBJECT *tree, WORD root)
{
    SMIB *submenu;

    /* search submenu array */
    for (submenu = gl_submenu; submenu < gl_submenu_hwm; submenu++)
    {
        if ((submenu->s_tree == tree)
         && (submenu->s_menu == root))
            return submenu;
    }

    return NULL;
}

/*
 * query a submenu
 *
 * NOTE: although not specified by TOS, we tolerate the pointer to the
 * return data to be NULL as a convenience
 */
static BOOL query_submenu(OBJECT *tree, WORD item, MENU *mdata)
{
    SMIB *info;
    OBJECT *obj;
    char *p;

    obj = &tree[item];

    /* menu item must have a submenu */
    if (!(obj->ob_flags & SUBMENU))
        return FALSE;

    /* the submenu marker must be installed */
    p = (char *)obj->ob_spec;
    if (*(p+strlen(p)-SUBMENU_MARKER_OFFSET) != SUBMENU_MARKER)
        return FALSE;

    /* lookup in submenu table */
    info = find_submenu_from_obtype(obj->ob_type);
    if (!info)
        return FALSE;

    if (mdata)
    {
        mdata->mn_tree = info->s_tree;
        mdata->mn_menu = info->s_menu;
        mdata->mn_item = info->s_start;
        mdata->mn_scroll = info->s_scroll;
        mdata->mn_keystate = 0;
    }

    return TRUE;
}

/*
 * detach a submenu
 */
static void detach_submenu(OBJECT *tree, WORD item)
{
    SMIB *submenu;
    OBJECT *obj;
    char *p;

    /* first, find the associated submenu */
    submenu = find_submenu_from_obtype(tree[item].ob_type);

    /* then remove the link from the main menu */
    obj = &tree[item];
    obj->ob_type &= 0x00ff;
    obj->ob_flags &= ~SUBMENU;
    p = (char *)obj->ob_spec;
    *(p + strlen(p) - SUBMENU_MARKER_OFFSET) = ' ';

    /* finally, clean up the submenu entry */
    if (submenu)                    /* paranoia */
    {
        if (submenu->s_usage > 0)   /* likewise */
            submenu->s_usage--;
    }
}

/*
 * attach a submenu
 */
static BOOL attach_submenu(OBJECT *tree, WORD item, MENU *mdata)
{
    SMIB *submenu;
    OBJECT *obj;
    char *p;

    /* if the item already has a submenu, we must detach it first */
    if (query_submenu(tree, item, NULL))
    {
        detach_submenu(tree, item);
        if (!mdata)         /* if ME_REMOVE */
            return TRUE;    /*  we're done  */
    }

    /* make sure a new submenu has been specified */
    if (!mdata)
        return FALSE;

    /* initialise submenu array if necessary */
    if (!gl_submenu)        /* no array yet! */
    {
        gl_submenu = dos_alloc_anyram(NUM_SMIBS*sizeof(SMIB));
        if (!gl_submenu)
            return FALSE;
        bzero(gl_submenu, NUM_SMIBS*sizeof(SMIB));
        gl_submenu_hwm = gl_submenu;
    }

    /* try to find existing entry in submenu array */
    submenu = find_submenu_from_tree(mdata->mn_tree, mdata->mn_menu);

    /* if not found, look for unused entry */
    if (!submenu)
    {
        for (submenu = gl_submenu; submenu < gl_submenu_hwm; submenu++)
            if (submenu->s_usage == 0)
                break;
    }

    /*
     * at this point, submenu points to either a matching or (if no match
     * found) an unused entry.  if the (unused) entry is above the high
     * water mark, we must reset the hwm
     */
    if (submenu >= gl_submenu_hwm)
    {
        if (submenu >= gl_submenu+NUM_SMIBS)    /* table is full ... */
            return FALSE;
        gl_submenu_hwm++;
    }

    /* update submenu array */
    submenu->s_usage++;
    submenu->s_tree = mdata->mn_tree;
    submenu->s_owner = rlr;
    submenu->s_menu = mdata->mn_menu;
    submenu->s_start = mdata->mn_item;
    submenu->s_scroll = mdata->mn_scroll;

    /* update menu item */
    obj = &tree[item];
    obj->ob_type |= ((submenu - gl_submenu) + 128) << 8;
    obj->ob_flags |= SUBMENU;
    p = (char *)obj->ob_spec;
    *(p + strlen(p) - SUBMENU_MARKER_OFFSET) = SUBMENU_MARKER;

    return TRUE;
}

/*
 * mn_attach: implements the menu_attach() function call
 */
WORD mn_attach(WORD flag, OBJECT *tree, WORD item, MENU *mdata)
{
    BOOL rc = FALSE;

    /* a submenu can only be attached to a string item */
    if ((tree[item].ob_type&0x00ff) != G_STRING)
        return FALSE;

    switch(flag)
    {
    case ME_INQUIRE:
        rc = query_submenu(tree, item, mdata);
        break;
    case ME_ATTACH:
        rc = attach_submenu(tree, item, mdata);
        break;
    case ME_REMOVE:
        rc = attach_submenu(tree, item, NULL);
        break;
    }

    return rc;
}

/*
 * a submenu of the AES itself: for an item of a menu that is made anew each
 * time that it is pulled down, so nobody would detach it
 */
void mn_ownsubmenu(OBJECT *tree, WORD item, OBJECT *sub)
{
    SMIB *submenu;
    MENU m;

    bzero(&m, sizeof(m));
    m.mn_tree = sub;
    m.mn_menu = ROOT;
    m.mn_item = 1;
    if (!attach_submenu(tree, item, &m))
        return;
    submenu = find_submenu_from_tree(sub, ROOT);
    if (submenu)
        submenu->s_usage = 1;
}

/*
 * mn_istart: implements the menu_istart() function call
 */
WORD mn_istart(WORD flag, OBJECT *tree, WORD menu, WORD start)
{
    SMIB *submenu;
    OBJECT *obj;

    submenu = find_submenu_from_tree(tree, menu);
    if (!submenu)
        return FALSE;

    switch(flag)
    {
    case 0:         /* inquire */
        break;
    case 1:         /* update */
        /* clamp 'start' to valid range */
        obj = &tree[menu];
        if (start < obj->ob_head)
            start = obj->ob_head;
        else if (start > obj->ob_tail)
            start = obj->ob_tail;
        submenu->s_start = start;
        break;
    default:
        return FALSE;
    }

    return submenu->s_start;
}

/*
 * mn_settings: implements the menu_settings() function call
 *
 * display: before a submenu opens; delay: before another item closes it, and
 * before scrolling starts; speed: between lines; drag is not used
 */
void mn_settings(WORD flag, MN_SET *set)
{
    switch(flag)
    {
    case 0:             /* return current values */
        *set = settings;
        break;
    case 1:             /* set new values, ignoring negative values, like TOS */
        if (set->display >= 0L)
            settings.display = set->display;
        if (set->drag >= 0L)
            settings.drag = set->drag;
        if (set->delay >= 0L)
            settings.delay = set->delay;
        if (set->speed >= 0L)
            settings.speed = set->speed;
        if (set->height >= 0)
            settings.height = clamp_height(set->height);
        break;
    }
}

#endif
