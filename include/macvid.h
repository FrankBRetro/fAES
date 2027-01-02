/*
 * macvid.h - the screen of SpriNTtoMac: 16 or 32 bits, any size
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * SpriNTtoMac is a program for the Mac around an emulated machine.  It has a
 * native feature (natfeats) that shows memory of ours as a screen, with
 * 16 bits (as on the Falcon) or 32 bits (0x00RRGGBB) for a pixel, and that
 * draws there for the VDI, at the speed of the Mac.  See its host/macvdi.c.
 */

#ifndef MACVID_H
#define MACVID_H

#define MACVID_MODE     0x0800      /* VsetMode(): this + VIDEL's 4 or MACVID_32BPP */
#define MACVID_32BPP    5
#define MACVID_SIZE     0x0010      /* + 1 to 7 times this: a size of its own, else that of the start */
#define MACVID_SIZES    0x0070

/* the sizes 1 to 7 */
#define MACVID_WIDTHS   { 640, 800, 1024, 1280, 1440, 1680, 1920 }
#define MACVID_HEIGHTS  { 480, 600, 768, 800, 900, 1050, 1080 }

/* what the native feature is asked for, added to its number */
#define MV_INFO         1           /* MACINFO *: the mode to start with, or 0 */
#define MV_SHOW         2           /* address, width, height, planes; 0: VIDEL's screen */
#define MV_RECT         16          /* these get a MACOP * */
#define MV_LINE         17          /* returns the line mask, rotated */
#define MV_GET          18
#define MV_PUT          19
#define MV_ENDS         20          /* returns left << 16 | right, the colour in fg */
#define MV_MONO         21
#define MV_TEXT         22
#define MV_COPY         23
#define MV_TRNFM        24
#define MV_MOUSE        25
#define MV_MOUSEOFF     26
#define MV_POLY         27          /* returns 0 if it was not done */
#define MV_SHAPE        28          /* a list of shapes: src, extra: its length; returns 0 if it was not done */
#define MV_TYPED        50          /* number: returns that character of what the Mac types, or 0 */
#define MV_LETTER       102         /* a letter of the system font, finer; returns 0 if it was not done */
#define MV_LINES        121         /* a polyline: aux, extra: its points; x1 to y2: the clipping, if sx; returns 0x10000 | line mask, or 0 if it was not done */
#define MV_VDI          123         /* parameter block: a whole call of the VDI; returns 0 if it was not done, else 0x10000 | flip_y */
#define MV_VDITAB       124         /* VDITAB *: where the VDI's variables are; returns 0 if it does not want them */
#define MV_KEYUP        45          /* scan code: returns 1 if that key is not down any more */

typedef struct {
    WORD width;
    WORD height;
    void *vram;                     /* the end of what we may use as fast RAM */
    LONG vramsize;
} MACINFO;

typedef struct {
    void *dst;                      /*  0  the first line, or the first pixel for MV_MONO */
    WORD dwrap;                     /*  4  bytes from line to line, may be negative */
    WORD planes;                    /*  6  16 or 32 */
    WORD mode;                      /*  8  as wrt_mode, or the logic operation */
    WORD x1, y1, x2, y2;            /* 10  or width and height in x2 and y2 */
    ULONG fg, bg;                   /* 18  pixel values */
    const void *src;                /* 26  */
    WORD swrap;                     /* 30  */
    WORD sx, sy;                    /* 32  */
    UWORD mask;                     /* 36  */
    WORD extra;                     /* 38  */
    const void *aux;                /* 40  */
} MACOP;

/*
 * SpriNTtoMac has all of this VDI as native code (its host/vdi), made from the same
 * sources: what is changed here in the drawing has to be changed there, too
 */
typedef struct {
    void *line_a;
    void *vwk_ptr;
    void *phys_work;
    void *map_col;
    void *rev_map_col;
    void *scratch;
    void *mcs_ptr;
    const void *dither, *oempat, *hatch0, *hatch1, *hollow, *solid;
    const void *fon6x6;
    LONG size;                      /* of a Vwk, to see that both mean the same */
} VDITAB;

extern LONG macvid_vdi;             /* what to ask for, or 0 */
void macvid_vditab(const VDITAB *table);

extern WORD macvid_mode;            /* the mode, or 0 if VIDEL has the screen */

BOOL macvid_init(void);
UBYTE macvid_typed(void);           /* the next character of a text that is typed by the Mac, or 0 */
BOOL macvid_keyup(UBYTE scancode);  /* has the Mac seen that key go up? */
void *macvid_ramtop(void *top);     /* fast RAM ends there */
BOOL macvid_boot(void);             /* start with that screen? sets it */
BOOL macvid_is_mode(WORD mode);
WORD macvid_setmode(WORD mode);     /* returns the old one */
LONG macvid_size(WORD mode);
void macvid_info(UWORD *planes, UWORD *width, UWORD *height);
void macvid_setphys(const void *addr);
const void *macvid_phys(void);
void *macvid_vram(void);
LONG macvid_op(WORD what, MACOP *op);

extern BOOL macvid_there;          /* is there such a feature at all? */

#define MAC_SCREEN  (macvid_mode != 0)
#define MAC_DRAWS   (macvid_there && (v_planes > 8))

#endif /* MACVID_H */
