/*      GEMFMLIB.C      03/15/84 - 06/16/85     Gregg Morris            */
/*      merge High C vers. w. 2.2 & 3.0         8/20/87         mdf     */

/*
*       Copyright 1999, Caldera Thin Clients, Inc.
*                 2002-2022 The EmuTOS development team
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
#include "string.h"
#include "struct.h"
#include "aesdefs.h"
#include "aesext.h"
#include "aesvars.h"
#include "obdefs.h"
#include "gem_rsc.h"
#include "biosbind.h"

#include "gemwmlib.h"
#include "gemrslib.h"
#include "geminput.h"
#include "gemctrl.h"
#include "gemmint.h"
#include "gemoblib.h"
#include "gemobjop.h"
#include "gemgrlib.h"
#include "gemevlib.h"
#include "gemobed.h"
#include "optimize.h"
#include "gemfmalt.h"
#include "geminit.h"
#include "gemmnlib.h"
#include "gemfmlib.h"
#include "rectfunc.h"
#include "scancode.h"
#include "gemwrect.h"
#include "gemlayer.h"
#include "gemws.h"


#define FORWARD 0
#define BACKWARD 1
#define DEFLT 2


/* Global variables: */


/* Local variables: */
#define ml_ctrl     (ws->ws_mlctrl)
#define ml_pmown    (ws->ws_pmown)
static char     alert_str[256]; /* must be long enough for longest alert in gem.rsc */

/*
 * The following arrays are used by eralert() to generate values to
 * pass to fm_show().  eralert() is passed an alert number N which is
 * used to index into these arrays:
 *  ml_alrt[N]  contains the object number of the alert string within
 *              the resource
 *  ml_pwlv[N]  contains a 2-byte value PPLL where:
 *              LL is the alert level (0-3 currently supported)
 *              PP is a drive letter indicator; if non-zero, a pointer
 *              to the drive letter corresponding to drive number D is
 *              passed to fm_show(); otherwise a null pointer is passed
 *
 * These arrays must be synchronized with "err_tbl" in gemdosif.S.
 */
static const WORD ml_alrt[] =
    {AL00CRT,AL01CRT,AL02CRT,AL03CRT,AL04CRT,AL05CRT};
static const WORD ml_pwlv[] =
    {0x0102,0x0102,0x0102,0x0101,0x0002,0x0001};



/*
 * MiNT mode: while one program has the mouse to itself (a dialog is open),
 * others go on running.  What they do to the menu bar and the windows then must
 * not take the mouse away from the dialog, nor switch the menus on: it
 * is kept in ml_mnhold, ml_pmown and ml_ctrl until fm_own(FALSE).
 */
BOOL fm_modal(void)
{
    return gl_mint && (ml_ocnt > 0);
}


/* who gets the mouse when the dialog is over */
void fm_setown(AESPD *p, const GRECT *pr)
{
    ml_pmown = p;
    rc_copy(pr, &ml_ctrl);
}


/*
 * MiNT mode: a dialog does not stop the other programs.
 *
 * form_dial(FMD_START) gives the program the area for its own: it is not in
 * the rectangle list of any window any more, so that nobody else draws there,
 * and FMD_FINISH gives it back.  In between, form_do() holds neither the screen
 * nor the mouse while it waits; what the program has locked itself is given
 * back until it goes on.  The menus, the windows of the other programs and the
 * other workspaces can be used as always.  The program's own windows and menus
 * have to wait: a click there brings the dialog back to the front.
 *
 * A dialog without FMD_START, and one that needs all of the screen, is as it
 * always was.
 */

BOOL fm_crit;                   /* an alert for a disk error */

/* the dialog that gets what is typed, or NULL */
DLG *fm_focus(void)
{
    WORD i;

    for (i = gl_ndlg - 1; i >= 0; i--)
        if (gl_dlg[i].d_focus)
            return &gl_dlg[i];

    return NULL;
}


/* the dialog in which the form_do() of p waits, or NULL */
static DLG *waiting(AESPD *p)
{
    WORD i;

    for (i = gl_ndlg - 1; i >= 0; i--)
        if ((gl_dlg[i].d_owner == p) && gl_dlg[i].d_tree)
            return &gl_dlg[i];

    return NULL;
}


BOOL fm_waits(AESPD *p)
{
    return gl_ndlg && (waiting(p) != NULL);
}


static void set_focus(DLG *d)
{
    WORD i;

    for (i = 0; i < gl_ndlg; i++)
        gl_dlg[i].d_focus = (d == &gl_dlg[i]);
    w_setactive();
}


/*
 * The button goes down: who gets it?  Called by bchange(), so there must be no
 * drawing here.
 */
AESPD *fm_click(WORD x, WORD y)
{
    AESPD *p;
    DLG *d;
    WORD i;

    for (i = gl_ndlg - 1; i >= 0; i--)
    {
        d = &gl_dlg[i];
        if (inside(x, y, &d->d_r))
        {
            if (d->d_tree)
                set_focus(d);
            return d->d_owner;
        }
    }

    /* not in the menu bar: that may be only for a look */
    if (!inside(x, y, &gl_rmenu) && fm_focus())
        set_focus(NULL);
    p = chkown();
    if ((p != ctl_pd) && fm_waits(p))
        set_focus(waiting(p));

    return p;
}


/* draw again the dialogs in the area 'pt', and what is above them */
static void draw_dlgs(GRECT *pt)
{
    GRECT c, r, t;
    DLG *d;
    WORD i;

    rc_copy(pt, &r);
    gsx_gclip(&c);
    if (gl_layers)                      /* they are all there still */
        return;
    for (i = 0; i < gl_ndlg; i++)
    {
        d = &gl_dlg[i];
        rc_copy(&d->d_r, &t);
        if (!d->d_tree || !rc_intersect(&r, &t))
            continue;
        gsx_sclip(&d->d_r);
        ob_draw(d->d_tree, ROOT, MAX_DEPTH);
        if (d->d_obj)
            ob_cursor(d->d_tree, d->d_obj, d->d_idx);
        rc_union(&d->d_r, &r);
    }
    gsx_sclip(&c);
}


/* put a dialog above the others.  The caller has the screen. */
static DLG *dlg_raise(DLG *d)
{
    DLG save = *d;
    GRECT t;
    BOOL covered = FALSE;

    for ( ; d < &gl_dlg[gl_ndlg-1]; d++)
    {
        rc_copy(&save.d_r, &t);
        if (rc_intersect(&d[1].d_r, &t))
            covered = TRUE;
        *d = d[1];
    }
    *d = save;
    lay_sync();
    if (covered)
        draw_dlgs(&d->d_r);

    return d;
}


/*
 * Program p has been chosen by the user: its dialog gets what is typed, or no
 * dialog does.  The caller has the screen.
 */
void fm_front(AESPD *p, BOOL bell)
{
    DLG *d;

    if (!gl_ndlg)
        return;
    d = waiting(p);
    if (d)
        d = dlg_raise(d);
    set_focus(d);
    if (d && bell)
        Bconout(2, 0x07);
}


/* the area pt is a dialog's from now on */
BOOL fm_open(GRECT *pt)
{
    static WORD number;
    DLG *d;
    GRECT t;
    WORD i;

    if (!gl_mint || !gl_setting[AIS_DIALOGS])
        return FALSE;
#if CONF_WITH_WORKSPACES
    if (ws->ws_vs.vs_tos)               /* there is nobody else */
        return FALSE;
#endif
    lay_walk(LAY_NONE);         /* what comes now is not for the window that it drew in last */
    rc_copy(pt, &t);
    if (!rc_intersect(&gl_rscreen, &t) || (gl_ndlg == NUM_DLG)
     || (!gl_layers && (t.g_w >= gl_rscreen.g_w - 8) && (t.g_h >= gl_rscreen.g_h - 8)))
        return FALSE;
    for (i = 0; i < gl_ndlg; i++)       /* some programs do it twice */
        if ((gl_dlg[i].d_owner == rlr) && rc_equal(&gl_dlg[i].d_r, &t))
            return TRUE;

    wm_update(BEG_UPDATE);
    d = &gl_dlg[gl_ndlg];
    bzero(d, sizeof(DLG));
    d->d_owner = rlr;
    rc_copy(&t, &d->d_r);
    number = (number + 1) & 0xff;
    d->d_id = 0x4000 + number;           /* above those of the windows */
    gl_ndlg++;
    allrects();
    wm_update(END_UPDATE);

    return TRUE;
}


static void remove_dlg(DLG *d)
{
    gl_ndlg--;
    for ( ; d < &gl_dlg[gl_ndlg]; d++)
        *d = d[1];
    allrects();
    w_setactive();
}


/* everything in 'pt' has to be drawn again.  The caller has the screen. */
static void repair(GRECT *pt)
{
    GRECT t;
    BOOL again = FALSE;

#if CONF_WITH_WORKSPACES
    if ((pt->g_w >= gl_rscreen.g_w) && (pt->g_h >= gl_rscreen.g_h - gl_hbox))
        again = ws_newcolours();        /* then all has to be drawn */
#endif
    if (gl_layers && !again)            /* nothing was ever covered */
        return;
    if (again)
        mn_again();
    rc_copy(pt, &t);
    w_drawdesk(&t);
    rc_copy(pt, &t);
    w_update(DESKWH, &t, DESKWH, FALSE);
    if (gl_ndlg)
        draw_dlgs(pt);
}


/* the last dialog of the program at 'pt' is over; that becomes its area, too */
BOOL fm_close(GRECT *pt)
{
    GRECT t;
    WORD i;

    for (i = gl_ndlg - 1; i >= 0; i--)
    {
        rc_copy(&gl_dlg[i].d_r, &t);
        if ((gl_dlg[i].d_owner == rlr) && rc_intersect(pt, &t))
        {
            rc_union(&gl_dlg[i].d_r, pt);
            remove_dlg(&gl_dlg[i]);
            return TRUE;
        }
    }

    return FALSE;
}


/*
 * A program waits for messages, but it still has the area of a dialog: it did
 * without FMD_FINISH, and draws what was there itself.
 */
void fm_forget(void)
{
    WORD i;

    for (i = gl_ndlg - 1; i >= 0; i--)
    {
        if ((gl_dlg[i].d_owner != rlr) || gl_dlg[i].d_tree)
            continue;
        wm_update(BEG_UPDATE);
        if ((i < gl_ndlg) && (gl_dlg[i].d_owner == rlr) && !gl_dlg[i].d_tree)
            remove_dlg(&gl_dlg[i]);
        wm_update(END_UPDATE);
        i = gl_ndlg;
    }
}


/*
 * wind_update(BEG_UPDATE) and (END_UPDATE) of a program.
 *
 * Most programs ask which parts of a window can be seen before they draw, and
 * so stay out of the area of a dialog.  Some take the screen and draw in all of
 * their window, as with MultiTOS nobody gets the screen while a dialog is open.
 * A program that has done that once waits here, as with MultiTOS, as long as
 * the dialog of another program is over one of its windows.
 */
BOOL fm_covers(void)
{
    GRECT t;
    WORD i, wh;

    if (gl_layers || !gl_ndlg || !rlr->p_direct || (wind_spb.sy_tas && (wind_spb.sy_owner == rlr)))
        return FALSE;
    for (wh = 1; wh < gl_nwin; wh++)
    {
        if ((gl_win[wh].w_owner != rlr) || !(gl_win[wh].w_flags & VF_ISOPEN))
            continue;
        for (i = 0; i < gl_ndlg; i++)
        {
            w_getsize(WS_CURR, wh, &t);
            if ((gl_dlg[i].d_owner != rlr) && rc_intersect(&gl_dlg[i].d_r, &t))
                return TRUE;
        }
    }

    return FALSE;
}


/*
 * Where windows are layers each program draws in its own, whatever the others do
 * at the same time: so BEG_UPDATE of a program does not keep them, or the menus,
 * waiting.  A benchmark holds it for seconds.  BEG_MCTRL is for one at a time as
 * always, as there is only one mouse.
 */
BOOL fm_alone(void)
{
    return !gl_layers || !gl_mint;
}


void fm_begin(void)
{
    BOOL first;

    if (!fm_alone())
    {
        if ((rlr->p_update++ == 0) && !(wind_spb.sy_tas && (wind_spb.sy_owner == rlr)))
            lay_hold(TRUE);
        return;
    }

    for (;;)
    {
        while (fm_covers())
            ev_timer(50L);
        first = !(wind_spb.sy_tas && (wind_spb.sy_owner == rlr));
        wm_update(BEG_UPDATE);
        if (first)
        {
            rlr->p_asked = FALSE;
            /* a dialog may have come while we waited for the screen */
            wind_spb.sy_tas--;
            if (fm_covers())
            {
                wind_spb.sy_tas++;
                wm_update(END_UPDATE);
                continue;
            }
            wind_spb.sy_tas++;
        }
        break;
    }
}


void fm_end(void)
{
    if (rlr->p_update)                  /* also if they are no layers any more */
    {
        if ((--rlr->p_update == 0) && !(wind_spb.sy_tas && (wind_spb.sy_owner == rlr)))
            lay_hold(FALSE);
        return;
    }
    if (gl_mint && (wind_spb.sy_tas == 1) && (wind_spb.sy_owner == rlr)
     && !rlr->p_asked && !fm_waits(rlr) && (wm_highest(rlr) != NIL)
     && (rlr != gl_win[0].w_owner)      /* our desktop and the launcher always ask */
     && !(rlr->p_flags & AP_LAUNCH))
        rlr->p_direct = TRUE;
    wm_update(END_UPDATE);
}


/* give back what the program has locked, and take it again */
void fm_suspend(WORD *pml, WORD *pupd)
{
    *pml = *pupd = 0;
    while ((ml_ocnt > 0) && (wind_spb.sy_owner == rlr))
    {
        fm_own(FALSE);
        (*pml)++;
    }
    while (wind_spb.sy_tas && (wind_spb.sy_owner == rlr))
    {
        wm_update(END_UPDATE);
        (*pupd)++;
    }
}


void fm_resume(WORD ml, WORD upd)
{
    while (upd-- > 0)
        wm_update(BEG_UPDATE);
    while (ml-- > 0)
        fm_own(TRUE);
}


/* process p has ended */
void fm_gone(AESPD *p)
{
    GRECT t;
    WORD i;

    for (i = gl_ndlg - 1; i >= 0; i--)
    {
        if (gl_dlg[i].d_owner != p)
            continue;
        rc_copy(&gl_dlg[i].d_r, &t);
        remove_dlg(&gl_dlg[i]);
        repair(&t);
        i = gl_ndlg;
    }
    if (fm_modal() && (ml_pmown == p))
        ml_pmown = ctl_pd;
}


void fm_own(WORD beg_ownit)
{
    if (beg_ownit)
    {
        wm_update(BEG_UPDATE);
        if (ml_ocnt == 0)
        {
            ml_mnhold = gl_mntree;
            gl_mntree = NULL;
            get_ctrl(&ml_ctrl);
            get_mown(&ml_pmown);
            ct_chgown(rlr, &gl_rscreen);
        }
        ml_ocnt++;
    }
    else
    {
        ml_ocnt--;
        if (ml_ocnt == 0)
        {
            ct_chgown(ml_pmown, &ml_ctrl);
            gl_mntree = ml_mnhold;
            wm_catchup();
        }
        wm_update(END_UPDATE);
    }
}


/*
 *  Routine to find the next editable text field, or a field that
 *  is marked as a default return field.
 */
static WORD find_obj(OBJECT *tree, WORD start_obj, WORD which)
{
    WORD obj, flag, state, inc;
    WORD            theflag;

    obj = 0;
    flag = EDITABLE;
    inc = 1;
    switch(which)
    {
    case BACKWARD:
        inc = -1;
        FALLTHROUGH;
    case FORWARD:
        obj = start_obj + inc;
        break;
    case DEFLT:
        flag = DEFAULT;
        break;
    }

    while (obj >= 0)
    {
        state = ob_fs(tree, obj, &theflag);
        if (!(theflag & HIDETREE) && !(state & DISABLED))
        {
            if (theflag & flag)
                return(obj);
        }
        if (theflag & LASTOB)
            obj = -1;
        else
            obj += inc;
    }

    return start_obj;
}


static WORD fm_inifld(OBJECT *tree, WORD start_fld)
{
    /* position cursor on the starting field */
    if (start_fld == 0)
        start_fld = find_obj(tree, 0, FORWARD);

    return start_fld;
}


WORD fm_keybd(OBJECT *tree, WORD obj, WORD *pchar, WORD *pnew_obj)
{
    WORD    direction;

    /* handle character */
    direction = -1;
    switch(*pchar)
    {
    case RETURN:
    case ENTER:
        obj = 0;
        direction = DEFLT;
        break;
    case ARROW_UP:
        direction = BACKWARD;
        break;
    case TAB:       /* shift-tab, ctrl-tab, alt-tab have the same scancode */
    case ARROW_DOWN:
        direction = FORWARD;
        break;
    }

    if (direction != -1)
    {
        *pchar = 0x00;
        *pnew_obj = find_obj(tree, obj, direction);
        if ((direction == DEFLT) && (*pnew_obj != 0))
        {
            OBJECT *objptr = tree + *pnew_obj;
            ob_change(tree, *pnew_obj, objptr->ob_state | SELECTED, TRUE);
            return FALSE;
        }
    }

    return TRUE;
}


WORD fm_button(OBJECT *tree, WORD new_obj, WORD clks, WORD *pnew_obj)
{
    WORD    tobj;
    WORD    orword;
    WORD    parent, state, flags;
    WORD    cont, tstate, tflags;
    WORD    rets[6];
    OBJECT  *objptr;

    cont = TRUE;
    orword = 0;

    state = ob_fs(tree, new_obj, &flags);

    /* handle touchexit case: if double click, then set high bit */
    if (flags & TOUCHEXIT)
    {
        if (clks == 2)
            orword = 0x8000;
        cont = FALSE;
    }

    /* handle selectable case */
    if ((flags & SELECTABLE) && !(state & DISABLED))
    {
        /* if it's a radio button */
        if (flags & RBUTTON)
        {
            /* check siblings to find and turn off the old RBUTTON */
            parent = get_par(tree, new_obj);
            objptr = tree + parent;
            tobj = objptr->ob_head;
            while (tobj != parent)
            {
                tstate = ob_fs(tree, tobj, &tflags);
                if ((tflags & RBUTTON) &&
                    ((tstate & SELECTED) || (tobj == new_obj)))
                {
                    if (tobj == new_obj)
                        state = tstate |= SELECTED;
                    else
                        tstate &= ~SELECTED;
                    ob_change(tree, tobj, tstate, TRUE);
                }
                objptr = tree + tobj;
                tobj = objptr->ob_next;
            }
        }
        else
        {   /* turn on new object   */
            if (gr_watchbox(tree, new_obj, state^SELECTED, state))
                state ^= SELECTED;
        }
        /* if not touchexit then wait for button up */
        if (cont && (flags & (SELECTABLE | EDITABLE)))
            ev_button(1, 0x00001, 0x0000, rets);
    }

    /* see if this selection gets us out */
    if ((state & SELECTED) && (flags & EXIT))
        cont = FALSE;

    /* handle click on another editable field */
    if (cont && !(flags & EDITABLE))
        new_obj = 0;

    *pnew_obj = new_obj | orword;

    return cont;
}


/*
 *  ForM DO routine to allow the user to interactively fill out a
 *  form.  The cursor is placed at the starting field.  This routine
 *  returns the object that caused the exit to occur
 */
static WORD fm_dowait(OBJECT *tree, WORD start_fld);

WORD fm_do(OBJECT *tree, WORD start_fld)
{
    WORD    edit_obj;
    WORD    next_obj;
    WORD    which, cont;
    WORD    idx;
    WORD    rets[6];

    late_forget();
    for (idx = gl_ndlg - 1; idx >= 0; idx--)
        if ((gl_dlg[idx].d_owner == rlr) && !gl_dlg[idx].d_tree
         && (inside(tree->ob_x + tree->ob_width / 2, tree->ob_y + tree->ob_height / 2,
                    &gl_dlg[idx].d_r)   /* or partly outside the screen: */
          || inside(tree->ob_x + gl_wchar, tree->ob_y + gl_hchar, &gl_dlg[idx].d_r)))
        {
            gl_dlg[idx].d_tree = tree;
            return fm_dowait(tree, start_fld);
        }

    /* grab ownership of screen and mouse */
    fm_own(TRUE);

    /* flush keyboard */
    fq();

    /* set clip so we can draw chars, and invert buttons */
    gsx_sclip(&gl_rfull);

    /* determine which is the starting field to edit */
    next_obj = fm_inifld(tree, start_fld);
    edit_obj = 0;

    /* interact with user */
    cont = TRUE;
    while(cont)
    {
        /* position cursor on the selected editing field */
        if ((next_obj != 0) && (edit_obj != next_obj))
        {
            edit_obj = next_obj;
            next_obj = 0;
            ob_edit(tree, edit_obj, 0, &idx, EDINIT);
        }
        /* wait for mouse or key */
#if CONF_WITH_MENU_EXTENSION
        which = ev_multi(MU_KEYBD | MU_BUTTON, NULL, NULL, NULL,
                         0x0L, 0x0002ff01L, NULL, rets);
#else
        which = ev_multi(MU_KEYBD | MU_BUTTON, NULL, NULL,
                         0x0L, 0x0002ff01L, NULL, rets);
#endif

        /* handle keyboard event */
        if (which & MU_KEYBD)
        {
            cont = fm_keybd(tree, edit_obj, &rets[4], &next_obj);
            if (rets[4])
              ob_edit(tree, edit_obj, rets[4], &idx, EDCHAR);
        }

        /* handle button event */
        if (which & MU_BUTTON)
        {
            next_obj = ob_find(tree, ROOT, MAX_DEPTH, rets[0], rets[1]);
            if (next_obj == NIL)
            {
                Bconout(2, 0x07);   /* bell sound */
                next_obj = 0;
            }
            else
                cont = fm_button(tree, next_obj, rets[5], &next_obj);
        }

        /* handle end of field clean up */
        if (!cont ||
            ((next_obj != 0) && (next_obj != edit_obj)))
        {
            ob_edit(tree, edit_obj, 0, &idx, EDEND);
        }
    }

    /* give up mouse and screen ownership */
    fm_own(FALSE);

    /* return exit object */
    return next_obj;
}


/* the same for a dialog that has its area: see above */
static WORD fm_dowait(OBJECT *tree, WORD start_fld)
{
    DLG     *d;
    WORD    edit_obj, next_obj;
    WORD    which, cont;
    WORD    idx = 0;
    WORD    rets[6];
    WORD    ml, upd;

    fq();
    d = waiting(rlr);
    fm_suspend(&ml, &upd);

    /*
     * Who is typing somewhere else shall not type into it.  (A program without
     * a menu bar is an accessory, that the user has just called.)
     */
    if (!rlr->p_mntree || (gl_mnppd == rlr) || !gl_mnppd
#if CONF_WITH_WORKSPACES
     || (rlr->p_flags & AP_LAUNCH)      /* called from the menu at the right */
#endif
       )
        set_focus(d);
    else
        Bconout(2, 0x07);

    next_obj = fm_inifld(tree, start_fld);
    edit_obj = 0;
    cont = TRUE;
    while(cont)
    {
        if ((next_obj != 0) && (edit_obj != next_obj))
        {
            wm_update(BEG_UPDATE);
            gsx_sclip(&gl_rfull);
            edit_obj = next_obj;
            next_obj = 0;
            ob_edit(tree, edit_obj, 0, &idx, EDINIT);
            d = waiting(rlr);
            d->d_obj = edit_obj;
            d->d_idx = idx;
            wm_update(END_UPDATE);
        }

#if CONF_WITH_MENU_EXTENSION
        which = ev_multi(MU_KEYBD | MU_BUTTON, NULL, NULL, NULL,
                         0x0L, 0x0002ff01L, NULL, rets);
#else
        which = ev_multi(MU_KEYBD | MU_BUTTON, NULL, NULL,
                         0x0L, 0x0002ff01L, NULL, rets);
#endif

        wm_update(BEG_UPDATE);
        d = waiting(rlr);
        if (d->d_focus)
            d = dlg_raise(d);
        gsx_sclip(&gl_rfull);

        if (which & MU_KEYBD)
        {
            cont = fm_keybd(tree, edit_obj, &rets[4], &next_obj);
            if (rets[4])
                ob_edit(tree, edit_obj, rets[4], &idx, EDCHAR);
        }

        if (which & MU_BUTTON)
        {
            next_obj = NIL;
            if (inside(rets[0], rets[1], &d->d_r))
                next_obj = ob_find(tree, ROOT, MAX_DEPTH, rets[0], rets[1]);
            if (next_obj == NIL)
            {
                Bconout(2, 0x07);
                next_obj = 0;
                ev_button(1, 0x00001, 0x0000, rets);
            }
            else
                cont = fm_button(tree, next_obj, rets[5], &next_obj);
        }

        if (!cont ||
            ((next_obj != 0) && (next_obj != edit_obj)))
        {
            ob_edit(tree, edit_obj, 0, &idx, EDEND);
            d->d_obj = 0;
        }
        else
            d->d_idx = idx;
        wm_update(END_UPDATE);
    }

    d = waiting(rlr);
    d->d_tree = NULL;
    if (d->d_focus)
    {
        d->d_focus = FALSE;
        w_setactive();
    }
    fm_resume(ml, upd);

    return next_obj;
}


/*
 *  Form DIALogue routine to handle visual effects of drawing and
 *  undrawing a dialogue
 */
WORD fm_dial(WORD fmd_type, GRECT *pi, GRECT *pt)
{
    /* adjust tree position */
    gsx_sclip(&gl_rscreen);
    switch(fmd_type)
    {
    case FMD_START:
        fm_open(pt);
        break;
    case FMD_GROW:
        if (gr_animates())
            gr_growbox(pi, pt);
        break;
    case FMD_SHRINK:
        if (gr_animates())
            gr_shrinkbox(pi, pt);
        break;
    case FMD_FINISH:
        if (gl_mint)
        {
            GRECT t;

            rc_copy(pt, &t);
            wm_update(BEG_UPDATE);
            fm_close(&t);
            repair(&t);
            wm_update(END_UPDATE);
            break;
        }
        /* update certain portion of the screen */
        w_drawdesk(pt);
        w_update(DESKWH, pt, DESKWH, FALSE);
        break;
    }

    return TRUE;
}


/*
 * issue form_alert(), with optional drive letter
 */
WORD fm_show(WORD string, WORD *pwd, WORD level)
{
    char *ad_alert;

    ad_alert = rs_str(string);
    if (pwd)
    {
        sprintf(alert_str, ad_alert, *pwd);
        ad_alert = alert_str;
    }

    return fm_alert(level, ad_alert);
}


/*
 * eralert() is called by the graphics critical alert handler
 * in gemdosif.S when a DOS error occurs.  it issues an alert
 * selected by the lookup tables ml_alrt[] & ml_pwlv[].
 *
 * input:   n   alert number (0-5), not checked
 *          d   drive number
 * returns: FALSE   user selected button 1 of the alert
 *                  (assumed to be Cancel)
 *          TRUE    user selected button 2 or 3 of the alert
 *                  (assumed to be Retry)
 */
WORD eralert(WORD n, WORD d)
{
    WORD    level;
    WORD    drive_let;
    WORD    *pwd;
    WORD    ret;

    drive_let = 'A' + d;

    level = LOBYTE(ml_pwlv[n]);
    pwd = HIBYTE(ml_pwlv[n]) ? &drive_let : NULL;

    fm_crit = TRUE;             /* the program is in the middle of a DOS call */
    ret = fm_show(ml_alrt[n], pwd, level);
    fm_crit = FALSE;
    if (ret == 1)
        return FALSE;

    /* retry requested, we'll be busy again */
    set_mouse_to_hourglass();   /* set mouse to hourglass */
    return TRUE;
}


WORD fm_error(WORD n)             /* n = dos error number */
{
    WORD    ret, string;

    if (n > 63)
        return FALSE;

    switch (n)
    {
    case 2:
    case 18:
    case 3:
        string = AL18ERR;
        break;
    case 4:
        string = AL04ERR;
        break;
    case 5:
        string = AL05ERR;
        break;
    case 15:
        string = AL15ERR;
        break;
    case 8:
    case 10:
    case 11:
        string = AL08ERR;
        break;
    default:
        string = ALXXERR;
        break;
    }

    ret = fm_show(string, ((string == ALXXERR) ? &n : 0), 1);

    return (ret != 1);
}
