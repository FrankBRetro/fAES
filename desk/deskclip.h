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

/*
 * Programs that have a version for the computer's own processor behind the one for the 68030
 * (SpriNTtoMac, native/mail.h): which one shall run?  The file itself says that
 */
#define CPU_ITEMS   2           /* "Open natively" and "Open as 68030", below "Open" */
extern WORD cpu_items;      /* so many of them are in the menu: none, if it is not for tests */
#define CPU_NATIVE  1
#define CPU_68030   2
WORD fat_cpu(const char *path);                 /* CPU_..., or 0: there is only one */
void fat_set(const char *path, WORD cpu);
char *cpu_env(const char *old, WORD cpu);       /* an environment that says it for one start.  dos_free() it; NULL: no memory */

#endif
#endif
