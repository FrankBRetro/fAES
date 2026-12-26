/*
 * aesprg.h - the AES as a program loaded from disk (aesext.c, loadaes.mk)
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef AESPRG_H
#define AESPRG_H

#ifndef CONF_AES_LOADABLE
# define CONF_AES_LOADABLE 0
#endif

#if CONF_AES_LOADABLE
void aesprg_init(void);
void aesprg_off(void);         /* switch the machine off */
UWORD aes_palette(WORD pen);
ULONG aes_palette32(WORD pen);
void aes_purewhite(BOOL on);
#endif

#endif /* AESPRG_H */
