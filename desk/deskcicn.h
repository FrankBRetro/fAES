/*
 * deskcicn.h - the colour icons of the desktop
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef _DESKCICN_H
#define _DESKCICN_H

#if CONF_DESK_STANDALONE

#define NUM_CICN    9           /* IG_HARD to IG_DOCU, IG_HELP */
#define CICN_SIZE   32          /* wide and high */

/* made by tools/mkcicons.py */
typedef struct
{
    UBYTE colour[15][3];                        /* red, green, blue for 1 to 15 */
    UBYTE dots[CICN_SIZE * CICN_SIZE / 2];      /* two in a byte, 0: nothing there */
} CICNDATA;

extern const CICNDATA cicn_data[NUM_CICN];
extern const ICONBLK help_icon;                 /* IG_HELP in black and white */

#endif

#endif  /* _DESKCICN_H */
