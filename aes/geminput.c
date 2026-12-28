/*      GEMINPUT.C      1/28/84 - 09/12/85      Lee Jay Lorenzen        */
/*      merge High C vers. w. 2.2               8/21/87         mdf     */

/*
*       Copyright 1999, Caldera Thin Clients, Inc.
*                 2002-2024 The EmuTOS development team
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
#include "aesvars.h"
#include "obdefs.h"

#include "geminput.h"
#include "gemdosif.h"
#include "gemctrl.h"
#include "gemmnlib.h"
#include "gemaplib.h"
#include "geminit.h"
#include "gempd.h"
#include "gemmint.h"
#include "gemevlib.h"
#include "gemwmlib.h"
#include "gemasync.h"
#include "gemdisp.h"
#include "gemgsxif.h"
#include "rectfunc.h"
#include "gemfmlib.h"


#if CONF_WITH_EXTENDED_MOUSE
void wheel_change(WORD wheel_number, WORD wheel_amount);    /* called only from aes/gemdosif.S */
#endif
void b_click(WORD state);   /* called only from aes/gemdosif.S */
void b_delay(WORD amnt);    /* called only from aes/gemdosif.S */


#define MB_DOWN 0x01


GLOBAL WORD     button, xrat, yrat, kstate, mclick, mtrans;
GLOBAL WORD     pr_button, pr_xrat, pr_yrat, pr_mclick;
GLOBAL WORD     dn_xrat, dn_yrat;       /* where the button went down */
static BOOL     dn_known;
static AESPD    *dn_owner;              /* who has not been told yet, or NULL */

                                /*  when it's outside the control rectangle.      */

GLOBAL WORD     gl_bclick;      /* # of times into the desired button state */
GLOBAL WORD     gl_bdesired;    /* the current desired button state  */
GLOBAL WORD     gl_btrue;       /* the current true button state     */
/*
 * MiNT mode: a program that is busy when the button goes down does not wait for a double
 * click then, so nobody counted.  Under load that is most of the time.  So the second press
 * soon after the first one always is a double click, and is told as that; the first one has been
 * told as a single click already.
 */
static ULONG    b_ticks;                /* b_delay() counts them */
static ULONG    b_last;                 /* the last press, and which one of a double click it was */
static WORD     b_which, b_state;
static WORD     was_x, was_y;           /* and where */
/*
 * MiNT mode: the last click on a program that was not waiting for one.  mtrans remembers
 * the button for one call only, of whatever program calls first, so under load a click got lost.
 */
static AESPD    *late_pd;               /* whose click, or NULL */
static WORD     late_x, late_y, late_wh, late_clicks, late_state;
static ULONG    late_tick;
static BOOL     dn_waited;              /* the last press: somebody waited for it */
static AESPD    *pr_owner, *b_owner;    /* whose pr_button and button were */
#define LATE_MS     8000L               /* after that it is forgotten */
GLOBAL WORD     gl_bdely;       /* the current amount of time before the */
                                /*  button event is considered finished  */

#define ctrl (ws->ws_ctrl)          /* current control rectangle            */
BOOL gl_dragging;               /* the button is down for the control manager, not for a program */
static WORD     gl_bpend;       /* number of pending events desiring */
                                /*  more than a single click         */

/* Prototypes: */
static void post_mouse(AESPD *pd, WORD x, WORD y);


/*
 *  Routine to return TRUE if mouse is in a position that
 *  satisfies a particular mouse rectangle block
 */
UWORD in_mrect(MOBLK *pmo)
{
    return (pmo->m_out != inside(xrat, yrat, &pmo->m_gr));
}


/*
 *  Routine to check if the mouse is in part of the screen owned by
 *  the control manager.  If so, return -1; otherwise return 0 if it
 *  is over the desktop, or +1 if it is over the active window.
 */
static WORD chk_ctrl(WORD mx, WORD my)
{
    WORD    wh;

#if CONF_WITH_WORKSPACES
    /*
     * a window that floats above the active one: a click there tells its program,
     * unless somebody has the mouse for himself, with a popup or a dialog
     */
    if (!gl_ctmown && !ml_ocnt && wm_floating(mx, my))
        return -1;
#endif
    /* if inside ctrl rectangle, then owned by active process */
    if (inside(mx, my, &ctrl))
        return 1;

    /* if in menu bar, then owned by ctrl mgr */
    if (inside(mx, my, &gl_rmenu))
        return -1;

    /* if on any window beside the desktop, then ctrl mgr owns */
    wh = wm_find(mx, my);
    if (wh)
    {
        return -1;
    }
    else
        return 0;
}


/*
 * The button went down here.  It goes through the fork ring between the movements
 * of the mouse; bchange() comes later, when it is sure that it is no double click,
 * and the mouse may be somewhere else by then.
 */
void bplace(LONG fdata)
{
    was_x = dn_xrat;
    was_y = dn_yrat;
    dn_xrat = xrat;
    dn_yrat = yrat;
    dn_known = TRUE;
}


/*
 *  Button click code call that is from the button interrupt code
 *  with interrupts off
 */
void b_click(WORD state)
{
    /* ignore it unless it represents a change */
    if (state != gl_btrue)
    {
        /* see if we've already set up a wait */
        if (gl_bdely)
        {
            /* if the change is into the desired state, increment cnt */
            if (state == gl_bdesired)
            {
                gl_bclick++;
                gl_bdely += 3;
                b_which = 2;
            }
        }
        else
        {
            if (state && (fpcnt < NFORKS / 2))
                forkq(bplace, 0L);

            /*
             * if someone cares about multiple clicks and this is not
             * a null mouse then set up delay else just fork it
             */
            if (gl_mint && state)
            {
                b_which = ((b_which == 1) && (b_state == state) && (b_ticks - b_last <= gl_dclick)) ? 2 : 1;
                b_last = b_ticks;
                b_state = state;
            }
            if (gl_mint && state && (b_which == 2))
                forkq(bchange, MAKE_ULONG(state, 0x102));   /* that is known now: no need to wait */
            else if (gl_bpend && state)
            {
                /* start click cnt at 1, establish desired state and set wait flag */
                gl_bclick = 1;
                gl_bdesired = state;
                gl_bdely = gl_dclick;   /* button delay set in ev_dclick() */
            }
            else
                forkq(bchange, MAKE_ULONG(state, 1));
        }
        /* update true state of the mouse */
        gl_btrue = state;
    }
}


/*
 *  Button delay code that is called from the tick interrupt code
 *  with interrupts off
 */
void b_delay(WORD amnt)
{
    WORD forkq_calls;

    b_ticks += amnt;
    /* see if we have a delay for mouse click in progress */
    if (gl_bdely)
    {
        /* see if decrementing delay cnt causes delay to be over */
        gl_bdely -= amnt;
        if (gl_bdely < 0)
            gl_bdely = 0;
        if (!gl_bdely)
        {
            /*
             * to avoid a 'button stuck down' problem, we must make sure
             * that, if we are creating two button change FPDs, there is
             * sufficient room for both of them
             */
            forkq_calls = (gl_bdesired==gl_btrue) ? 1 : 2;
            if (fpcnt+forkq_calls <= NFORKS)
            {
                forkq(bchange, MAKE_ULONG(gl_bdesired, gl_bclick));
                if (forkq_calls == 2)
                    forkq(bchange, MAKE_ULONG(gl_btrue, 1));
            }
        }
    }
}


/*
 *  Set the current control rectangle which is the part of the screen
 *  owned by the active process.  Normally, the work area of the top window.
 */
void set_ctrl(GRECT *pt)
{
    rc_copy(pt, &ctrl);
}


/*
 *  Get the current control rectangle which is the part of the screen
 *  owned by the active process.  Normally, the work area of the top
 *  window, but sometimes the whole screen during form fill-in.
 */
void get_ctrl(GRECT *pt)
{
    rc_copy(&ctrl, pt);
}


/*
 *  Used by form_do to remember the current keyboard and mouse owners
 */
void get_mown(AESPD **pmown)
{
    *pmown = gl_mowner;
}


/*
 *  Used by control manager and form_do() to give the mouse or keyboard
 *  to another process.  The mouse should only be transferred with the
 *  buttons in an up state.
 */
void set_mown(AESPD *mp)
{
    gl_newown = (gl_mint && my_button) ? mp : NULL;
    if (!my_button)
    {
        /* change the owner */
        gl_cowner = gl_mowner = mp;

        /*
         * pretend mouse moved to get the right form showing and
         * get the mouse event posted correctly
         */
        post_mouse(gl_mowner, xrat, yrat);
        /* post a button event in case the new owner was waiting */
        post_button(gl_mowner, my_button, 1);
    }
}


/*
 *  eNQueue a character on a circular keyboard buffer
 */
static void nq(UWORD ch, CQUEUE *qptr)
{
    if (qptr->c_cnt < KBD_SIZE)
    {
        qptr->c_buff[qptr->c_rear++] = ch;
        if ((qptr->c_rear) == KBD_SIZE)
            qptr->c_rear = 0;
        qptr->c_cnt++;
    }
}


/*
 *  DeQueue a character from a circular keyboard buffer
 */
UWORD dq(CQUEUE *qptr)
{
    WORD q2;

    qptr->c_cnt--;
    q2 = qptr->c_front++;
    if ((qptr->c_front) == KBD_SIZE)
        qptr->c_front = 0;

    return qptr->c_buff[q2];
}


/*
 *  Flush the characters from a circular keyboard buffer
 */
void fq(void)
{
    while (rlr->p_cda->c_q.c_cnt)
        dq(&rlr->p_cda->c_q);
}


void evremove(EVB *e, UWORD ret)
{
    e->e_pred->e_link = e->e_link;
    if (e->e_link)
        e->e_link->e_pred = e->e_pred;
    azombie(e, ret);
}


void kchange(LONG fdata)
{
    UWORD ch = HIWORD(fdata);
    WORD kstat = LOWORD(fdata);

    AESPD *p = gl_mowner;

    kstate = kstat;
    /*
     * MiNT mode: when the mouse goes over the menu bar, it belongs to the
     * control manager.  That may have to wait until the screen is free, and
     * would eat all that is typed until then.
     */
    if (gl_mint && (p == ctl_pd) && !gl_ctmown && gl_cowner)
        p = gl_cowner;
    if (ch)
        post_keybd(p->p_cda, ch);
}


void post_keybd(CDA *c, UWORD ch)
{
    EVB *e;

    /* if someone is waiting, wake him up */
    if ((e = c->c_iiowait) != 0)
        evremove(e, ch);
    else    /* no one is waiting, just toss it in the buffer */
        nq(ch, &c->c_q);
}


/*
 *  Return ptr to AESPD that owns the mouse, based on position.  Called
 *  when button initially goes down, or when the mouse is moved with
 *  the mouse button down.
 */
AESPD *chkown(void)
{
    WORD val, wh;

    val = chk_ctrl(xrat, yrat);
    if (val == 1)
        return gl_cowner;

    /* WF_BEVENT: the owner of the window gets the click, though it is not active */
    if ((val == -1) && gl_mint)
    {
        wh = wm_find(xrat, yrat);
        if ((wh > 0) && ((gl_win[wh].w_flags & (VF_BEVENT | VF_ICON)) == VF_BEVENT)
         && inside(xrat, yrat, &gl_win[wh].w_work))
            return gl_win[wh].w_owner;
    }

    return (val == -1) ? ctl_pd : gl_win[0].w_owner;
}


/*
 * Does this program wait for the button in this state?
 */
static BOOL waits_button(AESPD *pd, WORD state)
{
    EVB *e;

    for (e = pd->p_cda->c_bsleep; e; e = e->e_link)
        if (downorup(state, e->e_parm))
            return TRUE;

    return FALSE;
}


static void button_at(LONG fdata)
{
    WORD new = HIWORD(fdata);
    WORD clicks = LOWORD(fdata);
    WORD i;
    BOOL owned;
    static BOOL early;      /* until the button comes up */
    AESPD *p;

#if CONF_WITH_WORKSPACES
    /*
     * The gadget for the next workspace is looked at here, before anybody gets
     * the click: it works while a program has the screen locked for a long
     * time, and while a dialog is open.
     */
    if (ws_button(new))
        return;
#endif

    /*
     * MiNT mode: the menu manager still has the mouse, but only because nobody has told
     * it yet that that is not in the bar any more
     */
    owned = gl_ctmown;
    if (owned && gl_mint && mn_onlybar && new && !button && !inside(xrat, yrat, &gl_rmenu))
        early = TRUE;
    if (early)
        owned = FALSE;
    if (!new)
        early = FALSE;

    /* see if this button event causes an ownership change to or from ctrlmgr */
    if (!owned && (new == MB_DOWN) && (button == 0))
    {
        if (gl_ndlg && !fm_modal())
            gl_mowner = fm_click(xrat, yrat);
        else
            gl_mowner = chkown();
    }

    mtrans++;
    pr_button = button;
    pr_mclick = mclick;
    pr_xrat = xrat;
    pr_yrat = yrat;
    pr_owner = b_owner;
    b_owner = gl_mowner;
    button = new;
    mclick = clicks;
    dn_waited = owned || waits_button(gl_mowner, button);
    post_button(gl_mowner, button, clicks);

    /* the owner of a WF_BEVENT window has had its click: back to the active one */
    if (gl_mint && !owned && !button && pr_button && (gl_mowner != ctl_pd)
     && (gl_mowner != gl_win[0].w_owner))
        gl_mowner = gl_cowner;

    /* MiNT mode: a click on the desktop changes the menu bar (hctl_desktop()) */
    if (gl_mint && !owned && (new == MB_DOWN) && !pr_button
     && (gl_mowner == gl_win[0].w_owner) && (gl_mowner != gl_mnppd)
     && !fm_waits(gl_mowner)
     && (chk_ctrl(xrat, yrat) == 0))
        post_button(ctl_pd, button, clicks);

    /*
     * MiNT mode: tell the others who wait for the button to come up, too.
     * A program may call graf_rubbox() etc. for a click when the button is
     * down again already, in a window of another program: it would never
     * get to know, and keep the screen locked.  (Had it asked now, abutton()
     * would have told it.)
     */
    if (gl_mint && !button)
    {
        for (i = 0; i < totpds; i++)
        {
            p = pd_index(i);
            if ((p != gl_mowner) && p->p_cda->c_bsleep)
                post_button(p, button, 1);
        }
        if (gl_newown && !gl_ctmown)
            set_mown(gl_newown);
    }
}


/*
 * the button has changed.  A click belongs to whatever was below the mouse at
 * that time, not to what is there now
 */
void bchange(LONG fdata)
{
    WORD x = xrat, y = yrat;

    if (!HIWORD(fdata) || !gl_mint)
    {
        button_at(fdata);
        return;
    }
    if (LOWORD(fdata) == 0x102)     /* the second press soon after another: at the same place? */
        fdata = MAKE_ULONG(HIWORD(fdata), (dn_known && ((dn_xrat - was_x > 4) || (was_x - dn_xrat > 4)
                                                     || (dn_yrat - was_y > 4) || (was_y - dn_yrat > 4))) ? 1 : 2);
    if (!dn_known)              /* played by appl_tplay() */
    {
        dn_xrat = x;
        dn_yrat = y;
    }
    dn_known = FALSE;
    xrat = dn_xrat;
    yrat = dn_yrat;
    late_pd = NULL;
    dn_waited = TRUE;
    button_at(fdata);
    dn_owner = gl_mowner;
    if (!dn_waited && gl_mowner && (gl_mowner != ctl_pd))
    {
        late_pd = gl_mowner;
        late_x = xrat;
        late_y = yrat;
        late_wh = wm_find(xrat, yrat);
        late_clicks = LOWORD(fdata);
        late_state = HIWORD(fdata);
        late_tick = b_ticks;
    }
    xrat = x;
    yrat = y;
}


/*
 * A program asks for a click: is there one from the time when it was busy?  Only when
 * the same window is still there, so that no click gets to something that was not seen yet.
 */
WORD late_click(LONG buparm, WORD rets[])
{
    WORD val = (buparm >> 8) & buparm & 0x00ff;

    if (!late_pd || (late_pd != rlr) || !ws_shown() || gl_dragging)
        return 0;
    if (((ULONG)(b_ticks - late_tick) * gl_ticktime > LATE_MS) || (wm_find(late_x, late_y) != late_wh))
    {
        late_pd = NULL;
        return 0;
    }
    if (((val != 0) == ((buparm & 0xff000000L) != 0)) || !downorup(late_state, buparm))
        return 0;
    late_pd = NULL;
    if (dn_owner == rlr)
        dn_owner = NULL;
    rets[0] = late_x;
    rets[1] = late_y;

    return late_clicks;
}


/*
 * mtrans: the button went down and up again before anybody asked.  In MiNT mode, may
 * this program have that?  The next one who asks may be the control manager, which
 * would take a click in a popup for one on the window that was below it.
 */
BOOL quick_click(void)
{
    return (mtrans > 1) && (!gl_mint || (pr_owner == rlr));
}


/*
 * This program has got a click: there must not be the same one later
 */
void late_taken(LONG buparm)
{
    WORD val = (buparm >> 8) & buparm & 0x00ff;

    if ((late_pd == rlr) && ((val != 0) != ((buparm & 0xff000000L) != 0)))
        late_pd = NULL;
}


/*
 * This program's own dialog: an older click is not for that, and not for later
 */
void late_forget(void)
{
    if (late_pd == rlr)
        late_pd = NULL;
}


/*
 * A program gets a click: tell it, once, where that was, not where the mouse is now.
 * It would look there for its window, and find one of another program.
 */
void click_place(LONG buparm, WORD rets[])
{
    WORD val = (buparm >> 8) & buparm & 0x00ff;

    if ((dn_owner != rlr) || !ws_shown())
        return;
    if ((val != 0) == ((buparm & 0xff000000L) != 0))    /* it waits for the button to come up */
        return;
    dn_owner = NULL;
    rets[0] = dn_xrat;
    rets[1] = dn_yrat;
}


WORD downorup(WORD new, LONG buparm)
{
    WORD flag, mask, val;

    flag = (buparm >> 24) & 0x00ffL;
    mask = (buparm >> 8) & 0x00ffL;
    val = (buparm) & 0x00ffL;

    return (((mask & (val^new)) == 0) != flag);
}


void mchange(LONG fdata)
{
    WORD rx = HIWORD(fdata);
    WORD ry = LOWORD(fdata);

    /* zero out button wait if mouse moves more than a little */
    if (gl_bdely &&
        ((xrat-rx > 2) || (xrat-rx < -2) || (yrat-ry > 2) || (yrat-ry < -2)) )
        b_delay(gl_bdely );

    /* xrat, yrat hold true */
    xrat = rx;
    yrat = ry;

    /*
     * if we are running because of appl_tplay(), then we need to draw
     * the cursor ourselves
     */
    if (gl_play)
    {
        drawrat(rx, ry);
        gsx_setmousexy(rx, ry);     /* synchronise VDI cursor */
    }

    /*
     * give mouse to screen handler when not button down and
     * there is an active menu and it will satisfy his event
     */
    if ( (gl_mowner != ctl_pd) && (button == 0) && gl_mntree && (in_mrect(&gl_ctwait)) )
        gl_mowner = ctl_pd;
    post_mouse(gl_mowner, xrat, yrat);
}


#if CONF_WITH_EXTENDED_MOUSE
void wheel_change(WORD wheel_number, WORD wheel_amount)
{
    WORD wh;
    WORD type;

    /* Ignore the wheel messages if the menu is active */
    if (gl_mowner == ctl_pd)
        return;

    if (wheel_amount > 0)
        type = WA_DNLINE;
    else if (wheel_amount < 0)
        type = WA_UPLINE;
    else
        return;

    /* We have a problem here.
     * This function is called by forker(), where rlr is set to -1.
     * As a result, we can't call ap_sendmsg() which internally calls iasync().
     * Uncomment the following code when some solution has been found.
     */
/*
    assert(rlr != (AESPD *)-1);
    wh = wm_find(xrat, yrat);
    ap_sendmsg(appl_msg, WM_ARROWED, gl_win[wh].w_owner, wh, type, 0, 0, 0);
*/
    UNUSED(wh);
    UNUSED(type);
}
#endif


static WORD inorout(EVB *e, WORD rx, WORD ry)
{
    MOBLK   mo;

    /* in or out of specified rectangle */
    mo.m_out = ((e->e_flag & EVMOUT) != 0);
    mo.m_gr.g_x = HIWORD(e->e_parm);
    mo.m_gr.g_y = LOWORD(e->e_parm);
    mo.m_gr.g_w = HIWORD(e->e_return);
    mo.m_gr.g_h = LOWORD(e->e_return);

    return (mo.m_out != inside(rx, ry, &mo.m_gr));
}


/*
 *  Routine to walk the list of mouse events and remove
 *  the ones that are satisfied
 */
static void post_mouse(AESPD *pd, WORD x, WORD y)
{
    EVB     *e1, *e;

    for (e = pd->p_cda->c_msleep; e; e = e1)
    {
        e1 = e->e_link;
        if (inorout(e, x, y))
            evremove(e, 0);
    }
}


/*
 *  Routine to walk the list of button events and remove
 *  the ones that are satisfied
 */
void post_button(AESPD *pd, WORD new, WORD numclicks)
{
    EVB     *e1, *e;
    UWORD   clicks;

    for (e = pd->p_cda->c_bsleep; e; e = e1)
    {
        e1 = e->e_link;
        if (downorup(new, e->e_parm))
        {
            /*
             * decrement counting semaphore if one of the multi-click
             * guys was satisfied
             */
            clicks = LOBYTE((HIWORD(e->e_parm)));
            if (clicks > 1)
                gl_bpend--;
            evremove(e, (numclicks > clicks) ? clicks : numclicks);
        }
    }
}


void akbin(EVB *e)
{
    /* see if already satisfied */
    if (rlr->p_cda->c_q.c_cnt)
        azombie(e, dq(&rlr->p_cda->c_q));
    else                    /* time to zzzzz... */
        evinsert(e, &rlr->p_cda->c_iiowait);
}


void adelay(EVB *e, LONG c)
{
    EVB *p, *q;

    if (c == 0L)
        c = 1L;

    disable_interrupts();
    if (CMP_TICK)
    {
        /*
         * if already counting down, then reset CMP_TICK to the lower
         * number, but let NUM_TICK grow from its accumulated value
         */
        if (c <= CMP_TICK)
            CMP_TICK = c;
    }
    else
    {
        /*
         * if we aren't currently counting down for someone else,
         * then start ticking
         */
        CMP_TICK = c;
        NUM_TICK = 0L;      /* start NUM_TICK out at zero */
    }

    e->e_flag |= EVDELAY;
    q = FAKE_EVB(&dlr);
    for (p = dlr; p; p = (q = p) -> e_link)
    {
        if (c <= p->e_parm)
            break;
        c -= p->e_parm;
    }
    e->e_pred = q;
    q->e_link = e;
    e->e_parm = c;
    e->e_link = p;
    if (p)
    {
        c = p->e_parm - c;
        p->e_pred = e;
        p->e_parm = c;
    }
    enable_interrupts();
}

/*
 * The button is down: for another program, or in a menu?  Who asks just then would get that
 * click as well: a terminal came to the front when somebody chose from a popup above it.
 * When a window is brought to the front (the control manager has the button) its program may
 * still ask, as it always could; so may the one who has locked the mouse.
 */
static BOOL others_press(void)
{
    if (ml_ocnt && (wind_spb.sy_owner == rlr))
        return FALSE;

    return gl_ctmown || (gl_mowner != ctl_pd);
}




void abutton(EVB *e, LONG p)
{
    WORD bclicks;

    /*
     * a dialog that does not hold the screen: the button is down somewhere else.
     * Or its window is just being dragged, or the click is another program's
     */
    if (gl_mint && my_button && (rlr != ctl_pd)
     && (gl_dragging || ((rlr != gl_mowner) && (fm_waits(rlr) || others_press()))))
    {
        e->e_parm = p;
        if (LOBYTE(HIWORD(p)) > 1)
            gl_bpend++;
        evinsert(e, &rlr->p_cda->c_bsleep);
        return;
    }

    if (downorup(my_button, p))
    {
        azombie(e, 1);      /* 'nuff said */
    }
    else
    {
        /*
         * increment counting semaphore to show someone cares
         * about multiple clicks
         */
        bclicks = LOBYTE(HIWORD(p));
        if (bclicks > 1)
            gl_bpend++;
        e->e_parm = p;
        evinsert(e, &rlr->p_cda->c_bsleep);
    }
}


/*
 *  A button event is cancelled (another event came first): if it was for
 *  more than one click, there is one less who cares.  Otherwise b_click()
 *  would for ever hold back each click to see if there is a second one.
 */
void cancel_button(LONG p)
{
    WORD bclicks = LOBYTE(HIWORD(p));

    if ((bclicks > 1) && (gl_bpend > 0))
        gl_bpend--;
}


void amouse(EVB *e, LONG pmo)
{
    MOBLK   mob;

    mob = *(MOBLK *)pmo;

    /*
     * if already in (or out) of rectangle, signal immediately; not in a workspace that
     * is not shown: the mouse is not there.  Its screen manager would open a menu
     * and have the screen for ever.  ws_show() calls mchange() when it is shown.
     */
    if (ws_shown() && in_mrect(&mob))
        azombie(e, 0);
    else
    {
        if (mob.m_out)
            e->e_flag |= EVMOUT;
        else
            e->e_flag &= ~EVMOUT;
        e->e_parm = MAKE_ULONG(mob.m_gr.g_x, mob.m_gr.g_y);
        e->e_return = MAKE_ULONG(mob.m_gr.g_w, mob.m_gr.g_h);
        evinsert(e, &rlr->p_cda->c_msleep );
    }
}
