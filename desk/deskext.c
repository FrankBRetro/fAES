/*
 * deskext.c - public-interface replacements for the AES, VDI, BIOS and
 *             BDOS internals that the ROM desktop links against directly
 *
 * Copyright (C) 2026 Francis C Bullen
 * Parts of it: Copyright (C) 2002-2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * This module is only compiled into the standalone desktop (EMUDESK.PRG,
 * "make emudesk", CONF_DESK_STANDALONE=1).  The ROM desktop shares the
 * AES's VDI workstation and calls a few AES, BIOS and BDOS routines
 * directly.  A desktop loaded from disk must not do that, so this file
 * provides the same functions (same names, same parameters, same
 * results) built only on documented interfaces:
 *
 *   - its own VDI virtual workstation, reached via trap #2 (d0=0x73)
 *   - AES calls via trap #2 (d0=200), through gembind.c
 *   - GEMDOS (trap #1), BIOS (trap #13) and XBIOS (trap #14)
 *   - documented cookies (_CPU, _VDO, _AKP, __NF) found via Setexc()
 *
 * Most of the drawing code is derived from aes/gemgraf.c and
 * aes/gemgsxif.c, and xlate_obj_array() from aes/gemrslib.c, all by the
 * EmuTOS development team (based on GEM by Digital Research, Inc. and
 * Caldera Thin Clients, Inc.).
 */

/* #define ENABLE_KDEBUG */

#include "emutos.h"
#include "string.h"
#include "obdefs.h"
#include "gsxdefs.h"
#include "aesext.h"
#include "aesdefs.h"
#include "biosdefs.h"
#include "biosext.h"
#include "biosbind.h"
#include "xbiosbind.h"
#include "bdosbind.h"
#include "cookie.h"
#include "has.h"
#include "nls.h"
#include "optimize.h"
#include "aesbind.h"
#include "deskext.h"

#if CONF_DESK_STANDALONE

/*
 * VDI opcodes used here (standard GEM VDI numbering)
 */
#define VDI_V_PLINE         6
#define VDI_V_GTEXT         8
#define VDI_VST_HEIGHT      12
#define VDI_VSL_TYPE        15
#define VDI_VSL_WIDTH       16
#define VDI_VSL_COLOR       17
#define VDI_VST_COLOR       22
#define VDI_VSF_INTERIOR    23
#define VDI_VSF_STYLE       24
#define VDI_VSWR_MODE       32
#define VDI_VQT_ATTRIBUTES  38
#define VDI_V_OPNVWK        100
#define VDI_V_CLSVWK        101
#define VDI_VQ_EXTND        102
#define VDI_VRO_CPYFM       109
#define VDI_VRN_TRNFM       110
#define VDI_VSL_UDSTY       113
#define VDI_VR_RECFL        114
#define VDI_VS_CLIP         129

/*
 * The variables below are the same ones the ROM desktop reads from the
 * AES (see include/gsxdefs.h).  Here they belong to the desktop.
 */
WORD    gl_width;           /* screen width */
WORD    gl_height;          /* screen height */
WORD    gl_wchar;           /* width of character cell (normal font) */
WORD    gl_hchar;           /* height of character cell (normal font) */
WORD    gl_wschar;          /* width of character cell (small font) */
WORD    gl_hschar;          /* height of character cell (small font) */
WORD    gl_wbox;            /* box width */
WORD    gl_hbox;            /* box height */
GRECT   gl_clip;            /* current clipping rectangle */
WORD    gl_nplanes;         /* number of bit planes */
WORD    gl_handle;          /* our VDI workstation handle */
GRECT   gl_rscreen;         /* the entire screen */
GRECT   gl_rfull;           /* the screen except the menu bar */

WORD    contrl[12];
WORD    intin[128];
WORD    ptsin[20];
#ifdef __SPRINT64__
static WORD intout[280];    /* the library of native programs takes all that there is */
static WORD ptsout[32];
#else
static WORD intout[64];
static WORD ptsout[16];
#endif

static void *vdipb[5] = { contrl, intin, ptsin, intout, ptsout };

static WS   desk_ws;        /* our workstation's v_opnvwk() output */
FDB     gl_src, gl_dst;     /* MFDBs for blits & transforms */
static BOOL vwk_open;

/* cached attributes, to avoid unnecessary VDI calls (as in the AES) */
static WORD gl_mode, gl_tcolor, gl_lcolor, gl_fis, gl_patt, gl_font;
static WORD gl_wptschar, gl_hptschar, gl_wsptschar, gl_hsptschar;

/* hardware & system information, from cookies */
static ULONG cpu_cookie;
static ULONG vdo_cookie;
int has_videl;
int has_tt_shifter;
#if CONF_WITH_ALT_RAM
int has_alt_ram;
#endif
UBYTE bootflags;            /* the boot key state is private to the BIOS */

#if CONF_WITH_CACHE_CONTROL
static ULONG cacr_enable;   /* CACR value to use when enabling caches */
#endif


#ifdef __SPRINT64__
static FDB *vdi_from, *vdi_to;          /* of a raster call: contrl[] has no room for them */
#endif

/*
 * call the VDI: trap #2 with d0 = 0x73, d1 -> parameter block
 */
static void vdi(WORD opcode, WORD nptsin, WORD nintin)
{
    contrl[0] = opcode;
    contrl[1] = nptsin;
    contrl[3] = nintin;
    contrl[5] = 0;
    contrl[6] = gl_handle;

#ifdef __SPRINT64__
    d64_vdi(vdipb, vdi_from, vdi_to);
#else
    __asm__ volatile
    (
        "move.l  %0,d1\n\t"
        "moveq   #0x73,d0\n\t"
        "trap    #2"
    :
    : "g"(vdipb)
    : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc"
    );
#endif
}


static void vdi1(WORD opcode, WORD value)
{
    WORD save = intin[0];

    intin[0] = value;
    vdi(opcode, 0, 1);
    intin[0] = save;
}


static void vdi_mfdb(WORD opcode, WORD nptsin, WORD nintin, FDB *src, FDB *dst)
{
#ifdef __SPRINT64__
    vdi_from = src;
    vdi_to = dst;
    vdi(opcode, nptsin, nintin);
    vdi_from = vdi_to = NULL;
#else
    /* the MFDB pointers go in contrl[7..8] and contrl[9..10], high word first */
    contrl[7] = (WORD)((ULONG)src >> 16);
    contrl[8] = (WORD)(ULONG)src;
    contrl[9] = (WORD)((ULONG)dst >> 16);
    contrl[10] = (WORD)(ULONG)dst;
    vdi(opcode, nptsin, nintin);
#endif
}


static void vst_height(WORD height, WORD *pchw, WORD *pchh, WORD *pcellw, WORD *pcellh)
{
    ptsin[0] = 0;
    ptsin[1] = height;
    vdi(VDI_VST_HEIGHT, 1, 0);
    *pchw = ptsout[0];
    *pchh = ptsout[1];
    *pcellw = ptsout[2];
    *pcellh = ptsout[3];
}


static void vsl_udsty(WORD pattern)
{
    vdi1(VDI_VSL_UDSTY, pattern);
}


static void v_pline(WORD count, WORD *pxy)
{
    WORD i;

    if (pxy != ptsin)
        for (i = 0; i < 2*count; i++)
            ptsin[i] = pxy[i];
    vdi(VDI_V_PLINE, count, 0);
}


/*
 * Open our own VDI virtual workstation on the AES's physical one, and
 * set up everything the ROM desktop expects the AES to have set up.
 *
 * Must be called after graf_handle() has set gl_handle, gl_wchar,
 * gl_hchar, gl_wbox and gl_hbox.
 */
static WORD aes_handle;                 /* the AES's own workstation */

/* the first 16 colours that the AES draws with: with 16 and 32 bits ours are not the same */
void aes_pens(WORD pens[16][3])
{
    WORD i, k, mine = gl_handle;

    gl_handle = aes_handle;
    for (i = 0; i < 16; i++)
    {
        intin[0] = i;
        intin[1] = 0;
        vdi(26, 0, 2);                  /* vq_color() */
        for (k = 0; k < 3; k++)
            pens[i][k] = intout[k + 1];
    }
    gl_handle = mine;
}


static void desk_vwk_open(void)
{
    WORD i, dummy;
    WORD *ws = (WORD *)&desk_ws;

    aes_handle = gl_handle;
    intin[0] = Getrez() + 2;
    for (i = 1; i < 10; i++)
        intin[i] = 1;
    intin[10] = 2;                  /* raster coordinates */
    vdi(VDI_V_OPNVWK, 0, 11);       /* contrl[6] in: physical handle */
    gl_handle = contrl[6];          /*           out: our handle */
    vwk_open = (gl_handle > 0);

    for (i = 0; i < 45; i++)        /* same layout as the AES's gl_ws */
        ws[i] = intout[i];
    for (i = 0; i < 12; i++)
        ws[45+i] = ptsout[i];

    gl_width = desk_ws.ws_xres + 1;
    gl_height = desk_ws.ws_yres + 1;

    vdi1(VDI_VQ_EXTND, 1);
    gl_nplanes = intout[4];

    /* same as gsx_start() in the AES */
    gl_mode = gl_tcolor = gl_lcolor = -1;
    gl_fis = gl_patt = gl_font = -1;
    r_set(&gl_clip, 0, 0, gl_width, gl_height);

    vdi(VDI_VQT_ATTRIBUTES, 0, 0);
    gl_wptschar = ptsout[0];
    gl_hptschar = ptsout[1];
    desk_ws.ws_chmaxh = gl_hptschar;    /* the IBM font size */
    vst_height(desk_ws.ws_chminh, &gl_wsptschar, &gl_hsptschar, &gl_wschar, &gl_hschar);
    vst_height(desk_ws.ws_chmaxh, &dummy, &dummy, &dummy, &dummy);

    vdi1(VDI_VSL_TYPE, 7);
    ptsin[0] = 1;
    ptsin[1] = 0;
    vdi(VDI_VSL_WIDTH, 1, 0);
    vsl_udsty(0xffff);

    r_set(&gl_rscreen, 0, 0, gl_width, gl_height);
    r_set(&gl_rfull, 0, gl_hbox, gl_width, gl_height - gl_hbox);
}


static void desk_vwk_close(void)
{
    if (vwk_open)
        vdi(VDI_V_CLSVWK, 0, 0);
    vwk_open = FALSE;
}


/*
 * Cookies: the jar pointer is a documented system variable (0x5a0);
 * Setexc() returns it without needing supervisor mode.
 */
static struct cookie *cookie_jar(void)
{
    return (struct cookie *)Setexc(0x5a0/4, -1L);
}

BOOL cookie_get(ULONG tag, ULONG *pvalue)
{
    struct cookie *jar = cookie_jar();

    if (!jar)
        return FALSE;

    for ( ; jar->tag; jar++)
    {
        if (jar->tag == tag)
        {
            *pvalue = jar->value;
            return TRUE;
        }
    }

    return FALSE;
}

ULONG get_idt_cookie(void)
{
    ULONG idt;

    if (cookie_get(COOKIE_IDT, &idt))
        return idt;

    return (1<<12) | (2<<8) | '/';  /* 24-hour clock, YY-MM-DD, '/' */
}

#if CONF_WITH_FDC
WORD get_floppy_type(void)
{
    ULONG value;

    if (cookie_get(COOKIE_FDC, &value))
        return value >> 24;

    return 0;
}
#endif


#if CONF_WITH_NLS
/*
 * Choose the desktop language from the display language in the _AKP
 * cookie (high byte), using the country/language pairs of localise.ctl.
 */
static const struct { UBYTE country; char lang[3]; } country_lang[] = {
    { 0, "us" }, { 1, "de" }, { 2, "fr" }, { 3, "us" }, { 4, "es" },
    { 5, "it" }, { 6, "us" }, { 7, "fr" }, { 8, "de" }, { 9, "tr" },
    { 10, "fi" }, { 11, "us" }, { 14, "nl" }, { 15, "cs" }, { 16, "hu" },
    { 17, "pl" }, { 19, "ru" }, { 24, "ro" }, { 31, "gr" }, { 54, "ca" },
};

static void desk_set_language(void)
{
    ULONG akp;
    WORD i, country;

    nls_init();
    if (!cookie_get(COOKIE_AKP, &akp))
        return;
    country = (akp >> 8) & 0xff;
    for (i = 0; i < ARRAY_SIZE(country_lang); i++)
    {
        if (country_lang[i].country == country)
        {
            nls_set_lang(country_lang[i].lang);
            return;
        }
    }
}
#endif


/*
 * initialisation & termination: called from deskmain()
 */
void desk_ext_init(void)
{
    ULONG value;

    cpu_cookie = cookie_get(COOKIE_CPU, &value) ? value : 0;
    vdo_cookie = cookie_get(COOKIE_VDO, &value) ? value : 0;
    has_tt_shifter = ((vdo_cookie >> 16) == 2);
    has_videl = ((vdo_cookie >> 16) == 3);
#if CONF_WITH_ALT_RAM
    has_alt_ram = (Mxalloc(-1L, 1) > 0);
#endif
    bootflags = 0;

#if CONF_WITH_NLS
    desk_set_language();
#endif

#if CONF_WITH_CACHE_CONTROL
    if (cache_exists())
        cacr_enable = Supexec((LONG)desk_get_cacr);
#endif

    desk_vwk_open();

    KDEBUG(("desk_ext_init(): handle=%d %dx%d planes=%d cpu=%ld vdo=0x%08lx\n",
            gl_handle, gl_width, gl_height, gl_nplanes, cpu_cookie, vdo_cookie));
}

void desk_ext_term(void)
{
    desk_vwk_close();
}


/*
 * replacements for AES routines (see aes/gemgraf.c)
 */
void gsx_sclip(const GRECT *pt)
{
    gl_clip = *pt;

    if (gl_clip.g_w && gl_clip.g_h)
    {
        ptsin[0] = gl_clip.g_x;
        ptsin[1] = gl_clip.g_y;
        ptsin[2] = gl_clip.g_x + gl_clip.g_w - 1;
        ptsin[3] = gl_clip.g_y + gl_clip.g_h - 1;
        intin[0] = TRUE;
    }
    else
        intin[0] = FALSE;
    vdi(VDI_VS_CLIP, 2, 1);
}


void gsx_gclip(GRECT *pt)
{
    *pt = gl_clip;
}


static void gsx_xline(WORD ptscount, WORD *ppoints)
{
    static const WORD hztltbl[2] = { 0x5555, 0xaaaa };
    static const WORD verttbl[4] = { 0x5555, 0xaaaa, 0xaaaa, 0x5555 };
    WORD    *linexy, i;
    WORD    st;
    WORD    pts[4];

    for (i = 1; i < ptscount; i++)
    {
        if (*ppoints == *(ppoints + 2))
        {
            st = verttbl[((*ppoints & 1) | ((*(ppoints+1) & 1) << 1))];
        }
        else
        {
            linexy = (*ppoints < *(ppoints+2)) ? ppoints : ppoints + 2;
            st = hztltbl[*(linexy+1) & 1];
        }
        vsl_udsty(st);
        pts[0] = ppoints[0];
        pts[1] = ppoints[1];
        pts[2] = ppoints[2];
        pts[3] = ppoints[3];
        v_pline(2, pts);
        ppoints += 2;
    }
    vsl_udsty(0xffff);
}


void gsx_pline(WORD offx, WORD offy, WORD cnt, const Point *pts)
{
    WORD    i, j;
    WORD    xy[2*MAX_DESK_PLINE];

    if (cnt > MAX_DESK_PLINE)
        cnt = MAX_DESK_PLINE;

    for (i = 0; i < cnt; i++)
    {
        j = i * 2;
        xy[j] = offx + pts[i].x;
        xy[j+1] = offy + pts[i].y;
    }

    gsx_xline(cnt, xy);
}


void gsx_attr(UWORD text, UWORD mode, UWORD color)
{
    if (mode != gl_mode)
        vdi1(VDI_VSWR_MODE, gl_mode = mode);

    if (text)
    {
        if (color != gl_tcolor)
            vdi1(VDI_VST_COLOR, gl_tcolor = color);
    }
    else
    {
        if (color != gl_lcolor)
            vdi1(VDI_VSL_COLOR, gl_lcolor = color);
    }
}


static void gsx_fix_screen(FDB *pfd)
{
    pfd->fd_addr = NULL;
    pfd->fd_w = desk_ws.ws_xres + 1;
    pfd->fd_h = desk_ws.ws_yres + 1;
    pfd->fd_wdwidth = pfd->fd_w / 16;
    pfd->fd_stand = FALSE;
    pfd->fd_nplanes = gl_nplanes;
}


static void gsx_fix(FDB *pfd, void *theaddr, WORD wb, WORD h)
{
    if (theaddr == NULL)
    {
        gsx_fix_screen(pfd);
        return;
    }

    pfd->fd_addr = theaddr;
    pfd->fd_w = wb * 8;
    pfd->fd_h = h;
    pfd->fd_wdwidth = wb / 2;
    pfd->fd_stand = FALSE;
    pfd->fd_nplanes = 1;
}


void bb_screen(WORD scsx, WORD scsy, WORD scdx, WORD scdy, WORD scw, WORD sch)
{
    gsx_fix_screen(&gl_src);
    gsx_fix_screen(&gl_dst);

    graf_mouse(M_OFF, NULL);
    ptsin[0] = scsx;
    ptsin[1] = scsy;
    ptsin[2] = scsx + scw - 1;
    ptsin[3] = scsy + sch - 1;
    ptsin[4] = scdx;
    ptsin[5] = scdy;
    ptsin[6] = scdx + scw - 1;
    ptsin[7] = scdy + sch - 1;
    intin[0] = S_ONLY;
    vdi_mfdb(VDI_VRO_CPYFM, 4, 1, &gl_src, &gl_dst);
    graf_mouse(M_ON, NULL);
}


void gsx_trans(void *addr, UWORD wb, UWORD h)
{
    gsx_fix(&gl_src, addr, wb, h);
    gl_src.fd_stand = TRUE;

    gsx_fix(&gl_dst, addr, wb, h);
    vdi_mfdb(VDI_VRN_TRNFM, 0, 0, &gl_src, &gl_dst);
}


void bb_fill(WORD mode, WORD fis, WORD patt, WORD hx, WORD hy, WORD hw, WORD hh)
{
    gsx_attr(TRUE, mode, gl_tcolor);
    if (fis != gl_fis)
        vdi1(VDI_VSF_INTERIOR, gl_fis = fis);
    if (patt != gl_patt)
        vdi1(VDI_VSF_STYLE, gl_patt = patt);

    ptsin[0] = hx;
    ptsin[1] = hy;
    ptsin[2] = hx + hw - 1;
    ptsin[3] = hy + hh - 1;
    vdi(VDI_VR_RECFL, 2, 0);
}


/*
 * output 'tb_nc' characters, already placed in intin[] by the caller
 */
void gsx_tblt(WORD tb_f, WORD x, WORD y, WORD tb_nc)
{
    if (tb_f == IBM)
    {
        if (tb_f != gl_font)
        {
            vst_height(desk_ws.ws_chmaxh, &gl_wptschar, &gl_hptschar, &gl_wchar, &gl_hchar);
            gl_font = tb_f;
        }
        y += gl_hptschar;
    }

    if (tb_f == SMALL)
    {
        if (tb_f != gl_font)
        {
            vst_height(desk_ws.ws_chminh, &gl_wsptschar, &gl_hsptschar, &gl_wschar, &gl_hschar);
            gl_font = tb_f;
        }
        y += gl_hsptschar;
    }

    ptsin[0] = x;
    ptsin[1] = y;
    vdi(VDI_V_GTEXT, 1, tb_nc);
}


/*
 * replacement for xlate_obj_array() in aes/gemrslib.c: translate the
 * strings in an array of objects (the AES's copy uses the AES's own
 * translations; this one uses the desktop's)
 */
void xlate_obj_array(OBJECT *obj_array, int nobj)
{
    OBJECT *obj;
    char **str;

    for (obj = obj_array; --nobj >= 0; obj++) {
        switch(obj->ob_type)
        {
        case G_FTEXT:
        case G_FBOXTEXT:
            str = & ((TEDINFO *)obj->ob_spec)->te_ptmplt;
            *str = (char *)gettext(*str);
            break;
        case G_STRING:
        case G_BUTTON:
        case G_TITLE:
            obj->ob_spec = (LONG) gettext( (char *) obj->ob_spec);
            break;
        default:
            break;
        }
    }
}


/*
 * replacements for BIOS routines
 */
int rez_changeable(void)
{
    WORD rez;

    if (has_videl)          /* can't change if real ST monochrome monitor */
        return (VgetMonitor() != MON_MONO);

    rez = Getrez();
    if (has_tt_shifter)
        return (rez != TT_HIGH);

    return (rez != ST_HIGH);
}


#if CONF_WITH_VIDEL
WORD get_videl_mode(void)
{
    if (has_videl)
        return VsetMode(-1);

    return 0;
}
#endif


#if CONF_WITH_SHUTDOWN
/*
 * the AES can power off the machine if the emulator offers the
 * NF_SHUTDOWN native feature; ask via the documented __NF cookie
 */
struct nf_cookie {
    ULONG magic;                            /* 0x20021021 */
    LONG (*nf_id)(const char *);
    LONG (*nf_call)(LONG id, ...);
};

static LONG nf_mac_id(void)
{
#ifdef __SPRINT64__
    return nf_id("SPRINTTOMAC");
#else
    ULONG value;
    struct nf_cookie *nf;

    if (!cookie_get(0x5f5f4e46L, &value))
        return 0;
    nf = (struct nf_cookie *)value;
    if (!nf || (nf->magic != 0x20021021L))
        return 0;

    return nf->nf_id("SPRINTTOMAC");
#endif
}

/* 0: another system, 1: SpriNT, 2: SpriNTtoMac */
WORD which_system(void)
{
    ULONG value;

    if (!cookie_get(0x53707254L, &value))   /* 'SprT' */
        return 0;

    return (Supexec((LONG)nf_mac_id) > 0) ? 2 : 1;
}

static LONG nf_shutdown_id(void)
{
#ifdef __SPRINT64__
    return nf_id("NF_SHUTDOWN");
#else
    ULONG value;
    struct nf_cookie *nf;

    if (!cookie_get(0x5f5f4e46L, &value))   /* '__NF' */
        return 0;
    nf = (struct nf_cookie *)value;
    if (!nf || (nf->magic != 0x20021021L))
        return 0;

    return nf->nf_id("NF_SHUTDOWN");
#endif
}

BOOL can_shutdown(void)
{
    return Supexec((LONG)nf_shutdown_id) > 0;
}
#endif


#if CONF_WITH_CACHE_CONTROL
/*
 * cache control.  set_cache() is called via Supexec() by the desktop,
 * desk_get_cacr() via Supexec() by desk_ext_init().
 */
WORD cache_exists(void)
{
#ifdef __SPRINT64__
    return FALSE;                   /* that is the host's business */
#else
    return (cpu_cookie >= 20);
#endif
}

static ULONG default_cacr(void)
{
    if (cpu_cookie >= 60)
        return 0x80c08000L;     /* 060: EDC, EBC/CABC, EIC */
    if (cpu_cookie >= 40)
        return 0x80008000L;     /* 040: DE, IE */
    if (cpu_cookie >= 30)
        return 0x00000019L;     /* 030: instruction cache only (safe without a PMMU tree) */
    return 0x00000009L;         /* 020: clear & enable */
}

LONG desk_get_cacr(void)
{
    ULONG cacr;

#ifdef __SPRINT64__
    return 0;
#else
    __asm__ volatile
    (
        ".dc.l   0x4e7a0002\n\t"    /* movec cacr,d0 */
        "move.l  d0,%0"
    : "=g"(cacr)
    :
    : "d0", "cc"
    );

    /* if the caches are on, reuse the value the OS chose; else a safe default */
    return cacr ? cacr : default_cacr();
#endif
}

void set_cache(WORD enable)
{
    ULONG cacr = enable ? cacr_enable : 0;
    BOOL is040 = (cpu_cookie >= 40);

    if (!cache_exists())
        return;

#ifndef __SPRINT64__
    __asm__ volatile
    (
        "move.l  %0,d0\n\t"
        "tst.w   %1\n\t"
        "jeq     1f\n\t"
        "nop\n\t"
        ".dc.w   0xf478\n\t"        /* cpusha dc: write back dirty data */
        ".dc.w   0xf4d8\n\t"        /* cinva bc: invalidate both caches */
        "nop\n"
    "1:\n\t"
        ".dc.l   0x4e7b0002"        /* movec d0,cacr */
    :
    : "g"(cacr), "g"(is040)
    : "d0", "cc", "memory"
    );
#endif
}
#endif

#endif /* CONF_DESK_STANDALONE */
