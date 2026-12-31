/*
 * gemlayer.h - windows that are layers (SpriNTtoMac)
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMLAYER_H
#define GEMLAYER_H

#define LAY_NONE    -1
#define LAY_STRAY   -2          /* outlines: above everything, and gone with END_UPDATE */
#define LAY_DESK    0           /* the screen itself */

#if CONF_WITH_LAYERS

/* is it so on this workspace? */
#define gl_layers   (ws->ws_layers)

void lay_init(void);            /* a workspace begins, or has another resolution */
BOOL lay_room(void);            /* call it early, from a process that stays */
BOOL lay_can(void);             /* could it be so here? */
void lay_end(LONG base);        /* it is gone */
void lay_sync(void);            /* the windows or their order have changed */
WORD lay_aim(WORD id);          /* we draw there now; returns what it was */
void lay_walk(WORD id);         /* the program will draw there */
BOOL lay_glasses(WORD wh, const WORD *list, WORD count);     /* WF_GLASSES */
void lay_over(GRECT *pt, BOOL open);    /* a menu or an alert */
void lay_fine(WORD pid, BOOL on);       /* may that program have text finer than the pixels? */
void lay_hold(BOOL on);         /* the program has the screen */
void lay_move(WORD wh, WORD x, WORD y, BOOL last);       /* a window is dragged */
void lay_fly(WORD wh, BOOL back, BOOL edge);
void lay_theme(WORD n);
void lay_letters(WORD n);
void lay_through(const FDB *src, WORD x, WORD y, const GRECT *t, WORD solid);
void lay_frame(WORD wh, const WORD *where);
void lay_lift(const GRECT *t, const char *text, LONG len);
void lay_born(WORD pid);       /* it is hidden with its program, or shown again */
WORD lay_drag(WSPACE *w);       /* the screen goes with the mouse; 2: there has to be one behind it first: */
BOOL lay_add(WSPACE *w);        /* w comes there, if it is not in use yet */
void lay_nodrag(WSPACE *w);
void lay_rear(WSPACE *w);
void lay_slide(WSPACE *old, WSPACE *w, BOOL up);
WORD lay_depth(WSPACE *w);
WORD lay_last(void);
LONG lay_robot(WORD what, LONG a, LONG b, LONG ms);     /* the mouse for scripts */
LONG lay_caption(const char *text);             /* over all of the picture; 2: the user is tired of it */
LONG lay_behind(void);
BOOL lay_spread(BOOL spaces, AESPD *only, const GRECT *icon, WSPACE **pw, AESPD **owner, WORD *window);
AESPD *lay_tasks(void);                         /* Alternate-Tab: which program */
BOOL lay_there(void);
WORD lay_staged(void);
WORD lay_small(WSPACE *w, WORD front);          /* the mouse is on the one behind */

#else

#define gl_layers           FALSE
#define lay_init()
#define lay_sync()
static __inline__ WORD lay_aim(WORD id) { return id; }
#define lay_walk(id)
#define lay_over(pt, open)
#define lay_hold(on)
#define lay_fine(pid, on)
#define lay_fly(wh, back, edge)
#define lay_born(pid)
#define gr_lift(start)
#define lay_frame(wh, where)
#define lay_theme(n) ((void)0)
#define lay_letters(n) ((void)0)
#define lay_glasses(wh, list, count)    FALSE
#define lay_room()          FALSE
#define lay_can()           FALSE
#define lay_there()         FALSE
#define lay_end(base)
#define lay_move(wh, x, y, last)
#define lay_drag(w)         0
#define lay_add(w)          FALSE
#define lay_nodrag(w)
#define lay_rear(w)
#define lay_depth(w)        0
#define lay_last()          0
#define lay_robot(what, a, b, ms)   (-1L)
#define lay_caption(text)   (-1L)
#define lay_behind()        0L
static __inline__ BOOL lay_spread(BOOL spaces, AESPD *only, const GRECT *icon, WSPACE **pw, AESPD **owner, WORD *window)
{
    return FALSE;
}
static __inline__ WORD lay_small(WSPACE *w, WORD front) { return FALSE; }

#endif

#endif
