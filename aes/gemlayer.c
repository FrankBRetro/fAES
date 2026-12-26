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

#if CONF_WITH_WORKSPACES

#include "struct.h"
#include "obdefs.h"
#include "aesdefs.h"
#include "aesvars.h"
#include "gemlib.h"
#include "gemws.h"
#include "gemwmlib.h"
#include "gemmint.h"
#include "gemlayer.h"
#include "biosbind.h"
#include "string.h"

#define MV_LAYERS   32
#define MV_AIM      33
#define MV_WALK     34
#define MV_OVER     35
#define MV_HOLD     36
#define MV_DRAG     38
#define MV_GLASSES  39

#define ENTRY       14          /* words for each window: see host/layer.c */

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
    }

    return feature > 0;
}


/* the screen that we draw on */
#define BASE    (ws->ws_layers)

void lay_sync(void)
{
    static WORD list[(NUM_WIN + NUM_DLG) * ENTRY];
    WORD *p = list, wh, i;
    GRECT t, desk;

    if (!gl_layers)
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


void lay_hold(BOOL on)
{
    if (gl_layers)
        lay_nf(feature + MV_HOLD, BASE, (LONG)on, (LONG)(rlr->p_pid == 0));
}


/* ---- a screen that is dragged down: there one sees the workspace behind it ---- */

BOOL lay_drag(WSPACE *w)
{
    return there() && lay_nf(feature + MV_DRAG, 1L, w->ws_vs.vs_base, (LONG)w->ws_width,
                             (LONG)w->ws_height, (LONG)w->ws_nplanes);
}


void lay_nodrag(void)
{
    if (there())
        lay_nf(feature + MV_DRAG, 0L);
}


BOOL lay_behind(void)
{
    return there() && lay_nf(feature + MV_DRAG, 2L);
}

#endif /* CONF_WITH_WORKSPACES */
