/*
 * gemqueue.h - header for EmuTOS AES queue management functions
 *
 * Copyright (C) 2002-2020 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMQUEUE_H
#define GEMQUEUE_H

void aqueue(WORD isqwrite, EVB *e, LONG lm);
BOOL aq_redraws(AESPD *p, WORD wh, GRECT *pt);
BOOL aq_post(AESPD *p, WORD *msg);
BOOL aq_renew(AESPD *p, WORD *msg);
void aq_term(AESPD *p, WORD reason);

#endif
