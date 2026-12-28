/*      GEMAPLIB.C      03/15/84 - 08/21/85     Lee Lorenzen            */
/*      merge High C vers. w. 2.2 & 3.0         8/19/87         mdf     */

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
#include "struct.h"
#include "aesdefs.h"
#include "aesvars.h"
#include "obdefs.h"
#include "gemlib.h"

#include "geminit.h"
#include "gempd.h"
#include "geminput.h"
#include "gemflag.h"
#include "gemevlib.h"
#include "gemgsxif.h"
#include "gemwmlib.h"
#include "gemmnlib.h"
#include "gemmnext.h"
#include "gemdosif.h"
#include "gemasm.h"
#include "gemdisp.h"
#include "gemaplib.h"
#include "gemmint.h"
#include "gemctrl.h"
#include "gemfmlib.h"
#include "gemasync.h"
#include "gsx2.h"
#include "funcdef.h"
#include "intmath.h"
#include "string.h"
#include "asm.h"
#include "gemshlib.h"
#include "gemgraf.h"
#include "biosbind.h"
#include "xbiosbind.h"
#include "cookie.h"

/* Global variables: */
BOOL     gl_play;
BOOL     gl_recd;
WORD     gl_rlen;
FPD      *gl_rbuf;


/*
 *  Routine to initialize the application
 */
WORD ap_init(void)
{
    WORD    pid;

    pid = rlr->p_pid;

    rlr->p_flags |= AP_OPEN;        /* appl_init() done */

    return pid;
}


/*
 *  APplication READ or WRITE
 */
WORD ap_rdwr(WORD code, AESPD *p, WORD length, WORD *pbuff)
{
    QPB     m;

    /* no such process, e.g. it has terminated: appl_write() returns 0 */
    if (!p)
        return 0;

#if CONF_WITH_WORKSPACES
    if (gl_mint && (code == MU_SDMSG) && (length == 16)
     && (pbuff[0] >= 0x5258) && (pbuff[0] <= 0x5260) && ws_script(p, pbuff))
        return 1;
#endif

    /*
     * do quick version if it is standard 16-byte read and the
     * pipe has only 16 bytes inside it
     */
    if ((code == MU_MESAG) && (p->p_qindex == length) && (length == 16))
    {
        memcpy(pbuff, p->p_qaddr, p->p_qindex);
        p->p_qindex = 0;
        return 1;       /* non-zero means it worked */
    }

    m.qpb_ppd = p;
    m.qpb_cnt = length;
    m.qpb_buf = (LONG)pbuff;

    return ev_block(code, (LONG)&m);
}


/*
 *  APplication FIND
 */
WORD ap_find(char *pname)
{
    AESPD  *p;

    /* AES 4: the caller; or not a name, but the id of a process */
    if (!pname)
        return rlr->p_pid;
    switch (HIWORD((LONG)pname))
    {
    case 0xffff:                    /* MiNT's id: returns ours */
        return mint_find((WORD)(LONG)pname, FALSE);
    case 0xfffe:                    /* our id: returns MiNT's */
        return mint_find((WORD)(LONG)pname, TRUE);
    }

    p = fpdnm(pname, 0);
    return p ? p->p_pid : -1;
}


/*
 *  appl_search() (AES 4.0): enumerate the AES processes
 *
 *  mode 0 = first, 1 = next, 2 = the system shell (the desktop, when it
 *  is the running program).  The name is copied as 8 characters plus a
 *  terminating NUL (9 bytes, as the AES 4.0 documentation requires).
 *  Types: 1 = system process (the screen manager), 2 = application,
 *  4 = accessory; like MultiTOS, the desktop (the system shell) is
 *  2 | 8 = 10.  Returns 1 if a process was found, 0 if not.
 *  Each caller has its own "next" position (AESPD.p_searchnext).
 */

static void ap_sfill(WORD pid, char *pname, WORD *ptype, WORD *pid_out)
{
    AESPD *p = pd_index(pid);

    memcpy(pname, p->p_name, AP_NAMELEN);
    pname[AP_NAMELEN] = '\0';
    if (pid == 1)
        *ptype = 1;                         /* system process */
    else if (pid == 0)
        *ptype = gl_shell_running ? 10 : 2; /* shell or application */
    else if (pid >= gl_poolfirst)
        *ptype = (p->p_flags & AP_ACC) ? 4 : 2; /* MiNT process */
    else
        *ptype = 4;                         /* accessory */
    *pid_out = pid;
}

WORD ap_search(WORD mode, char *pname, WORD *ptype, WORD *pid)
{
    WORD i;

    switch(mode)
    {
    case 0:
        i = 0;
        break;
    case 1:
        i = rlr->p_searchnext;
        break;
    case 2:
        if (!gl_shell_running)
            return 0;
        ap_sfill(0, pname, ptype, pid);
        return 1;
    default:
        return 0;
    }

    if (i < 0)
        i = totpds;
    /* skip the slots of accessories not loaded, and free pool AESPDs */
    if (i >= curpid)
    {
        if (i < gl_poolfirst)
            i = gl_poolfirst;
        while ((i < totpds) && (pd_index(i)->p_mintpid < 0))
            i++;
    }
    if (i >= totpds)
    {
        rlr->p_searchnext = totpds;
        return 0;
    }

    ap_sfill(i, pname, ptype, pid);
    rlr->p_searchnext = i + 1;
    return 1;
}


/*
 *  read a cookie through the public interface (the cookie jar pointer
 *  at 0x5a0, read with Setexc())
 */
static BOOL ap_cookie(ULONG tag, ULONG *pvalue)
{
    ULONG *jar = (ULONG *)Setexc(0x5a0/4, -1L);

    if (!jar)
        return FALSE;
    for ( ; jar[0]; jar += 2)
    {
        if (jar[0] == tag)
        {
            *pvalue = jar[1];
            return TRUE;
        }
    }
    return FALSE;
}


/*
 *  appl_getinfo() (AES 4.0): information about the AES
 *
 *  Types 0-3 as in the AES 4.0 documentation and the Atari Compendium;
 *  other types return 0 (not available), as AES 4.0 does.  Where
 *  MultiTOS differs from the documents, we follow MultiTOS: the
 *  resolution is Getrez() + 2 (the VDI device number, e.g. 3 for ST
 *  medium), and the language is the TOS country code (3 for the UK).
 */
WORD ap_getinfo(WORD type, WORD *pout1, WORD *pout2, WORD *pout3, WORD *pout4)
{
    WORD normal, small;
    ULONG akp;

    *pout1 = *pout2 = *pout3 = *pout4 = 0;

    switch(type)
    {
    case 0:                 /* AES large (normal) font */
    case 1:                 /* AES small font */
        gsx_fontheights(&normal, &small);
        *pout1 = (type == 0) ? normal : small;
        *pout2 = 1;         /* font id: the system font */
        *pout3 = 0;         /* system font, not an outline font */
        return 1;
    case 2:                 /* resolution, colours, colour icons, new rsc format */
        *pout1 = Getrez() + 2;
        *pout2 = 16;        /* object colour indexes 0-15 */
#if CONF_WITH_COLOUR_ICONS
        *pout3 = 1;
        *pout4 = 1;
#endif
        return 1;
    case 3:                 /* AES language */
        if (ap_cookie(COOKIE_AKP, &akp))
            *pout1 = (akp >> 8) & 0xff;
        return 1;
    }

    /* AES 4.1, MiNT mode: what there is */
    if (gl_mint)
    {
        static const WORD info[][4] =
        {
            { 1, 1, 1, 1 },         /* 4: preemptive, appl_find(ids), appl_search, rsrc_rcfix */
            { 1, 0, 0, 0 },         /* 5: objc_xfind; not objc_gclip, menu_click, shel_rdef */
            { 1, 1, 1, 0 },         /* 6: appl_read(-1), shel_get(-1), menu_bar(-1); not MENU_INSTL */
            { 0, 0, 0, 0 },         /* 7: MagiC only */
            { 1, 1, 0, 0 },         /* 8: graf_mouse() 258-260; each program keeps its pointer */
            { 1, 1, 1, 1 },         /* 9: submenus, popups, scrolling, MN_SELECTED 5-7 */
            { 0x0f0a, 0, 1, 1 },    /* 10: shel_write(): modes, no cancel, 1 is at once, ARGV */
            { 0x01ff, 0, 0x0007, 1 }, /* 11: windows; iconify, depth, shift click; WU_NOWAIT */
            { 0x01be, 0, 1, 0 },    /* 12: messages; not CH_EXIT for all, WM_BOTTOMED */
            { 1, 1, 0, 0 },         /* 13: 3D objects, objc_sysvar; no scalable fonts */
            { 0, 0, 0, 0 },         /* 14: flying dialogs, key tables, cursor position */
        };

        if ((type >= 4) && (type < 4 + (WORD)ARRAY_SIZE(info)))
        {
            *pout1 = info[type-4][0];
            *pout2 = info[type-4][1];
            *pout3 = info[type-4][2];
            *pout4 = info[type-4][3];
            return 1;
        }
    }

    switch(type)
    {
#if CONF_WITH_WORKSPACES
    case AI_WORKSPACE:      /* ours: see gemws.c */
        return ws_info(pout1, pout2, pout3, pout4);
#endif
    default:
        return 0;
    }
}


/*
 *  APplication Tape PLAYer
 *
 *  this is relatively straightforward, except if we have to playback
 *  mouse movement.  in this case, we need to:
 *      a) disconnect the cursor from the VDI (done here), and
 *      b) draw it ourselves (done in mchange() in geminput.c).
 */
void ap_tplay(const EVNTREC *pbuff,WORD length,WORD scale)
{
    WORD   i;
    FPD    f;
    PFVOID mot_vecx_save = NULL;

    gl_play = TRUE;

    for (i = 0; i < length; i++, pbuff++) {
        /* set up FPD for forkq */
        f.f_code = NULL;            /* by default we don't call forkq() */
        f.f_data = pbuff->ap_value;

        /* convert to form suitable for forkq */
        switch(pbuff->ap_event) {
        case TCHNG:
            ev_timer(divu(f.f_data*100L, scale));
            break;
        case BCHNG:
            f.f_code = bchange;
            break;
        case MCHNG:
            if (!mot_vecx_save)     /* i.e. first time for MCHNG */
            {
                /*
                 * disconnect cursor drawing & movement routines
                 */
                i_ptr(just_rts);
                gsx_0code(CUR_VECX);
                m_lptr2(&drwaddr);  /* old address will be used by drawrat() */
                i_ptr(just_rts);
                gsx_0code(MOT_VECX);
                m_lptr2(&mot_vecx_save);
            }
            f.f_code = mchange;
            break;
        case KCHNG:
            f.f_code = kchange;
            break;
        }

        if (f.f_code)   /* if valid, add to queue */
        {
            disable_interrupts();
            forkq_safe(f.f_code,f.f_data);
            enable_interrupts();
        }

        dsptch();       /* let someone run */
    }

    /*
     *  if we disconnected above, reconnect the old routines
     */
    if (mot_vecx_save)
    {
        drawrat(xrat, yrat);
        gsx_setmousexy(xrat, yrat);     /* no jumping cursors, please */
        i_ptr(drwaddr);                 /* restore vectors */
        gsx_0code(CUR_VECX);
        i_ptr(mot_vecx_save);
        gsx_0code(MOT_VECX);
    }

    gl_play = FALSE;
}

/*
 *  APplication Tape RECorDer
 */
WORD ap_trecd(EVNTREC *pbuff,WORD length)
{
    WORD   i;
    LONG   code;
    FCODE  proutine;

    /*
     * start recording in forker() [gemdisp.c]
     *
     * the events are recorded in the buffer in FPD format, and converted
     * to EVNTREC format below, after recording is complete.  This assumes
     * that sizeof(FPD) = sizeof(EVNTREC).
     *
     * if the size of the FPD structure changes (unlikely), you'll get
     * an error from _Static_assert(), and you'll probably need to do
     * the conversion to EVNTREC on the fly in gemdisp.c.
     */
    _Static_assert(sizeof(EVNTREC)==sizeof(FPD),
                    "EVNTREC & FPD structures are not the same size!");

    disable_interrupts();
    gl_recd = TRUE;
    gl_rlen = length;
    gl_rbuf = (FPD *)pbuff;
    enable_interrupts();

    /* check every 0.1 seconds if recording is done */
    while(gl_recd)
        ev_timer(100L);

    /*
     * recording complete:
     * figure out actual length & reset globals for next time
     */
    disable_interrupts();
    length = (WORD)(gl_rbuf - (FPD *)pbuff);
    gl_rlen = 0;
    gl_rbuf = NULL;
    enable_interrupts();

    /* convert to standard format */
    for (i = 0; i < length; i++, pbuff++) {
        proutine = (FCODE)pbuff->ap_event;
        if (proutine == tchange)
            code = TCHNG;
        else if (proutine == bchange)
            code = BCHNG;
        else if (proutine == mchange)
            code = MCHNG;
        else if (proutine == kchange)
            code = KCHNG;
        else code = -1;
        pbuff->ap_event = code;
        /* ap_value is the (unchanged) f_data */
    }

    return length;
}

/*
 *  APplication EXIT
 */
/*
 *  MiNT mode: clean up after a process with a pool AESPD, at its
 *  appl_exit() (rlr is the process), or when it terminated without
 *  appl_exit() (see mint_reap()): then called by the dispatcher
 *  (dispatching is off) with rlr set to the dead process's AESPD, and
 *  only when the screen (wind_update()) is free or owned by it, so that
 *  nothing here waits.
 *
 *  Undoes what the process left behind: its pending events, its windows,
 *  its menu bar and Desk menu entries, the mouse, the mouse control
 *  (BEG_MCTRL) and the screen (BEG_UPDATE), in that order, so that the
 *  screen is released last, to whoever is waiting for it.
 */
void ap_cleanup(AESPD *p)
{
    WORD wh;
    EVB *e;

    acancel(0xffff);                    /* events not yet completed */
    while (p->p_evlist)                 /* events completed, not yet seen */
        apret(p->p_evlist->e_mask);
    p->p_evwait = p->p_evflg = 0;
    p->p_stat &= ~WAITIN;

    for (wh = 1; wh < gl_nwin; wh++)
    {
        if ((gl_win[wh].w_flags & VF_INUSE) && (gl_win[wh].w_owner == p))
            wm_delete(wh);              /* closes it first if open */
    }

    mn_handover(p);
    mn_unregister();
#if CONF_WITH_WORKSPACES
    mn_noplace(p);
    p->p_svgs = 0;
    wm_nodesk(p);
#endif
#if CONF_WITH_MENU_EXTENSION
    mn_detachall();
#endif
    fm_gone(p);

    if (gl_mowner == p)
    {
        set_mown(ctl_pd);
        gl_mowner = ctl_pd;
    }
    if (gl_cowner == p)
        gl_cowner = ctl_pd;
#if CONF_WITH_WORKSPACES
    ws_scriptgone(p);
#endif
    if (gl_newown == p)
        gl_newown = NULL;

    while (p->p_update)
        fm_end();
    while ((ml_ocnt > 0) && (wind_spb.sy_owner == p))
        fm_own(FALSE);
    while (wind_spb.sy_owner == p)
        unsync(&wind_spb);
    while (fs_spb.sy_owner == p)
        unsync(&fs_spb);

    /* those who wait to send it a message: 0, it is not there */
    while ((e = p->p_qnq) != NULL)
    {
        e->e_flag |= NOCANCEL;
        p->p_qnq = e->e_link;
        if (e->e_link)
            e->e_link->e_pred = e->e_pred;
        azombie(e, 0);
    }

    /* it has hidden the mouse: the others need it */
    while (p->p_moff > 0)
    {
        p->p_moff--;
        gsx_mon();
    }

    p->p_qindex = 0;
    p->p_flags &= ~(AP_OPEN | AP_LOST);
}


void ap_exit(void)
{
    if (rlr->p_pid >= gl_poolfirst)
    {
        /*
         * MiNT mode, a process with an AESPD of its own: the accessories
         * are not told anything (AC_CLOSE is for the end of the program
         * that the AES runs).  The AESPD is freed when the call returns
         * (see mint_trap_exit()).
         */
        /*
         * Under TOS the AES cleans the windows up between programs; here
         * the other programs carry on, so whatever this one leaves (its
         * windows, menu bar, Desk menu entries, the mouse, BEG_UPDATE or
         * BEG_MCTRL still held) is undone now, as for a process that dies
         * without appl_exit()
         */
        ap_cleanup(rlr);
        return;
    }

    wm_update(BEG_UPDATE);
    mn_cleanup();
    if (!gl_mint)               /* else the DAs keep their memory and windows */
        wait_for_accs(AP_ACCLOSE);  /* block until all DAs have seen AC_CLOSE */
    if (rlr->p_qindex)
        ap_rdwr(MU_MESAG, rlr, rlr->p_qindex, (WORD *)D.g_valstr);
    wm_update(END_UPDATE);
    all_run();
    rlr->p_flags &= ~AP_OPEN;   /* say appl_exit() is done */
}
