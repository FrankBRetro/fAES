/*
 * gemplane.h - workspaces that use fewer planes than the ST's screen has
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef GEMPLANE_H
#define GEMPLANE_H

#include "gemws.h"

#if CONF_WITH_WORKSPACES
BOOL pl_vdi(WSPACE *w, WORD **pb, BOOL aes);
void pl_opening(WSPACE *w, WORD **pb, WORD *keep);
void pl_opened(WSPACE *w, WORD **pb, const WORD *keep);
void pl_closed(WORD handle);
void pl_palette(WSPACE *w, BOOL same);
WORD pl_pens(WSPACE *w);
WORD pl_pen(WSPACE *w, WORD i);
#endif

#endif
