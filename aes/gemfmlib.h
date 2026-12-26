/*
 * gemfmlib.h - header for EmuTOS AES Form Library functions (excluding form_alert())
 *
 * Copyright (C) 2002-2020 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMFMLIB_H
#define GEMFMLIB_H

#include "gemws.h"

BOOL fm_modal(void);
void fm_setown(AESPD *p, const GRECT *pr);
void fm_gone(AESPD *p);


extern BOOL fm_crit;
DLG *fm_focus(void);
BOOL fm_waits(AESPD *p);
AESPD *fm_click(WORD x, WORD y);
void fm_front(AESPD *p, BOOL bell);
void fm_forget(void);
BOOL fm_covers(void);
BOOL fm_alone(void);
void fm_begin(void);
void fm_end(void);
BOOL fm_open(GRECT *pt);
BOOL fm_close(GRECT *pt);
void fm_suspend(WORD *pml, WORD *pupd);
void fm_resume(WORD ml, WORD upd);

void fm_own(WORD beg_ownit);

WORD fm_keybd(OBJECT *tree, WORD obj, WORD *pchar, WORD *pnew_obj);
WORD fm_button(OBJECT *tree, WORD new_obj, WORD clks, WORD *pnew_obj);
WORD fm_do(OBJECT *tree, WORD start_fld);
WORD fm_dial(WORD fmd_type, GRECT *pi, GRECT *pt);
WORD fm_show(WORD string, WORD *pwd, WORD level);
WORD eralert(WORD n, WORD d);
WORD fm_error(WORD n);

#endif
