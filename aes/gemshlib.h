/*
 * gemshlib.h - header for EmuTOS AES Shell Library functions
 *
 * Copyright (C) 2002-2020 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMSHLIB_H
#define GEMSHLIB_H

extern char     *ad_stail;

extern WORD     gl_changerez;
extern WORD     gl_nextrez;

void sh_read(char *pcmd, char *ptail);
#define DISK_DESKTOP    "EMUDESK.PRG"
extern char sh_desktop[];               /* the same with its path, once it has been found */

void sh_cnf(void);
void sh_cnfrun(void);
WORD sh_tellall(WORD *msg, AESPD *not);
WORD sh_write(WORD doex, WORD isgem, WORD isover, const char *pcmd, const char *ptail);
WORD sh_get(void *pbuffer, WORD len);

extern BOOL gl_shell_running;
void sh_put(const void *pdata, WORD len);
void sh_tographic(void);

char *sh_name(char *ppath);
#define LEN_ROOT 48
void sh_root(char *out, const char *name);
void sh_envrn(char **ppath, const char *psrch);
BOOL sh_ownenv(void);

WORD sh_find(char *pspec);
BOOL sh_sdcheck(void);       /* MiNT mode */

void sh_rdef(char *lpcmd, char *lpdir);
void sh_wdef(const char *lpcmd, const char *lpdir);

void sh_main(BOOL isauto, BOOL isgem);
BOOL sh_isoff(void);

LONG aes_run_rom_program(PRG_ENTRY *entry);
#endif
