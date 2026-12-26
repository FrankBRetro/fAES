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

extern WORD     gl_dafirst;


BOOL do_chg(OBJECT *tree, WORD iitem, UWORD chgvalue,
             WORD dochg, WORD dodraw, WORD chkdisabled);

#if CONF_WITH_MENU_EXTENSION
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
BOOL mn_showother(AESPD *gone);
void mn_init(void);
AESPD *mn_deskapp(WORD *item, BOOL *isapp);
void mn_switchto(AESPD *p);
#if CONF_WITH_WORKSPACES
/* the submenu of a program in the Desk menu */
#define APM_SHOW    1
#define APM_HIDE    2
#define APM_OTHERS  3
/*                  4: a line */
#define APM_ALL     5
#define APM_TIDY    6
#define APM_COUNT   6
BOOL mn_appaction(OBJECT *tree, AESPD **app);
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
#define WSM_LAYERS  4
BOOL mn_wshit(WORD x, WORD y);
void mn_wsdo(WSPICK *pick);
#endif
void mn_getownid(AESPD **owner,WORD *id,WORD item);


#endif
