/*
 * gemwmlib.h - header for EmuTOS AES Window Library functions
 *
 * Copyright (C) 2002-2022 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMWMLIB_H
#define GEMWMLIB_H

#define DESKWH  0       /* window handle for desktop */

/* gadgets classified by type (location) */
#define TGADGETS    (NAME | CLOSER | FULLER | MOVER)    /* for 'top' window gadgets */
#define VGADGETS    (UPARROW | DNARROW | VSLIDE)        /* for vertical scroll bar */
#define HGADGETS    (LFARROW | RTARROW | HSLIDE)        /* for horizontal scroll bar */

/* a character that stands for a symbol of ours, in window elements only */
#define SYM_DEPTH   0xff

#include "gemws.h"

void w_getsize(WORD which, WORD w_handle, GRECT *pt);
void w_drawdesk(GRECT *pc);
void wm_nodesk(AESPD *p);
void w_setactive(void);
void w_bldactive(WORD w_handle);

void ap_sendmsg(WORD ap_msg[], WORD type, AESPD *towhom,
                WORD w3, WORD w4, WORD w5, WORD w6, WORD w7);
void w_update(WORD bottom, GRECT *pt, WORD top, BOOL moved);

void wm_start(void);
void wm_colours(const WORD *tcol, const WORD *bcol);
#if CONF_WITH_WORKSPACES
BOOL wm_room(WSPACE *w);
#endif
void wm_init(void);

WORD wm_create(WORD kind, GRECT *pt);
BOOL wm_open(WORD w_handle, GRECT *pt);
BOOL wm_close(WORD w_handle);
BOOL wm_delete(WORD w_handle);
BOOL wm_get(WORD w_handle, WORD w_field, WORD *poutwds, WORD *pinwds);
BOOL wm_set(WORD w_handle, WORD w_field, WORD *pinwds);

WORD wm_find(WORD x, WORD y);
WORD wm_tab(WORD wh);
WORD wm_gadgets(WORD wh, WORD *where);
WORD wm_titleheight(void);
void wm_update(WORD beg_update);
void wm_hold(WORD wh, BOOL isvert, WORD value);
void wm_letgo(WORD wh, BOOL isvert);
void wm_snap(WORD wh, GRECT *pt);
void wm_border(WORD wh);
void wm_asked(WORD wh, WORD x, WORD y);
WORD wm_highest(AESPD *p);
WORD wm_sleep(void);
void wm_wake(void);
void wm_lost(AESPD *p);
void wm_catchup(void);
void wm_calc(WORD wtype, UWORD kind, WORD x, WORD y, WORD w, WORD h,
             WORD *px, WORD *py, WORD *pw, WORD *ph);
void wm_new(void);
#if CONF_WITH_WORKSPACES
BOOL wm_layers(BOOL on);
BOOL wm_floating(WORD x, WORD y);
void wm_again(void);
void wm_deskarea(void);
#endif
#define DROP_SHADOW_SIZE    2   /* size of drop shadow on windows */

extern UBYTE gl_setting[AIS_COUNT];         /* see WSO_SETTING */
void wm_borders(void);
#if CONF_WITH_LAYERS
void wm_allagain(void);
#else
#define wm_allagain()
#endif
BOOL wm_hasedge(WORD wh);
BOOL wm_haspairs(WORD wh);
BOOL wm_twodepths(WORD wh);
BOOL wm_noicon(WORD wh);
void wm_press(WORD wh, WORD gadget);
WORD wm_pressed(WORD wh);
#if CONF_WITH_WORKSPACES
void wm_arrive(WORD wh, const WINDOW *was, const GRECT *pt);
void wm_resized(WORD which);        /* NIL: all: they have another theme */
#else
#define wm_resized(which) ((void)0)
#endif
void wm_iconplace(GRECT *pt);
GRECT *wm_toolrect(WORD wh, GRECT *pt);
BOOL wm_iconify(WORD wh, GRECT *pt, BOOL ours);
BOOL wm_uniconify(WORD wh, GRECT *pt);
BOOL wm_ishidden(AESPD *p);
BOOL wm_isbare(void);
void wm_bare(void);
void wm_hideapp(AESPD *p, BOOL edge);
void wm_showapp(AESPD *p, BOOL edge);
void wm_tidy(void);
void wm_iconmove(WORD wh, GRECT *pt);
void wm_depth(WORD wh);

#if CONF_WITH_3D_OBJECTS
void w_redraw_desktop(GRECT *pt);
#endif

#endif
