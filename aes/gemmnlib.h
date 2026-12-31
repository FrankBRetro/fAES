/*
 * gemmnlib.h - header for EmuTOS AES Menu Library functions
 *
 * Copyright (C) 2002-2022 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMMNLIB_H
#define GEMMNLIB_H

/* thickness of menu outline */
#define MENU_THICKNESS  1

#include "gemws.h"

WORD mn_dafirst(void);


BOOL do_chg(OBJECT *tree, WORD iitem, UWORD chgvalue,
             WORD dochg, WORD dodraw, WORD chkdisabled);

#if CONF_WITH_MENU_EXTENSION
extern BOOL mn_onlybar;
WORD mn_do(WORD *ptitle, WORD *pitem, OBJECT **ptree);
#else
WORD mn_do(WORD *ptitle, WORD *pitem);
#endif

void mn_bar(OBJECT *tree, WORD showit);
void mn_cleanup(void);
void mn_unregister(void);
void mn_acclose(BOOL apterm, WORD reason);
void mn_handover(AESPD *gone);
void mn_followtop(void);
BOOL mn_background(OBJECT *tree);
OBJECT *mn_shown(void);
void mn_again(void);
void mn_bare(void);
BOOL mn_showother(AESPD *gone);
void mn_init(void);
AESPD *mn_deskapp(WORD *item, BOOL *isapp);
void mn_tables(BOOL on);
void mn_number(char *d, LONG value);
void mn_switchto(AESPD *p);
void app_name(AESPD *p, char *d, WORD width);
#if CONF_WITH_WORKSPACES
/* the submenu of a program in the Desk menu */
#define APM_SHOW    1
#define APM_HIDE    2
#define APM_OTHERS  3
/*                  4: a line */
#define APM_ALL     5
#define APM_TIDY    6
#define APM_COUNT   6
WORD mn_deskspace(WORD item);
#endif
WORD mn_register(WORD pid, char *pstr);
#if CONF_WITH_WORKSPACES
/* what was chosen in the menu for workspaces */
typedef struct
{
    WORD    op;                 /* WSM_xxx */
    WORD    num;                /* the workspace, */
    AESPD   *app;               /* ... a program in it, or NULL */
} WSPICK;
#define WSM_NONE    0
#define WSM_SHOW    1
#define WSM_NEW     2
#define WSM_CLOSE   3
#define WSM_SMALL   5           /* in a window, or as large as the picture */
#define WSM_ALLWIN  6           /* side by side: all windows, */
#define WSM_ITSWIN  7           /* those of the program that has the menu, */
#define WSM_ALLWS   8           /* all workspaces */
#define WSM_LAYERS  4
#define WSM_HIDE    9           /* the program that has the menu, */
#define WSM_OTHERS  10          /* all but that, */
#define WSM_HIDEALL 11          /* all but the desktop */
#define WSM_SHOWALL 12
#define WSM_LAUNCH  13          /* the launcher */
#define WSM_TIDY    15
#define WSM_FOCUS   16          /* only the active program is to be seen, on or off */
#define WSM_DESK    14          /* all windows away, or those back */
void ws_chosen(WSPICK *pick);           /* does it: in gemctrl.c */
BOOL mn_onws(WORD x, WORD y);
BOOL mn_wsclick(WORD x, WORD y);
BOOL mn_wshit(void);
BOOL mn_onplace(WORD x, WORD y);
WORD mn_idle(MOBLK *titles, MOBLK *leave, MOBLK *other);
WORD mn_place(WORD w, const ULONG *pic);
AESPD *mn_whose(WORD n, GRECT *t);
void mn_noplace(AESPD *p);
void mn_places(void);
BOOL mn_placehit(WORD x, WORD y, WORD buttons);
void mn_wsdo(WSPICK *pick);
#endif
void mn_getownid(AESPD **owner,WORD *id,WORD item);


#endif
