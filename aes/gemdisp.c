/*      GEMDISP.C       1/27/84 - 09/13/85      Lee Jay Lorenzen        */
/*      merge High C vers. w. 2.2 & 3.0         8/19/87         mdf     */
/*      add beep in chkkbd                      11/12/87        mdf     */

/*
*       Copyright 1999, Caldera Thin Clients, Inc.
*                 2002-2021 The EmuTOS development team
*
*       This software is licenced under the GNU Public License.
*       Please see LICENSE.TXT for further information.
*
*                  Historical Copyright
*       -------------------------------------------------------------
*       GEM Application Environment Services              Version 2.3
*       Serial No.  XXXX-0000-654321              All Rights Reserved
*       Copyright (C) 1987                      Digital Research Inc.
*       -------------------------------------------------------------
*/

/* #define ENABLE_KDEBUG */

#include "emutos.h"
#include "gemdisp.h"
#include "string.h"
#include "struct.h"
#include "aesvars.h"
#include "obdefs.h"

#include "geminput.h"
#include "gempd.h"
#include "gemgsxif.h"
#include "gemaplib.h"
#include "geminit.h"
#include "gemflag.h"
#include "gemasm.h"
#include "optimize.h"
#include "gemdosif.h"
#include "gemmint.h"
#include "gemshlib.h"

#include "asm.h"

#define KEYMASK 0xffff0000L             /* for comparing data to KEYSTOP */
#define KEYSTOP 0x2b1c0000L             /* control-backslash */


/*
 * forkq(): put an FPD (containing a function address and a parameter) into the fork ring
 *
 * this is expected to be called with interrupts disabled
 *
 * returns -ve value iff it fails (the fork ring is full)
 */
WORD forkq(FCODE fcode, LONG fdata)
{
    FPD *f;

    if (fpcnt < NFORKS)
    {
        f = &D.g_fpdx[fpt++];
        if (fpt == NFORKS)      /* wrap pointer around  */
            fpt = 0;

        f->f_code = fcode;
        f->f_data = fdata;

        fpcnt++;
        return 0;   /* forkq() succeeded */
    }

    KDEBUG(("forkq() failed: fcode=%p, fdata=0x%08lx\n",fcode,fdata));
    return -1;      /* forkq() failed */
}


/*
 * the same from a process, not from an interrupt: the clock's tchange() could come between, use
 * the same place in the ring and be lost.  Then nobody would count the time for the AES any more,
 * and all that wait for a timer would do so for ever
 */
WORD forkq_safe(FCODE fcode, LONG fdata)
{
    WORD ret;

    disable_interrupts();
    ret = forkq(fcode, fdata);
    enable_interrupts();

    return ret;
}


static void disp_act(AESPD *p)
{
    /* process is ready, so put him on RLR */
    p->p_stat &= ~WAITIN;
    insert_process(p, &rlr);
    if (gl_sprint)
        mint_ready(p);
}


static void mwait_act(AESPD *p)
{
    /* sleep on nrl if event flags are not set */
    if (p->p_evwait & p->p_evflg)
        disp_act(p);
    else
    {
        /* good night, Mrs. Calabash, wherever you are */
        p->p_link = nrl;
        nrl = p;
    }
}


/*
 * forker(): remove all FPDs from the fork ring, calling the specified function each time
 *
 * this also handles event recording for the AES function appl_trecd()
 */
void forker(void)
{
    FPD *f;
    AESPD *oldrl;
    FPD g;
#if CONF_WITH_WORKSPACES
    WSPACE *mine = ws;

    ws = ws_front;              /* the mouse and the keyboard are there */
#endif

    oldrl = rlr;
    rlr = (AESPD *) -1;
    while(fpcnt)
    {
        /* critical area        */
        disable_interrupts();
        fpcnt--;
        f = &D.g_fpdx[fph++];

        /* copy FPD so an interrupt doesn't overwrite it */
        memcpy(&g, f, sizeof(FPD));
        if (fph == NFORKS)
            fph = 0;
        enable_interrupts();

        /* see if recording */
        if (gl_recd && (g.f_code != bplace))
        {
            /* check for stop key */
            if ((g.f_code == kchange) && ((g.f_data&KEYMASK) == KEYSTOP))
                gl_recd = FALSE;

            /* if still recording, then handle event */
            if (gl_recd)
            {
                /* if it's a time event & the previously recorded one
                 * was also a time event, then coalesce them.
                 * otherwise record the event
                 */
                if ((g.f_code == tchange) && ((gl_rbuf-1)->f_code == tchange))
                {
                    (gl_rbuf-1)->f_data += g.f_data;
                }
                else
                {
                    memcpy(gl_rbuf, f, sizeof(FPD));
                    gl_rbuf++;
                    gl_rlen--;
                    if (gl_rlen <= 0)
                        gl_recd = FALSE;
                }
            }
        }

        (*g.f_code)(g.f_data);
    }

    rlr = oldrl;
#if CONF_WITH_WORKSPACES
    ws = mine;
#endif
}


#if CONF_WITH_WORKSPACES
/*
 * What was typed at a program that does not fetch its keys.  They wait here and not in the BIOS, as
 * those for the workspaces behind them would then never be seen, and one could not get away from it
 */
#define KEYS_KEPT 32
static WORD kept[KEYS_KEPT], kept_first, kept_count;
#endif

void chkkbd(void)
{
    WORD achar, kstat;

    if (gl_play)
        return;

#if CONF_WITH_WORKSPACES
    ws_hotkey();
#endif
    kstat = gsx_kstate();
    achar = 0;

#if CONF_WITH_WORKSPACES
    if (ws_wantskeys(ws_front))
        achar = gsx_char();     /* returns 0 if no key available */
    if (achar && ws_key(achar, kstat))
        achar = kept_count = 0; /* it was to show another workspace; what waits is not for that one */
    if (achar && (kept_count < KEYS_KEPT))
        kept[(kept_first + kept_count++) % KEYS_KEPT] = achar;
    achar = 0;

    /* only pass one on if there's room in the buffer */
    if (kept_count && (ws_front->ws_mowner->p_cda->c_q.c_cnt < KBD_SIZE))
    {
        achar = kept[kept_first];
        kept_first = (kept_first + 1) % KEYS_KEPT;
        kept_count--;
    }
#else
    /* only get a key if there's room in the buffer */
    if (ws_front->ws_mowner->p_cda->c_q.c_cnt < KBD_SIZE)
        achar = gsx_char();     /* returns 0 if no key available */
#endif

    if (achar || (kstat != kstate))
    {
        disable_interrupts();
        forkq(kchange, MAKE_ULONG(achar, kstat));
        enable_interrupts();
    }
}


static void schedule(void)
{
    AESPD *p;

    /* run through lists until someone is on the rlr
     * or the fork list
     */
    for (;;)
    {
        /* poll the keyboard    */
        chkkbd();
        /* now move drl processes to rlr */
        while (drl)
        {
            drl = (p = drl) -> p_link;
            disp_act(p);
        }
        /* check if there is something to run */
        if (rlr || fpcnt)
            break;
#if USE_STOP_INSN_TO_FREE_HOST_CPU
        stop_until_interrupt();
#endif
    }
}


/************************************************************************/
/*                                                                      */
/*   This dispatcher is called from dsptch().                           */
/*   Its job is to determine the next task to be run.                   */
/*   This function must end by calling switchto() and will never return.*/
/*   rlr -> p_stat determines the action to perform on the process that */
/*              was in context                                          */
/*   rlr -> p_uda -> dparam is used by the action routines              */
/*                                                                      */
/************************************************************************/

void disp(void); /* called only from aes/gemasm.S */


/*
 * the dispatcher in MiNT mode (see gemmint.c): only the AESPDs of
 * MiNT process 'me' (the caller) can be switched to.  While none of them is
 * ready, the process waits with the AES lock released, so that other
 * MiNT processes can use the AES; whoever holds the lock runs the fork
 * ring, so events are delivered to everybody.
 */
void mint_dispatch(WORD me)
{
    AESPD *p, **pp;
    WORD naps = 0;
    BOOL housekeeping = FALSE;

    for (;;)
    {
        do
        {
            if (fpcnt)
                forker();
            chkkbd();
            while (drl)
            {
                drl = (p = drl) -> p_link;
                disp_act(p);
            }
        } while (fpcnt);

        for (pp = &rlr; (p = *pp) != NULL; pp = &p->p_link)
        {
            if (mint_owns(p, me))
            {
                *pp = p->p_link;        /* move it to the head of rlr */
                p->p_link = rlr;
                rlr = p;
#if CONF_WITH_WORKSPACES
                ws_use(ws_of(p));
#endif
                switchto(p->p_uda);
            }
        }

        /*
         * every few waits, or when the kernel says so (SpriNT), clean up
         * after processes that died
         */
        if (housekeeping || mint_late || (!gl_sprint && (++naps >= 8)))
        {
            naps = 0;
            housekeeping = FALSE;
            if (mint_reap() | mint_children(me) | sh_sdcheck())
                continue;
        }

        if (mint_grow(me))
            continue;
        housekeeping = mint_sleep(me);
    }
}


void disp(void)
{
    AESPD *p;

    /* take the process p off the ready list root */
    p = rlr;
    rlr = p->p_link;
    KDEBUG(("disp() to \"%8.8s\"\n", rlr->p_name));

    /* based on the state of the process p, do something */
    if (p->p_stat & WAITIN)
        mwait_act(p);
    else
        disp_act(p);

    if (gl_mint)
        mint_dispatch(mint_getpid());

    /* run through and execute all the fork processes */
    do
    {
        if (fpcnt)
        {
            forker();
        }
        schedule();
    } while (fpcnt);

    /* switchto() is a machine dependent routine which:
     *      1) restores machine state
     *      2) clear "indisp" semaphore
     *      3) returns to appropriate address
     * so we'll never return from this
     */
    switchto(rlr->p_uda);
}
