/*
 * gemws.h - what belongs to one screen (workspace) of the AES
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMWS_H
#define GEMWS_H

#include "struct.h"
#include "obdefs.h"
#include "gemlib.h"

/*
 * The AES code is there once, but everything that describes a screen is
 * in here: its windows, menu bar, who has the mouse and the keyboard, the
 * wind_update() lock, the state of an open dialog.  With more than one of
 * these (CONF_WITH_WORKSPACES) a dialog or a BEG_UPDATE stops the programs
 * of its own workspace only.
 *
 * 'ws' is the workspace of the process that is running AES code (rlr);
 * ws_set() changes it whenever rlr changes.  Events from the mouse and the
 * keyboard are for the workspace on the monitor, ws_front.
 *
 * The rest of the AES goes on using the old names, defined below.
 */
typedef struct wspace WSPACE;

struct wspace
{
    WSPACE  *ws_next;
    WORD    ws_num;             /* 1, 2, 3... */
    BOOL    ws_used;            /* a program has been started in it */

    /* gemws.c: its screen, and what there is only one of in the machine */
    LONG    ws_screen;
    void    *ws_mem;
    WORD    ws_nhide;           /* the VDI's count for the mouse pointer */
    WORD    ws_ncolors;
    WORD    *ws_palette;        /* VDI values, 3 for each colour */

    /* the AES's own dialogs, the file selector's list */
    OBJECT  *ws_rsc[3];
    char    *ws_fsnames;
    LONG    *ws_fslist;
    LONG    ws_nmfiles;
    LONG    ws_fssize;
    void    *ws_fslong;

    /* geminit.c: the wind_update() lock */
    SPB     ws_spb;

    /* geminput.c: owner of the mouse and the keyboard, of the control rectangle */
    AESPD   *ws_mowner;
    AESPD   *ws_cowner;
    AESPD   *ws_ctlpd;          /* the screen manager */
    GRECT   ws_ctrl;

    /* gemctrl.c */
    MOBLK   ws_ctwait;          /* MOBLK telling if menu bar is waiting */
    BOOL    ws_ctmown;
    WORD    ws_tmpmoff;
    WORD    ws_applmsg[8];

    /* gemgsxif.c, geminit.c: the mouse pointer */
    WORD    ws_moff;            /* == 0: on, > 0: off */
    MFORM   ws_mouse;
    MFORM   ws_prevmouse;
    void    *ws_savebuf;        /* what is under a menu or an alert */
    void    *ws_bigbuf;         /* for a menu too large for that, or NULL */

    /* gemmnlib.c, gemmnext.c: the menu bar and its owner */
    OBJECT  *ws_mntree;
    AESPD   *ws_mnppd;
    AESPD   *ws_mnactive;       /* see mn_active */
    WORD    ws_keystate;

    /* gemfmlib.c: fm_own() */
    WORD    ws_ocnt;
    OBJECT  *ws_mnhold;         /* the menu bar, while fm_own() has it off */
    GRECT   ws_mlctrl;
    AESPD   *ws_pmown;

    /* gemwmlib.c, gemwrect.c: the windows */
    WORD    ws_wtop;            /* the active window, or NIL */
    WORD    ws_idle;            /* see wm_sleep() */
    BOOL    ws_late;            /* wm_sleep(), wm_wake() during a dialog: not drawn yet */
    OBJECT  *ws_newdesk;        /* current desktop background pattern */
    WORD    ws_newroot;         /* current object within ws_newdesk */
    WORD    ws_windmsg[8];
    ORECT   *ws_rul;            /* unused entries of ws_olist */
    TEDINFO ws_aname;
    TEDINFO ws_ainfo;
    OBJECT  ws_tree[NUM_WIN];
    OBJECT  ws_active[NUM_ELEM];
    WINDOW  ws_win[NUM_WIN];
    ORECT   ws_olist[NUM_ORECT];
};

#if CONF_WITH_WORKSPACES
extern WSPACE *ws;
extern WSPACE *ws_front;
#else
extern WSPACE ws_only;          /* no pointer to follow: as fast as before */
# define ws         (&ws_only)
# define ws_front   (&ws_only)
#endif

/* a tree of the AES's resource */
#if CONF_WITH_WORKSPACES
# define ws_rsctree(n)  (ws->ws_rsc[n])
# define ws_shown()     (ws == ws_front)
#else
# define ws_rsctree(n)  (rs_trees[n])
# define ws_shown()     (TRUE)
#endif

#define wind_spb    (ws->ws_spb)
#define gl_mowner   (ws->ws_mowner)
#define gl_cowner   (ws->ws_cowner)
#define ctl_pd      (ws->ws_ctlpd)
#define gl_ctwait   (ws->ws_ctwait)
#define gl_ctmown   (ws->ws_ctmown)
#define gl_tmpmoff  (ws->ws_tmpmoff)
#define appl_msg    (ws->ws_applmsg)
#define gl_moff     (ws->ws_moff)
#define gl_mouse    (ws->ws_mouse)
#define gl_prevmouse (ws->ws_prevmouse)
#define gl_mntree   (ws->ws_mntree)
#define gl_mnppd    (ws->ws_mnppd)
#define ml_ocnt     (ws->ws_ocnt)
#define ml_mnhold   (ws->ws_mnhold)
#define gl_wtop     (ws->ws_wtop)
#define w_idle      (ws->ws_idle)
#define gl_wtree    (ws->ws_tree)
#define gl_awind    (ws->ws_active)
#define gl_win      (ws->ws_win)

/* the mouse button, as the programs of the current workspace see it */
#define my_button   (ws_shown() ? button : 0)

#if CONF_WITH_WORKSPACES
void ws_init(void);
void ws_start(void);
void ws_stop(void);
void ws_use(WSPACE *w);
WSPACE *ws_of(AESPD *p);
WSPACE *ws_caller(void);
WSPACE *ws_nth(WORD n);
WORD ws_info(WORD *count, WORD *mine, WORD *front, WORD *unused);
BOOL ws_vdi(WORD **pb);                         /* called from gemdosif.S */
BOOL ws_show(WSPACE *w);
BOOL ws_key(WORD key, WORD shift);
BOOL ws_service(void);
BOOL ws_waiting(void);
void ws_ended(WSPACE *w);
WORD ws_write(WORD op, WORD n, const char *pcmd, const char *ptail);
#endif

#endif /* GEMWS_H */
