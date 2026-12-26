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

#if CONF_DESK_STANDALONE

#define WALL_COLOURS -1         /* wall_dialog(): the user wants the other dialog */

BOOL wall_can(void);            /* this screen can have one */
void wall_background(void);     /* put it into the desktop's tree */
void wall_glass(WORD handle);   /* one of our windows is new */
char *wall_read(char *pcurr);   /* the line of EMUDESK.INF, behind #J ... */
char *wall_write(char *pcurr);  /* ... and all of it */
WORD wall_dialog(void);

#endif

#endif  /* _DESKWALL_H */
