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



/*
 * put a redraw message together with one for the same window that is
 * still in the queue.  This needs no room in the queue, so whoever draws
 * never has to wait for a program that is slow with its redraws: it holds
 * the screen (BEG_UPDATE), which that program may be waiting for.
 */
static BOOL merge_redraw(AESPD *p, const WORD *nm)
{
    WORD index;
    WORD *om;

    for (index = 0; index < p->p_qindex; index += om[2] + 16)
    {
        om = (WORD *)&p->p_queue[index];
        if ((om[0] == WM_REDRAW) && (om[3] == nm[3]))
        {
            rc_union((const GRECT *)&nm[4], (GRECT *)&om[4]);  /* FIXME: Ugly pointer typecasting */
            return TRUE;
        }
    }

    return FALSE;
}


static void doq(WORD donq, AESPD *p, QPB *m)
{
    WORD n, index;
    WORD *om, *nm;

    n = m->qpb_cnt;
    if (donq)
    {
        nm = (WORD *)m->qpb_buf;
        if ((n == 16) && (nm[0] == WM_REDRAW) && merge_redraw(p, nm))
            return;
        memcpy(p->p_qaddr+p->p_qindex, (char *)m->qpb_buf, n);
        /*
         * if it's an arrow or slider msg, replace one that is still there
         */
        nm = (WORD *) &p->p_queue[p->p_qindex];
        if ((nm[0] == WM_ARROWED) || (nm[0] == WM_HSLID) || (nm[0] == WM_VSLID))
        {
            index = 0;
            while ((index < p->p_qindex) && n)
            {
                om = (WORD *) &p->p_queue[index];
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
    {
        if ((m->qpb_cnt == 16) && (*(WORD *)m->qpb_buf == WM_REDRAW)
         && merge_redraw(p, (WORD *)m->qpb_buf))
        {
            azombie(e, 1);
            return;
        }
        qready = (m->qpb_cnt <= (QUEUE_SIZE-p->p_qindex));
    }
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


/* what p has still to draw of a window, or FALSE */
BOOL aq_redraws(AESPD *p, WORD wh, GRECT *pt)
{
    WORD index, *om;

    r_set(pt, 0, 0, 0, 0);
    for (index = 0; index < p->p_qindex; index += om[2] + 16)
    {
        om = (WORD *)&p->p_qaddr[index];
        if ((om[0] != WM_REDRAW) || (om[3] != wh))
            continue;
        if (pt->g_w)
            rc_union((GRECT *)&om[4], pt);
        else
            rc_copy((GRECT *)&om[4], pt);
    }

    return pt->g_w != 0;
}


/* a reader waiting: as aqueue() does for a write */
static void aq_wake(AESPD *p)
{
    EVB *e = p->p_qdq;

    if (!e || !p->p_qindex)
        return;
    e->e_flag |= NOCANCEL;
    p->p_qdq = e->e_link;
    if (e->e_link)
        e->e_link->e_pred = e->e_pred;
    doq(FALSE, p, (QPB *)e->e_parm);
    azombie(e, 1);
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

    if ((msg[0] == WM_REDRAW) && merge_redraw(p, msg))
        return TRUE;
    /* a slider is moved: one of these is enough, it asks for the value then */
    if ((msg[0] == MS_THEME) && (p->p_qindex >= 16) && (*(WORD *)(p->p_qaddr + p->p_qindex - 16) == MS_THEME))
        return TRUE;
    if (16 > (QUEUE_SIZE - p->p_qindex))
        return FALSE;

    m.qpb_ppd = p;
    m.qpb_cnt = 16;
    m.qpb_buf = (LONG)msg;
    doq(TRUE, p, &m);

    aq_wake(p);

    return TRUE;
}


/* only the last message of this kind matters: it takes the place of one that p has not read yet.  With
 * a queue of 8, and four workspaces opened at once, the one about the last got lost */
BOOL aq_renew(AESPD *p, WORD *msg)
{
    WORD i;

    for (i = 0; i + 16 <= p->p_qindex; i += 16)
        if (*(WORD *)(p->p_qaddr + i) == msg[0])
        {
            memcpy(p->p_qaddr + i, msg, 16);
            aq_wake(p);
            return TRUE;
        }

    return aq_post(p, msg);
}


/*
 * tell process p with AP_TERM to end.  This must not get lost: if there is no
 * room in its queue, it is sent when p has read a message (ev_mesag()).
 */
void aq_term(AESPD *p, WORD reason)
{
    WORD msg[8];

    bzero(msg, sizeof(msg));
    msg[0] = AP_TERM;
    msg[5] = reason;
    p->p_term = aq_post(p, msg) ? 0 : reason;
}
