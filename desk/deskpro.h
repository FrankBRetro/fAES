/*
 * deskpro.h - the header for EmuDesk's deskpro.c
 *
 * Copyright (C) 2002-2020 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef _DESKPRO_H
#define _DESKPRO_H

#if CONF_DESK_LONGNAMES
extern char *tail_name;
#endif
#if CONF_DESK_STANDALONE
struct _applstr;
extern struct _applstr *pro_space;     /* the next one gets the workspace of this anode */
extern BOOL pro_small;                 /* its workspace is shown in a window */
extern WORD pro_nice;                  /* for the program that starts next */
extern WORD pro_cpu;                   /* CPU_... (deskclip.h) for the next one, or 0 */
extern BOOL pro_coarse;                /* the next one has no finer text */
extern UWORD pro_tosmode;       /* AF_TOSLOW or AF_TOSMED: the next one gets a workspace */
#endif
#if CONF_DESK_STANDALONE
char *text_viewer(void);
#endif
WORD pro_run(WORD isgraf, char *cmd, char *tail, WORD wh, WORD curr);

#endif  /* _DESKPRO_H */
