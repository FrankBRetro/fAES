/*
 * deskclip.h - files and folders: cut, copy and paste, also to and from the Mac
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */
#ifndef _DESKCLIP_H
#define _DESKCLIP_H

#if CONF_WITH_WALLPAPER         /* the desktop of SpriNTtoMac */

/* these come after the last object of the menu that the resource has */
#define CLIP_ITEMS  4           /* the line above them, too */
extern WORD clip_first;         /* the number of that line */
#define CUTITEM     (clip_first+1)
#define COPYITEM    (clip_first+2)
#define PASTITEM    (clip_first+3)

OBJECT *clip_menu(OBJECT *tree);                /* the menu with our items */
void clip_shortcuts(OBJECT *tree);              /* ^X... behind them, as far as the user has not given those to others */
WORD clip_shortcut(OBJECT *tree, WORD letter);  /* 'X': the item, or -1 */
void clip_enable(OBJECT *tree, WORD selected, BOOL window);
BOOL clip_item(WORD item, WNODE *pw);           /* FALSE: that is not one of ours */

#endif
#endif
