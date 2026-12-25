/*
 * gemplasm.S - the inner loops of gemplane.c
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#include "asmdefs.h"

#if WITH_AES && CONF_WITH_WORKSPACES

        .globl  _pl_fonts
        .globl  _pl_bitblt
        .globl  _pl_copy
        .globl  _pl_fill
        .globl  _pl_text1
        .globl  _pl_text2

        .text

// UBYTE **pl_fonts(void)
_pl_fonts:
        movem.l d2/a2,-(sp)
        .dc.w   0xa000
        move.l  a1,d0
        movem.l (sp)+,d2/a2
        rts

// void pl_bitblt(void *blk)
_pl_bitblt:
        move.l  4(sp),a0
        movem.l d2-d7/a2-a6,-(sp)
        move.l  a0,a6
        .dc.w   0xa007
        movem.l (sp)+,d2-d7/a2-a6
        rts

// void pl_copy(const UBYTE *src, UBYTE *dst, LONG longs, LONG lines, LONG step)
// longs: 1 to 40 for each line
_pl_copy:
        movem.l d2-d3/a2-a3,-(sp)
        movem.l 20(sp),d0-d3/a2         // src, dst, longs, lines, step
        moveq   #40,d0
        sub.l   d2,d0
        add.l   d0,d0                   // each move.l (a0)+,(a1)+ is 2 bytes
        lea     2f(pc,d0.l),a3
        lsl.l   #2,d2
        sub.l   d2,a2                   // from the end of a line to the next
        move.l  20(sp),a0
        move.l  d1,a1
        subq.w  #1,d3
        jmp     (a3)
2:
        .rept   40
        move.l  (a0)+,(a1)+
        .endr
        add.l   a2,a0
        add.l   a2,a1
        dbra    d3,3f
        movem.l (sp)+,d2-d3/a2-a3
        rts
3:      jmp     (a3)

// void pl_fill(UBYTE *dst, ULONG value, LONG longs, LONG lines)
_pl_fill:
        movem.l d2-d3/a2-a3,-(sp)
        movem.l 20(sp),d0-d3            // dst, value, longs, lines
        move.l  d0,a1
        moveq   #40,d0
        sub.l   d2,d0
        add.l   d0,d0
        lea     2f(pc,d0.l),a3
        lsl.l   #2,d2
        move.w  #160,a2
        sub.l   d2,a2
        subq.w  #1,d3
        jmp     (a3)
2:
        .rept   40
        move.l  d1,(a1)+
        .endr
        add.l   a2,a1
        dbra    d3,3f
        movem.l (sp)+,d2-d3/a2-a3
        rts
3:      jmp     (a3)

// void pl_text1(UBYTE *dst, const WORD *text, LONG n, const UBYTE *font, LONG step)
// step: from an odd byte to the next word of the plane.  8 x 8, black on white
        .macro  textout second
        movem.l d2-d5/a2-a4,-(sp)
        movem.l 32(sp),a0-a1            // dst, text
        movem.l 40(sp),d3/a2            // n, font
        move.l  48(sp),d5               // step
        lea     1024(a2),a2
        subq.w  #1,d3
        move.w  a0,d4                   // bit 0: is it odd?
1:      moveq   #0,d0
        move.w  (a1)+,d0
        and.w   #0xff,d0
        lea     0(a2,d0.w),a3
        move.b  -1024(a3),d0
        move.b  -768(a3),d1
        move.b  d0,(a0)
        move.b  d1,160(a0)
        .if     \second
        move.b  d0,2(a0)
        move.b  d1,162(a0)
        .endif
        move.b  -512(a3),d0
        move.b  -256(a3),d1
        move.b  d0,320(a0)
        move.b  d1,480(a0)
        .if     \second
        move.b  d0,322(a0)
        move.b  d1,482(a0)
        .endif
        move.b  (a3),d0
        move.b  256(a3),d1
        move.b  d0,640(a0)
        move.b  d1,800(a0)
        .if     \second
        move.b  d0,642(a0)
        move.b  d1,802(a0)
        .endif
        move.b  512(a3),d0
        move.b  768(a3),d1
        move.b  d0,960(a0)
        move.b  d1,1120(a0)
        .if     \second
        move.b  d0,962(a0)
        move.b  d1,1122(a0)
        .endif
        not.b   d4
        btst    #0,d4
        jeq     2f                      // was odd
        addq.l  #1,a0
        dbra    d3,1b
        jra     3f
2:      add.l   d5,a0
        dbra    d3,1b
3:      movem.l (sp)+,d2-d5/a2-a4
        rts
        .endm

_pl_text1:
        textout 0

_pl_text2:
        textout 1

#endif
