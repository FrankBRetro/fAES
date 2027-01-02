/*
 * gemws.h - what belongs to one screen (workspace) of the AES
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMWS_H
#define GEMWS_H

#include "struct.h"
#include "obdefs.h"
#include "gemlib.h"
#include "gsxdefs.h"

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

#if CONF_WITH_WORKSPACES
/* SpriNT's struct vscreen: see spr_vscreen() in its sched.c */
typedef struct
{
    LONG    vs_base;            /* the screen */
    ULONG   vs_devtab;          /* the largest x and y of the mouse */
    UWORD   *vs_save;           /* the TOS's variables, while they are not there */
    WORD    vs_rez;             /* what Getrez() and VsetMode(-1) return */
    WORD    vs_mode;
    void    *vs_pal;            /* the colour registers, while it is not shown */
    WORD    vs_tos;             /* WSO_TOS: the kernel looks after vectors, MFP... */
    WORD    vs_hwrez;           /* what its program has set: the resolution of the ST, */
    LONG    vs_phys;            /* the screen (0: nothing yet) */
    void    *vs_mach;           /* the kernel's */
} VSCREEN;
#endif

/* MiNT mode: the area of a dialog, see gemfmlib.c */
#define NUM_DLG     6
typedef struct
{
    AESPD   *d_owner;
    GRECT   d_r;
    OBJECT  *d_tree;            /* its form_do() waits, or NULL */
    WORD    d_obj;              /* the field with the text cursor, or 0, */
    WORD    d_idx;              /* and the position there */
    BOOL    d_focus;            /* it gets what is typed, and the clicks */
    WORD    d_id;               /* the number of its layer */
} DLG;


struct wspace
{
    WSPACE  *ws_next;
    WORD    ws_num;             /* 1, 2, 3... */
    BOOL    ws_full;            /* ... but it starts as large as the picture */
    GRECT   ws_msmall;          /* the gadget for that in the menu bar; g_w is 0: none */
    WORD    ws_small;           /* number of the one that it is shown on top of, or 0 */
    char    ws_name[16];        /* or empty */
#if CONF_WITH_LAYERS
#define LEN_WALL    64
    char    ws_wall[LEN_WALL];  /* WSO_WALL */
#endif
    WORD    ws_leftx, ws_lefty; /* where the pointer was when it was last shown */
    WORD    ws_rawhide;         /* a TOS workspace that is not shown: how often the */
    WORD    ws_rawform[37];     /* pointer is switched off, and its form (Line-A's) */
    WORD    ws_back;            /* WSO_FULL: number of the one its program came from */
    BOOL    ws_used;            /* a program has been started in it */
    BOOL    ws_stays;           /* also without one: the launcher's */
    WORD    ws_set, ws_part;    /* WSO_GROUP: see ws_group() */
    BOOL    ws_last;            /* the one of them that was shown last */

    /* gemws.c: its screen, and what there is only one of in the machine */
    void    *ws_mem;            /* its screen, if it is our memory */
    WORD    ws_nhide;           /* the VDI's count for the mouse pointer */
    WORD    ws_ncolors;
    WORD    *ws_palette;        /* VDI values, 3 for each colour */

    /* the AES's own dialogs, the file selector's list */
    OBJECT  *ws_rsc[3];
    char    *ws_fsnames;
    LONG    *ws_fslist;
    LONG    ws_nmfiles;
    LONG    ws_fssize;
    WORD    ws_fsrows;          /* lines in its list */
    void    *ws_fslong;

    /* geminit.c: the wind_update() lock */
    SPB     ws_spb;

    /* geminput.c: owner of the mouse and the keyboard, of the control rectangle */
    AESPD   *ws_mowner;
    AESPD   *ws_cowner;
    AESPD   *ws_newown;         /* set_mown() came while the button was down */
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
    OBJECT  ws_bar[8+NUM_ACCS]; /* a menu bar for programs without one: see own_bar() */
    char    ws_barname[20];
    WORD    ws_keystate;

    /* gemfmlib.c: fm_own() */
    WORD    ws_ocnt;
    OBJECT  *ws_mnhold;         /* the menu bar, while fm_own() has it off */
    GRECT   ws_mlctrl;
    AESPD   *ws_pmown;

    /* gemfmlib.c: areas of the screen that belong to a dialog, the last on top */
    WORD    ws_ndlg;
    BOOL    ws_nolayers;        /* the user does not want them here ... */
    BOOL    ws_said;            /* ... and has said so for this one */
    WORD    ws_mndown;          /* a menu is down */
    LONG    ws_layers;          /* its screen, if windows are layers: gemlayer.c */
    DLG     ws_dlg[NUM_DLG];
    SPB     ws_fsspb;           /* there is one file selector only */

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
    WORD    ws_nwin;            /* so many windows, with the desktop: NUM_WIN, or MORE_WIN on SpriNTtoMac */
    OBJECT  *ws_tree;
    OBJECT  ws_active[NUM_ELEM];
    WINDOW  *ws_win;
    ORECT   *ws_olist;

#if CONF_WITH_WORKSPACES
    /* what depends on the resolution (gemgraf.c, gemgsxif.c...) */
    WORD    ws_width;
    WORD    ws_height;
    WORD    ws_wchar;
    WORD    ws_hchar;
    WORD    ws_wschar;
    WORD    ws_hschar;
    WORD    ws_wbox;
    WORD    ws_hbox;
    GRECT   ws_clip;
    WORD    ws_nplanes;
    WORD    ws_handle;
    GRECT   ws_rscreen;
    GRECT   ws_rfull;
    GRECT   ws_rzero;
    GRECT   ws_rcenter;
    GRECT   ws_rmenu;
    WORD    ws_mode;
    WORD    ws_tcolor;
    WORD    ws_lcolor;
    WORD    ws_fis;
    WORD    ws_patt;
    WORD    ws_fcolor;
    WORD    ws_font;
    WORD    ws_wptschar;
    WORD    ws_hptschar;
    WORD    ws_wsptschar;
    WORD    ws_hsptschar;
    LONG    ws_mlen;
    GRECT   ws_rfs;
    WS      ws_vdi;             /* work_out[] of v_opnwk() */
    FDB     ws_tmp;
    WORD    ws_adjw, ws_adjh;
    WORD    ws_tcol[NUM_ELEM], ws_bcol[NUM_ELEM];
    WORD    ws_indcol, ws_actcol, ws_backcol;
    WORD    ws_vmode;           /* Setscreen()'s or VsetMode()'s number */
    WORD    ws_planes;          /* 0, or how many of the planes are used: gemplane.c */
    GRECT   ws_mtitle;          /* its menu's title in the menu bar, */
    GRECT   ws_mcycle;          /* and the gadget: g_w is 0 if there is no room */
    GRECT   ws_mplaces;         /* and left of the title what mn_place() has given away */
    BOOL    ws_own;             /* a program has opened it for itself: the launcher does not come */
    BOOL    ws_newpal;          /* its program has set colours while it was not shown */
    AESPD   *ws_bare;           /* who wants no menu bar here: WSO_BARE */
    WORD    ws_focus;           /* only the active program's windows are shown: app_focus() */
    WORD    ws_theme;           /* 0: as AIS_THEME says; n: n - 1 here (WSO_THEME) */
    WORD    ws_vwk;             /* ws_handle is one of ours to close */
    VSCREEN ws_vs;              /* for SpriNT */
#endif
};

#if CONF_WITH_WORKSPACES
extern WSPACE *ws;
extern WSPACE *ws_front;
WORD ws_place(const WSPACE *w); /* the lowest number in its group */
#if CONF_WITH_LAYERS
extern BOOL ws_jump;
extern WORD ws_round;
#endif
WORD ws_most(void);             /* the highest number that there is */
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

#if CONF_WITH_WORKSPACES
# define ws_look()    (ws->ws_theme ? ws->ws_theme - 1 : gl_setting[AIS_THEME])
#else
# define ws_look()    (gl_setting[AIS_THEME])
#endif
#define gl_ndlg     (ws->ws_ndlg)
#define gl_dlg      (ws->ws_dlg)
#define fs_spb      (ws->ws_fsspb)
#define wind_spb    (ws->ws_spb)
#define gl_mowner   (ws->ws_mowner)
#define gl_cowner   (ws->ws_cowner)
#define gl_newown   (ws->ws_newown)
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
#define gl_nwin     (ws->ws_nwin)

#if CONF_WITH_WORKSPACES
#define gl_width     (ws->ws_width)
#define gl_height    (ws->ws_height)
#define gl_wchar     (ws->ws_wchar)
#define gl_hchar     (ws->ws_hchar)
#define gl_wschar    (ws->ws_wschar)
#define gl_hschar    (ws->ws_hschar)
#define gl_wbox      (ws->ws_wbox)
#define gl_hbox      (ws->ws_hbox)
#define gl_clip      (ws->ws_clip)
#define gl_nplanes   (ws->ws_nplanes)
#define gl_handle    (ws->ws_handle)
#define gl_rscreen   (ws->ws_rscreen)
#define gl_rfull     (ws->ws_rfull)
#define gl_rzero     (ws->ws_rzero)
#define gl_rcenter   (ws->ws_rcenter)
#define gl_rmenu     (ws->ws_rmenu)
#define gl_mode      (ws->ws_mode)
#define gl_tcolor    (ws->ws_tcolor)
#define gl_lcolor    (ws->ws_lcolor)
#define gl_fis       (ws->ws_fis)
#define gl_patt      (ws->ws_patt)
#define gl_fcolor    (ws->ws_fcolor)
#define gl_font      (ws->ws_font)
#define gl_wptschar  (ws->ws_wptschar)
#define gl_hptschar  (ws->ws_hptschar)
#define gl_wsptschar (ws->ws_wsptschar)
#define gl_hsptschar (ws->ws_hsptschar)
#define gl_mlen      (ws->ws_mlen)
#define gl_rfs       (ws->ws_rfs)
#define gl_ws       (ws->ws_vdi)
#define gl_tmp      (ws->ws_tmp)
#define adj_wbox    (ws->ws_adjw)
#define adj_hbox    (ws->ws_adjh)
#define gl_wtcolor  (ws->ws_tcol)
#define gl_wbcolor  (ws->ws_bcol)
#define indbutcol   (ws->ws_indcol)
#define actbutcol   (ws->ws_actcol)
#define backgrcol   (ws->ws_backcol)
#endif

/* the mouse button, as the programs of the current workspace see it */
#define my_button   (ws_shown() ? button : 0)

#if CONF_WITH_WORKSPACES
void ws_init(void);
LONG ws_base(void);             /* the screen of this workspace */
void ws_start(void);
void ws_stop(void);
void ws_use(WSPACE *w);
WSPACE *ws_of(AESPD *p);
WSPACE *ws_caller(void);
WSPACE *ws_nth(WORD n);
WSPACE *ws_partof(const WSPACE *w, WORD part);  /* of the same block */
const char *ws_group(const WSPACE *w);      /* the name of the group that it is a part of, or NULL */
WSPACE *ws_grouped(WSPACE *w);              /* the part of its group that was shown last, or itself */
WORD ws_label(const WSPACE *w);             /* its number for the user: a group is one */
#if CONF_WITH_LAYERS
#define WS_NUMBERS  10000                   /* their numbers are less: memory is what limits them */
#else
#define WS_NUMBERS  1000
#endif
BOOL ws_script(AESPD *p, WORD *msg);         /* STREX: the port AES.1 */
void ws_scriptgone(AESPD *p);
WORD ws_info(WORD *count, WORD *mine, WORD *front, WORD *unused);
BOOL ws_vdi(WORD **pb);                         /* called from gemdosif.S */
BOOL ws_show(WSPACE *w);
void ws_deskcame(void);                         /* the caller is a desktop, and is ready */
BOOL ws_key(WORD key, WORD shift);
AESPD *ws_tasks(void);
void ws_tiles(void);
WORD ws_untile(WORD wh);
void ws_hotkey(void);
BOOL ws_wantskeys(WSPACE *w);
BOOL ws_service(void);
void ws_vwks(void);
void ws_home(AESPD *p);
void ws_fullgone(AESPD *p);
void ws_fullend(void);
BOOL ws_waiting(void);
BOOL ws_next(void);
BOOL ws_leaving(void);
void ws_menudone(void);
BOOL ws_button(WORD new);
BOOL ws_long(void);
LONG ws_freemem(void);
#if CONF_WITH_LAYERS
BOOL ws_twomems(LONG *old, LONG *own);   /* KB that are free for 32-bit and for 64-bit programs.  FALSE: they share it */
#endif
AESPD *ws_desktop(WSPACE *w);
AESPD *ws_launcher(void);       /* or NULL */
#define MS_COLOURS   0x5755     /* to a desktop: the user has other colours now */
#define MS_SHOWN     0x575b     /* to the launcher: word 5: this workspace is shown now, */
                                /* word 6: 1: it has a desktop */
#define MS_LEAVE     0x575c     /* to the launcher: word 5: this workspace is being closed */
#define MS_RECENT    0x575d     /* to the launcher: another document, see WSO_DOCUMENT */
BOOL ws_stage(WSPACE *w);           /* it stays to be seen below what is for all workspaces: WSO_STAGE */
#define MS_PICTURE   0x5760     /* to a desktop and the launcher: word 5: this one has another picture: WSO_WALL */
#define MS_TASKS     0x5761     /* to the screen manager: Alternate-Tab */
#define MS_DECK      0x5769     /* the button is down on the gadget or the bar, see ws_long() */
#define MS_TILES     0x5762     /* to the screen manager: word 3: this window was chosen from all, or NIL */
#define MS_FOCUS     0x5763     /* to the screen manager: another program is active, see app_focus() */
#define MS_WORKSPACE 0x5753     /* to a desktop: word 3: 0: open a workspace, 1: close its own */
BOOL ws_newcolours(void);
void ws_syscolours(void);
void ws_ended(WSPACE *w);
void ws_again(void);
WORD ws_exec(WORD doex, WORD isgem, WORD isover, const char *pcmd, const char *ptail);
#if CONF_WITH_LAYERS
void ws_travel(void);
BOOL ws_wintaken(WORD wh);
#endif
WORD ws_write(WORD op, WORD n, const char *pcmd, const char *ptail);
#endif
#if !CONF_WITH_LAYERS
# define ws_wintaken(wh)    FALSE
#endif

#endif /* GEMWS_H */
