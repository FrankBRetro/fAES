/*
 * deskmain.h - the header for EmuDesk's deskmain.c
 *
 * Copyright (C) 2002-2022 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef _DESKMAIN_H
#define _DESKMAIN_H

/* architectural */
#define CHAR_WIDTH      8   /* in pixels */

/* menu shortcut specifications */
#define SHORTCUT_SIZE   3   /* allow for ' ^X' in menu items */
#define NUM_SHORTCUTS   33

extern char     gl_amstr[4];
extern char     gl_pmstr[4];

extern WORD     gl_apid;

extern UBYTE    menu_shortcuts[NUM_SHORTCUTS];
extern const UBYTE shortcut_mapping[NUM_SHORTCUTS];

extern GRECT    gl_savewin[];
extern GRECT    gl_normwin;


WORD hndl_msg(void);
BOOL deskmain(void);
void align_title(OBJECT *tree);
void install_shortcuts(void);

#if CONF_DESK_STANDALONE
BOOL has_workspaces(WORD *mine);
#endif

#if CONF_DESK_STANDALONE
void desk_tell_others(const char *path);
struct _applstr;
void desk_installed(const struct _applstr *pa, const char *olddata, BOOL removed);

/* from another desktop, words 3, 4 are the address of an INSTBLOCK */
#define MS_SHORTCUT  0x575e             /* from LAUNCH.ACC: app_shortcut() */
#define MS_DOCK      0x575f             /* from LAUNCH.ACC: it has a dock with the groups, or no longer */
#define MS_INSTALLED 0x5758             /* installed applications: app_share() */
#define MS_INSTDONE  0x5759             /* they are copied: free the block */
#define MS_INSTASK   0x575a             /* a new desktop: which ones do you have? */
#endif

#endif  /* _DESKMAIN_H */
