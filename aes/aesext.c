/*
 * aesext.c - what the loadable AES needs from elsewhere
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * Only part of the AES that is loaded from disk (loadaes.mk,
 * CONF_AES_LOADABLE=1).  The AES in the ROM calls a few BIOS and VDI
 * routines and looks at a few of their variables directly.  Here are
 * the same names, made of documented calls only, so that the AES runs on
 * any TOS.
 */

/* #define ENABLE_KDEBUG */

#include "emutos.h"
#include "obdefs.h"
#include "aesext.h"
#include "aesdefs.h"
#include "biosdefs.h"
#include "biosext.h"
#include "biosbind.h"
#include "xbiosbind.h"
#include "bdosbind.h"
#include "gemdos.h"
#include "cookie.h"
#include "has.h"
#include "aesprg.h"
#include "gsx2.h"
#include "gsxdefs.h"
#include "gemgsxif.h"
#include "macvid.h"

#if CONF_AES_LOADABLE

UBYTE bootflags;                /* 0: nothing is to be skipped */
int has_blitter;
WORD bootdev;
int has_videl;
int has_tt_shifter;
BOOL gl_ste;                    /* the shifter of an STE: ws_slide() */
WORD ws_longframe;              /* gemdosif.S: 68010 and up */

/* the cookie jar, or NULL */
static struct cookie *jar;

static BOOL get_cookie(ULONG tag, ULONG *value)
{
    struct cookie *c;

    if (jar)
        for (c = jar; c->tag; c++)
            if (c->tag == tag)
            {
                *value = c->value;
                return TRUE;
            }

    return FALSE;
}


/* called from gem_main() */
void aesprg_init(void)
{
    ULONG vdo = 0, cpu = 0;

    bootdev = *(volatile WORD *)0x446;     /* _bootdev; supervisor mode */
    jar = (struct cookie *)Setexc(0x5a0/4, (LONG)-1);
    get_cookie(COOKIE_VDO, &vdo);
    has_videl = (vdo >> 16) == 3;
    gl_ste = (vdo >> 16) == 1;
    has_tt_shifter = (vdo >> 16) == 2;
    get_cookie(0x5f435055UL, &cpu);         /* _CPU */
    ws_longframe = cpu != 0;
    /* TOS before 1.02 has no Blitmode(): it returns the opcode or 0 */
    has_blitter = (Blitmode(-1) & 2) ? 1 : 0;
}


BOOL nvdi_cookie_present(void)
{
    ULONG dummy;

    return get_cookie(COOKIE_NVDI, &dummy);
}


/*
 * is this address part of the ROM?  No: this keeps gsx_init() from calling
 * vex_wheelv(), which only EmuTOS's VDI knows
 */
BOOL is_text_pointer(const void *p)
{
    return FALSE;
}


/*
 * Only emulators can be switched off by software: they have the native feature
 * NF_SHUTDOWN, and the cookie __NF for those who want to use it.
 */
struct nf_cookie
{
    ULONG magic;                            /* 0x20021021 */
    LONG (*nf_id)(const char *);
    LONG (*nf_call)(LONG id, ...);
};

static LONG shutdown_id(struct nf_cookie **pnf)
{
    const ULONG *jar = *(ULONG **)0x5a0L;   /* we run in supervisor mode */

    if (!jar)
        return 0;
    while (jar[0] && (jar[0] != 0x5f5f4e46L))   /* '__NF' */
        jar += 2;
    if (!jar[0] || !jar[1])
        return 0;
    *pnf = (struct nf_cookie *)jar[1];
    if ((*pnf)->magic != 0x20021021L)
        return 0;

    return (*pnf)->nf_id("NF_SHUTDOWN");
}


BOOL can_shutdown(void)
{
    struct nf_cookie *nf;

    return shutdown_id(&nf) > 0;
}


static LONG kernel_shutdown(void)
{
    register LONG ret __asm__("d0");

    __asm__ volatile
    (
        "clr.l   -(sp)\n\t"
        "move.w  #0x151,-(sp)\n\t"          /* Shutdown(0) */
        "trap    #1\n\t"
        "addq.l  #6,sp"
    : "=d"(ret)
    :
    : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
    );

    return ret;
}


/* all programs have ended, and so has the AES: the last thing that it does */
void aesprg_off(void)
{
    struct nf_cookie *nf;
    LONG id;

    dos_conws("\033E\033fShutting down...\r\n");
    kernel_shutdown();                      /* writes what is not on the disks yet */
    id = shutdown_id(&nf);                  /* the kernel doesn't know that call */
    if (id > 0)
        nf->nf_call(id, 0L);
}


void set_cache(WORD enable)
{
}


/* like the EmuTOS BIOS's vfixmode(): the mode as this monitor needs it */
static WORD falcon_mode(WORD mode, WORD now)
{
    WORD monitor = VgetMonitor();

    mode = (mode & ~VIDEL_PAL) | (now & VIDEL_PAL);
    if (((mode & VIDEL_VGA) != 0) != (monitor == MON_VGA))
        mode ^= VIDEL_VERTICAL | VIDEL_VGA;
    if (mode & VIDEL_COMPAT)
    {
        if (((mode & VIDEL_BPPMASK) == 0) == (monitor == MON_VGA))
            mode &= ~VIDEL_VERTICAL;
        else
            mode |= VIDEL_VERTICAL;
    }

    return mode;
}


/*
 * the resolution wished for in EMUDESK.INF: 0 if it is the present one or not
 * possible, else the value to use (0xffXX: Setscreen() value XX, or > 0: a Falcon
 * mode)
 */
WORD check_moderez(WORD moderez)
{
    WORD rez, now = Getrez();

    if (has_videl)
    {
        now = VsetMode(-1);             /* the present mode */
        if ((moderez <= 0) || (VgetMonitor() == MON_MONO))
            return 0;
        if ((moderez & ~(VIDEL_BPPMASK|MACVID_SIZES)) == MACVID_MODE)
        {
            /* SpriNTtoMac's: only there, where 1024x768 can have 32 bits */
            if (VgetSize(MACVID_MODE | 3 * MACVID_SIZE | MACVID_32BPP) != 1024L * 768 * 4)
                return 0;
            return (moderez == now) ? 0 : moderez;
        }
        rez = falcon_mode(moderez, now);
        return (rez == now) ? 0 : rez;
    }
    if (moderez > 0)            /* that is a Falcon mode */
        return 0;
    rez = moderez & 0x00ff;
    if ((now == 2) || (now == 6) || (rez == 2) || (rez == 6))
        return 0;               /* a high resolution monitor */

    return (rez == now) ? 0 : (0xff00 | rez);
}


/* Setscreen() of a TOS in ROM keeps the palette: nothing to do */
void initialise_palette_registers(WORD rez, WORD mode)
{
}


/*
 * colour icons on a 16-bit screen: the RGB565 value of VDI pen 'pen'
 */
UWORD aes_palette(WORD pen)
{
    contrl[0] = 26;             /* vq_color() */
    contrl[1] = 0;
    contrl[3] = 2;
    contrl[6] = gl_handle;
    intin[0] = pen;
    intin[1] = 1;               /* the colour really shown */
    gsx2();

    return (((intout[1] * 31L + 500) / 1000) << 11) | (((intout[2] * 63L + 500) / 1000) << 5)
            | ((intout[3] * 31L + 500) / 1000);
}


/*
 * With 16 and 32 bits a colour icon is ANDed with a white shape of it.  That needs
 * all bits, but pen 0 may be another colour, as with a theme: so it is white until
 * 'on' is FALSE.  Nothing on the screen changes with that.
 */
void aes_purewhite(BOOL on)
{
    static WORD was[3];
    static BOOL other;
    WORD i;

    if (on)
    {
        contrl[0] = 26;         /* vq_color() */
        contrl[1] = 0;
        contrl[3] = 2;
        contrl[6] = gl_handle;
        intin[0] = 0;
        intin[1] = 0;
        gsx2();
        for (i = 0, other = FALSE; i < 3; i++)
        {
            was[i] = intout[i + 1];
            if (was[i] != 1000)
                other = TRUE;
        }
    }
    if (!other)
        return;
    contrl[0] = 14;             /* vs_color() */
    contrl[1] = 0;
    contrl[3] = 4;
    contrl[6] = gl_handle;
    intin[0] = 0;
    for (i = 0; i < 3; i++)
        intin[i + 1] = on ? 1000 : was[i];
    gsx2();
}


/* aes_palette() for 32 bits */
ULONG aes_palette32(WORD pen)
{
    aes_palette(pen);           /* leaves it in intout */

    return ((intout[1] * 255L + 500) / 1000 << 16) | ((intout[2] * 255L + 500) / 1000 << 8)
            | ((intout[3] * 255L + 500) / 1000);
}


/* the AES prints nothing on a debugger's console here */
int kprintf(const char *fmt, ...)
{
    return 0;
}


void panic(const char *fmt, ...)
{
    (void)Cconws("AES: internal error\r\n");
    for (;;)
        ;
}

#endif /* CONF_AES_LOADABLE */
