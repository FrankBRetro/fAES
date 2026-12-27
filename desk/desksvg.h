/*
 * desksvg.h - icons as SVG, with all pixels of the Mac's display (SpriNTtoMac)
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef _DESKSVG_H
#define _DESKSVG_H

#if CONF_WITH_WALLPAPER

void svg_start(void);                       /* reads what there is, once */
/* ib gets the picture with that name, "DISK" or "=OFFICE", if there is one */
BOOL svg_name(ICONBLK *ib, const char *name);
/* the same for a program: C:\ICONS\NAME.SVG or NAME.SVG beside it.  dir may be NULL: it is in name */
BOOL svg_program(ICONBLK *ib, const char *dir, const char *name);
void svg_builtin(ICONBLK *ib, WORD icon);   /* one of the first ones, IG_xxx */

/*
 * icons that are dragged: what is selected below root follows the mouse, one sees through it.
 * FALSE: not on this screen
 */
BOOL svg_hold(OBJECT *tree, WORD root);
void svg_move(WORD dx, WORD dy);            /* so far from where they were */
void svg_release(void);
void svg_land(const OBJECT *tree, WORD obj);        /* it was dropped there: it bounces */

#else

#define svg_hold(tree, root)        FALSE
#define svg_move(dx, dy)
#define svg_release()
#define svg_land(tree, obj)
#define svg_start()
#define svg_name(ib, name)          FALSE
#define svg_program(ib, dir, name)  FALSE
#define svg_builtin(ib, icon)

#endif

#endif  /* _DESKSVG_H */
