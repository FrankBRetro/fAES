/*      GEMCTRL.C       5/14/84 - 08/22/85      Lee Jay Lorenzen        */
/*      GEM 2.0         11/06/85                Lowell Webster          */
/*      merge High C vers. w. 2.2 & 3.0         8/19/87         mdf     */
/*      fix menu bar hang                       11/16/87        mdf     */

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
#include "struct.h"
#include "aesdefs.h"
#include "aesext.h"
#include "aesvars.h"
#include "obdefs.h"

#include "geminput.h"
#include "gemevlib.h"
#include "gemwmlib.h"
#include "gemmnlib.h"
#include "gemlayer.h"
#include "geminit.h"
#include "gemgsxif.h"
#include "gemgrlib.h"
#include "gemoblib.h"
#include "gemobjop.h"
#include "gemasm.h"
#include "rectfunc.h"
#include "gemctrl.h"
#include "gemqueue.h"
#include "string.h"
#include "gemmint.h"
#include "gemfmlib.h"


#define THEDESK 3       /* MUST be the same value as DESKMENU in desk/desk_rsc.h */


/*
 * Global variables
 */
                        /*  to be entered or exited by ctrl mgr */


/*
 * Local variables
 */

/*
 * array used to convert from window object # to window message code
 *
 * the first entry maps to the up arrow object
 */
static const WORD gl_wa[] =
{
        WA_UPLINE,      /* W_UPARROW */
        WA_DNLINE,      /* W_DNARROW */
        WA_UPPAGE,      /* W_VSLIDE */
        WA_DNPAGE,      /* W_VELEV */
        0x0,            /* W_HBAR */
        WA_LFLINE,      /* W_LFARROW */
        WA_RTLINE,      /* W_RTARROW */
        WA_LFPAGE,      /* W_HSLIDE */
        WA_RTPAGE       /* W_HELEV */
};


/*
 * Let the others run while the mouse button is down
 *
 * In MiNT mode the applications are other MiNT processes, which can only
 * run when this one waits: dsptch() alone would come straight back, and
 * with a scroll arrow held down the application would never get to scroll.
 */
static void ct_wait(void)
{
    if (gl_mint)
        ev_timer(10L);
    else
        dsptch();
}


/*
 * Send message and wait for the mouse button to come up
 */
void ct_msgup(WORD message, AESPD *owner, WORD wh, WORD m1, WORD m2, WORD m3, WORD m4)
{
    if (message)
    {
        if (message == WM_MOVED)
            wm_asked(wh, m1, m2);
        ap_sendmsg(appl_msg, message, owner, wh, m1, m2, m3, m4);
    }

#if CONF_WITH_PCGEM
    /*
     * if close on a hotclose window, return immediately
     */
    if ((message == WM_CLOSED) && (gl_win[wh].w_kind & HOTCLOSE))
    {
        button = 0;     /* we fake button up, otherwise a slow click will */
        return;         /*  cause us to stay in ctlmgr(), eating keys     */
    }
#endif

    /*
     * otherwise, wait for the button to come up.  MiNT mode: the press that has chosen
     * something in a menu is not a click for the program, too
     */
    if (gl_mint && ((message == MN_SELECTED) || (message == AC_OPEN)))
        gl_dragging = TRUE;
    while(button & 0x0001)
        ct_wait();
    if ((message == MN_SELECTED) || (message == AC_OPEN))
        gl_dragging = FALSE;
}


/*
 * handle WM_ARROWED message
 *
 * this function sends WM_ARROWED messages continuously whilst the left
 * button is held down.
 */
static void handle_arrow_msg(WORD w_handle, WORD gadget)
{
    WINDOW *pwin = &gl_win[w_handle];
    AESPD *p = pwin->w_owner;
    WORD action;

    wm_update(END_UPDATE);      /* give up the screen */

    action = gl_wa[gadget - W_UPARROW];

    do
    {
        if (p->p_stat & WAITIN) /* send message now if he's waiting */
        {
            ap_sendmsg(appl_msg, WM_ARROWED, p, w_handle, action, 0, 0, 0);
        }
        else                    /* else make it the next to be processed */
        {
            if (p->p_msg.action < 0)    /* (if no pending message) */
            {
                p->p_msg.action = action;
                p->p_msg.wh = w_handle;
            }
        }
        ct_wait();
    } while(button & 0x0001);

    wm_update(BEG_UPDATE);      /* take back the screen */
}


/*
 * perform window untopping: send WM_UNTOPPED message to window owner,
 * wait for button up, then dispatch any waiting gem processes
 */
static void perform_untop(WORD wh)
{
    WORD i;

    if (wh == NIL)          /* no window is active */
        return;

    /* send msg, wait for button up */
    ct_msgup(WM_UNTOPPED, gl_win[wh].w_owner, wh, 0, 0, 0, 0);

    for (i = 0; i < num_accs; i++)
        dsptch();
}


/*
 * A click on an iconified window: if it is dragged it moves, else it is opened
 * again.
 */
static void hctl_icon(WORD wh)
{
    WINDOW *pwin = &gl_win[wh];
    GRECT f, t;
    WORD ox, oy;

    w_getsize(WS_CURR, wh, &t);
    ox = t.g_x;
    oy = t.g_y;
    r_set(&f, 0, gl_hbox, gl_rscreen.g_w + t.g_w - gl_wbox - 6, MAX_COORDINATE);
    gr_grab(NIL);
    gr_dragbox(t.g_w, t.g_h, ox, oy, &f, &t.g_x, &t.g_y);

    ox -= t.g_x;
    oy -= t.g_y;
    if ((ox > 3) || (ox < -3) || (oy > 3) || (oy < -3))
    {
        if (pwin->w_flags & VF_AUTOICON)
            wm_iconmove(wh, &t);
        else
            ct_msgup(WM_MOVED, pwin->w_owner, wh, t.g_x, t.g_y, t.g_w, t.g_h);
        return;
    }

    if (pwin->w_flags & VF_AUTOICON)
    {
        wm_uniconify(wh, NULL);
    }
    else
        ct_msgup(WM_UNICONIFY, pwin->w_owner, wh, pwin->w_norm.g_x, pwin->w_norm.g_y,
                 pwin->w_norm.g_w, pwin->w_norm.g_h);
}


/* is this the second click at the same place? */
static BOOL twice(WORD wh, WORD obj)
{
    static ULONG last;
    static WORD last_wh, last_obj;
    ULONG now = (ULONG)*(volatile LONG *)0x4baL;
    BOOL ret = (wh == last_wh) && (obj == last_obj)
                && (now - last <= (ULONG)gl_dclick * gl_ticktime / 5 + 40);

    last = ret ? 0 : now;
    last_wh = wh;
    last_obj = obj;

    return ret;
}


#if CONF_WITH_WORKSPACES
/*
 * SpriNTtoMac: not an outline but the window itself goes with the mouse.  It costs its
 * program nothing, and all of them go on working.
 */
static void drag_window(WORD wh, WORD w, WORD h, GRECT *limits, WORD *px, WORD *py)
{
    WORD offx = dn_xrat - *px, offy = dn_yrat - *py;
    BOOL down;
    GRECT t;

    r_set(&t, *px, *py, w, h);
    /* the programs see no button that is down: the mouse can be over the contents for a
     * moment, before the window has followed it, and they would take that for a click */
    gl_dragging = TRUE;
    do
    {
        down = button & 0x0001;         /* it may be up already: then where it came up */
        t.g_x = (down ? xrat : pr_xrat) - offx;
        t.g_y = (down ? yrat : pr_yrat) - offy;
        rc_constrain(limits, &t);
        wm_snap(wh, &t);
        lay_move(wh, t.g_x, t.g_y, FALSE);
        if (down)
            ct_wait();
    } while (down);
    gl_dragging = FALSE;
    lay_move(wh, t.g_x, t.g_y, TRUE);
    *px = t.g_x;
    *py = t.g_y;
}


/*
 * The same for a slider: its program is told all the time where it is, whenever it has
 * done what it was told before, and moves the slider itself with wind_set().  Returns
 * the last value if it still has to be told, else -1.
 */
static WORD drag_slider(WORD wh, WORD slider, WORD message)
{
    AESPD *owner = gl_win[wh].w_owner;
    BOOL isvert = (message == WM_VSLID), adjust, down;
    WORD offx, offy, value, told, shown;
    GRECT c, t;

    adjust = gr_slidewhere(gl_awind, slider - 1, slider, &c, &t);
    offx = dn_xrat - t.g_x;
    offy = dn_yrat - t.g_y;
    told = shown = gr_slidevalue(&c, &t, adjust, isvert);
    wm_hold(wh, isvert, shown);

    gl_dragging = TRUE;                 /* the programs see no button that is down */
    wm_update(END_UPDATE);              /* as for the arrows: give up the screen */
    do
    {
        down = button & 0x0001;
        t.g_x = (down ? xrat : pr_xrat) - offx;
        t.g_y = (down ? yrat : pr_yrat) - offy;
        rc_constrain(&c, &t);
        value = gr_slidevalue(&c, &t, adjust, isvert);
        if (!(gl_win[wh].w_flags & VF_ISOPEN) || (gl_win[wh].w_owner != owner))
        {
            value = told;               /* it has gone */
            break;
        }
        if (value != shown)
        {
            wm_hold(wh, isvert, value);
            shown = value;
        }
        /* one at a time; it may be busy, or work in the background and never wait */
        if ((value != told) && ((owner->p_stat & WAITIN) || !owner->p_qindex))
        {
            ap_sendmsg(appl_msg, message, owner, wh, value, 0, 0, 0);
            told = value;
        }
        if (down)
            ct_wait();
    } while (down);
    gl_dragging = FALSE;
    wm_letgo(wh, isvert);
    wm_update(BEG_UPDATE);

    return (value == told) ? -1 : value;
}


/*
 * And for a window that is not a layer, or that gets another size: its program is told
 * all the time, and moves or sizes it itself: for each step the AES copies what it can
 * and only what comes into sight is drawn.  Returns FALSE if the last one has been told.
 */
static BOOL drag_told(WORD wh, WORD message, GRECT *limits, WORD wmin, WORD hmin, GRECT *pt)
{
    AESPD *owner = gl_win[wh].w_owner;
    BOOL moves = (message == WM_MOVED), down;
    WORD offx = dn_xrat - (moves ? pt->g_x : pt->g_x + pt->g_w), offy = dn_yrat - (moves ? pt->g_y : pt->g_y + pt->g_h);
    WORD x, y;
    GRECT told = *pt;

    gl_dragging = TRUE;                 /* the programs see no button that is down */
    wm_update(END_UPDATE);              /* as for the arrows: give up the screen */
    do
    {
        down = button & 0x0001;
        x = (down ? xrat : pr_xrat) - offx;
        y = (down ? yrat : pr_yrat) - offy;
        if (moves)
        {
            pt->g_x = x;
            pt->g_y = y;
            rc_constrain(limits, pt);
            wm_snap(wh, pt);
        }
        else
        {
            pt->g_w = x - pt->g_x;
            pt->g_h = y - pt->g_y;
            if (pt->g_w < wmin)
                pt->g_w = wmin;
            if (pt->g_h < hmin)
                pt->g_h = hmin;
        }
        if (!(gl_win[wh].w_flags & VF_ISOPEN) || (gl_win[wh].w_owner != owner))
        {
            *pt = told;                 /* it has gone */
            break;
        }
        if (!rc_equal(pt, &told) && ((owner->p_stat & WAITIN) || !owner->p_qindex))
        {
            if (moves)
                wm_asked(wh, pt->g_x, pt->g_y);
            ap_sendmsg(appl_msg, message, owner, wh, pt->g_x, pt->g_y, pt->g_w, pt->g_h);
            told = *pt;
        }
        if (down)
            ct_wait();
    } while (down);
    gl_dragging = FALSE;
    if (moves)
        wm_border(wh);                  /* its patterns have been copied, a little beside those around */
    wm_update(BEG_UPDATE);

    return !rc_equal(pt, &told);
}
#endif

/* a gadget of a window is pressed, or not any more: it is drawn there, and a theme is told */
static void show_gadget(WORD wh, WORD gadget, WORD state)
{
    WORD aim = lay_aim(wh);

    ob_change(gl_awind, gadget, state, TRUE);
    lay_aim(aim);
#if CONF_WITH_WORKSPACES
    wm_press(wh, (state & SELECTED) ? gadget : 0);
#endif
}


/* as gr_watchbox() */
static BOOL watch_gadget(WORD wh, WORD gadget, WORD selected, WORD normal)
{
    BOOL out = FALSE;
    GRECT t;

    gsx_sclip(&gl_rscreen);
    ob_actxywh(gl_awind, gadget, &t);
    do
    {
        show_gadget(wh, gadget, out ? normal : selected);
        out = !out;
    } while (gr_stilldn(out, t.g_x, t.g_y, t.g_w, t.g_h));

    return out;
}


static void hctl_window(WORD w_handle, WORD mx, WORD my)
{
    GRECT   t, f;
    WINDOW  *pwin = &gl_win[w_handle];
    WORD    x, y, w, h;
    WORD    wm, hm;
    WORD    elev_x, elev_y;
    WORD    kind;
    WORD    cpt, message;
    WORD    gadget, normal, selected;
    BOOL    told = FALSE;       /* the program knows it already */
    BOOL    alone = FALSE;
#if CONF_WITH_3D_OBJECTS
    BOOL    opaque = FALSE;
#endif
#if !CONF_WITH_3D_OBJECTS
    BOOL    need_normal = FALSE;
#endif

    if (pwin->w_flags & VF_ICON)
    {
        hctl_icon(w_handle);
        return;
    }

    if (fm_waits(pwin->w_owner))        /* its dialog comes first */
    {
        fm_front(pwin->w_owner, TRUE);
        while (button & 0x0001)
            ct_wait();
        return;
    }

    /* AES 4.1: with a shift key, put it below the others */
    if (gl_mint && (kstate & (K_RSHIFT | K_LSHIFT)))
    {
        wm_depth(w_handle);
        while (button & 0x0001)
            ct_wait();
        return;
    }

#if CONF_WITH_WORKSPACES
    /* the Amiga's gadget to the back does that with any window */
    if (gl_mint && (w_handle != gl_wtop) && wm_twodepths(w_handle))
    {
        w_bldactive(w_handle);
        if (ob_find(gl_awind, W_BOX, MAX_DEPTH, mx, my) == W_BOTTOMER)
        {
            ob_actxywh(gl_awind, W_BOTTOMER, &f);
            if (mx < f.g_x + f.g_w / 2)
            {
                wm_depth(w_handle);
                while (button & 0x0001)
                    ct_wait();
                return;
            }
        }
    }
#endif

    if (w_handle != gl_wtop)
    {
        if (!gl_mint)       /* else its owner is told when it happens */
            perform_untop(gl_wtop);
        /*
         * went down on inactive window so tell owner to bring it to top
         */
#if CONF_WITH_WORKSPACES
        /*
         * One that floats is never the active one: its program moves it while the button is
         * down, and we must not wait for that with the screen locked
         */
        if (gl_layers && (pwin->w_tab[0] & 8))
        {
            ap_sendmsg(appl_msg, WM_TOPPED, pwin->w_owner, w_handle, 0, 0, 0, 0);
            return;
        }
#endif
        ct_msgup(WM_TOPPED, pwin->w_owner, w_handle, 0, 0, 0, 0);
        return;
    }

    if (gl_mint && (pwin->w_owner != gl_mnppd))
        mn_followtop();
    message = 0;

    /*
     * went down on active window so handle control points
     */
    w_bldactive(w_handle);
    gadget = cpt = ob_find(gl_awind, W_BOX, MAX_DEPTH, mx, my);
#if CONF_WITH_3D_OBJECTS
    normal = gl_awind[gadget].ob_state & ~SELECTED;
    selected = normal | SELECTED;
#else
    normal = NORMAL;
    selected = SELECTED;
#endif
    w_getsize(WS_CURR, w_handle, &t);
    r_get(&t, &x, &y, &w, &h);
    kind = pwin->w_kind;

#if CONF_WITH_3D_OBJECTS
    /* since we animate gadgets, we must set clipping here */
    ob_actxywh(gl_awind, gadget, &f);
    gsx_sclip(&f);
#endif

    switch(cpt)
    {
    case W_CLOSER:
#if CONF_WITH_PCGEM
        if (kind & HOTCLOSE)
        {
            message = WM_CLOSED;
            break;
        }
        FALLTHROUGH;
#endif
    case W_FULLER:
        if (watch_gadget(w_handle, gadget, selected, normal))
        {
            message = (cpt == W_CLOSER) ? WM_CLOSED : WM_FULLED;
#if !CONF_WITH_3D_OBJECTS
            need_normal = TRUE;
#endif
        }
        break;
    case W_BOTTOMER:
    case W_SMALLER:
#if CONF_WITH_WORKSPACES
        if ((cpt == W_BOTTOMER) && wm_twodepths(w_handle))
        {
            OBJECT *ob = &gl_awind[W_BOTTOMER];

            /* only the one that was meant */
            opaque = mx >= f.g_x + f.g_w / 2;
            if (opaque)
                ob->ob_x += ob->ob_width / 2 + 1;
            ob->ob_width = ob->ob_width / 2 - 2;
            ob_actxywh(gl_awind, gadget, &f);
            gsx_sclip(&f);
        }
#endif
        if (!watch_gadget(w_handle, gadget, selected, normal))
            break;
        show_gadget(w_handle, gadget, normal);
#if CONF_WITH_WORKSPACES
        if ((cpt == W_BOTTOMER) && (kstate & K_CTRL) && wm_noicon(w_handle))
        {
            cpt = W_SMALLER;
            alone = TRUE;               /* Control is for all of them elsewhere */
        }
        if ((cpt == W_BOTTOMER) && opaque)
            return;                     /* it is in front already */
#endif
        if (cpt == W_BOTTOMER)
            wm_depth(w_handle);
        else if (kind & SMALLER)        /* the program does it itself */
        {
            wm_iconplace(&t);
            ct_msgup(((kstate & K_CTRL) && !alone) ? WM_ALLICONIFY : WM_ICONIFY, pwin->w_owner,
                     w_handle, t.g_x, t.g_y, t.g_w, t.g_h);
        }
        else
        {
            t.g_w = 0;
            wm_iconify(w_handle, &t, TRUE);
        }
        return;
#if CONF_WITH_WORKSPACES
    case W_BOX:                         /* some themes: by its frame, too */
        if (!wm_hasedge(w_handle))
            break;
        gadget = cpt = W_NAME;
        FALLTHROUGH;
#endif
    case W_NAME:
        if (kind & MOVER)
        {
#if CONF_WITH_3D_OBJECTS
#if CONF_WITH_WORKSPACES
            if (gl_mint && gl_setting[gl_layers ? AIS_OPAQUE : AIS_SOLID])
                opaque = TRUE;          /* it would be drawn where it was */
            else
#endif
            show_gadget(w_handle, gadget, selected);
            /* prevent the mover gadget from being moved completely offscreen */
            r_set(&f, 0, gl_hbox, gl_rscreen.g_w+w-gl_wbox-6-2*ADJ3DSTD, MAX_COORDINATE);
#else
            /* prevent the mover gadget from being moved completely offscreen */
            r_set(&f, 0, gl_hbox, gl_rscreen.g_w+w-gl_wbox-6, MAX_COORDINATE);
#endif
            wm = x;
            hm = y;
#if CONF_WITH_WORKSPACES
            if (gl_layers && gl_setting[AIS_OPAQUE])
                drag_window(w_handle, w, h, &f, &x, &y);
            else if (gl_mint && gl_setting[AIS_SOLID] && !gl_layers)
            {
                r_set(&t, x, y, w, h);
                told = !drag_told(w_handle, WM_MOVED, &f, 0, 0, &t);
                x = t.g_x;
                y = t.g_y;
            }
            else
#endif
            {
                gr_grab(w_handle);
                gr_dragbox(w, h, x, y, &f, &x, &y);
            }
            message = WM_MOVED;
            if (gl_mint && (x == wm) && (y == hm))      /* it has not */
            {
                message = 0;
                if (twice(w_handle, W_NAME) && (kind & FULLER))
                    message = WM_FULLED;
            }
            else if (told)
                message = 0;
        }
        break;
    case W_SIZER:
        if (kind & SIZER)
        {
#if CONF_WITH_WORKSPACES
            told = gl_mint && gl_setting[AIS_SIZING];
#endif
#if CONF_WITH_3D_OBJECTS
            if (told)
                opaque = TRUE;
            else
                show_gadget(w_handle, gadget, selected);
#endif
            w_getsize(WS_WORK, w_handle, &t);
            t.g_x -= x;
            t.g_y -= y;
            t.g_w -= w;
            t.g_h -= h;
            wm = gl_wchar;
            hm = gl_hchar;
            if (kind & (TGADGETS | HGADGETS))
                wm = gl_wbox * 4;
            if (kind & VGADGETS)
                hm = gl_hbox * 6;
            message = WM_SIZED;
#if CONF_WITH_WORKSPACES
            if (told)
            {
                r_set(&t, x, y, w, h);
                if (!drag_told(w_handle, WM_SIZED, NULL, wm, hm, &t))
                    message = 0;
                w = t.g_w;
                h = t.g_h;
                break;
            }
#endif
            gr_rubwind(x, y, wm, hm, &t, &w, &h);
        }
        break;
    case W_HSLIDE:
    case W_VSLIDE:
        /*
         * because of the way W_ACTIVE is arranged, adding 1 to cpt
         * converts W_HSLIDE->W_HELEV, W_VSLIDE->W_VELEV
         */
        ob_offset(gl_awind, cpt+1, &elev_x, &elev_y);
        if (cpt == W_HSLIDE)
        {
            if ( !(mx < elev_x) )
                cpt += 1;
        }
        else
        {
            if ( !(my < elev_y) )
                cpt += 1;
        }
        FALLTHROUGH;
    case W_UPARROW:
    case W_DNARROW:
    case W_LFARROW:
    case W_RTARROW:
#if CONF_WITH_WORKSPACES
        /* BeOS has both of them at each end: the half that is nearer to the slider is the other one */
        if ((cpt == gadget) && wm_haspairs(w_handle))
        {
            ob_actxywh(gl_awind, gadget, &t);
            if ((cpt == W_UPARROW) && (t.g_h > t.g_w * 3 / 2) && (my >= t.g_y + t.g_h / 2))
                cpt = W_DNARROW;
            else if ((cpt == W_DNARROW) && (t.g_h > t.g_w * 3 / 2) && (my < t.g_y + t.g_h / 2))
                cpt = W_UPARROW;
            else if ((cpt == W_LFARROW) && (t.g_w > t.g_h * 3 / 2) && (mx >= t.g_x + t.g_w / 2))
                cpt = W_RTARROW;
            else if ((cpt == W_RTARROW) && (t.g_w > t.g_h * 3 / 2) && (mx < t.g_x + t.g_w / 2))
                cpt = W_LFARROW;
        }
#endif
#if CONF_WITH_3D_OBJECTS
        if ((gadget != W_HSLIDE) && (gadget != W_VSLIDE))
            show_gadget(w_handle, gadget, selected);
#endif
        handle_arrow_msg(w_handle, cpt);
#if CONF_WITH_3D_OBJECTS
        if ((gadget != W_HSLIDE) && (gadget != W_VSLIDE))
            show_gadget(w_handle, gadget, normal);
#endif
        return;
        break;
    case W_WORK:
        if (wm_toolrect(w_handle, &t) && inside(mx, my, &t))
        {
            OBJECT *tools = pwin->w_tools;
            WORD obj = ob_find(tools, ROOT, MAX_DEPTH, mx, my);

            if ((obj != NIL) && (tools[obj].ob_flags & TOUCHEXIT)
             && !(tools[obj].ob_state & DISABLED))
                ct_msgup(WM_TOOLBAR, pwin->w_owner, w_handle, obj,
                         twice(w_handle, 0x100 + obj) ? 2 : 1, kstate, 0);
            return;
        }
        break;
    case W_HELEV:
    case W_VELEV:
#if CONF_WITH_WORKSPACES
        if (gl_mint && gl_setting[AIS_SCROLL])
        {
            message = (cpt == W_HELEV) ? WM_HSLID : WM_VSLID;
            x = drag_slider(w_handle, cpt, message);
            ct_msgup((x < 0) ? 0 : message, pwin->w_owner, w_handle, x, 0, 0, 0);
            return;
        }
#endif
#if CONF_WITH_3D_OBJECTS
        show_gadget(w_handle, gadget, selected);
#endif
        message = (cpt == W_HELEV) ? WM_HSLID : WM_VSLID;
        /*
         * as noted above, subtracting 1 from cpt converts
         * W_HELEV->W_HSLIDE, W_VELEV->W_VSLIDE
         */
        x = gr_slidebox(gl_awind, cpt-1, cpt, (cpt == W_VELEV));
        break;
    }

#if !CONF_WITH_3D_OBJECTS
    if (need_normal)
#else
    if (!opaque)
#endif
        show_gadget(w_handle, gadget, normal);

    ct_msgup(message, pwin->w_owner, w_handle, x, y, w, h);
}


/* a program was chosen in the Desk menu, or has to follow one that hides */
static void app_front(AESPD *owner)
{
    WORD wh;

    mn_switchto(owner);
    wm_showapp(owner, wm_isbare());
    fm_front(owner, FALSE);
    if (fm_waits(owner))
        return;
    wh = wm_highest(owner);
    if (wh == NIL)
    {
        if (owner == gl_mnppd)
            perform_untop(wm_sleep());
    }
    else        /* MultiTOS: even if it is on top */
        ct_msgup(WM_TOPPED, owner, wh, 0, 0, 0, 0);
}


#if CONF_WITH_WORKSPACES
/* Hide... for a program: from the menu for workspaces.  One with a dialog stays. */
static void app_action(WORD what, AESPD *p)
{
    AESPD *q;
    WORD wh;

    switch(what)
    {
    case APM_SHOW:
        app_front(p);
        break;
    case APM_HIDE:
        if (fm_waits(p))
            break;
        wm_hideapp(p, FALSE);
        if (p != gl_mnppd)
            break;
        /* the next one is active now, or the desktop if there are no more windows */
        q = gl_win[0].w_owner;
        wh = gl_wtop;
        if ((wh != NIL) && gl_win[wh].w_owner && gl_win[wh].w_owner->p_mntree)
            q = gl_win[wh].w_owner;
        if (q && (q != p))
            app_front(q);
        break;
    case APM_OTHERS:
        for (wh = 1; wh < gl_nwin; wh++)
        {
            q = gl_win[wh].w_owner;
            if ((gl_win[wh].w_flags & VF_ISOPEN) && q && (q != p) && !fm_waits(q))
                wm_hideapp(q, FALSE);
        }
        app_front(p);
        break;
    case APM_ALL:
        for (wh = 1; wh < gl_nwin; wh++)
            if ((gl_win[wh].w_flags & VF_HIDDEN) && (gl_win[wh].w_owner != p))
                wm_showapp(gl_win[wh].w_owner, FALSE);
        app_front(p);
        break;
    case APM_TIDY:
        wm_tidy();
        break;
    }
}


/*
 * Focus mode: only the windows of the active program are to be seen.  The others are
 * hidden as with "Hide others", each time another program becomes active, however that
 * comes about: mn_bar() sends us MS_FOCUS.  An accessory in front may stay.
 */
static void app_focus(void)
{
    AESPD *p = gl_mnppd, *q;
    WORD wh;

    if (!ws->ws_focus || !p)
        return;
    if (wm_ishidden(p))
        wm_showapp(p, FALSE);
    for (wh = 1; wh < gl_nwin; wh++)
    {
        q = gl_win[wh].w_owner;
        if (!(gl_win[wh].w_flags & VF_ISOPEN) || !q || (q == p) || fm_waits(q))
            continue;
        if ((q->p_flags & AP_ACC) && (gl_wtop != NIL) && (gl_win[gl_wtop].w_owner == q))
            continue;
        if (gl_layers && (gl_win[wh].w_tab[0] & 8))     /* for all workspaces, above the others */
            continue;
        wm_hideapp(q, FALSE);
    }
}


/* "Quit" in the menu bar that we have made for a program without one */
static void app_quit(AESPD *p)
{
    WORD wh = wm_highest(p);

    if (p->p_flags & AP_APTERM)
        aq_term(p, AP_TERM);
    else if (wh != NIL)                 /* most of them end with their window */
        ct_msgup(WM_CLOSED, p, wh, 0, 0, 0, 0);
}
#endif


#if CONF_WITH_WORKSPACES
/* show the workspace of program p, and p there if no dialog is in the way */
static void go_there(AESPD *p, WORD window)
{
    WSPACE *w = ws_of(p), *mine = ws;
    WORD msg[8], wh;

    while (button & 0x0001)
        ct_wait();
    if (!ws_show(w))
        return;
    ws_use(w);
    if (!wind_spb.sy_tas)
    {
        mn_switchto(p);
        fm_front(p, FALSE);
    }
    wh = (window == NIL) ? wm_highest(p) : window;
    ws_use(mine);

    if (wh != NIL)
    {
        bzero(msg, sizeof(msg));
        msg[0] = WM_TOPPED;
        msg[1] = rlr->p_pid;
        msg[3] = wh;
        aq_post(p, msg);
    }
}
#endif


#if CONF_WITH_WORKSPACES
/* what was chosen in the menu for workspaces */
void ws_chosen(WSPICK *pick)
{
    WSPACE *w = ws_nth(pick->num);
    AESPD *p;
    WORD msg[8];

    while (button & 0x0001)
        ct_wait();

    switch (pick->op)
    {
    case WSM_SHOW:
        if (pick->app && w && (ws_of(pick->app) == w))
            go_there(pick->app, NIL);
        else if (w)
            ws_show(w);
        break;
    case WSM_ALLWIN:
#if !CONF_WITH_LAYERS
        ws_tiles();
        break;
#endif
    case WSM_ITSWIN:
    case WSM_ALLWS:
        {
            WSPACE *back = ws;
            WORD window;

            if (ws->ws_small)       /* the picture is that of the large one */
            {
#if CONF_WITH_LAYERS
                ws_jump = TRUE;
#endif
                ws_show(ws_nth(ws->ws_small));
            }
            if (!lay_spread(pick->op == WSM_ALLWS, (pick->op == WSM_ITSWIN) ? pick->app : NULL, NULL, &w, &p, &window))
            {
#if CONF_WITH_LAYERS
                ws_jump = TRUE;
#endif
                ws_show(back);
            }
            else
            {
#if CONF_WITH_LAYERS
                ws_jump = TRUE;     /* one has just seen it: there is no way to go */
#endif
                if (p)
                    go_there(p, window);
                else
                    ws_show(w);
#if CONF_WITH_LAYERS
                ws_jump = FALSE;
#endif
            }
        }
        break;
    case WSM_SMALL:
        if (w)
        {
            lay_small(w, 2);
            if (lay_small(w, 3))    /* large: then one wants to see it */
                ws_show(w);
        }
        break;
    case WSM_HIDE:
        app_action(APM_HIDE, pick->app);
        break;
    case WSM_OTHERS:
        app_action(APM_OTHERS, pick->app);
        break;
    case WSM_DESK:
        wm_bare();
        if (gl_wtop != NIL)
            app_front(gl_win[gl_wtop].w_owner);
        else if (ws_desktop(ws))
            mn_switchto(ws_desktop(ws));
        break;
    case WSM_HIDEALL:                   /* what the desktop has stays */
        if (ws_desktop(ws))
            app_action(APM_OTHERS, ws_desktop(ws));
        break;
    case WSM_FOCUS:
        ws->ws_focus = !ws->ws_focus;
        if (ws->ws_focus)
        {
            app_focus();
            break;
        }
        /* fall through */
    case WSM_SHOWALL:
        ws->ws_focus = FALSE;
        app_action(APM_ALL, pick->app);
        break;
    case WSM_TIDY:
        app_action(APM_TIDY, pick->app);
        break;
    case WSM_LAYERS:
        ws_write(WSO_LAYERS, (ws->ws_num << 8) | !ws->ws_layers, NULL, NULL);
        break;
    case WSM_LAUNCH:
    case WSM_NEW:
        p = ws_launcher();
        if (p)
        {
            BOOL over = FALSE;

#if CONF_WITH_LAYERS
            /* its dock comes over an ST's screen, which stays there meanwhile */
            w = ws;
            if ((pick->op == WSM_LAUNCH) && ws_stage(w))
            {
                over = TRUE;
                ws_use(ws_front);
            }
#endif
            bzero(msg, sizeof(msg));
            msg[0] = (pick->op == WSM_NEW) ? MS_WORKSPACE : AC_OPEN;
            msg[1] = rlr->p_pid;
            msg[5] = ws->ws_num;
            msg[6] = ws_desktop(ws) != NULL;
            if (over)
                msg[7] = 2;
            aq_post(p, msg);
#if CONF_WITH_LAYERS
            ws_use(w);
#endif
            break;
        }
        if (pick->op == WSM_LAUNCH)
            break;
        FALLTHROUGH;
    case WSM_CLOSE:
        /*
         * the desktop does it: that may need a dialog.  If it has gone from this
         * workspace another one can open a new one, too.
         */
        if ((pick->op == WSM_CLOSE) && ws_group(ws))
        {
            /* all of it; the first workspace stays.  What does not end by itself is left for the
             * desktop to ask about, as it would be if it was alone */
            WORD n, left = 0;

            for (n = ws_most(); n > 1; n--)
            {
                w = ws_nth(n);
                if (w && (w->ws_set == ws->ws_set) && !ws_write(WSO_CLOSE, n, NULL, NULL))
                    left = n;
            }
            if (!left)
            {
                ws_show(ws_nth(1));
                break;
            }
            ws_show(ws_nth(left));
        }
        w = ws;
        p = ws_desktop(w);
        if (!p && (pick->op == WSM_CLOSE))
        {
            ws_write(WSO_CLOSE, w->ws_num, NULL, NULL);
            break;
        }
        for (w = ws_nth(1); !p && w; w = w->ws_next)
            p = ws_desktop(w);
        if (!p)
            break;
        if (ws_of(p) != ws)
            ws_show(ws_of(p));
        bzero(msg, sizeof(msg));
        msg[0] = MS_WORKSPACE;
        msg[1] = rlr->p_pid;
        msg[3] = (pick->op == WSM_CLOSE);
        aq_post(p, msg);
        break;
    }
}
#endif


static void hctl_rect(void)
{
    WORD    title, item;
    WORD    mesag;
    AESPD   *owner;
#if CONF_WITH_WORKSPACES
    WSPACE  *mesag_ws;
#endif
#if CONF_WITH_MENU_EXTENSION
    OBJECT *tree;
    WORD    treehi, treelo, parent;
#endif

#if CONF_WITH_WORKSPACES
again:
    while (gl_mntree && mn_wshit())
    {
        WSPICK pick;

        mn_wsdo(&pick);
        if (pick.op != WSM_NONE)
        {
            ws_chosen(&pick);
            return;
        }
    }
    if (ws->ws_mcycle.g_w && inside(xrat, yrat, &ws->ws_mcycle))
        return;                     /* the mouse is on the gadget: see ws_button() */
    if (mn_onplace(xrat, yrat) || mn_onws(xrat, yrat))
        return;                     /* that has its own program */
#endif
    if ( gl_mntree )
    {
#if CONF_WITH_MENU_EXTENSION
        if (mn_do(&title, &item, &tree))
#else
        if ( mn_do(&title, &item) )
#endif
        {
            /* check system menu:   */
            if ((title == THEDESK) && (item >= mn_dafirst()))
            {
                BOOL isapp;

                item -= mn_dafirst();
                owner = mn_deskapp(&item, &isapp);
                if (isapp)
                {
                    /* MiNT mode, a running application: switch to it */
                    do_chg(gl_mntree, title, SELECTED, FALSE, TRUE, TRUE);
#if CONF_WITH_WORKSPACES
                    if (!owner && mn_deskspace(item))
                    {
                        while (button & 0x0001)
                            ct_wait();
                        if (ws_nth(mn_deskspace(item)))
                            ws_show(ws_nth(mn_deskspace(item)));
                        return;
                    }
                    if (owner && (ws_of(owner) != ws))
                    {
                        go_there(owner, NIL);
                        return;
                    }
#endif
                    if (owner)
                        app_front(owner);
                    return;
                }
                mn_getownid(&owner,&item,item); /* get accessory owner & menu id */
#if CONF_WITH_WORKSPACES
                /* it moves here, unless it has a window where it is */
                if ((mesag_ws = ws_of(owner)) != ws)
                {
                    WSPACE *mine = ws;

                    ws = mesag_ws;
                    if (wm_highest(owner) == NIL)
                        owner->p_ws = mine;
                    ws = mine;
                    /* ... or if it moves with that itself: it is told where to */
                    if ((owner->p_ws != mine) && !(owner->p_flags & AP_FOLLOW))
                    {
                        do_chg(gl_mntree, title, SELECTED, FALSE, TRUE, TRUE);
                        go_there(owner, NIL);
                        return;
                    }
                }
#endif
                do_chg(gl_mntree, title, SELECTED, FALSE, TRUE, TRUE);

                if (!gl_mint && (gl_wtop >= 0))
                    perform_untop(gl_wtop);

                mesag = AC_OPEN;
#if CONF_WITH_MENU_EXTENSION
                treehi = treelo = parent = 0;
#if CONF_WITH_WORKSPACES
                if (owner->p_flags & AP_FOLLOW)
                {
                    treehi = ws->ws_num;
                    treelo = ws_desktop(ws) != NULL;
                }
#endif
#endif
            }
            else
            {
                owner = gl_mnppd;
                if (fm_waits(owner))    /* its dialog comes first */
                {
                    do_chg(gl_mntree, title, SELECTED, FALSE, TRUE, TRUE);
                    fm_front(owner, TRUE);
                    return;
                }
#if CONF_WITH_WORKSPACES
                if (gl_mntree == ws->ws_bar)
                {
                    do_chg(gl_mntree, title, SELECTED, FALSE, TRUE, TRUE);
                    app_quit(owner);
                    return;
                }
#endif
                mesag = MN_SELECTED;
#if CONF_WITH_MENU_EXTENSION
                treehi = HIWORD(tree);
                treelo = LOWORD(tree);
                parent = get_par(tree, item);
#endif
            }
            /*
             * application menu item has been selected so send it
             */
#if CONF_WITH_MENU_EXTENSION
            ct_msgup(mesag, owner, title, item, treehi, treelo, parent);
#else
            ct_msgup(mesag, owner, title, item, 0, 0, 0);
#endif
        }
#if CONF_WITH_WORKSPACES
        else if (mn_wshit())            /* a click that was on that menu's title */
            goto again;
#endif
    }
}


#if CONF_WITH_3D_OBJECTS
/*
 * handle messages caught by control manager
 *
 * we currently only handle redraws
 */
static void hctl_msg(WORD *msgbuf)
{
    if (msgbuf[0] == WM_REDRAW)
        w_redraw_desktop((GRECT *)&msgbuf[4]);
}
#endif


/*
 * Control change of ownership to this rectangle and this process.
 * Doing the control rectangle first is important.
 */
void ct_chgown(AESPD *mpd, GRECT *pr)
{
    set_ctrl(pr);
    if (!gl_ctmown)
        set_mown(mpd);
}


void ct_mouse(WORD grabit)
{
    if (grabit)
    {
        gl_ctmown = TRUE;
        set_mouse_to_arrow();
        gl_tmpmoff = gl_moff;
        if (gl_tmpmoff)
            ratinit();
    }
    else
    {
        if (gl_tmpmoff)
            gsx_moff();
        gl_moff = gl_tmpmoff;
        gsx_mfset(&gl_mouse);
        gl_ctmown = FALSE;
    }
}


/*
 * MiNT mode: the desktop has been clicked on (bchange() tells us, too): its
 * owner becomes the active program, as in MultiTOS.  The windows stay where
 * they are, but one of another program is not active any more.
 */
static void hctl_desktop(void)
{
    AESPD *owner = gl_win[0].w_owner;

    if (!owner || !owner->p_mntree)
        return;
    mn_switchto(owner);
    fm_front(owner, FALSE);
    if ((owner == gl_mnppd) && (gl_wtop != NIL) && (gl_win[gl_wtop].w_owner != owner))
        perform_untop(wm_sleep());
}


#if CONF_WITH_LAYERS
/* SpriNTtoMac: a long press on the gadget or the menu bar: all workspaces, one behind the other */
static void choose_deck(void)
{
    WSPACE *back = ws, *w;
    AESPD *p;
    WORD window;
    GRECT r;

    if (!ws_long())
        return;
    if (ws->ws_small)                   /* the picture is that of the large one */
    {
        ws_jump = TRUE;
        ws_show(ws_nth(ws->ws_small));
    }
    r.g_x = back->ws_num;
    r.g_y = 0;
    r.g_w = r.g_h = -2;                 /* (no icon has that) */
    if (!lay_spread(TRUE, NULL, &r, &w, &p, &window))
        w = back;
    ws_jump = TRUE;
    ws_show(w);
    ws_jump = FALSE;
}
#endif


/*
 * Internal process context used to control the screen for use by
 * the menu manager, and the window manager.
 * This process never terminates and forms an integral part of
 * the system.
 */
void ctlmgr(void)
{
    WORD    ev_which;
    WORD    rets[6];
    WORD    wh;
    WORD    msgbuf[8];
    MOBLK   leave;
#if CONF_WITH_WORKSPACES
    MOBLK   titles, other;
    WORD    idle;
#endif

    /*
     * set defaults for multi wait
     */
    gl_ctwait.m_out = FALSE;
    rc_copy(&gl_rmenu, &gl_ctwait.m_gr);
    while(TRUE)
    {
        /* fix up ctrl rect */
        w_setactive();
        /*
         * wait for something to happen, keys need to be eaten
         * including fake key sent by mn_bar() [the menu bar handler]
         */
#if CONF_WITH_3D_OBJECTS
        ev_which = MU_KEYBD | MU_BUTTON | MU_MESAG;
#else
        ev_which = MU_KEYBD | MU_BUTTON;
#endif
#if CONF_WITH_LAYERS
        ev_which |= MU_MESAG;
#endif
        if (gl_mntree)                  /* only wait on bar when there  */
            ev_which |= MU_M1;          /* is a menu                    */
#if CONF_WITH_WORKSPACES
        /* on a small program's place: the menus have to wait until the mouse leaves that */
        if (gl_mntree && mn_onplace(xrat, yrat))
        {
            ev_which = (ev_which & ~MU_M1) | MU_M2;
            leave.m_out = TRUE;
            rc_copy(&ws->ws_mplaces, &leave.m_gr);
        }
        idle = mn_idle(&titles, &leave, &other);
        if (idle)
            ev_which = (ev_which & ~MU_M1) | idle;
#endif

#if CONF_WITH_WORKSPACES
        ev_which = ev_multi(ev_which, idle ? &titles : &gl_ctwait, &leave, &other,
                                0x0L, 0x0001ff01L, msgbuf, rets);
        if (idle)
            ev_which &= ~(MU_M1 | MU_M2 | MU_M3);   /* now it is another place */
        else if ((ev_which & MU_M1) && mn_idle(&titles, &leave, &other))
            ev_which &= ~MU_M1;                     /* into the bar, where there is nothing */
        if (!ev_which)
            continue;
#elif CONF_WITH_MENU_EXTENSION
        ev_which = ev_multi(ev_which, &gl_ctwait, &leave, NULL,
                                0x0L, 0x0001ff01L, msgbuf, rets);
#else
        ev_which = ev_multi(ev_which, &gl_ctwait, &leave,
                                0x0L, 0x0001ff01L, msgbuf, rets);
#endif

        if (ev_which == MU_M2)
            continue;
#if CONF_WITH_LAYERS
        /* the others go on meanwhile: that is seen */
        if ((ev_which & MU_MESAG) && (msgbuf[0] == MS_TASKS))
        {
            AESPD *p = lay_tasks();

            if (p)
                go_there(p, NIL);
            continue;
        }
        if ((ev_which & MU_MESAG) && (msgbuf[0] == MS_DECK))
        {
            choose_deck();
            continue;
        }
#endif
        wm_update(BEG_UPDATE);          /* take the screen */
#if CONF_WITH_WORKSPACES
        if ((ev_which & MU_MESAG) && (msgbuf[0] == MS_FOCUS))
        {
            app_focus();
            ev_which &= ~MU_MESAG;
        }
#endif
#if CONF_WITH_WORKSPACES && !CONF_WITH_LAYERS
        if ((ev_which & MU_MESAG) && (msgbuf[0] == MS_TASKS))
        {
            AESPD *p = ws_tasks();

            wm_update(END_UPDATE);
            if (p)
                go_there(p, NIL);
            continue;
        }
        if ((ev_which & MU_MESAG) && (msgbuf[0] == MS_TILES))
        {
            wh = ws_untile(msgbuf[3]);
            wm_update(END_UPDATE);
            if (wh != NIL)
                go_there(gl_win[wh].w_owner, wh);
            continue;
        }
#endif
        /*
         * button down over area ctrl mgr owns.  find out which
         * window the mouse clicked over and handle it
         */
        if (ev_which & MU_BUTTON)
        {
            /*
             * a program was busy, and the mouse may have gone on since: what
             * counts is where the click was
             */
            if (gl_mint)
            {
                rets[0] = dn_xrat;
                rets[1] = dn_yrat;
            }
            wh = wm_find(rets[0], rets[1]);
            if (gl_mint && inside(rets[0], rets[1], &gl_rmenu))
            {                           /* in the menu bar: no window's */
#if CONF_WITH_WORKSPACES
                if (gl_mntree && mn_wsclick(rets[0], rets[1]))
                    hctl_rect();
#endif
            }
            else if (wh > 0)
                hctl_window( wh, rets[0], rets[1] );
            else if (gl_mint && (wh == 0))
                hctl_desktop();
        }
                                        /* mouse over menu bar  */
        if (ev_which & MU_M1)
            hctl_rect();

#if CONF_WITH_3D_OBJECTS
        /* handle messages for e.g. depressed activators */
        if (ev_which & MU_MESAG)
            hctl_msg(msgbuf);
#endif

        wm_update(END_UPDATE);          /* give up the screen */
        /*
         * nobody else has waited for the button to come up: ev_multi() would
         * return at once as long as it is down, and nobody else would run
         */
        if (gl_mint && (ev_which & MU_BUTTON))
            while (button & 0x0001)
                ct_wait();
#if CONF_WITH_WORKSPACES
        ws_menudone();
#endif
    }
}
