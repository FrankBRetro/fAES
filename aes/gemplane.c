/*
 * gemplane.c - workspaces that use fewer planes than the ST's screen has
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

/*
 * The ST has 2 interleaved planes in 640 x 200 and 4 in 320 x 200, and no way
 * to have less.  But whoever writes text needs one, and with the blitter each
 * one that is left alone saves its share of the time.
 *
 * In such a workspace programs are told that there are ws_planes planes.  What
 * is in the others does not matter, as the colour registers repeat: with one
 * plane, colours 0, 2, 4... are the same, and 1, 3, 5...  So the VDI of the ROM
 * can go on drawing in all of them, which is right for everything that is not
 * done often.  What is, is done here, in the planes that count: text in the
 * system font, copies on the screen, filled rectangles.
 *
 * Copies between the screen and memory must be done here, as the ROM would
 * expect all the planes in memory.
 *
 * Without a blitter, planes that are left alone save nothing in copies and fills:
 * longwords one after the other are the fastest.  So there all are written.
 */

#include "emutos.h"

#if WITH_AES && CONF_WITH_WORKSPACES

#include "struct.h"
#include "aesdefs.h"
#include "aesext.h"
#include "aesvars.h"
#include "obdefs.h"
#include "gsxdefs.h"
#include "gemlib.h"
#include "gsx2.h"
#include "has.h"
#include "gemplane.h"
#include "xbiosbind.h"
#include "intmath.h"
#include "string.h"

#define V_BAS_AD    (*(UBYTE *volatile *)0x44eL)
#define LINE        160                 /* bytes, in both resolutions */

/* VDI functions */
#define F_TEXT      8
#define F_HEIGHT    12
#define F_ROTATION  13
#define F_COLOR     14
#define F_LCOLOR    17
#define F_MCOLOR    20
#define F_FONT      21
#define F_TCOLOR    22
#define F_INTERIOR  23
#define F_FCOLOR    25
#define F_QCOLOR    26
#define F_MODE      32
#define F_ALIGN     39
#define F_EXTND     102
#define F_CONTOUR   103
#define F_PIXEL     105
#define F_EFFECTS   106
#define F_POINT     107
#define F_COPY      109
#define F_UDPAT     112
#define F_RECT      114
#define F_VRTCOPY   121
#define F_CLIP      129

extern ULONG savetrap2;                         /* gemdosif.S */
void ws_romvdi(ULONG entry, VDIPB *pb);

/* gemplasm.S */
UBYTE **pl_fonts(void);                         /* Line-A: the system fonts */
void pl_bitblt(void *blk);                      /* Line-A: BitBlt */
void pl_copy(const UBYTE *src, UBYTE *dst, LONG longs, LONG lines, LONG step);
void pl_fill(UBYTE *dst, ULONG value, LONG longs, LONG lines);
void pl_text1(UBYTE *dst, const WORD *text, LONG n, const UBYTE *font, LONG step);
void pl_text2(UBYTE *dst, const WORD *text, LONG n, const UBYTE *font, LONG step);

/* what we must know of a workstation */
typedef struct
{
    WORD    handle;                     /* 0: free */
    BOOL    known;                      /* raster coordinates */
    WORD    font, cell;                 /* number, and 8 if it is 8 x 8 */
    WORD    tcolor, effects, rotation, halign, valign;
    WORD    mode, fcolor, interior;
    BOOL    clip;
    WORD    c[4];                       /* x1, y1, x2, y2 */
} VWK;

#define NUM_VWK     64
static VWK vwk[NUM_VWK];
static VWK *last = vwk;

static VWK *find(WORD handle)
{
    WORD i;

    if (last->handle == handle)
        return last;
    for (i = 0; i < NUM_VWK; i++)
        if (vwk[i].handle == handle)
            return last = &vwk[i];

    return NULL;
}


#define rom(pb)     ws_romvdi(savetrap2, (VDIPB *)(pb))

/* planes the hardware has */
#define hwplanes(w) (((w)->ws_vmode == 0) ? 4 : 2)

/* pens that there are not are black */
static WORD pen(WORD c, WORD ncol)
{
    return ((c < 0) || (c >= ncol)) ? 1 : c;
}


/* value of the planes for a pen, as the VDI has it */
static WORD pixel(WORD c, WORD ncol)
{
    if (c <= 0)
        return 0;
    return (c == 1) ? ncol - 1 : c - 1;     /* for up to 4 */
}


/* ---- workstations ---------------------------------------------------------- */

static void fewer(WORD *work, WORD planes)
{
    work[13] = work[39] = 1 << planes;
    work[35] = (planes > 1);
}


/* v_opnvwk(): before the VDI gets it.  keep[] is what the caller has in intin[] */
void pl_opening(WSPACE *w, WORD **pb, WORD *keep)
{
    static const UBYTE which[4] = { 2, 4, 6, 9 };
    WORD i;

    for (i = 0; i < 4; i++)
    {
        keep[i] = pb[1][which[i]];
        pb[1][which[i]] = pen(keep[i], 1 << w->ws_planes);
    }
}


void pl_opened(WSPACE *w, WORD **pb, const WORD *keep)
{
    static const UBYTE which[4] = { 2, 4, 6, 9 };
    WORD *in = pb[1], i;
    VWK *v = find(pb[0][6]);

    if (!pb[0][6])
        v = NULL;
    else if (!v)
        v = find(0);
    if (v)
    {
        bzero(v, sizeof(*v));
        v->handle = pb[0][6];
        v->known = (in[10] == 2);
        v->font = in[5];
        v->cell = 8;                    /* the default with 200 lines */
        v->tcolor = in[6];
        v->interior = in[7];
        v->fcolor = in[9];
        v->mode = 1;
    }
    for (i = 0; i < 4; i++)
        in[which[i]] = keep[i];
    fewer(pb[3], w->ws_planes);
}


void pl_closed(WORD handle)
{
    VWK *v = handle ? find(handle) : NULL;

    if (v)
        v->handle = 0;
}


/* ---- colours ------------------------------------------------------------------ */

/*
 * The hardware's registers while the workspace is not shown: let them repeat.
 * same: they come from one with the same number of colours
 */
void pl_palette(WSPACE *w, BOOL same)
{
    UWORD *pal = w->ws_vs.vs_pal, col[4];
    WORD i, n = 1 << w->ws_planes, all = 1 << hwplanes(w);

    for (i = 0; i < n; i++)
        col[i] = pal[(!same && (i == n - 1)) ? all - 1 : i];
    for (i = 0; i < 16; i++)
        pal[i] = col[i & (n - 1)];
}


/* how many pens the ROM has there */
WORD pl_pens(WSPACE *w)
{
    return 1 << hwplanes(w);
}


/* which one of the workspace's pens looks like the ROM's pen i */
WORD pl_pen(WSPACE *w, WORD i)
{
    static const UBYTE map4[4] = { 0, 3, 1, 2 };        /* pen -> pixel */
    static const UBYTE map16[16] = { 0, 15, 1, 2, 4, 6, 3, 5, 7, 8, 9, 10, 12, 14, 11, 13 };
    const UBYTE *map = (hwplanes(w) == 4) ? map16 : map4;
    WORD me, n = 1 << w->ws_planes;

    for (me = 0; me < n - 1; me++)
        if ((map[i] & (n - 1)) == pixel(me, n))
            break;

    return me;
}


/* vs_color() while it is shown: for all pens of the ROM that look the same */
static void set_color(WSPACE *w, WORD **pb)
{
    WORD *in = pb[1], me = in[0], i, n = 1 << w->ws_planes;

    if ((me < 0) || (me >= n))
        return;
    for (i = (1 << hwplanes(w)) - 1; i >= 0; i--)
        if (pl_pen(w, i) == me)
        {
            in[0] = i;
            rom(pb);
        }
    in[0] = me;
}


/* ---- drawing -------------------------------------------------------------------- */

/* x1, y1, x2, y2 of what is to be drawn: FALSE if nothing is left */
static BOOL clip(WSPACE *w, VWK *v, WORD *r)
{
    WORD x2 = (w->ws_vmode == 0) ? 319 : 639, y2 = 199, x1 = 0, y1 = 0;

    if (v && v->clip)
    {
        x1 = max(x1, v->c[0]);
        y1 = max(y1, v->c[1]);
        x2 = min(x2, v->c[2]);
        y2 = min(y2, v->c[3]);
    }
    r[0] = max(r[0], x1);
    r[1] = max(r[1], y1);
    r[2] = min(r[2], x2);
    r[3] = min(r[3], y2);

    return (r[0] <= r[2]) && (r[1] <= r[3]);
}


typedef struct
{
    UWORD   halftone[16];
    WORD    src_xinc, src_yinc;
    ULONG   src;
    UWORD   mask1, mask2, mask3;
    WORD    dst_xinc, dst_yinc;
    ULONG   dst;
    UWORD   xcount, ycount;
    UBYTE   hop, op, line, skew;
} BLIT;
#define BLIT_REGS   ((volatile BLIT *)0xffff8a00L)

static BOOL blitter(void)
{
    return has_blitter && (Blitmode(-1) & 1);
}


/* shared with the processor, but it goes on at once */
static void blit_go(void)
{
    __asm__ volatile
    (
        "lea     0xffff8a3c.w,a0\n\t"
        "move.b  #0x80,(a0)\n\t"
        "nop\n"
        "1:\n\t"
        "bset    #7,(a0)\n\t"
        "nop\n\t"
        "jne     1b"
    :
    :
    : "a0", "memory", "cc"
    );
}


static UWORD left_mask(WORD x)
{
    return 0xffffU >> (x & 15);
}

static UWORD right_mask(WORD x)
{
    return 0xffffU << (15 - (x & 15));
}

#define TWICE(m)    (((ULONG)(m) << 16) | (m))


/*
 * copy on the screen, where the words need no shift.  r: where to
 */
static void copy_words(WSPACE *w, const WORD *r, WORD sx, WORD sy)
{
    WORD hw = hwplanes(w), group = 2 * hw, words, lines, p, i, y;
    UBYTE *dst, *src;
    UWORD m1, m3;
    LONG step = LINE;

    words = (r[2] >> 4) - (r[0] >> 4) + 1;
    lines = r[3] - r[1] + 1;
    dst = V_BAS_AD + muls(r[1], LINE) + (r[0] >> 4) * group;
    src = V_BAS_AD + muls(sy, LINE) + (sx >> 4) * group;
    m1 = left_mask(r[0]);
    m3 = right_mask(r[2]);
    if (words == 1)
        m1 &= m3;

    if (blitter())
    {
        volatile BLIT *b = BLIT_REGS;
        WORD yinc = LINE - (words - 1) * group;

        /*
         * Down: the last line first, but each from the left.  From the right, without
         * a shift, the blitter writes the word that it has read before this one.
         */
        if (dst > src)
        {
            LONG end = muls(lines - 1, LINE);

            src += end;
            dst += end;
            yinc = -LINE - (words - 1) * group;
        }
        b->src_xinc = group;
        b->dst_xinc = group;
        b->src_yinc = yinc;
        b->dst_yinc = yinc;
        b->mask1 = m1;
        b->mask2 = 0xffff;
        b->mask3 = m3;
        b->hop = 2;
        b->op = 3;
        b->skew = 0;
        for (p = 0; p < w->ws_planes; p++)
        {
            b->src = (ULONG)src;
            b->dst = (ULONG)dst;
            b->xcount = words;
            b->ycount = lines;
            blit_go();
            src += 2;
            dst += 2;
        }
        return;
    }

    if (dst > src)                      /* the last line first */
    {
        LONG end = muls(lines - 1, LINE);

        src += end;
        dst += end;
        step = -LINE;
    }
    if (m1 != 0xffff)
    {
        ULONG m = TWICE(m1), *s, *d;

        for (y = 0, s = (ULONG *)src, d = (ULONG *)dst; y < lines; y++)
        {
            for (i = 0; i < hw / 2; i++)
                d[i] = (d[i] & ~m) | (s[i] & m);
            s = (ULONG *)((UBYTE *)s + step);
            d = (ULONG *)((UBYTE *)d + step);
        }
        src += group;
        dst += group;
        words--;
    }
    if (words && (m3 != 0xffff))
    {
        ULONG m = TWICE(m3), *s, *d;

        words--;
        for (y = 0, s = (ULONG *)(src + words * group), d = (ULONG *)(dst + words * group); y < lines; y++)
        {
            for (i = 0; i < hw / 2; i++)
                d[i] = (d[i] & ~m) | (s[i] & m);
            s = (ULONG *)((UBYTE *)s + step);
            d = (ULONG *)((UBYTE *)d + step);
        }
    }
    if (words)
        pl_copy(src, dst, words * (hw / 2), lines, step);
}


static void fill(WSPACE *w, const WORD *r, WORD value)
{
    WORD hw = hwplanes(w), group = 2 * hw, words, lines, p, i, y;
    UWORD m1 = left_mask(r[0]), m3 = right_mask(r[2]);
    UBYTE *dst;
    ULONG v;

    words = (r[2] >> 4) - (r[0] >> 4) + 1;
    lines = r[3] - r[1] + 1;
    dst = V_BAS_AD + muls(r[1], LINE) + (r[0] >> 4) * group;
    if (words == 1)
        m1 &= m3;

    if (blitter())
    {
        volatile BLIT *b = BLIT_REGS;

        b->dst_xinc = group;
        b->dst_yinc = LINE - (words - 1) * group;
        b->mask1 = m1;
        b->mask2 = 0xffff;
        b->mask3 = m3;
        b->hop = 0;
        b->skew = 0;
        for (p = 0; p < w->ws_planes; p++, dst += 2)
        {
            b->op = (value >> p & 1) ? 15 : 0;
            b->dst = (ULONG)dst;
            b->xcount = words;
            b->ycount = lines;
            blit_go();
        }
        return;
    }

    /* one plane: the same in all of them; two: the same in each pair */
    v = (value & 1) ? 0xffff0000UL : 0;
    if ((w->ws_planes == 1) ? (value & 1) : (value & 2))
        v |= 0xffff;
    if (m1 != 0xffff)
    {
        ULONG m = TWICE(m1), *d;

        for (y = 0, d = (ULONG *)dst; y < lines; y++, d += LINE / 4)
            for (i = 0; i < hw / 2; i++)
                d[i] = (d[i] & ~m) | (v & m);
        dst += group;
        words--;
    }
    if (words && (m3 != 0xffff))
    {
        ULONG m = TWICE(m3), *d;

        words--;
        for (y = 0, d = (ULONG *)(dst + words * group); y < lines; y++, d += LINE / 4)
            for (i = 0; i < hw / 2; i++)
                d[i] = (d[i] & ~m) | (v & m);
    }
    if (words)
        pl_fill(dst, v, words * (hw / 2), lines);
}


/* v_gtext() with the 8 x 8 font, where each character is one byte */
static BOOL text(WSPACE *w, VWK *v, WORD **pb)
{
    const WORD *in = pb[1];
    WORD x = pb[2][0], y = pb[2][1], n = pb[0][3], r[4], p, i, row, value, step;
    const UBYTE *font, *g;
    UBYTE *dst, *d, *q;

    if (!v || !v->known || (v->font != 1) || (v->cell != 8) || v->effects || v->rotation
     || v->halign || (v->mode > 3) || (x & 7) || (n <= 0))
        return FALSE;
    switch (v->valign)
    {
    case 0:                             /* base line */
        y -= 6;
        break;
    case 3:                             /* bottom */
        y -= 7;
        break;
    case 5:                             /* top */
        break;
    default:
        return FALSE;
    }

    r[0] = x;
    r[1] = y;
    r[2] = x + n * 8 - 1;
    r[3] = y + 7;
    if (!clip(w, v, r))
        return TRUE;
    if ((r[1] != y) || (r[3] != y + 7) || (r[0] & 7) || ((r[2] & 7) != 7))
        return FALSE;                   /* it cuts through characters */
    in += (r[0] - x) >> 3;
    x = r[0];
    n = (r[2] - r[0] + 1) >> 3;

    step = 2 * hwplanes(w) - 1;         /* from an odd byte to the next one */
    dst = V_BAS_AD + muls(y, LINE) + (x >> 4) * (step + 1) + ((x >> 3) & 1);
    font = *(UBYTE **)(pl_fonts()[1] + 76);
    value = pixel(v->tcolor, 1 << w->ws_planes);

    if ((v->mode == 1) && (value == (1 << w->ws_planes) - 1))
    {
        if (w->ws_planes == 1)
            pl_text1(dst, in, n, font, step);
        else
            pl_text2(dst, in, n, font, step);
        return TRUE;
    }

    for (i = 0; i < n; i++)
    {
        g = font + (in[i] & 0xff);
        for (p = 0, d = dst; p < w->ws_planes; p++, d += 2)
        {
            BOOL set = value >> p & 1;

            for (row = 0, q = d; row < 8; row++, q += LINE)
            {
                UBYTE c = g[row << 8];

                switch (v->mode)
                {
                case 1:
                    *q = set ? c : 0;
                    break;
                case 2:
                    if (set)
                        *q |= c;
                    else
                        *q &= ~c;
                    break;
                case 3:
                    *q ^= c;
                    break;
                }
            }
        }
        dst += ((LONG)dst & 1) ? step : 1;
    }

    return TRUE;
}


/* vro_cpyfm(): FALSE if the ROM can do it */
static BOOL copy(WSPACE *w, VWK *v, WORD **pb)
{
    WORD *ctrl = pb[0], *pts = pb[2], r[4], s[4], op = pb[1][0], dx, dy, hw = hwplanes(w);
    FDB *src = *(FDB **)&ctrl[7], *dst = *(FDB **)&ctrl[9];
    BOOL from, to;
    struct
    {
        WORD    wd, ht, planes, fg, bg;
        UBYTE   op[4];
        WORD    sx, sy;
        void    *s;
        WORD    snxwd, snxln, snxpl, dx, dy;
        void    *d;
        WORD    dnxwd, dnxln, dnxpl;
        void    *pat;
        WORD    pnxln, pnxpl, pmask;
        WORD    space[12];
    } b;

    from = !src->fd_addr || (src->fd_addr == (void *)V_BAS_AD);
    to = !dst->fd_addr || (dst->fd_addr == (void *)V_BAS_AD);
    if (!from && !to)
        return FALSE;
    /* memory with all the planes: the program knows more than we have told it */
    if ((!from && (src->fd_nplanes != w->ws_planes)) || (!to && (dst->fd_nplanes != w->ws_planes)))
        return FALSE;

    s[0] = min(pts[0], pts[2]);
    s[1] = min(pts[1], pts[3]);
    r[0] = min(pts[4], pts[6]);
    r[1] = min(pts[5], pts[7]);
    r[2] = r[0] + max(pts[0], pts[2]) - s[0];
    r[3] = r[1] + max(pts[1], pts[3]) - s[1];
    dx = s[0] - r[0];
    dy = s[1] - r[1];
    if (to && !clip(w, v, r))
        return TRUE;
    if (from)
    {
        s[0] = r[0] + dx;
        s[1] = r[1] + dy;
        s[2] = r[2] + dx;
        s[3] = r[3] + dy;
        if (!clip(w, NULL, s))
            return TRUE;
        r[0] = s[0] - dx;
        r[1] = s[1] - dy;
        r[2] = s[2] - dx;
        r[3] = s[3] - dy;
    }

    /*
     * the processor copies the words at the edges first: to the left or right they
     * would be there before the others have been read
     */
    if (from && to && (op == 3) && !(dx & 15) && dy && (!dx || blitter()))
    {
        copy_words(w, r, r[0] + dx, r[1] + dy);
        return TRUE;
    }

    bzero(&b, sizeof(b));
    b.wd = r[2] - r[0] + 1;
    b.ht = r[3] - r[1] + 1;
    b.planes = w->ws_planes;
    b.op[0] = b.op[1] = b.op[2] = b.op[3] = op;
    b.sx = r[0] + dx;
    b.sy = r[1] + dy;
    b.dx = r[0];
    b.dy = r[1];
    b.s = from ? (void *)V_BAS_AD : src->fd_addr;
    b.snxwd = from ? 2 * hw : 2 * w->ws_planes;
    b.snxln = from ? LINE : src->fd_wdwidth * 2 * w->ws_planes;
    b.d = to ? (void *)V_BAS_AD : dst->fd_addr;
    b.dnxwd = to ? 2 * hw : 2 * w->ws_planes;
    b.dnxln = to ? LINE : dst->fd_wdwidth * 2 * w->ws_planes;
    b.snxpl = b.dnxpl = 2;
    pl_bitblt(&b);

    return TRUE;
}


/* v_contourfill() looks at all the planes: give them the same contents */
static void same_planes(WSPACE *w)
{
    UWORD *p = (UWORD *)V_BAS_AD;
    WORD i, k, hw = hwplanes(w);

    for (i = 0; i < 32000 / (2 * hw); i++, p += hw)
        for (k = w->ws_planes; k < hw; k++)
            p[k] = p[k - w->ws_planes];
}


/*
 * A call from a program in such a workspace, or from the AES (aes: ws_show() is
 * at work, and knows about colours).  TRUE if it is done.
 */
BOOL pl_vdi(WSPACE *w, WORD **pb, BOOL aes)
{
    WORD *ctrl = pb[0], *in = pb[1], *out = pb[3], *ptsout = pb[4];
    WORD ncol = 1 << w->ws_planes, i, keep, r[4];
    VWK *v = find(ctrl[6]);

    if (!ctrl[6])
        v = NULL;

    switch (ctrl[0])
    {
    case F_TEXT:
        return text(w, v, pb);
    case F_COPY:
        return copy(w, v, pb);
    case F_RECT:
        if (!v || !v->known || (v->mode != 1) || (v->interior > 1))
            return FALSE;
        r[0] = min(pb[2][0], pb[2][2]);
        r[1] = min(pb[2][1], pb[2][3]);
        r[2] = max(pb[2][0], pb[2][2]);
        r[3] = max(pb[2][1], pb[2][3]);
        if (clip(w, v, r))
            fill(w, r, v->interior ? pixel(v->fcolor, ncol) : 0);
        return TRUE;

    case F_TCOLOR:
    case F_FCOLOR:
    case F_LCOLOR:
    case F_MCOLOR:
        keep = in[0];
        in[0] = pen(keep, ncol);
        if (v && (ctrl[0] == F_TCOLOR))
            v->tcolor = in[0];
        if (v && (ctrl[0] == F_FCOLOR))
            v->fcolor = in[0];
        rom(pb);
        in[0] = keep;
        return TRUE;

    case F_FONT:
        rom(pb);
        if (v)
        {
            if ((v->font != 1) || (out[0] != 1))
                v->cell = 0;            /* not before its height is known */
            v->font = out[0];
        }
        return TRUE;
    case F_HEIGHT:
    case F_POINT:
        rom(pb);
        if (v)
            v->cell = ((ptsout[2] == 8) && (ptsout[3] == 8)) ? 8 : 0;
        return TRUE;
    case F_ROTATION:
        if (v)
            v->rotation = in[0];
        break;
    case F_EFFECTS:
        if (v)
            v->effects = in[0];
        break;
    case F_ALIGN:
        if (v)
        {
            v->halign = in[0];
            v->valign = in[1];
        }
        break;
    case F_MODE:
        if (v)
            v->mode = ((in[0] < 1) || (in[0] > 4)) ? 1 : in[0];
        break;
    case F_INTERIOR:
        if (v)
            v->interior = ((in[0] < 0) || (in[0] > 4)) ? 0 : in[0];
        break;
    case F_CLIP:
        if (v)
        {
            v->clip = in[0] != 0;
            v->c[0] = min(pb[2][0], pb[2][2]);
            v->c[1] = min(pb[2][1], pb[2][3]);
            v->c[2] = max(pb[2][0], pb[2][2]);
            v->c[3] = max(pb[2][1], pb[2][3]);
        }
        break;

    case F_COLOR:
        if (aes || (w != ws_front))
            break;
        set_color(w, pb);
        return TRUE;
    case F_QCOLOR:
        if ((in[0] >= 0) && (in[0] < ncol))
            break;
        out[0] = -1;
        ctrl[4] = 4;
        return TRUE;

    case F_EXTND:
        rom(pb);
        if (in[0])
            out[4] = w->ws_planes;
        else
            fewer(out, w->ws_planes);
        return TRUE;
    case F_PIXEL:
        rom(pb);
        out[0] &= ncol - 1;
        out[1] = !out[0] ? 0 : (out[0] == ncol - 1) ? 1 : out[0] + 1;
        return TRUE;
    case F_CONTOUR:
        same_planes(w);
        keep = in[0];
        if (keep >= 0)
            in[0] = pen(keep, ncol);
        rom(pb);
        in[0] = keep;
        return TRUE;
    case F_UDPAT:
        if ((w->ws_planes > 1) && (ctrl[3] == 16 * w->ws_planes) && (hwplanes(w) > w->ws_planes))
        {
            static WORD pat[64];

            for (i = 0; i < 64; i++)
                pat[i] = in[i & 31];
            ctrl[3] = 64;
            pb[1] = pat;
            rom(pb);
            pb[1] = in;
            ctrl[3] = 16 * w->ws_planes;
            return TRUE;
        }
        break;
    case F_VRTCOPY:
        {
            WORD fg = in[1], bg = in[2];

            in[1] = pen(fg, ncol);
            in[2] = pen(bg, ncol);
            rom(pb);
            in[1] = fg;
            in[2] = bg;
        }
        return TRUE;
    }

    return FALSE;
}

#endif /* WITH_AES && CONF_WITH_WORKSPACES */
