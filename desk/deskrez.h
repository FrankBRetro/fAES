/*
 * deskrez.h - the header for EmuDesk's deskrez.c
 *
 * Copyright (C) 2012-2020 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef _DESKREZ_H
#define _DESKREZ_H

int change_resolution(WORD *newres,WORD *newmode);
WORD workspace_resolution(void);
void resolution_name(WORD mode, char *s);
extern BOOL other_layers;
#if CONF_WITH_MACVID || CONF_DESK_STANDALONE
void mac_object(OBJECT *tree, WORD i, WORD parent, UWORD type, UWORD flags, LONG spec,
                WORD x, WORD y, WORD w, WORD h);
#endif

#endif  /* _DESKREZ_H */
