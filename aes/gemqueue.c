/*      GEMQUEUE.C      1/27/84 - 07/09/85      Lee Jay Lorenzen        */
/*      merge High C vers. w. 2.2               8/21/87         mdf     */

/*
*       Copyright 1999, Caldera Thin Clients, Inc.
*                 2002-2024 The EmuTOS development team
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

#include "emutos.h"
#include "string.h"
#include "struct.h"
#include "obdefs.h"
#include "aesdefs.h"

#include "rectfunc.h"
#include "gemasync.h"
#include "gemqueue.h"



static void doq(WORD donq, AESPD *p, QPB *m)
{
    WORD n, index;
    WORD *om, *nm;

    n = m->qpb_cnt;
    if (donq)
    {
        memcpy(p->p_qaddr+p->p_qindex, (char *)m->qpb_buf, n);
        /*
         * if it's a redraw msg, try to find a matching msg and
         * union the redraw rectangles together
         */
        nm = (WORD *) &p->p_queue[p->p_qindex];
        if ((nm[0] == WM_REDRAW) || (nm[0] == WM_ARROWED) || (nm[0] == WM_HSLID) || (nm[0] == WM_VSLID))
        {
            index = 0;
            while ((index < p->p_qindex) && n)
            {
                om = (WORD *) &p->p_queue[index];
                /* if redraw and same handle then union */
                if ((om[0] == WM_REDRAW) && (nm[3] == om[3]))
                {
                    rc_union((GRECT *)&nm[4], (GRECT *)&om[4]);  /* FIXME: Ugly pointer typecasting */
                    n = 0;
                }
                else
                {
                    /*
                     * if another arrow command then copy over with new msg
                     * else add in length and get next msg
                     */
                    if (om[0] == WM_ARROWED)
                    {
                        memcpy(om, nm, 16);
                        n = 0;
                    }
                    else
                        index += om[2] + 16;
                }
            }
        }
        p->p_qindex += n;
    }
    else
    {
        memcpy((char *)m->qpb_buf, p->p_qaddr, n);
        p->p_qindex -= n;
        if (p->p_qindex)
            memcpy(p->p_qaddr, p->p_qaddr+n, p->p_qindex);
    }
}


void aqueue(WORD isqwrite, EVB *e, LONG lm)
{
    AESPD   *p;
    QPB     *m;
    EVB     **ppe;
    WORD    qready;

    m = (QPB *)lm;

    p = m->qpb_ppd;

    if (isqwrite)
        qready = (m->qpb_cnt <= (QUEUE_SIZE-p->p_qindex));
    else
        qready = (p->p_qindex > 0);

    ppe = (isqwrite ^ qready) ? &p->p_qnq : &p->p_qdq;

    /* room for message or messages in q */
    if (qready)
    {
        doq(isqwrite, p, m);
        azombie(e, 1);          /* ap_rdwr() will return 1 => OK */ 
        if ((e = *ppe) != 0)    /* assignment ok */
        {
            e->e_flag |= NOCANCEL;
            *ppe = e->e_link;

            if (e->e_link)
                e->e_link->e_pred = e->e_pred;

            doq(!isqwrite, p, (QPB *)e->e_parm);
            azombie(e, 1);
        }
    }
    else            /* "block" the event */
    {
        e->e_parm = lm;
        evinsert(e, ppe);
    }
}


/*
 * post a 16-byte message to process p without waiting (MiNT mode:
 * messages sent by the AES itself, also from the dispatcher, where
 * nothing may wait).  If p is waiting for a message, it gets it at
 * once.  Returns FALSE if p's queue is full (the message is dropped).
 */
BOOL aq_post(AESPD *p, WORD *msg)
{
    QPB m;
    EVB *e;

    if (16 > (QUEUE_SIZE - p->p_qindex))
        return FALSE;

    m.qpb_ppd = p;
    m.qpb_cnt = 16;
    m.qpb_buf = (LONG)msg;
    doq(TRUE, p, &m);

    /* a reader waiting: as aqueue() does for a write */
    if ((e = p->p_qdq) != NULL)
    {
        e->e_flag |= NOCANCEL;
        p->p_qdq = e->e_link;
        if (e->e_link)
            e->e_link->e_pred = e->e_pred;
        doq(FALSE, p, (QPB *)e->e_parm);
        azombie(e, 1);
    }

    return TRUE;
}
