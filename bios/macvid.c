/*
 * macvid.c - the screen of SpriNTtoMac: 16 or 32 bits, any size
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * See include/macvid.h
 */

#include "emutos.h"
#include "biosdefs.h"
#include "intmath.h"
#include "natfeat.h"
#include "macvid.h"

#if CONF_WITH_MACVID

WORD macvid_mode;
BOOL macvid_there;

LONG macvid_vdi;

static LONG id;
static WORD boot_mode;
static MACINFO info;
static const void *phys;

BOOL macvid_init(void)
{
    macvid_mode = boot_mode = 0;
    macvid_vdi = 0;
    phys = NULL;
    id = has_natfeats() ? NFID("SPRINTTOMAC") : 0;
    if (id)
        boot_mode = NFCall(id | MV_INFO, &info);

    /* 0x4000: draw with the VDI's own code, to compare (not with 32 bits) */
    macvid_there = (id != 0) && !(boot_mode & 0x4000);
    boot_mode &= ~0x4000;

    return macvid_there;
}


/*
 * The code for a key that goes up can come late, or not at all: ask before a
 * key is repeated
 */
BOOL macvid_keyup(UBYTE scancode)
{
    return id && (NFCall(id | MV_KEYUP, (LONG)scancode) == 1);
}


UBYTE macvid_typed(void)
{
    static ULONG number;
    UBYTE c = id ? (UBYTE)NFCall(id | MV_TYPED, number + 1) : 0;

    if (c)
        number++;

    return c;
}


void *macvid_ramtop(void *top)
{
    if (id && info.vram && ((ULONG)top > (ULONG)info.vram))
        return info.vram;
    return top;
}


BOOL macvid_is_mode(WORD mode)
{
    return id && (mode > 0) && ((mode & ~(VIDEL_BPPMASK|MACVID_SIZES)) == MACVID_MODE)
        && (((mode & VIDEL_BPPMASK) == VIDEL_TRUECOLOR) || ((mode & VIDEL_BPPMASK) == MACVID_32BPP));
}


static WORD planes(WORD mode)
{
    return ((mode & VIDEL_BPPMASK) == MACVID_32BPP) ? 32 : 16;
}


static void size(WORD mode, UWORD *width, UWORD *height)
{
    static const UWORD widths[] = MACVID_WIDTHS, heights[] = MACVID_HEIGHTS;
    WORD n = (mode & MACVID_SIZES) / MACVID_SIZE;

    *width = n ? widths[n-1] : info.width;
    *height = n ? heights[n-1] : info.height;
}


static void show(void)
{
    UWORD width, height;

    size(macvid_mode, &width, &height);
    NFCall(id | MV_SHOW, phys, (LONG)width, (LONG)height,
            macvid_mode ? (LONG)planes(macvid_mode) : 0L);
}


WORD macvid_setmode(WORD mode)
{
    WORD old = macvid_mode;

    macvid_mode = macvid_is_mode(mode) ? mode : 0;
    /*
     * always: the AES has a copy of the TOS's variables for each workspace, so
     * the mode may be the right one already while the Mac shows another
     */
    if (id)
        show();

    return old;
}


BOOL macvid_boot(void)
{
    if (!macvid_is_mode(boot_mode))
        return FALSE;
    phys = macvid_vram();
    macvid_setmode(boot_mode);

    return TRUE;
}


LONG macvid_size(WORD mode)
{
    UWORD width, height;

    size(mode, &width, &height);
    return muls(width, planes(mode) / 8) * height;
}


void macvid_info(UWORD *p, UWORD *width, UWORD *height)
{
    *p = planes(macvid_mode);
    size(macvid_mode, width, height);
}


void macvid_setphys(const void *addr)
{
    phys = addr;
    if (id && macvid_mode)
        show();
}


const void *macvid_phys(void)
{
    return phys;
}


/*
 * the screen: not right behind the memory for programs, as one that draws
 * above the screen without clipping would hit their stacks
 */
#define GAP 0x20000L

void *macvid_vram(void)
{
    return (UBYTE *)info.vram + GAP;
}


void macvid_vditab(const VDITAB *table)
{
    macvid_vdi = (macvid_there && NFCall(id | MV_VDITAB, table)) ? (id | MV_VDI) : 0;
}


LONG macvid_op(WORD what, MACOP *op)
{
    return NFCall(id | what, op);
}

#endif /* CONF_WITH_MACVID */
