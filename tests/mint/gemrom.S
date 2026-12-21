/*
 * gemrom.S - GEMROM.PRG: start the AES in ROM as MiNT's GEM process
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

/*
 * The MiNT 1.0x kernel of MultiTOS runs one initial program, named by
 * GEM= (or INIT=) in MINT.CNF, defaulting to \MULTITOS\GEM.SYS; if that
 * program cannot be run, MiNT leaves.  Later FreeMiNT kernels accept
 * "GEM=ROM" to run the AES in ROM instead; MiNT 1.0x does not.  This
 * program does the same job:
 *
 *     GEM=C:\MULTITOS\GEMROM.PRG
 *
 * It finds the ROM AES through the documented OS header chain
 * (_sysbase -> os_beg -> os_magic -> GEM_MUPB, gm_init) and jumps to it
 * with the stack exactly as it received it (basepage at 4(sp)), which is
 * how the ROM boot starts the AES through exec_os.  The AES then runs as
 * this MiNT process.
 */

        .text
        .globl  _start
_start:
        pea     get_gm_init(pc)
        move.w  #38,-(sp)               /* Supexec: $4f2 needs supervisor */
        trap    #14
        addq.l  #6,sp
        tst.l   d0
        beq.s   fail
        movea.l d0,a0
        jmp     (a0)                    /* into the ROM AES, 4(sp) = basepage */

fail:
        pea     nogem(pc)
        move.w  #9,-(sp)                /* Cconws */
        trap    #1
        addq.l  #6,sp
        move.w  #-1,-(sp)
        move.w  #0x4c,-(sp)             /* Pterm(-1) */
        trap    #1

/* in supervisor mode: return gm_init of the ROM's GEM_MUPB, or 0 */
get_gm_init:
        movea.l 0x4f2.w,a0              /* _sysbase */
        movea.l 8(a0),a0                /* os_beg: the ROM's own header */
        movea.l 0x14(a0),a0             /* os_magic: GEM_MUPB */
        cmpi.l  #0x87654321,(a0)        /* gm_magic */
        bne.s   1f
        move.l  8(a0),d0                /* gm_init */
        rts
1:      moveq   #0,d0
        rts

        .data
nogem:  .ascii  "GEMROM: no AES found in ROM (GEM_MUPB)\r\n"
        .byte   0
        .even
