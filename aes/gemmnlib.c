/*      GEMMNLIB.C      04/26/84 - 08/14/86     Lowell Webster          */
/*      merge High C vers. w. 2.2               8/21/87         mdf     */
/*      fix mn_bar -- bar too wide              11/19/87        mdf     */

/*
*       Copyright 1999, Caldera Thin Clients, Inc.
*                 2002-2022 The EmuTOS development team
*
*       This software is licenced under the GNU Public License.
*       Please see LICENSE.TXT for further information.
*
*                  Historical Copyright
*       -------------------------------------------------------------
*       GEM Application Environment Services              Version 3.0
*       Serial No.  XXXX-0000-654321              All Rights Reserved
*       Copyright (C) 1987                      Digital Research Inc.
*       -------------------------------------------------------------
*/

/* #define ENABLE_KDEBUG */

#include "emutos.h"
#include "struct.h"
#include "aesdefs.h"
#include "aesext.h"
#include "aesvars.h"
#include "gemdos.h"
#include "obdefs.h"
#include "gemlib.h"

#include "gemgsxif.h"
#include "gemevlib.h"
#include "gemoblib.h"
#include "gemwmlib.h"
#include "gemgraf.h"
#include "geminput.h"
#include "gemsuper.h"
#include "gemctrl.h"
#include "gempd.h"
#include "rectfunc.h"
#include "gemmnlib.h"
#include "gemmint.h"
#include "gemfmlib.h"
#include "gemqueue.h"
#include "string.h"
#include "nls.h"
#include "intmath.h"
#include "gemmnext.h"
#include "geminit.h"
#include "gemlayer.h"


#define THESCREEN 0
#define THEBAR 1
#define THEACTIVE 2

/*** STATE DEFINITIONS FOR menu_state ***********************************/

#define START_STATE     1   /* mouse position: in menu bar, outside title part */

#define INTITLE_STATE   2   /* mouse position: inside title part of menu bar */

#define INITEM_STATE    3   /* mouse position: inside menu item */

#define OUTSIDE_STATE   4   /* mouse position: outside title bar & menu items */

#define SUBMENU_STATE   5   /* something was chosen in a submenu */


/*
 * MiNT mode: the active program, normally gl_mnppd.  A program that removes its
 * menu bar to set another one stays the active one in between, although
 * another program's menu bar is shown then.
 */
#define mn_active   (ws->ws_mnactive)

static AESPD    *desk_ppd[NUM_ACCS];
static char     acc_title[NUM_ACCS][DESK_TITLELEN]; /* MiNT mode */
static WORD     acc_display[NUM_ACCS];


/*
 * MiNT mode: as in MultiTOS, the Desk menu also lists the running
 * applications, before the accessories, and grows as needed.  Programs
 * leave room for NUM_ACCS entries in their menu tree only, so the menu that
 * is pulled down is a tree of our own, desk_tree: the box, the program's
 * "About..." line, the separator line and the entries (see desk_menu()).
 * desk_app[n] is the application in entry n.
 *
 * Without CONF_WITH_MENU_EXTENSION (small ROMs) the program's tree is used
 * as always, and what does not fit is left out.
 */
#define MAX_APPS    (MINT_MAX_PDS+1)        /* the pool, and process 0; see mn_tables() */
#if CONF_WITH_MENU_EXTENSION
# define APP_SLOTS  MAX_APPS
#define MANY_APPS   64                      /* room for more is made when it is needed */
#ifndef WS_NUMBERS
# define WS_NUMBERS 2                       /* the ROM's AES has one screen only */
#endif
#if CONF_WITH_WORKSPACES
# define SPACES     16                      /* the other workspaces: a line and a name for each */
#else
# define SPACES     0
#endif
#define FEW         (MAX_APPS+SPACES)
#define TREE_LINES(n)   (2*(n)+NUM_ACCS+6)  /* a dashed line for each at most; the first two, the arrows */
static OBJECT   few_tree[TREE_LINES(FEW)];
static OBJECT   *desk_tree;                 /* these have their values from mn_init(): in a ROM nothing can be written */
#else
# define APP_SLOTS  (NUM_ACCS-D.g_accreg)
#endif

#define HIDDEN_MARK 0xf9                    /* a dot in front of a hidden program */
#if !CONF_WITH_MENU_EXTENSION
# define SPACES     0
#endif
static AESPD    *few_app[MAX_APPS+SPACES];
static char     few_text[MAX_APPS+SPACES][DESK_TITLELEN];
static AESPD    **desk_app;
static char     (*desk_text)[DESK_TITLELEN];
static WORD     desk_room;                  /* for so many lines, those of the other workspaces included */
static WORD     desk_napps;                 /* those of this workspace; after them the others */
static WORD     desk_nall;
static WORD     desk_nshown;                /* of the first ones: so many have room */
#if CONF_WITH_WORKSPACES
static WORD     few_other[2*FEW];
static WORD     *desk_other = few_other;    /* what the lines below the accessories are, in desk_app[] */
#endif


#if CONF_WITH_MENU_EXTENSION
static char *desk_mem;

/* room for so many programs and workspaces */
static void desk_grow(WORD n)
{
    char *p;

    if (n <= desk_room)
        return;
    p = dos_alloc_anyram(n * (LONG)(sizeof(AESPD *) + 2*sizeof(WORD) + DESK_TITLELEN)
                         + TREE_LINES((LONG)n) * sizeof(OBJECT));
    if (!p)
        return;                             /* then some are not in the menu */
    if (desk_mem)
        dos_free(desk_mem);
    desk_mem = p;
    desk_app = (AESPD **)p;
    p += n * (LONG)sizeof(AESPD *);
    desk_tree = (OBJECT *)p;
    p += TREE_LINES((LONG)n) * sizeof(OBJECT);
#if CONF_WITH_WORKSPACES
    desk_other = (WORD *)p;
#endif
    p += n * (LONG)(2*sizeof(WORD));
    desk_text = (char (*)[DESK_TITLELEN])p;
    desk_room = n;
}


/*
 * MiNT mode, called when the AES starts (on) and ends: a menu for more
 * programs, where there can be more
 */
void mn_tables(BOOL on)
{
    if (desk_mem)
        dos_free(desk_mem);
    desk_mem = NULL;
    desk_tree = few_tree;
    desk_app = few_app;
    desk_text = few_text;
#if CONF_WITH_WORKSPACES
    desk_other = few_other;
#endif
    desk_room = MAX_APPS+SPACES;
    if (on && (gl_maxpds > MINT_MAX_PDS))
        desk_grow(MANY_APPS);
}


/*
 * A menu with more lines than there is room for: a part of it goes up and down between two lines
 * with arrows, as long as the mouse is on one of these.  All objects are there and keep their
 * numbers; those that are not to be seen are not among the box's children for a while.
 */
static struct
{
    OBJECT  *tree;              /* NULL: the one that is down has room */
    WORD    n;                  /* its lines; then come the arrows */
    WORD    first, last;        /* what moves */
    WORD    rows;               /* so many of it are seen, */
    WORD    top;                /* from this one on */
    WORD    at;                 /* the column of the arrows */
} roll;

#define ROLL_TIME   40L         /* ms for each line */
#define ROLL_LEAST  6

static char roll_arrows[2][DESK_TITLELEN];      /* up, down */

/* where the lines are */
static void roll_place(void)
{
    OBJECT *tree = roll.tree, *obj;
    WORD i, before = NIL, row, most = roll.last - roll.first + 1 - roll.rows;

    for (i = 1; i <= roll.n + 2; i++)
    {
        obj = tree + i;
        if (i > roll.n)
            row = roll.first - 1 + ((i > roll.n + 1) ? roll.rows + 1 : 0);
        else if (i < roll.first)
            row = i - 1;
        else if (i > roll.last)
            row = roll.first + roll.rows + i - roll.last;
        else
        {
            row = i - roll.first - roll.top;
            if ((row < 0) || (row >= roll.rows))
                continue;
            row += roll.first;
        }
        obj->ob_y = row * gl_hchar;
        if (before == NIL)
            tree[ROOT].ob_head = i;
        else
            tree[before].ob_next = i;
        before = i;
    }
    tree[before].ob_next = ROOT;
    tree[ROOT].ob_tail = before;
    /* no arrow where there is no more */
    roll_arrows[0][roll.at] = (roll.top > 0) ? 1 : ' ';
    roll_arrows[1][roll.at] = (roll.top < most) ? 2 : ' ';
    tree[roll.n+1].ob_state = (roll.top > 0) ? NORMAL : DISABLED;
    tree[roll.n+2].ob_state = (roll.top < most) ? NORMAL : DISABLED;
}


/*
 * the menu in 'tree' has n lines, its objects 1 to n, and there is room for 'lines'.  Those from
 * first to last can move; 'show' is one that is to be seen, or NIL.  Sets the height
 */
static void roll_set(OBJECT *tree, WORD n, WORD first, WORD last, WORD show, WORD lines)
{
    OBJECT *obj;
    WORD i, at, high = n;

    roll.tree = NULL;
    if (n > lines)
    {
        roll.tree = tree;
        roll.n = n;
        roll.first = first;
        roll.last = last;
        roll.rows = lines - 2 - (n - (last - first + 1));
        if (roll.rows < ROLL_LEAST)         /* then all of it */
        {
            roll.first = 1;
            roll.last = n;
            roll.rows = lines - 2;
        }
        for (i = 0; i < 2; i++)
        {
            obj = tree + n + 1 + i;
            *obj = tree[n];
            at = min(tree[ROOT].ob_width / gl_wchar / 2 - 1, DESK_TITLELEN - 2);
            memset(roll_arrows[i], ' ', at + 1);
            roll_arrows[i][at+1] = '\0';
            roll.at = at;
            obj->ob_type = G_STRING;
            obj->ob_flags = NONE;
            obj->ob_spec = (LONG)roll_arrows[i];
            obj->ob_next = obj->ob_head = obj->ob_tail = NIL;
            ob_add(tree, ROOT, n + 1 + i);
        }
        roll.top = 0;
        if ((show != NIL) && (show >= roll.first) && (show <= roll.last))
            roll.top = min(max(show - roll.first - roll.rows / 2, 0), roll.last - roll.first + 1 - roll.rows);
        roll_place();
        high = lines;
        n += 2;
    }
    tree[n].ob_flags |= LASTOB;
    tree[ROOT].ob_height = high * gl_hchar;
}


/* is that one of the arrows?  Then -1 (up) or 1, else 0 */
static WORD roll_arrow(const OBJECT *tree, WORD item)
{
    if (!roll.tree || (tree != roll.tree) || (item <= roll.n))
        return 0;

    return (item == roll.n + 1) ? -1 : 1;
}


/* so many lines on; FALSE: it was at its end */
static BOOL roll_on(WORD by)
{
    WORD top = roll.top;
    GRECT t;

    roll.top = min(max(top + by, 0), roll.last - roll.first + 1 - roll.rows);
    if (roll.top == top)
        return FALSE;
    roll_place();
    ob_actxywh(roll.tree, ROOT, &t);
    t.g_y += (roll.first - 1) * gl_hchar;
    t.g_h = (roll.rows + 2) * gl_hchar;
    gsx_sclip(&t);
    ob_draw(roll.tree, ROOT, MAX_DEPTH);
    gsx_sclip(&gl_rzero);

    return TRUE;
}
#endif


static WORD menu_sub(OBJECT *tree, WORD ititle)
{
    WORD    themenus, imenu;
    WORD    i;

    themenus = (tree+THESCREEN)->ob_tail;

    /* correlate title # to menu subtree # */
    imenu = (tree+themenus)->ob_head;
    for (i = ititle-THEACTIVE; i > 1; i--)
    {
        imenu = (tree+imenu)->ob_next;
    }

    return imenu;
}


/* TRUE if p is a running application (not the screen manager or an accessory) */
static BOOL is_app(AESPD *p)
{
    if (!(p->p_flags & AP_OPEN) || (p->p_flags & AP_ACC))
        return FALSE;

    return (p == pd_index(0)) || ((p->p_pid >= gl_poolfirst) && (p->p_mintpid >= 0));
}


/* TRUE if p is in the current workspace */
static BOOL here(AESPD *p)
{
#if CONF_WITH_WORKSPACES
    return ws_of(p) == ws;
#else
    return TRUE;
#endif
}


/* the name of a program as in the Desk menu: with two blanks in front */
void app_name(AESPD *p, char *d, WORD width)
{
    char *s;
    WORD len = 0;

    if (p->p_title[0])
    {
        for (s = p->p_title; *s && (len < width); len++)
            *d++ = *s++;
    }
    else
    {
        *d++ = ' ';
        *d++ = ' ';
        for (s = p->p_name, len = 2; (s < p->p_name+AP_NAMELEN) && (*s != ' ')
                                    && *s && (len < width); len++)
            *d++ = *s++;
    }
    *d = '\0';
}


/*
 * MiNT mode: make the list of applications for the Desk menu; the names
 * are cut to 'width' characters.  If there are more than 'room', the one
 * whose menu bar is shown is left out first.
 */
static void list_apps(WORD width, WORD room)
{
    AESPD   *p;
    WORD    i, n, count;

    if (width > DESK_TITLELEN-1)
        width = DESK_TITLELEN-1;

    for (i = 0, count = 0; i < totpds; i++)
        if (is_app(pd_index(i)) && here(pd_index(i)))
            count++;

    n = 0;
    for (i = 0; (i < totpds) && (n < room); i++)
    {
        p = pd_index(i);
        if (!is_app(p) || ((count > room) && (p == gl_mnppd)))
            continue;
        if (!here(p))               /* the others are in the menu for workspaces */
            continue;

        app_name(p, desk_text[n], width);
        desk_app[n++] = p;
    }
    desk_napps = n;
}


#if CONF_WITH_WORKSPACES
void mn_number(char *d, LONG value)
{
    char buf[12];
    WORD n = 0;

    do
        buf[n++] = '0' + value % 10;
    while ((value /= 10) > 0);
    while (n > 0)
        *d++ = buf[--n];
    *d = '\0';
}


/* "Workspace 1", or its name; what belongs together has one */
static void space_name(WSPACE *w, char *text)
{
    WORD num = ws_label(w);

    strcpy(text, "  Workspace 1");
    mn_number(text + 12, num);
    if (w->ws_name[0])
        strlcpy(text + 2, w->ws_name, DESK_TITLELEN - 2);
}


static LONG space_key(WSPACE *w)
{
    return ((LONG)ws_place(w) << 2) + (ws_group(w) ? w->ws_part : 0);
}


/* the workspaces in the order that they have for the user: what belongs together comes in one piece.
 * NULL: the first; returns NULL after the last */
static WSPACE *space_after(WSPACE *w)
{
    WSPACE *q, *best = NULL;
    LONG key = w ? space_key(w) : 0, k, least = 0x7fffffffL;

    for (q = ws_nth(1); q; q = q->ws_next)
    {
        k = space_key(q);
        if ((k > key) && (k < least))
        {
            least = k;
            best = q;
        }
    }

    return best;
}


/* the same for the other workspaces, each with its name first: desk_app[] has its number there */
static void list_others(WORD width, WORD room)
{
    WSPACE *w;
    AESPD *p;
    WORD i, n = desk_napps, named = 0;      /* named: the place that has its line */

    for (w = space_after(NULL); w && (n < room); w = space_after(w))
    {
        if (w == ws)
            continue;
        if (ws_place(w) != named)
        {
            named = ws_place(w);
            space_name(w, desk_text[n]);
            desk_app[n++] = (AESPD *)(LONG)ws_grouped(w)->ws_num;
        }
        for (i = 0; (i < totpds) && (n < room); i++)
        {
            p = pd_index(i);
            /* the desktop is the workspace itself */
            if (!is_app(p) || (ws_of(p) != w) || (!ws_group(w) && (p == ws_desktop(w))))
                continue;
            desk_text[n][0] = desk_text[n][1] = ' ';
            app_name(p, desk_text[n] + 2, width - 2);
            desk_app[n++] = p;
        }
    }
    desk_nall = n;
}
#endif


/*
 * MiNT mode: the application shown in slot 'item' of the Desk menu, or
 * NULL if that slot is an accessory's (*item is then its number among
 * the accessories) or the application has ended since
 */
AESPD *mn_deskapp(WORD *item, BOOL *isapp)
{
    AESPD *p;

    *isapp = FALSE;
    if (!gl_mint)
        return NULL;
    if (*item >= desk_nshown)
    {
        *item -= desk_nshown;
#if CONF_WITH_WORKSPACES
        if (*item < D.g_accreg)
            return NULL;
        *item = desk_other[*item - D.g_accreg];     /* a program somewhere else */
#else
        return NULL;
#endif
    }
    *isapp = TRUE;
    p = desk_app[*item];
#if CONF_WITH_WORKSPACES
    if (*item >= desk_napps && (ULONG)p < WS_NUMBERS)       /* the name of a workspace */
        return NULL;
#endif

    return is_app(p) ? p : NULL;
}


#if CONF_WITH_WORKSPACES
/* after mn_deskapp() has returned NULL for an application: the workspace whose name it was, or 0 */
WORD mn_deskspace(WORD item)
{
    ULONG n = (ULONG)desk_app[item];

    return ((item >= desk_napps) && (n < WS_NUMBERS)) ? n : 0;
}
#endif


/* the menu bar that is there now, once more */
void mn_again(void)
{
    AESPD *save = rlr;

    if (!gl_mnppd || !mn_shown())
        return;
    rlr = gl_mnppd;
    mn_bar(mn_shown(), TRUE);
    rlr = save;
}


#if CONF_WITH_WORKSPACES
static OBJECT *bar_for(AESPD *p);
#else
# define bar_for(p) ((p)->p_mntree)
#endif


#if CONF_WITH_WORKSPACES
/* WSO_BARE: it goes, or it comes back */
void mn_bare(void)
{
    AESPD *save = rlr;

    if (!gl_mnppd || !bar_for(gl_mnppd))
        return;
    rlr = gl_mnppd;
    mn_bar(bar_for(rlr), TRUE);
    rlr = save;
}
#endif


/*
 * MiNT mode: an application was chosen in the Desk menu: show its menu
 * bar (at once: it may have no window, or be busy).  Its window is topped
 * by the caller, hctl_rect(), with a message.
 */
void mn_switchto(AESPD *p)
{
    AESPD *save;

    if (!bar_for(p))
        return;
    mn_active = p;
    if ((p == gl_mnppd) && (mn_shown() == bar_for(p)))
        return;

    save = rlr;
    rlr = p;
    mn_bar(bar_for(p), TRUE);
    rlr = save;
}


/*
 * The object number of the first accessory in the Desk menu of the menu bar that is
 * shown.  It depends on that bar: each workspace has another one, so this is not
 * something to remember for all of them.
 */
WORD mn_dafirst(void)
{
    OBJECT *tree = gl_mntree;

    return tree ? tree[tree[THESCREEN].ob_tail].ob_head + 3 : 0;
}


static void menu_fixup(void)
{
    WORD    themenus, dabox, ob;
    WORD    i, cnt, st, height, napps;
    OBJECT  *tree;

    if ((tree=gl_mntree) == NULL)
        return;

    /*
     * add the objects describing the DAs to the menu tree
     */
    themenus = tree[THESCREEN].ob_tail;
    dabox = tree[themenus].ob_head;
    tree[dabox].ob_head = tree[dabox].ob_tail = NIL;

    napps = 0;
#if !CONF_WITH_MENU_EXTENSION
    if (gl_mint)
    {
        list_apps(tree[dabox].ob_width / gl_wchar, APP_SLOTS);
        napps = desk_napps;
    }
#endif
    cnt = (napps + D.g_accreg) ? (2 + napps + D.g_accreg) : 1;

    for (i = 1, st = 0, height = 0; i <= cnt; i++)
    {
        ob = dabox + i;
        ob_add(tree, dabox, ob);
        if ((i > 2) && (i <= 2 + napps))        /* applications: MiNT mode only */
        {
            tree[ob].ob_spec = (LONG)desk_text[i-3];
            tree[ob].ob_state = (desk_app[i-3] == gl_mnppd) ? CHECKED : NORMAL;
        }
        else if (i > 2) /* the DAs come after the accessory separator line */
        {
            if (gl_mint)                /* the slot may have been an application's */
                tree[ob].ob_state &= ~CHECKED;
            for ( ; st < NUM_ACCS; st++)
                if (D.g_acctitle[st])
                    break;
            if (st >= NUM_ACCS)     /* should not happen */
                break;
            tree[ob].ob_spec = (LONG)D.g_acctitle[st++];
        }
        height += gl_hchar;
    }

    tree[dabox].ob_height = height;
}


/*
 *  Change a mouse-wait rectangle based on an object's size
 */
static void rect_change(OBJECT *tree, MOBLK *prmob, WORD iob, BOOL x)
{
    ob_actxywh(tree, iob, &prmob->m_gr);
    prmob->m_out = x;
}



/*
 * TRUE for a hidden program in the Desk menu: that is grey, but one can choose it, and so
 * it comes back
 */
static BOOL hidden_entry(OBJECT *tree, OBJECT *obj)
{
    return (tree == desk_tree) && (obj->ob_type == G_STRING) && (*(UBYTE *)obj->ob_spec == HIDDEN_MARK);
}


/*
 *  Routine to change the state of a particular object.  The change in
 *  state will not occur if the object is disabled and the chkdisabled
 *  parameter is set.  The object will be drawn with its new state only
 *  if the dodraw parameter is set.
 */
BOOL do_chg(OBJECT *tree, WORD iitem, UWORD chgvalue,
             WORD dochg, WORD dodraw, WORD chkdisabled)
/* tree:         tree that holds item */
/* iitem:        item to affect       */
/* chgvalue:     bit value to change  */
/* dochg:        set or reset value   */
/* dodraw:       draw resulting change*/
/* chkdisabled:  only if item enabled */
{
    UWORD   curr_state;
    OBJECT  *obj;

    obj = tree + iitem;
    curr_state = obj->ob_state;
    if (chkdisabled && (curr_state & DISABLED) && !hidden_entry(tree, obj))
        return FALSE;

    if (dochg)
        curr_state |= chgvalue;
    else
        curr_state &= ~chgvalue;

    if (dodraw)
        gsx_sclip(&gl_rzero);

    ob_change(tree, iitem, curr_state, dodraw);
    return TRUE;
}


/*
 *  Test if an item number has changed
 */
static BOOL item_changed(WORD last_item, WORD cur_item)
{
    if (last_item == NIL)
        return FALSE;

    if (last_item == cur_item)
        return FALSE;

    return TRUE;
}

/*
 *  Set or reset the SELECTED flag of an item iff the item number has changed
 */
static BOOL menu_select(OBJECT *tree, WORD last_item, WORD cur_item, WORD setit)
{
    if (item_changed(last_item, cur_item))
    {
        return do_chg(tree, last_item, SELECTED, setit, TRUE, TRUE);
    }

    return FALSE;
}


/*
 *  Routine to save or restore the portion of the screen underneath a
 *  menu tree.  This involves BLTing out and back the data that was
 *  underneath the menu before it was pulled down.
 */
static void menu_sr(WORD saveit, OBJECT *tree, WORD imenu)
{
    GRECT   t;

    /* do the blit to save or restore */
    gsx_sclip(&gl_rzero);
    ob_actxywh(tree, imenu, &t);
    t.g_x -= MENU_THICKNESS;
    t.g_w += 2 * MENU_THICKNESS;
    t.g_h += 2 * MENU_THICKNESS;
#if CONF_WITH_WORKSPACES
    ws->ws_mndown = saveit;
#endif
    if (saveit)
        bb_save(&t);
    else
        bb_restore(&t);
}


/*
 *  Routine to pull a menu down.  This involves saving the data
 *  underneath the menu and drawing in the proper menu sub-tree.
 */
static WORD menu_down(OBJECT *tree, WORD ititle)
{
    WORD    imenu;

    imenu = menu_sub(tree, ititle);

    /* draw title selected */
    if (do_chg(tree, ititle, SELECTED, TRUE, TRUE, TRUE))
    {
        /* save area underneath the menu */
        menu_sr(TRUE, tree, imenu);
        /* draw all items in menu */
        ob_draw(tree, imenu, MAX_DEPTH);
    }

    return imenu;
}


#if CONF_WITH_MENU_EXTENSION
/* set up entry n of desk_tree, 'text' or a copy of object *from */
static void desk_entry(WORD n, OBJECT *from, char *text, UWORD state)
{
    OBJECT *obj = desk_tree + n;

    if (from)
        *obj = *from;
    else
    {
        obj->ob_type = G_STRING;
        obj->ob_flags = NONE;
        obj->ob_state = state;
        obj->ob_spec = (LONG)text;
    }
    obj->ob_next = obj->ob_head = obj->ob_tail = NIL;
    obj->ob_flags &= ~LASTOB;
    obj->ob_state &= ~SELECTED;
    obj->ob_x = 0;
    obj->ob_y = (n - 1) * gl_hchar;
    obj->ob_width = desk_tree[ROOT].ob_width;
    obj->ob_height = gl_hchar;
    ob_add(desk_tree, ROOT, n);
}


/*
 * MiNT mode: build the Desk menu in desk_tree, for the menu bar 'tree'
 *
 * It is as wide as the program's, or wider if a name needs it, and as high
 * as necessary, up to what the screen and the buffer for the background
 * allow.  Below the programs and the accessories come the other workspaces,
 * each with its programs.
 */
static void desk_menu(OBJECT *tree)
{
    OBJECT  *root;
    GRECT   t;
    LONG    addr, buflen, linelen;
    WORD    themenus, dabox, i, k, n, len, width, lines;
#if CONF_WITH_WORKSPACES
    static char dashes[64];
#endif

    themenus = tree[THESCREEN].ob_tail;
    dabox = tree[themenus].ob_head;
    ob_actxywh(tree, dabox, &t);

    for (i = 0, n = 8; i < totpds; i++)
        if (is_app(pd_index(i)))
            n++;
#if CONF_WITH_WORKSPACES
    {
        WSPACE *w;

        for (w = ws_nth(1); w; w = w->ws_next)
            n++;
    }
#endif
    if (n > desk_room)                      /* some more, for the next time */
        desk_grow(n + n / 2);
    root = desk_tree;

    list_apps(DESK_TITLELEN-3, desk_room);
    desk_nall = desk_napps;
#if CONF_WITH_WORKSPACES
    list_others(DESK_TITLELEN-3, desk_room);
#endif

    width = t.g_w / gl_wchar;
    for (i = 0; i < desk_nall; i++)
    {
        len = strlen(desk_text[i]) + 1;
        width = max(width, len);
    }
    for (i = 0; i < desk_nall; i++)
    {
        for (len = strlen(desk_text[i]); (len < width) && (len < DESK_TITLELEN-1); )
            desk_text[i][len++] = ' ';
        desk_text[i][len] = '\0';
        if ((i < desk_napps) && wm_ishidden(desk_app[i]))
            desk_text[i][0] = HIDDEN_MARK;
    }

    *root = tree[dabox];
    root->ob_next = root->ob_head = root->ob_tail = NIL;
    root->ob_flags &= ~LASTOB;
    root->ob_x = t.g_x;
    root->ob_y = t.g_y;
    root->ob_width = width * gl_wchar;

    /* how many lines fit: on the screen, and in the buffer (see bb_set()) */
    lines = (gl_height - t.g_y - MENU_THICKNESS) / gl_hchar;
    gsx_mret(&addr, &buflen);
    linelen = (LONG)((root->ob_width + 2*MENU_THICKNESS + 30) / 16) * 2 * gl_nplanes * gl_hchar;
    if (!gl_layers)                     /* (else what is below is not saved) */
        lines = min(lines, buflen / linelen - 1);

    n = 1;
    desk_entry(n++, &tree[dabox+1], NULL, NORMAL);
    if (desk_napps + D.g_accreg)
        desk_entry(n++, &tree[dabox+2], NULL, NORMAL);

    k = desk_napps;
    for (i = 0; i < k; i++)
        desk_entry(n++, NULL, desk_text[i], (desk_app[i] == gl_mnppd) ? CHECKED
                    : ((UBYTE)desk_text[i][0] == HIDDEN_MARK) ? DISABLED : NORMAL);
    /* those that do not fit: the numbers of the others are not touched by that */
    desk_nshown = k;
    for (i = 0; i < NUM_ACCS; i++)
        if (D.g_acctitle[i])
            desk_entry(n++, NULL, D.g_acctitle[i], NORMAL);
#if CONF_WITH_WORKSPACES
    len = min(width, (WORD)sizeof(dashes) - 1);
    memset(dashes, '-', len);
    dashes[len] = '\0';
    for (i = desk_napps, k = 0; i < desk_nall; i++)
    {
        if ((ULONG)desk_app[i] < WS_NUMBERS)
        {
            desk_other[k++] = i;        /* a line, that cannot be chosen */
            desk_entry(n++, NULL, dashes, DISABLED);
        }
        desk_other[k++] = i;
        desk_entry(n++, NULL, desk_text[i], NORMAL);
    }
#endif

    roll_set(desk_tree, n - 1, min(3, n - 1), n - 1, NIL, lines);
}


/*
 * pull down the menu of title 'ititle'; returns the menu's root object and,
 * in *pmtree, the tree it is in: desk_tree for the Desk menu in MiNT mode
 */
static WORD menu_pulldown(OBJECT *tree, WORD ititle, OBJECT **pmtree)
{
    *pmtree = tree;
    if (!gl_mint || (ititle != THEACTIVE+1))
        return menu_down(tree, ititle);

    desk_menu(tree);
    *pmtree = desk_tree;
    if (do_chg(tree, ititle, SELECTED, TRUE, TRUE, TRUE))
    {
        menu_sr(TRUE, desk_tree, ROOT);
        ob_draw(desk_tree, ROOT, MAX_DEPTH);
    }

    return ROOT;
}


#if CONF_WITH_WORKSPACES
/*
 *  The menu for workspaces, at the right end of the menu bar whoever's that
 *  is, and next to it, in the corner, a gadget that shows the next one.  The
 *  menu lists the workspaces with the programs in them, opens and closes them,
 *  and says how much memory is free.  It is a tree of our own, as the Desk menu
 *  is; there is one only, as the menu can be down in one workspace only.
 */
#define WSM_LINES   40                  /* room for more is made when it is needed */
#if CONF_WITH_LAYERS
#define WSM_WIDTH   24                  /* characters */
#else
#define WSM_WIDTH   22
#endif

static OBJECT   *wsm_tree;              /* 1 + wsm_room + the arrows */
static char     (*wsm_text)[WSM_WIDTH+1];
static WSPICK   *wsm_pick;              /* op is WSM_NONE: nothing to choose */
static WORD     wsm_room;
static WORD     wsm_n;
static OBJECT   wsm_title;              /* the title, for do_chg() */
static char     wsm_name[DESK_TITLELEN+2];


static void wsm_drawgadget(void)
{
    GRECT *t = &ws->ws_mcycle;
    WORD x, y, w, h, i;

    /* two screens, the one in front is black */
    gsx_sclip(&gl_rzero);
    gsx_attr(FALSE, MD_REPLACE, BLACK);
    gsx_cline(t->g_x, 0, t->g_x, t->g_h - 1);

    w = t->g_w * 7 / 16;
    h = t->g_h * 7 / 16;
    x = t->g_x + t->g_w * 4 / 16;
    y = t->g_h * 3 / 16;
    gsx_cline(x, y, x + w, y);
    gsx_cline(x, y + h, x + w, y + h);
    gsx_cline(x, y, x, y + h);
    gsx_cline(x + w, y, x + w, y + h);
    x += max(t->g_w * 3 / 16, 2);
    y += max(t->g_h * 3 / 16, 2);
    for (i = 0; i <= h; i++)
        gsx_cline(x, y + i, x + w, y + i);
}


/* SpriNTtoMac: a small screen in a window, or as large as the picture */
static void wsm_drawsmall(void)
{
    GRECT *t = &ws->ws_msmall;
    WORD x, y, w, h;

    gsx_sclip(&gl_rzero);
    gsx_attr(FALSE, MD_REPLACE, BLACK);
    gsx_cline(t->g_x, 0, t->g_x, t->g_h - 1);
    w = t->g_w * 4 / 16;
    h = t->g_h * 8 / 16;
    x = t->g_x + t->g_w / 2;
    y = t->g_h * 4 / 16;
    gsx_cline(x, y, x - w, y + h);
    gsx_cline(x, y, x + w, y + h);
    gsx_cline(x - w, y + h, x + w, y + h);
}


/*
 *  SpriNTtoMac: places in the menu bar for small programs: a meter, a clock...
 *  Such a program gives us a picture with 32 bits a pixel, a new one as often as
 *  it likes, and gets a message for a click there.  It is seen in the workspace that
 *  the program is in, if that has as many colours and its bar has the room.  They
 *  stand from right to left in the order in which they came.
 */
#define NUM_PLACES  8
#define PLACE_LINE(w)   (((w) + 15) & ~15)      /* what the VDI wants */

static struct
{
    AESPD   *app;                       /* NULL: free */
    WSPACE  *where;
    WORD    w, h;
    BOOL    all;                        /* an accessory's: in each workspace, whichever it is in itself */
    ULONG   *pic;                       /* a copy, that we have allocated */
} place[NUM_PLACES];

#define PLACE_HERE(n)   (place[n].app && (place[n].all || (place[n].where == ws)))


/* the rectangle of number n in the current workspace; FALSE: not there */
static BOOL place_rect(WORD n, GRECT *t)
{
    WORD i;

    if (!PLACE_HERE(n) || !ws->ws_mplaces.g_w)
        return FALSE;
    rc_copy(&ws->ws_mplaces, t);
    for (i = 0; i < n; i++)
        if (PLACE_HERE(i))
            t->g_w -= place[i].w;
    t->g_x += t->g_w - place[n].w;
    t->g_w = place[n].w;

    return TRUE;
}


static void place_draw(WORD n)
{
    GRECT t, clip;
    WORD h, pxy[8], aim;

    if (!place_rect(n, &t) || !place[n].pic)
        return;
    h = min(place[n].h, t.g_h);
    gsx_gclip(&clip);
    gsx_sclip(&gl_rzero);
    gsx_fix(&gl_src, place[n].pic, PLACE_LINE(place[n].w) / 8, place[n].h);
    gl_src.fd_nplanes = gl_nplanes;
    gsx_fix_screen(&gl_dst);
    pxy[0] = pxy[1] = 0;
    pxy[2] = t.g_w - 1;
    pxy[3] = h - 1;
    pxy[4] = t.g_x;
    pxy[5] = t.g_y + (t.g_h - h) / 2;
    pxy[6] = pxy[4] + pxy[2];
    pxy[7] = pxy[5] + pxy[3];
    aim = lay_aim(0);                   /* not to a window of the program above it */
    gsx_moff();
    vro_cpyfm(S_ONLY, pxy, &gl_src, &gl_dst);
    gsx_mon();
    lay_aim(aim);
    gsx_sclip(&clip);
}


static void place_forget(WORD n)
{
    place[n].app = NULL;
    if (place[n].pic)
        dos_free(place[n].pic);
    place[n].pic = NULL;
}


/* its menu bar again: there is one more, or one less.  NULL: that of each workspace */
static void place_bar(WSPACE *w)
{
    WSPACE *mine = ws, *place_ws;
    WORD i;

    for (i = 1; i <= ws_most(); i++)    /* (if it is still there) */
        if ((place_ws = ws_nth(i)) != NULL && (!w || (place_ws == w)) && !place_ws->ws_vs.vs_tos)
        {
            ws_use(place_ws);
            mn_again();
            ws_use(mine);
        }
}


/* p is no more, or does not want its places any longer */
void mn_noplace(AESPD *p)
{
    WORD i;

    for (i = 0; i < NUM_PLACES; i++)
        if (place[i].app == p)
        {
            place_forget(i);
            place_bar(place[i].all ? NULL : place[i].where);
        }
}


/* place n of the current workspace: the program that has it, or NULL */
AESPD *mn_whose(WORD n, GRECT *t)
{
    return (n < NUM_PLACES) && place[n].app && place_rect(n, t) ? place[n].app : NULL;
}


/*
 *  The caller's place is w pixels wide, and this is its picture (each line is as
 *  long as the next multiple of 16).  Returns how high the picture has to be;
 *  without one (NULL) this is all that it does.  0: there are no places here.
 *  w is -1: returns where the place begins, or -1.
 */
WORD mn_place(WORD w, const ULONG *pic)
{
    WORD n, h;
    LONG size;

    if (!w)
    {
        mn_noplace(rlr);
        return 0;
    }
    if (w == -1)                        /* where is it? */
    {
        GRECT t;

        for (n = 0; n < NUM_PLACES; n++)
            if ((place[n].app == rlr) && place_rect(n, &t))
                return t.g_x;
        return -1;
    }
    h = lay_can() ? gl_hbox - 1 : 0;
    if (!pic || !h)
        return h;
    if ((w < 0) || (w > 200))
        return 0;

    size = (LONG)PLACE_LINE(w) * h * sizeof(ULONG);
    for (n = 0; (n < NUM_PLACES) && (place[n].app != rlr); n++)
        ;
    if (n >= NUM_PLACES)
    {
        for (n = 0; (n < NUM_PLACES) && place[n].app; n++)
            ;
        if (n >= NUM_PLACES)
            return 0;
        place[n].w = 0;
    }
    if ((place[n].w != w) || (!place[n].all && (place[n].where != ws)) || (place[n].h != h))
    {
        if (place[n].pic)
            dos_free(place[n].pic);
        place[n].app = NULL;
        place[n].pic = dos_alloc_anyram(size);
        if (!place[n].pic)
            return 0;
        place[n].w = w;
        place[n].h = h;
        place[n].where = ws;
        place[n].all = (rlr->p_flags & AP_ACC) != 0;
        place[n].app = rlr;
        memcpy(place[n].pic, pic, size);
        place_bar(place[n].all ? NULL : ws);
        return h;
    }
    memcpy(place[n].pic, pic, size);
    if (place[n].all && (ws != ws_front) && !ws_front->ws_vs.vs_tos)
    {
        WSPACE *mine = ws;

        ws_use(ws_front);               /* the others get it when they are shown */
        if (ws->ws_mntree)
            place_draw(n);
        ws_use(mine);
    }
    else if (ws->ws_mntree)
        place_draw(n);

    return h;
}


/* the current workspace comes to the front: these may have changed meanwhile */
void mn_places(void)
{
    WORD n;

    if (ws->ws_mntree && !ws->ws_mndown)
        for (n = 0; n < NUM_PLACES; n++)
            if (place[n].all)
                place_draw(n);
}


/* a button is down at x, y in the menu bar that is shown: TRUE if it was for one of these */
BOOL mn_placehit(WORD x, WORD y, WORD buttons)
{
    WSPACE *mine = ws;
    WORD i, msg[8];
    GRECT t;
    BOOL hit = FALSE;

    ws = ws_front;                      /* (only to look) */
    for (i = 0; !hit && (i < NUM_PLACES); i++)
        if (place_rect(i, &t) && inside(x, y, &t))
        {
            msg[0] = BAR_CLICK;
            msg[1] = ws_front->ws_num;
            msg[2] = 0;
            msg[3] = buttons;
            msg[4] = t.g_x;
            msg[5] = t.g_w;
            msg[6] = x;
            msg[7] = t.g_y + t.g_h + 1; /* the line under the bar */
            if (place[i].all && (ws_of(place[i].app) != ws_front))
            {                           /* what it opens now has to be here, unless it has a window there */
                ws = ws_of(place[i].app);
                if (wm_highest(place[i].app) == NIL)
                    place[i].app->p_ws = ws_front;
                ws = ws_front;
            }
            aq_post(place[i].app, msg);
            hit = TRUE;
        }
    ws = mine;

    return hit;
}


/* where they go in the menu bar 'tree', as far as there is room */
static void wsm_layout(OBJECT *tree)
{
    GRECT t;
    WORD last, chars, room;
    WORD count, mine, front, unused, right, i;

    ws->ws_mplaces.g_w = ws->ws_mtitle.g_w = ws->ws_mcycle.g_w = ws->ws_msmall.g_w = 0;
    if (!ws_info(&count, &mine, &front, &unused))
        return;

    /* to the right of the last title */
    last = tree[THEACTIVE].ob_tail;
    if (last == NIL)
        return;
    ob_actxywh(tree, last, &t);
    room = gl_width - (t.g_x + t.g_w);

    r_set(&t, gl_width - gl_wbox, 0, gl_wbox, gl_hbox - 1);
    if (room < gl_wbox + 3 * gl_wchar)
        return;
    rc_copy(&t, &ws->ws_mcycle);
    room -= gl_wbox + gl_wchar;
    right = gl_width - gl_wbox;
    if (ws->ws_small && (room >= gl_wbox + 3 * gl_wchar))
    {
        right -= gl_wbox;
        room -= gl_wbox;
        r_set(&ws->ws_msmall, right, 0, gl_wbox, gl_hbox - 1);
    }

    space_name(ws, wsm_name);
    strcpy(wsm_name, wsm_name + 1);         /* one blank in front, and one behind it */
    if (ws_group(ws) && (strlen(wsm_name) + 4 < sizeof(wsm_name)))
    {
        char part[3] = ": ";                /* which one of them it is */

        part[1] = '1' + ws->ws_part;
        strcat(wsm_name, part);
    }
    strcat(wsm_name, " ");
    chars = strlen(wsm_name);
    if (room < chars * gl_wchar)
    {
        strcpy(wsm_name, " 1 ");
        wsm_name[1] = '0' + ws_label(ws) % 10;
        chars = 3;
        if (room < chars * gl_wchar)
            return;
    }
    wsm_title.ob_next = wsm_title.ob_head = wsm_title.ob_tail = NIL;
    wsm_title.ob_type = G_TITLE;
    wsm_title.ob_flags = LASTOB;
    wsm_title.ob_state = NORMAL;
    wsm_title.ob_spec = (LONG)wsm_name;
    wsm_title.ob_x = right - chars * gl_wchar;
    wsm_title.ob_y = 0;
    wsm_title.ob_width = chars * gl_wchar;
    wsm_title.ob_height = gl_hbox - 1;
    ob_actxywh(&wsm_title, ROOT, &ws->ws_mtitle);

    if (!lay_can())
        return;
    for (i = 0, chars = 0; i < NUM_PLACES; i++)
        if (PLACE_HERE(i))
            chars += place[i].w;
    if (chars && (ws->ws_mtitle.g_x - chars > gl_width - room - gl_wbox + gl_wchar))
        r_set(&ws->ws_mplaces, ws->ws_mtitle.g_x - chars, 0, chars, gl_hbox - 1);
}


static void wsm_drawbar(OBJECT *tree)
{
    WORD i;

    wsm_layout(tree);
    if (ws->ws_mtitle.g_w)
    {
        gsx_sclip(&gl_rzero);
        ob_draw(&wsm_title, ROOT, MAX_DEPTH);
    }
    for (i = 0; i < NUM_PLACES; i++)
        place_draw(i);
    if (ws->ws_mcycle.g_w)
        wsm_drawgadget();
    if (ws->ws_msmall.g_w)
    {
        wsm_drawsmall();
        lay_small(ws, 4);
    }
}


/*
 * Our menu comes with a click, not when the mouse passes over its title, as those of the
 * programs do: the gadget is next to it, and one had it down each time on the way there.
 */
static BOOL wsm_clicked;


/* for mn_do(): wait for the mouse to come to a place, or also to our title */
static WORD wsm_wait(MOBLK *mo, BOOL title)
{
    if (!ws->ws_mtitle.g_w || (!title && !ws->ws_mplaces.g_w))
        return 0;
    rc_copy(title ? &ws->ws_mtitle : &ws->ws_mplaces, &mo->m_gr);
    if (title && ws->ws_mplaces.g_w)    /* they are next to it */
    {
        mo->m_gr.g_x = ws->ws_mplaces.g_x;
        mo->m_gr.g_w += ws->ws_mplaces.g_w;
    }
    mo->m_out = FALSE;

    return MU_M3;
}


/* TRUE if x, y is on a place that a small program has in the bar: no menu of ours */
BOOL mn_onplace(WORD x, WORD y)
{
    return ws->ws_mplaces.g_w && inside(x, y, &ws->ws_mplaces);
}


/* TRUE if x, y is on our title (the gadget is ws_button()'s) */
BOOL mn_onws(WORD x, WORD y)
{
    return ws->ws_mtitle.g_w && inside(x, y, &ws->ws_mtitle);
}


/* a click at x, y: TRUE if our menu is to come */
BOOL mn_wsclick(WORD x, WORD y)
{
    wsm_clicked = mn_onws(x, y);

    return wsm_clicked;
}


/* TRUE if it is to come: mn_wsdo() */
BOOL mn_wshit(void)
{
    return wsm_clicked;
}


/*
 * The mouse is in the bar, where there is nothing: sets when that is over (it comes to
 * the titles, it leaves the bar, it comes to a place) and returns the events, or 0.
 * mn_do() would wait for the same, but has the screen meanwhile: a mouse that somebody
 * leaves there would stop all programs that draw.
 */
WORD mn_idle(MOBLK *titles, MOBLK *leave, MOBLK *other)
{
    WORD x = xrat, y = yrat;

    if (!gl_mint || !gl_mntree || !inside(x, y, &gl_rmenu) || mn_onplace(x, y))
        return 0;
    rect_change(gl_mntree, titles, THEACTIVE, FALSE);
    if (inside(x, y, &titles->m_gr))
        return 0;
    leave->m_out = TRUE;
    rc_copy(&gl_rmenu, &leave->m_gr);

    return MU_M1 | MU_M2 | wsm_wait(other, FALSE);
}


static BOOL wsm_grow(WORD n)
{
    static OBJECT few_line[1+WSM_LINES+2];
    static char few_words[WSM_LINES][WSM_WIDTH+1];
    static WSPICK few_pick[WSM_LINES];
    char *p;

    if (!wsm_room)
    {
        wsm_tree = few_line;
        wsm_text = few_words;
        wsm_pick = few_pick;
        wsm_room = WSM_LINES;
    }
    if (n <= wsm_room)
        return TRUE;
    n += n / 2;
    p = dos_alloc_anyram((n + 3L) * sizeof(OBJECT) + n * (LONG)(sizeof(WSPICK) + WSM_WIDTH + 1));
    if (!p)
        return FALSE;                   /* then the end of it is not there */
    if (wsm_tree != few_line)
        dos_free(wsm_tree);
    wsm_tree = (OBJECT *)p;
    p += (n + 3L) * sizeof(OBJECT);
    wsm_pick = (WSPICK *)p;
    p += n * (LONG)sizeof(WSPICK);
    wsm_text = (char (*)[WSM_WIDTH+1])p;
    wsm_room = n;

    return TRUE;
}


static WORD wsm_line(const char *text, WORD op, WORD num, AESPD *app)
{
    OBJECT *obj;

    if (wsm_n >= wsm_room)
        return 0;
    strlcpy(wsm_text[wsm_n], text, WSM_WIDTH+1);
    wsm_pick[wsm_n].op = op;
    wsm_pick[wsm_n].num = num;
    wsm_pick[wsm_n].app = app;
    wsm_n++;

    obj = &wsm_tree[wsm_n];
    bzero(obj, sizeof(OBJECT));
    obj->ob_next = obj->ob_head = obj->ob_tail = NIL;
    obj->ob_type = G_STRING;
    obj->ob_spec = (LONG)wsm_text[wsm_n-1];
    obj->ob_y = (wsm_n - 1) * gl_hchar;
    obj->ob_width = wsm_tree[ROOT].ob_width;
    obj->ob_height = gl_hchar;
    ob_add(wsm_tree, ROOT, wsm_n);

    return wsm_n;
}


/* so many KB, in the unit that is easy to read: 4111 KB, 57.3 MB, 2.9 GB */
static void wsm_free(char *d, LONG kb)
{
    WORD tenths = -1;

    if (kb >= 1000L * 1024)
    {
        kb /= 1024;
        tenths = (kb % 1024) * 10 / 1024;
        kb /= 1024;
        if (kb == 0)                    /* from 1000 to 1023 MB */
        {
            kb = 1;
            tenths = 0;
        }
        mn_number(d, kb);
        d += strlen(d);
        *d++ = '.';
        *d++ = '0' + tenths;
        strcpy(d, _(" GB free"));
        return;
    }
    if (kb >= 10L * 1024)
    {
        tenths = (kb % 1024) * 10 / 1024;
        mn_number(d, kb / 1024);
        d += strlen(d);
        *d++ = '.';
        *d++ = '0' + tenths;
        strcpy(d, _(" MB free"));
        return;
    }
    mn_number(d, kb);
    strcat(d, _(" KB free"));
}


static void wsm_build(void)
{
    static const char dashes[] = "----------------------";
    OBJECT  *root;
    WSPACE  *w;
    AESPD   *p;
    char    text[40];
    LONG    addr, buflen, linelen;
    WORD    i, num, lines, count, mine, front, unused, here = NIL, last;
    BOOL    launcher = ws_launcher() != NULL;
    WORD    named = 0;                  /* the place of the group that has its line */

    ws_info(&count, &mine, &front, &unused);
    for (i = 0, num = 2 * count + 24; i < totpds; i++)
        if (is_app(pd_index(i)))
            num++;
    wsm_grow(num);
    root = wsm_tree;

    bzero(root, sizeof(OBJECT));
    root->ob_next = root->ob_head = root->ob_tail = NIL;
    root->ob_type = G_BOX;
    root->ob_spec = 0x00ff1100L;        /* as the box of any menu */
    root->ob_width = WSM_WIDTH * gl_wchar;
    root->ob_x = gl_width - root->ob_width - MENU_THICKNESS;
    root->ob_y = gl_hbox;
    wsm_n = 0;

    /* how many lines fit, see desk_menu() */
    lines = (gl_height - gl_hbox - MENU_THICKNESS) / gl_hchar;
    gsx_mret(&addr, &buflen);
    linelen = (LONG)((root->ob_width + 2*MENU_THICKNESS + 30) / 16) * 2 * gl_nplanes * gl_hchar;
    if (!gl_layers)                     /* (else what is below is not saved) */
        lines = min(lines, buflen / linelen - 1);

    for (w = space_after(NULL); w; w = space_after(w))
    {
        num = w->ws_num;
        if (ws_group(w))
        {
            /* one line with the name of all of them; then each screen with its programs */
            if (ws_place(w) != named)
            {
                named = ws_place(w);
                space_name(w, text);
                wsm_line(text, WSM_SHOW, ws_grouped(w)->ws_num, NULL);
            }
            strcpy(text, "   Screen 1");         /* as it lies: 1 and 2, below them 3 and 4 */
            text[10] = '1' + w->ws_part;
            if (w->ws_ocnt)
                strcat(text, " !");
            i = wsm_line(text, WSM_SHOW, num, NULL);
            if (i && (w == ws))
                wsm_tree[here = i].ob_state |= CHECKED;
            for (i = 0; i < totpds; i++)
            {
                p = pd_index(i);
                if (!is_app(p) || (ws_of(p) != w) || (p == ws_desktop(w)))
                    continue;
                text[0] = text[1] = ' ';
                app_name(p, text + 2, WSM_WIDTH - 3);
                wsm_line(text, WSM_SHOW, num, p);
            }
            continue;
        }
        space_name(w, text);
        if (w->ws_ocnt)                 /* a dialog is open there */
            strcat(text, " !");
        i = wsm_line(text, WSM_SHOW, num, NULL);
        if (i && (w == ws))
            wsm_tree[here = i].ob_state |= CHECKED;
        if (w->ws_small)
        {
            i = wsm_line(_("    In a window"), WSM_SMALL, num, NULL);
            if (i && !lay_small(w, 3))
                wsm_tree[i].ob_state |= CHECKED;
        }

        /* its programs; the desktop is the workspace itself */
        for (i = 0; i < totpds; i++)
        {
            p = pd_index(i);
            if (!is_app(p) || (ws_of(p) != w) || (p == ws_desktop(w)))
                continue;
            text[0] = text[1] = ' ';
            app_name(p, text + 2, WSM_WIDTH - 3);
            wsm_line(text, WSM_SHOW, num, p);
        }
    }

    last = wsm_n;
    i = wsm_line(dashes, WSM_NONE, 0, NULL);
    wsm_tree[i].ob_state |= DISABLED;
    if (launcher)
        wsm_line(_("  Apps"), WSM_LAUNCH, 0, NULL);
    i = wsm_line(_("  New workspace..."), WSM_NEW, 0, NULL);
    if (!unused)
        wsm_tree[i].ob_state |= DISABLED;
    i = wsm_line(_("  Close workspace"), WSM_CLOSE, mine, NULL);
    if ((mine == 1) && !ws_group(ws))   /* the first one stays */
        wsm_tree[i].ob_state |= DISABLED;
    if (lay_can())                      /* SpriNTtoMac */
    {
        i = wsm_line(_("  Windows as layers"), WSM_LAYERS, mine, NULL);
        if (gl_layers)
            wsm_tree[i].ob_state |= CHECKED;
    }
#if !CONF_WITH_LAYERS
    i = wsm_line(dashes, WSM_NONE, 0, NULL);
    wsm_tree[i].ob_state |= DISABLED;
    wsm_line(_("  All windows"), WSM_ALLWIN, 0, NULL);
#endif
    if (lay_can() || ws->ws_small)
    {
        i = wsm_line(dashes, WSM_NONE, 0, NULL);
        wsm_tree[i].ob_state |= DISABLED;
        wsm_line(_("  All windows"), WSM_ALLWIN, 0, NULL);
        if (lay_can())
            wsm_line(_("  This program's"), WSM_ITSWIN, 0, gl_mnppd);
        wsm_line(_("  All workspaces"), WSM_ALLWS, 0, NULL);
    }
    /* as in MagiC */
    i = wsm_line(dashes, WSM_NONE, 0, NULL);
    wsm_tree[i].ob_state |= DISABLED;
    wsm_line(wm_isbare() ? _("  Show windows") : _("  Show desktop"), WSM_DESK, 0, NULL);
    i = wsm_line(_("  Hide this program"), WSM_HIDE, 0, gl_mnppd);
    if (gl_mnppd == ws_desktop(ws))
        wsm_tree[i].ob_state |= DISABLED;
    wsm_line(_("  Hide others"), WSM_OTHERS, 0, gl_mnppd);
    i = wsm_line(_("  Focus mode"), WSM_FOCUS, 0, gl_mnppd);
    if (ws->ws_focus)
        wsm_tree[i].ob_state |= CHECKED;
    i = wsm_line(_("  Hide all"), WSM_HIDEALL, 0, gl_mnppd);
    if (!ws_desktop(ws))
        wsm_tree[i].ob_state |= DISABLED;
    wsm_line(_("  Show all"), WSM_SHOWALL, 0, gl_mnppd);
    wsm_line(_("  Tidy up"), WSM_TIDY, 0, gl_mnppd);
    i = wsm_line(dashes, WSM_NONE, 0, NULL);
    wsm_tree[i].ob_state |= DISABLED;

    strcpy(text, "  ");
#if CONF_WITH_LAYERS
    {
        LONG old, own;

        /* 64-bit programs have memory of their own: one number would be half of the truth */
        if (ws_twomems(&old, &own))
        {
            strcpy(text + 2, "32-bit: ");
            wsm_free(text + 10, old);
            wsm_line(text, WSM_NONE, 0, NULL);
            strcpy(text + 2, "64-bit: ");
            wsm_free(text + 10, own);
        }
        else
            wsm_free(text + 2, (ULONG)ws_freemem() / 1024);
    }
#else
    wsm_free(text + 2, (ULONG)ws_freemem() / 1024);
#endif
    wsm_line(text, WSM_NONE, 0, NULL);

    roll_set(wsm_tree, wsm_n, 1, last, here, lines);
}


/* the line of the menu that the mouse is on */
static WORD wsm_at(const WORD *rets)
{
    WORD item = ob_find(wsm_tree, ROOT, 1, rets[0], rets[1]);

    return (item > ROOT) ? item : 1;
}


/*
 *  A click on our title: pull down the menu.  If the mouse goes to a title of the program the menu is
 *  closed, and mn_do() comes next.
 */
void mn_wsdo(WSPICK *pick)
{
    OBJECT  *tree = gl_mntree;
    GRECT   box;
    MOBLK   leave, enter, other;
    LONG    buparm = 0x00010101L;
    WORD    rets[6], item = NIL, last = NIL, arrow = 0;
    WORD    title;
    UWORD   which;
    BOOL    down = FALSE;               /* the menu */
    BOOL    up = FALSE;                 /* the button has been let go */
    BOOL    done = FALSE;

    wsm_clicked = FALSE;
    pick->op = WSM_NONE;
    rets[0] = ws->ws_mtitle.g_x;        /* the click was there, the mouse may have gone on */
    rets[1] = ws->ws_mtitle.g_y;
    up = !(button & 0x0001);
    if (!up)
        buparm = 0x00010100L;
    wsm_layout(tree);                   /* (another workspace may have been here) */
    ct_mouse(TRUE);
    if (gl_mint)
        gl_mowner = ctl_pd;             /* a program may have got it again since we were woken */

    while (!done)
    {
        /* where are we? */
        last = item;
        item = NIL;
        arrow = 0;
        if (inside(rets[0], rets[1], &ws->ws_mtitle) && ws->ws_mtitle.g_w)
        {
            if (!down)
            {
                wsm_build();
                do_chg(&wsm_title, ROOT, SELECTED, TRUE, TRUE, TRUE);
                menu_sr(TRUE, wsm_tree, ROOT);
                ob_draw(wsm_tree, ROOT, MAX_DEPTH);
                ob_actxywh(wsm_tree, ROOT, &box);
                down = TRUE;
            }
            rc_copy(&ws->ws_mtitle, &leave.m_gr);
            leave.m_out = TRUE;
        }
        else if (down && inside(rets[0], rets[1], &box))
        {
            item = wsm_at(rets);
            ob_actxywh(wsm_tree, item, &leave.m_gr);
            leave.m_out = TRUE;
            arrow = roll_arrow(wsm_tree, item);
            if (!arrow && ((wsm_pick[item-1].op == WSM_NONE) || (wsm_tree[item].ob_state & DISABLED)))
                item = NIL;
            buparm = (button & 0x0001) ? 0x00010100L : 0x00010101L;
        }
        else
        {
            title = ob_find(tree, THEACTIVE, 1, rets[0], rets[1]);
            if (!down || ((title != NIL) && (title != THEACTIVE)))
                break;
            /* outside: the menu stays until there is a click */
            rc_copy(&box, &leave.m_gr);
            leave.m_out = FALSE;
        }
        if (item != last)
        {
            if (last != NIL)
                do_chg(wsm_tree, last, SELECTED, FALSE, TRUE, TRUE);
            if (item != NIL)
                do_chg(wsm_tree, item, SELECTED, TRUE, TRUE, TRUE);
        }

        which = MU_BUTTON | MU_M1;
        if (down)
        {
            /* back to the title, or to one of the program */
            if (!leave.m_out || !inside(rets[0], rets[1], &ws->ws_mtitle))
            {
                rc_copy(&ws->ws_mtitle, &enter.m_gr);
                enter.m_out = FALSE;
                which |= MU_M2;
            }
            rect_change(tree, &other, THEACTIVE, FALSE);
            if (!inside(rets[0], rets[1], &other.m_gr))
                which |= MU_M3;
        }
        if (arrow && !(wsm_tree[item].ob_state & DISABLED))
            which |= MU_TIMER;
        which = ev_multi(which, &leave, &enter, &other, ROLL_TIME, buparm, NULL, rets);
        if (arrow && (which == MU_TIMER))
            roll_on(arrow);

        if (which & MU_BUTTON)
        {
            if (inside(rets[0], rets[1], &ws->ws_mtitle))
            {
                if (buparm & 0x00000001)
                {
                    if (up)             /* another click on the title */
                        break;
                }
                else
                    up = TRUE;
                buparm ^= 0x00000001;   /* held down as far as the item, or a click */
                continue;
            }
            if (gl_mint && down)        /* what the click was on: the mouse may have been elsewhere */
            {
                item = inside(rets[0], rets[1], &box) ? wsm_at(rets) : NIL;
                arrow = roll_arrow(wsm_tree, item);
                if (arrow)
                {
                    if (button & 0x0001)
                        roll_on(arrow * (roll.rows - 1));
                    continue;
                }
                if ((item != NIL) && ((wsm_pick[item-1].op == WSM_NONE) || (wsm_tree[item].ob_state & DISABLED)))
                    item = NIL;
            }
            if (item != NIL)
                *pick = wsm_pick[item-1];
            done = TRUE;
        }
    }

    if (down)
    {
        menu_sr(FALSE, wsm_tree, ROOT);
        do_chg(&wsm_title, ROOT, SELECTED, FALSE, TRUE, TRUE);
    }
    ct_mouse(FALSE);
}
#endif


/*
 * The mouse is in the bar and no menu is down.  When it leaves the bar and there is a
 * click at once, we may not have had our turn yet: see button_at().
 */
BOOL mn_onlybar;

WORD mn_do(WORD *ptitle, WORD *pitem, OBJECT **ptree)
{
    OBJECT  *tree, *p1tree;
    OBJECT  *smtree = NULL; /* the submenu that something was chosen in */
    OBJECT  *mtree;         /* the tree that cur_menu and cur_item are in */
    LONG    buparm;
    WORD    mnu_flags, done, main_rect;
    WORD    cur_menu, cur_item, last_item;
    WORD    cur_title, last_title;
    WORD    cur_submenu = NIL;
    UWORD   ev_which;
    MOBLK   p1mor, p2mor, p3mor;
    WORD    menu_state;
    BOOL    leave_flag;
    WORD    rets[6];
    OBJECT  *obj;

    /*
     * initially wait to go into the active part of the bar,
     * or for the button state to change, or to go out of the
     * bar when nothing is down
     */
    menu_state = START_STATE;

    done = FALSE;
    buparm = 0x00010101L;
    cur_title = cur_menu = cur_item = NIL;
    tree = mtree = gl_mntree;

    ct_mouse(TRUE);
    if (gl_mint)
        gl_mowner = ctl_pd;             /* a program may have got it again since we were woken */

    while (!done)
    {
        p1tree = tree;      /* normal tree for primary mouse rectangle */
        mnu_flags = MU_BUTTON | MU_M1;

        switch(menu_state)
        {
        case START_STATE:
            /* secondary wait for mouse to leave THEBAR */
            mnu_flags |= MU_M2;
            rect_change(tree, &p2mor, THEBAR, TRUE);
            main_rect = THEACTIVE;
            leave_flag = FALSE;
#if CONF_WITH_WORKSPACES
            mnu_flags |= wsm_wait(&p3mor, TRUE);
#endif
            break;
        case OUTSIDE_STATE:
            /* secondary wait for mouse to enter cur_menu */
            mnu_flags |= MU_M2;
            rect_change(mtree, &p2mor, cur_menu, FALSE);
#if CONF_WITH_WORKSPACES
            mnu_flags |= wsm_wait(&p3mor, FALSE);
#endif
            main_rect = THEACTIVE;
            leave_flag = FALSE;
            break;
        case INITEM_STATE:
            p1tree = mtree;
            main_rect = cur_item;
            buparm = (button & 0x0001) ? 0x00010100L : 0x00010101L;
            leave_flag = TRUE;
            if (roll_arrow(mtree, cur_item) && !(mtree[cur_item].ob_state & DISABLED))
                mnu_flags |= MU_TIMER;
            break;
        default:    /* INTITLE_STATE */
            main_rect = cur_title;
            leave_flag = TRUE;
            break;
        }

        /* set up primary mouse rectangle wait according to p1tree/main_rect set above */
        rect_change(p1tree, &p1mor, main_rect, leave_flag);

        /*
         * at this point the mouse rectangle waits are as follows:
         * 1) START_STATE
         *      primary: wait for mouse to enter THEACTIVE
         *      secondary: wait for mouse to leave THEBAR
         *      tertiary: unused
         * 2) INTITLE_STATE:
         *      primary: wait for mouse to leave cur_title
         *      secondary: unused
         *      tertiary: unused
         * 3) INITEM_STATE:
         *      primary: wait for mouse to leave cur_item
         *      secondary: unused
         *      tertiary: unused
         * 4) OUTSIDE_STATE:
         *      primary: wait for mouse to enter THEACTIVE
         *      secondary: wait for mouse to enter cur_menu
         *      tertiary: unused
         */

        /* wait for something */
        mn_onlybar = gl_mint && (menu_state == START_STATE);
        ev_which = ev_multi(mnu_flags, &p1mor, &p2mor, &p3mor, ROLL_TIME, buparm, NULL, rets);
        mn_onlybar = FALSE;
        if ((mnu_flags & MU_TIMER) && (ev_which == MU_TIMER))
        {
            roll_on(roll_arrow(mtree, cur_item));
            continue;
        }

        /*
         * if it's a button. first check if we are still in the initial state.
         * if so, the user is just holding the button down in the bar, and we stay in
         * the loop, doing nothing, not even checking where the mouse is.
         *
         * otherwise, check if we're in a title.  if not, exit this loop (and
         * subsequently the function).
         *
         * if we are in a title, we flip the button state that we will wait for on
         * the next time around, and continue with menu processing.
         */
        if (ev_which & MU_BUTTON)
        {
#if CONF_WITH_WORKSPACES
            if (ws_leaving())       /* a click on the gadget */
                break;
#endif
            if (menu_state == START_STATE)
                continue;
            /*
             * MiNT mode: the click may come before we have heard that the mouse has moved.
             * What counts is what it is on, not what it was on.
             */
            if (gl_mint && (cur_menu != NIL))
            {
                WORD title = ob_find(tree, THEACTIVE, 1, rets[0], rets[1]);
                WORD there = ob_find(mtree, cur_menu, 1, rets[0], rets[1]);

                if ((there != NIL) && (there != cur_menu) && ((title == NIL) || (title == THEACTIVE)))
                {
                    WORD arrow = roll_arrow(mtree, there);

                    if (arrow && !(button & 0x0001))
                        continue;
                    if (there != cur_item)
                    {
                        menu_select(mtree, cur_item, there, FALSE);
                        menu_select(mtree, there, cur_item, TRUE);
                        cur_item = there;
                    }
                    menu_state = INITEM_STATE;
                    if (arrow)              /* a screenful */
                    {
                        roll_on(arrow * (roll.rows - 1));
                        continue;
                    }
                    break;
                }
            }
            if (menu_state != INTITLE_STATE)
            {
#if CONF_WITH_WORKSPACES
                mn_wsclick(rets[0], rets[1]);   /* on to the menu for workspaces: see hctl_rect() */
#endif
                break;
            }
            buparm ^= 0x00000001;
        }

        /* do menus */

#if CONF_WITH_WORKSPACES
        /* no menu is down, and that one waits for a click; or on a place */
        if (!(ev_which & MU_BUTTON)
         && (((menu_state == START_STATE) && mn_onws(rets[0], rets[1])) || mn_onplace(rets[0], rets[1])))
        {
            if (cur_item != NIL)
                do_chg(mtree, cur_item, SELECTED, FALSE, FALSE, TRUE);
            cur_item = NIL;
            break;
        }
#endif

        /* save old values      */
        last_title = cur_title;
        last_item = cur_item;

        /*
         * switch to new state according to mouse action
         * (the do-while avoids hard-to-follow indentation)
         */
        do
        {
            /* see if mouse cursor is over the bar  */
            cur_title = ob_find(tree, THEACTIVE, 1, rets[0], rets[1]);
            if ((cur_title != NIL) && (cur_title != THEACTIVE))
            {
                menu_state = INTITLE_STATE;
                cur_item = NIL;
                continue;
            }

            cur_title = last_title;
            /* if menu never shown, nothing selected */
            if (cur_menu == NIL)
                cur_title = NIL;
            /* if nothing selected, get out */
            if (cur_title == NIL)
            {
                done = TRUE;
                continue;
            }

            cur_item = ob_find(mtree, cur_menu, 1, rets[0], rets[1]);
            if (cur_item != NIL)
            {
                menu_state = INITEM_STATE;
                continue;
            }

            obj = tree + cur_title;
            if (obj->ob_state & DISABLED)
            {
                cur_title = NIL;
                done = TRUE;
                continue;
            }

            /* the mouse must be in "no man's land" */
            menu_state = OUTSIDE_STATE;
        } while(0);

        /* unhilite old item */
        menu_select(mtree, last_item, cur_item, FALSE);

        /* unhilite old title & pull up old menu */
        if (menu_select(tree, last_title, cur_title, FALSE))
            menu_sr(FALSE, mtree, cur_menu);

        /* hilite new title & pull down new menu */
        if (menu_select(tree, cur_title, last_title, TRUE))
            cur_menu = menu_pulldown(tree, cur_title, &mtree);

        /* hilite new item, and see to its submenu if it has one */
        if (menu_select(mtree, cur_item, last_item, TRUE))
        {
            smtree = mtree;
            cur_submenu = cur_item;
            main_rect = mn_submenu(&smtree, cur_menu, &cur_submenu);
            if ((main_rect == SUB_PICK) && ((smtree != mtree) || (cur_submenu != cur_item)))
                menu_state = SUBMENU_STATE;
            if (main_rect == SUB_OUT)
            {
                do_chg(mtree, cur_item, SELECTED, FALSE, FALSE, TRUE);
                cur_item = NIL;
            }
            if (main_rect != SUB_NONE)
                break;
        }
    }

    /* decide what should be cleaned up and returned */
    done = FALSE;
    if (cur_title != NIL)
    {
        /* pull up menu */
        menu_sr(FALSE, mtree, cur_menu);
        if ((cur_item != NIL) && do_chg(mtree, cur_item, SELECTED, FALSE, FALSE, TRUE))
        {
            /* only return TRUE when item is enabled and is not NIL */
            *ptitle = cur_title;
            if (menu_state == SUBMENU_STATE)
            {
                *pitem = cur_submenu;
                *ptree = smtree;
            }
            else
            {
                *pitem = cur_item;
                if (mtree != tree)      /* desk_tree: its objects 1, 2, 3... are */
                    *pitem += mn_dafirst() - 3;   /* the program's box + 1, 2, 3... */
                *ptree = gl_mntree;
            }
            done = TRUE;
        }
        else
            do_chg(tree, cur_title, SELECTED, FALSE, TRUE, TRUE);
    }

    ct_mouse(FALSE);

    return done;
}
#else
WORD mn_do(WORD *ptitle, WORD *pitem)
{
    OBJECT  *tree;
    LONG    buparm;
    WORD    mnu_flags, done, main_rect;
    WORD    cur_menu, cur_item, last_item;
    WORD    cur_title, last_title;
    UWORD   ev_which;
    MOBLK   p1mor, p2mor;
    WORD    menu_state;
    BOOL    leave_flag;
    WORD    rets[6];
    OBJECT  *obj;

    /*
     * initially wait to go into the active part of the bar,
     * or for the button state to change, or to go out of the
     * bar when nothing is down
     */
    menu_state = START_STATE;

    done = FALSE;
    buparm = 0x00010101L;
    cur_title = cur_menu = cur_item = NIL;
    tree = gl_mntree;

    /* programs may have started or ended since the menu bar was set */
    if (gl_mint)
        menu_fixup();

    ct_mouse(TRUE);
    if (gl_mint)
        gl_mowner = ctl_pd;             /* a program may have got it again since we were woken */

    while (!done)
    {
        mnu_flags = MU_BUTTON | MU_M1;

        switch(menu_state)
        {
        case START_STATE:
            /* secondary wait for mouse to leave THEBAR */
            mnu_flags |= MU_M2;
            rect_change(tree, &p2mor, THEBAR, TRUE);
            main_rect = THEACTIVE;
            leave_flag = FALSE;
            break;
        case OUTSIDE_STATE:
            /* secondary wait for mouse to enter cur_menu */
            mnu_flags |= MU_M2;
            rect_change(tree, &p2mor, cur_menu, FALSE);
            main_rect = THEACTIVE;
            leave_flag = FALSE;
            break;
        case INITEM_STATE:
            main_rect = cur_item;
            buparm = (button & 0x0001) ? 0x00010100L : 0x00010101L;
            leave_flag = TRUE;
            break;
        default:    /* INTITLE_STATE */
            main_rect = cur_title;
            leave_flag = TRUE;
            break;
        }

        /* set up primary mouse rectangle wait according to 'main_rect' set above */
        rect_change(tree, &p1mor, main_rect, leave_flag);

        /*
         * at this point the mouse rectangle waits are as follows:
         * 1) START_STATE
         *      primary: wait for mouse to enter THEACTIVE
         *      secondary: wait for mouse to leave THEBAR
         * 2) OUTSIDE_STATE:
         *      primary: wait for mouse to enter THEACTIVE
         *      secondary: wait for mouse to enter cur_menu
         * 3) INITEM_STATE:
         *      primary: wait for mouse to leave cur_item
         *      secondary: unused
         * 4) INTITLE_STATE:
         *      primary: wait for mouse to leave cur_title
         *      secondary: unused
         */

        /* wait for something */
        ev_which = ev_multi(mnu_flags, &p1mor, &p2mor, 0x0L, buparm, NULL, rets);

        /*
         * if it's a button. first check if we are still in the initial state.
         * if so, the user is just holding the button down in the bar, and we stay in
         * the loop, doing nothing, not even checking where the mouse is.
         *
         * otherwise, check if we're in a title.  if not, exit this loop (and
         * subsequently the function).
         *
         * if we are in a title, we flip the button state that we will wait for on
         * the next time around, and continue with menu processing.
         */
        if (ev_which & MU_BUTTON)
        {
            if (menu_state == START_STATE)
                continue;
            if (menu_state != INTITLE_STATE)
                break;
            buparm ^= 0x00000001;
        }

        /* do menus */

        /* save old values      */
        last_title = cur_title;
        last_item = cur_item;

        /* see if mouse cursor is over the bar  */
        cur_title = ob_find(tree, THEACTIVE, 1, rets[0], rets[1]);
        if ((cur_title != NIL) && (cur_title != THEACTIVE))
        {
            menu_state = INTITLE_STATE;
            cur_item = NIL;
        }
        else
        {
            cur_title = last_title;
            /* if menu never shown, nothing selected */
            if (cur_menu == NIL)
                cur_title = NIL;
            /* if nothing selected, get out */
            if (cur_title == NIL)
            {
                done = TRUE;
            }
            else
            {
                cur_item = ob_find(tree, cur_menu, 1, rets[0], rets[1]);
                if (cur_item != NIL)
                    menu_state = INITEM_STATE;
                else
                {
                    obj = tree + cur_title;
                    if (obj->ob_state & DISABLED)
                    {
                        cur_title = NIL;
                        done = TRUE;
                    }
                    else
                        menu_state = OUTSIDE_STATE;
                }
            }
        }

        /* unhilite old item */
        menu_select(tree, last_item, cur_item, FALSE);
        /* unhilite old title & pull up old menu */
        if (menu_select(tree, last_title, cur_title, FALSE))
            menu_sr(FALSE, tree, cur_menu);
        /* hilite new title & pull down new menu */
        if (menu_select(tree, cur_title, last_title, TRUE))
        {
            cur_menu = menu_down(tree, cur_title);
        }
        /* hilite new item */
        menu_select(tree, cur_item, last_item, TRUE);
    }

    /* decide what should be cleaned up and returned */
    done = FALSE;
    if (cur_title != NIL)
    {
        menu_sr(FALSE, tree, cur_menu);
        if ((cur_item != NIL) && do_chg(tree, cur_item, SELECTED, FALSE, FALSE, TRUE))
        {
            /* only return TRUE when item is enabled and is not NIL */
            *ptitle = cur_title;
            *pitem = cur_item;
            done = TRUE;
        }
        else
            do_chg(tree, cur_title, SELECTED, FALSE, TRUE, TRUE);
    }

    ct_mouse(FALSE);

    return done;
}
#endif

/*
 *  Routine to display the menu bar.  Clipping is turned completely
 *  off so that this operation will be as fast as possible.  The
 *  global variable gl_mntree is also set or reset.
 */
/*
 *  The menu bar on the screen, or NULL.  During a dialog gl_mntree is NULL,
 *  to switch the menus off (see fm_own()).
 */
OBJECT *mn_shown(void)
{
    return fm_modal() ? ml_mnhold : gl_mntree;
}


#if CONF_WITH_WORKSPACES
/*
 *  MiNT mode: a menu bar for program p that has none, so that not the one of the
 *  program before stays there: its name, with "Quit" and the list of programs.
 *  There is one for each workspace, made again whenever it is shown.
 */
static void bar_object(OBJECT *tree, WORD i, WORD parent, WORD type, LONG spec, WORD x, WORD y, WORD w, WORD h)
{
    OBJECT *obj = tree + i;

    bzero(obj, sizeof(OBJECT));
    obj->ob_next = obj->ob_head = obj->ob_tail = NIL;
    obj->ob_type = type;
    obj->ob_spec = spec;
    obj->ob_x = x;
    obj->ob_y = y;
    obj->ob_width = w;
    obj->ob_height = h;
    if (parent != NIL)
        ob_add(tree, parent, i);
}

static void own_bar(AESPD *p)
{
    OBJECT *tree = ws->ws_bar;
    char *name = ws->ws_barname;
    WORD i, n, width = DESK_TITLELEN * gl_wchar;

    app_name(p, name, sizeof(ws->ws_barname) - 2);
    for (i = 0; name[i] == ' '; i++)
        ;
    memmove(name + 1, name + i, strlen(name + i) + 1);
    name[0] = ' ';
    for (n = strlen(name); (n > 1) && (name[n-1] == ' '); n--)
        ;
    name[n++] = ' ';
    name[n] = '\0';

    bar_object(tree, 0, NIL, G_IBOX, 0L, 0, 0, gl_width, gl_height);
    bar_object(tree, THEBAR, 0, G_BOX, 0x00001100L, 0, 0, gl_width, gl_hbox - 1);
    bar_object(tree, THEACTIVE, THEBAR, G_IBOX, 0L, 2 * gl_wchar, 0, n * gl_wchar, gl_hbox);
    bar_object(tree, 3, THEACTIVE, G_TITLE, (LONG)name, 0, 0, n * gl_wchar, gl_hbox);
    bar_object(tree, 4, 0, G_IBOX, 0L, 0, gl_hbox, gl_width, gl_height - gl_hbox);
    bar_object(tree, 5, 4, G_BOX, 0x00ff1100L, 2 * gl_wchar, 0, width, (2 + NUM_ACCS) * gl_hchar);
    for (i = 0; i < 2 + NUM_ACCS; i++)
        bar_object(tree, 6 + i, 5, G_STRING, (LONG)"", 0, i * gl_hchar, width, gl_hchar);
    tree[6].ob_spec = (LONG)_("  Quit");
    tree[7].ob_spec = (LONG)"--------------------";
    tree[7].ob_state = DISABLED;
    tree[7 + NUM_ACCS].ob_flags = LASTOB;
}


/* the menu bar that is shown when a window of p is on top, or NULL: the one there stays */
static OBJECT *bar_for(AESPD *p)
{
    if (!p->p_mntree && gl_mint && is_app(p) && (p != pd_index(0)) && (p != ws_desktop(ws)))
        return ws->ws_bar;

    return p->p_mntree;
}
#endif


void mn_bar(OBJECT *tree, WORD showit)
{
    AESPD   *p;
    OBJECT  *obj;

    p = fpdnm(NULL, rlr->p_pid);

    if (showit)
    {
#if CONF_WITH_WORKSPACES
        /* it is not the program's: the rules for windows are those for one without */
        if (tree == ws->ws_bar)
            own_bar(rlr);
        else
#endif
        rlr->p_mntree = tree;
        mn_active = p;
#if CONF_WITH_WORKSPACES
        if ((p != gl_mnppd) && gl_mnppd && (gl_mnppd == ws_desktop(ws)))
            ws_syscolours();        /* before the new one sets its own */
#endif
        gl_mnppd = p;
#if CONF_WITH_WORKSPACES
        if (ws->ws_focus)               /* the others go: that is the screen manager's work */
        {
            WORD msg[8];

            bzero(msg, sizeof(msg));
            msg[0] = MS_FOCUS;
            aq_post(ws->ws_ctlpd, msg);
        }
#endif
#if CONF_WITH_WORKSPACES
        if (ws->ws_bare)                /* a program has the whole screen */
        {
            gl_mntree = NULL;
            ws->ws_mplaces.g_w = ws->ws_mtitle.g_w = ws->ws_mcycle.g_w = ws->ws_msmall.g_w = 0;
            rc_copy(&gl_rmenu, &gl_ctwait.m_gr);
            post_keybd(ctl_pd->p_cda, 0x0000);
            return;
        }
#endif
        gl_mntree = tree;
        menu_fixup();
        obj = tree + 1;
        obj->ob_width = gl_width - obj->ob_x;
        ob_actxywh(tree, THEACTIVE, &gl_ctwait.m_gr);
        gsx_sclip(&gl_rmenu);           /* Atari's VDI goes on at the left with what is too long for 320 dots */
        ob_draw(tree, THEBAR, MAX_DEPTH);
#if CONF_WITH_WORKSPACES
        wsm_drawbar(tree);
        /*
         * wait for all of the bar from here on, but not for the gadget: we hold
         * the screen as long as the mouse is there, and that is ws_button()'s
         */
        if (ws->ws_mcycle.g_w)
            gl_ctwait.m_gr.g_w = ws->ws_mcycle.g_x - gl_ctwait.m_gr.g_x;
#endif
        /* ensure the separator line is drawn in black in replace mode */
        gsx_attr(FALSE, MD_REPLACE, BLACK);
        gsx_cline(0, gl_hbox - 1, gl_width - 1, gl_hbox - 1);
        if (fm_modal())         /* menus stay off until the dialog is over */
        {
            ml_mnhold = tree;
            gl_mntree = NULL;
        }
    }
    else
    {
        BOOL active = (mn_active == p);

        rlr->p_mntree = NULL;
        /*
         * MiNT mode: when the owner removes its menu bar (as programs do
         * before appl_exit()), show another process's menu bar instead.
         * If another process's is shown already, leave it alone: that is so
         * when the program closed its windows first (mn_followtop()).
         */
        if (gl_mint && ((gl_mnppd != rlr) || mn_showother(rlr)))
        {
            if (active)
                mn_active = p;
            return;
        }
        gl_mntree = NULL;
#if CONF_WITH_WORKSPACES
        ws->ws_mtitle.g_w = ws->ws_mcycle.g_w = 0;
#endif
        if (fm_modal())
            ml_mnhold = NULL;
        rc_copy(&gl_rmenu, &gl_ctwait.m_gr);
    }

    /* make ctlmgr fix up the size of rect it's waiting for by sending fake key */
    post_keybd(ctl_pd->p_cda, 0x0000);
}


/*
 *  MiNT mode: show the menu bar of a process other than 'gone', as
 *  MultiTOS does when the menu bar's owner removes it or leaves: the
 *  owner of the top window if it has one, else the desktop's (process
 *  0), else any.  Returns FALSE if no other process has one.
 *
 *  mn_handover(): process 'gone' is leaving (appl_exit(), or it died)
 *  with the menu bar still up; its menu tree is no longer valid after
 *  it terminates.
 */
BOOL mn_showother(AESPD *gone)
{
    AESPD *p, *save;
    WORD i;

    wm_wake();
    p = NULL;
    if (gl_wtop != NIL)
        p = gl_win[gl_wtop].w_owner;
    if (!p || (p == gone) || !bar_for(p))
    {
        p = pd_index(0);
        if (!p->p_mntree || !here(p))
        {
            for (i = 0, p = NULL; i < totpds; i++)
            {
                AESPD *q = pd_index(i);
                if (((i < curpid) || (q->p_mintpid >= 0)) && (q != gone) && q->p_mntree && here(q))
                {
                    p = q;
                    break;
                }
            }
        }
    }

    if (!p)
        return FALSE;

    save = rlr;
    rlr = p;
    mn_bar(bar_for(p), TRUE);
    rlr = save;

    return TRUE;
}

/*
 *  MiNT mode: the current process sets its menu bar while another
 *  program is the active one: as in MultiTOS, it is only remembered, and shown
 *  when the user switches to the program.  Not if this is its first one
 *  (it has just been started), or if its window is on top.
 *  Nor if the active program has no menu bar at present: then the one shown is
 *  only filling in.
 */
BOOL mn_background(OBJECT *tree)
{
    BOOL first = !(rlr->p_flags & AP_HADMENU);

    rlr->p_flags |= AP_HADMENU;
    /* the desktop is started after the programs that start automatically */
    if (first && (rlr == pd_index(0)) && (gl_wtop != NIL) && gl_mnppd
     && (gl_win[gl_wtop].w_owner == gl_mnppd) && (gl_mnppd != rlr))
        first = FALSE;
#if CONF_WITH_WORKSPACES
    /* it took its time: its window is open already, and another program's on top of it */
    if (first && (gl_wtop != NIL) && (gl_win[gl_wtop].w_owner == gl_mnppd) && (gl_mnppd != rlr)
     && (wm_highest(rlr) != NIL))
        first = FALSE;
#endif
    if (first || !mn_shown() || (gl_mnppd == rlr) || (mn_active != gl_mnppd))
        return FALSE;
    if ((gl_wtop != NIL) && (gl_win[gl_wtop].w_owner == rlr))
        return FALSE;
    rlr->p_mntree = tree;

    return TRUE;
}


/*
 *  MiNT mode: a new window is on top; if its owner has a menu bar that
 *  is not the one shown, show it (as MultiTOS does)
 */
void mn_followtop(void)
{
    AESPD *p, *save;

    if (gl_wtop == NIL)
    {
#if CONF_WITH_WORKSPACES
        /* a program without a menu bar and now without a window: another one's turn */
        if (gl_mnppd && (mn_shown() == ws->ws_bar) && (wm_highest(gl_mnppd) == NIL))
        {
            save = rlr;
            rlr = gl_mnppd;
            mn_bar(NULL, FALSE);
            mn_active = gl_mnppd;
            rlr = save;
        }
#endif
        return;
    }
    p = gl_win[gl_wtop].w_owner;
    if (!p || !bar_for(p))
        return;
    mn_active = p;
    if ((p == gl_mnppd) && (mn_shown() == bar_for(p)))
        return;

    save = rlr;
    rlr = p;
    mn_bar(bar_for(p), TRUE);
    rlr = save;
}


void mn_handover(AESPD *gone)
{
    AESPD *save;

    gone->p_mntree = NULL;
    if ((gl_mnppd == gone) && mn_shown())
    {
        save = rlr;
        rlr = gone;
        mn_bar(NULL, FALSE);    /* shows another process's bar if there is one */
        rlr = save;
    }
    if (mn_active == gone)
        mn_active = gl_mnppd;
}


static void build_menuid_lookup(void);

/*
 *  Routine to cleanup some menu stuff:
 *  - tell all DAs that the currently running application is about to terminate
 *  . free up the submenu array in the AESPD if necessary
 */
void mn_cleanup(void)
{
    WORD i;

    for (i = 0; i < NUM_ACCS; i++)
    {
        if (desk_ppd[i] && !(desk_ppd[i]->p_flags & AP_ACC))
            ap_sendmsg(appl_msg, AC_CLOSE, desk_ppd[i], i, 0, 0, 0, 0);
    }

    mn_unregister();

#if CONF_WITH_MENU_EXTENSION
    if (gl_mint)                    /* others go on using it, see mnext_init() */
        mn_detachall();
    else if (gl_submenu)
    {
        dos_free(gl_submenu);
        gl_submenu = NULL;
        gl_submenu_hwm = NULL;
    }
#endif
}


/*
 * MiNT mode, shutdown or resolution change (shel_write(4/5)): tell the
 * accessories with AC_CLOSE, then (full shutdown) AP_TERM with 'reason'
 * in word 5.  Posted without waiting (see aq_post()).
 */
void mn_acclose(BOOL apterm, WORD reason)
{
    WORD i, msg[8];

    for (i = 0; i < NUM_ACCS; i++)
    {
        if (!desk_ppd[i])
            continue;
        bzero(msg, sizeof(msg));
        msg[0] = AC_CLOSE;
        msg[3] = i;
        aq_post(desk_ppd[i], msg);
        if (apterm)
        {
            msg[0] = AP_TERM;
            msg[3] = 0;
            msg[5] = reason;
            aq_post(desk_ppd[i], msg);
        }
    }
}


/*
 * A normal application (pid 0, or in MiNT mode a process with an AESPD
 * from the pool) may also call menu_register().  Its entry points to a
 * string in the application, which is about to be freed, so remove the
 * entry now (as MultiTOS does) instead of leaving a dangling title in
 * the Desk menu.  Accessories are not affected.
 */
void mn_unregister(void)
{
    WORD i;

    if ((rlr->p_pid == 0) || (rlr->p_pid >= gl_poolfirst))
    {
        rlr->p_title[0] = '\0';
        BOOL changed = FALSE;

        for (i = 0; i < NUM_ACCS; i++)
        {
            if (desk_ppd[i] == rlr)
            {
                desk_ppd[i] = NULL;
                D.g_acctitle[i] = NULL;
                D.g_accreg--;
                changed = TRUE;
            }
        }
        /*
         * not menu_fixup(): gl_mntree may be the exiting application's
         * own menu; the next menu_bar() rebuilds the Desk menu anyway
         */
        if (changed)
            build_menuid_lookup();
    }
}


/*
 *  Routine to build lookup table for displayslot->menuid conversion.
 *  On completion, acc_display[n] will contain the menu_id for the
 *  nth accessory slot as displayed on the desktop.
 */
static void build_menuid_lookup(void)
{
    WORD i, slot;

    for (i = 0, slot = 0; i < NUM_ACCS; i++)
    {
        if (D.g_acctitle[i])
        {
            acc_display[slot++] = i;
        }
    }

    for ( ; slot < NUM_ACCS; slot++)
    {
        acc_display[slot] = -1;     /* was [slot++]: only every other slot was cleared */
    }
}


/*
 *  Routine to register a desk accessory item on the menu bar.  The
 *  return value is the object index of the menu item that was added.
 */
WORD mn_register(WORD pid, char *pstr)
{
    WORD    openda;

    if (gl_mint)
    {
        /* AES 4.0: REG_NEWNAME (-1) changes the name of the process */
        if (pid == -1)
        {
            p_nameit(rlr, pstr);
            return rlr->p_pid;
        }
        /*
         * an application changes its name in the Desk menu, where it is
         * already; copied, as it is shown while other programs run
         */
        if (!(rlr->p_flags & AP_ACC) && ((rlr->p_pid == 0) || (rlr->p_pid >= gl_poolfirst)))
        {
            strlcpy(rlr->p_title, pstr, DESK_TITLELEN);
            return rlr->p_pid;
        }
    }

    /* add desk accessory if room */
    if ((pid >= 0) && (D.g_accreg < NUM_ACCS))
    {
        D.g_accreg++;
        for (openda = 0; openda < NUM_ACCS; openda++)
        {
            if (!D.g_acctitle[openda])
                  break;
        }
        if (openda >= NUM_ACCS)         /* shouldn't happen */
        {
            KDEBUG(("g_acctitle[] has no free slots!\n"));
            openda = NUM_ACCS - 1;      /* kludge - fixup, it might survive */
        }
        desk_ppd[openda] = rlr;
        if (gl_mint)                    /* the pointer is good in its process only */
        {
            strlcpy(acc_title[openda], pstr, DESK_TITLELEN);
            pstr = acc_title[openda];
        }
        D.g_acctitle[openda] = pstr;    /* save pointer, like Atari TOS */

        menu_fixup();
        build_menuid_lookup();
        return openda;
    }
    else
        return -1;
}

/*
 *  Routine to reset all variables related to menu registration
 */
void mn_init(void)
{
    WORD i;

#if CONF_WITH_MENU_EXTENSION
    desk_tree = few_tree;
#endif
    desk_app = few_app;
    desk_text = few_text;
    desk_room = MAX_APPS;

    for (i = 0; i < NUM_ACCS; i++)
    {
        desk_ppd[i] = NULL;
        D.g_acctitle[i] = NULL;
    }

    D.g_accreg = 0;
}

/*
 *  Routine to get the owner and menu id of the DA corresponding
 *  to the desktop display item number
 */
void mn_getownid(AESPD **owner,WORD *id,WORD item)
{
    WORD n;

    n = acc_display[item];              /* get menu_id */
    if ((n >= 0) && (n < NUM_ACCS))     /* paranoia */
    {
        *id = n;
        *owner = desk_ppd[n];
    }
}
