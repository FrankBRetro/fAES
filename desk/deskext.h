/*
 * deskext.h - public-interface replacements for the standalone desktop
 *
 * Copyright (C) 2026 Francis C Bullen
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

/*
 * The desktop can also be a native program of SpriNTtoMac (its native/desk): then a pointer has 64 bits, and a word its
 * low byte first.  What the machine reads, or has written, goes through these.  For an Atari they are nothing at all.
 */
#ifdef __SPRINT64__
#include "desk64.h"
typedef int LONG32;
typedef unsigned int ULONG32;
#define BE16(x)         ((UWORD)__builtin_bswap16((UWORD)(x)))
#define BE32(x)         ((ULONG32)__builtin_bswap32((ULONG32)(x)))
#define POINTER(hi, lo) d64_at((ULONG32)MAKE_ULONG(hi, lo))
#define ADDRESS(p)      ((LONG)d64_address(p))
#define TURN(p, n)      acc_turn(p, (n) / 2)        /* so many bytes of words, there and back */
#else
typedef LONG LONG32;
typedef ULONG ULONG32;
#define BE16(x)         (x)
#define BE32(x)         (x)
#define POINTER(hi, lo) ((void *)MAKE_ULONG(hi, lo))
#define ADDRESS(p)      ((LONG)(p))
#define TURN(p, n)      do { } while (0)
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
