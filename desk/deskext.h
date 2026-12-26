/*
 * deskext.h - public-interface replacements for the standalone desktop
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef _DESKEXT_H
#define _DESKEXT_H

/*
 * CONF_DESK_STANDALONE is set by "make emudesk" when building the
 * desktop as a separate program (EMUDESK.PRG) that only uses the
 * documented AES/VDI/GEMDOS/BIOS/XBIOS interfaces.
 */
#ifndef CONF_DESK_STANDALONE
# define CONF_DESK_STANDALONE 0
#endif

#if CONF_DESK_STANDALONE

/* maximum points per gsx_pline() call (same limit as the AES: ptsin[20]) */
#define MAX_DESK_PLINE  10

void desk_ext_init(void);   /* call after graf_handle() */
void aes_pens(WORD pens[16][3]);
void desk_ext_term(void);   /* call before appl_exit() */

#if CONF_WITH_CACHE_CONTROL
LONG desk_get_cacr(void);   /* must be called via Supexec() */
#endif

#endif /* CONF_DESK_STANDALONE */

/* 0: another system, 1: SpriNT, 2: SpriNTtoMac */
WORD which_system(void);

#endif /* _DESKEXT_H */
