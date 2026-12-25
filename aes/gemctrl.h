/*
 * gemctrl.h - header for EmuTOS AES control manager
 *
 * Copyright (C) 2002-2022 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMCTRL_H
#define GEMCTRL_H

#include "gemws.h"

void ct_chgown(AESPD *mpd, GRECT *pr);
void ct_mouse(WORD grabit);
void ctlmgr(void);

#endif
