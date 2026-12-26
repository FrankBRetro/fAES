/*
 * gemmint.h - MiNT support for the AES (see doc/mint-aes-plan.txt)
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMMINT_H
#define GEMMINT_H

#include "struct.h"
#include "gemsuper.h"

/*
 * MiNT version from the 'MiNT' cookie (major << 8 | minor), or 0 when the
 * AES is not running under MiNT.  Everything MiNT-specific in the AES is
 * conditional on this, so without MiNT the AES behaves exactly as before.
 */
extern UWORD gl_mint;
extern BOOL gl_sprint;
extern BOOL mint_late;

/*
 * MiNT version needed by the AES in MiNT mode: Psemaphore() needs 0.92.
 * The cookie holds the major version in the high byte and the minor
 * version as a number in the low byte (1.04 is 0x0104, 0.92 is 0x005c).
 * All MiNT versions shipped with MultiTOS (1.0x) are above this.
 */
#define MINT_MIN_VERSION    0x005c

/*
 * AESPDs for other MiNT processes in MiNT mode (each is an AESPROCESS,
 * about 8.5 KB with its stack): MINT_NUM_PDS are allocated when the AES
 * starts, and more when needed, up to MINT_MAX_PDS (see mint_grow()), or
 * as many as there can be processes where that is more than usual
 * (SpriNTtoMac): gl_maxpds
 */
#ifndef MINT_NUM_PDS
#define MINT_NUM_PDS        2
#endif
#ifndef MINT_MAX_PDS
#define MINT_MAX_PDS        30
#endif

extern WORD gl_maxpds;

/* index of the first pool AESPD; equal to totpds without MiNT */
extern WORD gl_poolfirst;

/* UDA of the AES process calling dos_exec(), for gemstart.S */
extern UDA *gl_execuda;

void mint_init(void);
void mint_exit(void);
WORD mint_poolsize(void);
void mint_setaccs(WORD n);
BOOL mint_accs_ready(UWORD bitmask);
AESPD *mint_extpd(WORD i);
BOOL mint_grow(WORD me);
void mint_wakesm(void);
void mint_forget(AESPD *p);

/*
 * The AES lock: in MiNT mode, held by the process executing AES code.
 * Without MiNT these do nothing.  Calls may nest within one process.
 */
void aes_lock(void);
void aes_unlock(void);

/* the calling process's MiNT process id, or -1 without MiNT */
WORD mint_getpid(void);
WORD mint_getprog(void);
void mint_term(WORD pid);
WORD mint_find(WORD id, BOOL ours);

/*
 * Running AES calls from several MiNT processes (MiNT mode only, see
 * gemmint.c): the trap entry and exit, the dispatcher's wait, and the
 * points where an AES process leaves AES code.
 */
WORD mint_trap_enter(WORD opcode, AESPB *pb);   /* called from gemdosif.S */
void mint_trap_exit(void);                      /* called from gemdosif.S */
void mint_to_user(void);                        /* called from gemasm.S */
void mint_claim(void);
void mint_release(void);
BOOL mint_sleep(WORD me);
void mint_ready(AESPD *p);
BOOL mint_reap(void);
BOOL mint_children(WORD me);
void mint_nap(void);
BOOL mint_alive(WORD pid);
WORD mint_poolcount(void);

/*
 * The screen manager process (gemmint.c): its memory block, the basepage
 * and a stack; sm_start in gemstart.S puts its stack at the end of the
 * block, so keep the two in step
 */
#define MINT_SM_BLOCK       (256 + 4096)
void mint_sm_start(void);
void mint_sm_main(void) NORETURN;   /* called from gemstart.S */
void mint_sm_stop(void);
extern void sm_start(void);         /* gemstart.S */
void mint_limits(LONG limit, WORD nice);
WORD mint_launch(char *path, char *name, const char *tail, const char *env, const char *dir, BOOL isacc);
BOOL mint_owns(AESPD *p, WORD pid);

#endif /* GEMMINT_H */
