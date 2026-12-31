/*
 * deskwall.h - a picture behind the desktop (SpriNTtoMac)
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef _DESKWALL_H
#define _DESKWALL_H

#if CONF_WITH_WALLPAPER

#include "gsxdefs.h"

#define WALL_COLOURS -1         /* wall_dialog(): the user wants the other dialog */

void *wall_named(const char *name, FDB *pic, WORD w, WORD h);
BOOL wall_can(void);
LONG wall_native(LONG what, LONG a, LONG b, LONG c, const void *d, LONG e);            /* this screen can have one */
void wall_background(void);
void wall_chosen(void);     /* put it into the desktop's tree */
void wall_glass(WORD handle);   /* one of our windows is new */
char *wall_read(char *pcurr);   /* the line of EMUDESK.INF, behind #J ... */
char *wall_write(char *pcurr);  /* ... and all of it */
WORD wall_dialog(void);

#else

#define WALL_COLOURS -1
#define wall_can()          FALSE
#define wall_background()
#define wall_glass(handle)
static __inline__ char *wall_read(char *pcurr) { return pcurr; }
static __inline__ char *wall_write(char *pcurr) { return pcurr; }
static __inline__ WORD wall_dialog(void) { return FALSE; }

#endif

#endif  /* _DESKWALL_H */
