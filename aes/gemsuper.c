/*
*       gemsuper.c - AES function call handler
*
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

/* #define ENABLE_KDEBUG */

#include "emutos.h"
#include "struct.h"
#include "aesdefs.h"
#include "aesext.h"
#include "aesvars.h"
#include "obdefs.h"
#include "intmath.h"
#include "gemlib.h"
#include "gem_rsc.h"

#include "gemsuper.h"
#include "gempd.h"
#include "gemaplib.h"
#include "gemmint.h"
#include "geminit.h"
#include "gemevlib.h"
#include "geminput.h"
#include "rectfunc.h"
#include "gemmnext.h"
#include "gemmnlib.h"
#include "gemoblib.h"
#include "gemobed.h"
#include "gemfmlib.h"
#include "gemfslib.h"
#include "gemgrlib.h"
#include "gemgsxif.h"
#include "gemws.h"
#include "gemsclib.h"
#include "gemwmlib.h"
#include "gemrslib.h"
#include "gemshlib.h"
#include "gemfmalt.h"
#include "gemasm.h"
#include "gemctrl.h"

#include "string.h"


LONG super(WORD cx, AESPB *pcrys_blk);  /* called only from gemdosif.S */

static void     *ad_rso;



#ifdef ENABLE_KDEBUG
static void aestrace(const char* message)
{
    char appname[AP_NAMELEN+1];
    const char *src = rlr->p_name;
    char *dest = appname;

    while (dest < &appname[AP_NAMELEN] && *src != ' ')
        *dest++ = *src++;
    *dest++ = '\0';

    kprintf("AES: %s: %s\n", appname, message);
}
#else
#define aestrace(a)
#endif

static UWORD crysbind(WORD opcode, AESGLOBAL *pglobal, WORD control[], WORD int_in[], WORD int_out[], LONG addr_in[])
{
    LONG    count, buparm;
    OBJECT  *tree;
    WORD    ret;
    WORD    unsupported = FALSE;

    count = 0L;
    ret = TRUE;

    switch(opcode)
    {
    /* Application Manager */
    case APPL_INIT:
        aestrace("appl_init()");
        /* in MiNT mode, as MultiTOS: AES 4.0, any number of processes */
        pglobal->ap_version = gl_mint ? 0x0400 : AES_VERSION;  /* version number     */
        pglobal->ap_count = gl_mint ? -1 : 1;                  /* # concurrent procs */
        pglobal->ap_id = rlr->p_pid;
        tree = ws_rsctree(DESKTOP);
        pglobal->ap_private = tree[ROOT].ob_spec;
        pglobal->ap_planes = gl_nplanes;
        pglobal->ap_3resv = (LONG)&D;
        ret = ap_init();
        break;
    case APPL_READ:
        /* AES 4.0: do not wait */
        if (gl_mint && (AP_RWID == -1))
        {
            ret = (rlr->p_qindex >= AP_LENGTH) ? ap_rdwr(MU_MESAG, rlr, AP_LENGTH, (WORD *)AP_PBUFF) : 0;
            break;
        }
        FALLTHROUGH;
    case APPL_WRITE:
        ret = ap_rdwr(opcode == APPL_READ ? MU_MESAG : MU_SDMSG,
                fpdnm(NULL, AP_RWID), AP_LENGTH, (WORD *)AP_PBUFF);
        break;
    case APPL_FIND:
        ret = ap_find((char *)AP_PNAME);
        break;
    case APPL_SEARCH:       /* AES 4.0 */
        ret = ap_search(AP_SMODE, (char *)AP_SNAME, &AP_STYPE, &AP_SID);
        break;
    case APPL_GETINFO:      /* AES 4.0 */
        ret = ap_getinfo(AP_GTYPE, &AP_GOUT1, &AP_GOUT2, &AP_GOUT3, &AP_GOUT4);
        break;
    case APPL_TPLAY:
        ap_tplay((EVNTREC *)AP_TBUFFER, AP_TLENGTH, AP_TSCALE);
        break;
    case APPL_TRECORD:
        ret = ap_trecd((EVNTREC *)AP_TBUFFER, AP_TLENGTH);
        break;
#if CONF_WITH_PCGEM
    case APPL_YIELD:
        dsptch();
        break;
#endif
    case APPL_EXIT:
        aestrace("appl_exit()");
#if CONF_WITH_WORKSPACES
        ws_fullend();
#endif
        ap_exit();
        break;

    /* Event Manager */
    case EVNT_KEYBD:
        ret = ev_block(MU_KEYBD, 0x0L);
        break;
    case EVNT_BUTTON:
        gl_late = gl_mint;
        ret = ev_button(B_CLICKS, B_MASK, B_STATE, &EV_MX);
        break;
    case EVNT_MOUSE:
        ev_mouse((MOBLK *)&MO_FLAGS, &EV_MX);
        break;
    case EVNT_MESAG:
        aestrace("evnt_mesag()");
        rlr->p_flags |= AP_MESAG;
        ev_mesag((WORD *)ME_PBUFF);
        if (*(WORD *)ME_PBUFF == AC_CLOSE)
            rlr->p_flags |= AP_ACCLOSE;
        break;
    case EVNT_TIMER:
        ev_timer(MAKE_ULONG(T_HICOUNT, T_LOCOUNT));
        break;
    case EVNT_MULTI:
        aestrace("evnt_multi()");
        if (MU_FLAGS & MU_MESAG)
            rlr->p_flags |= AP_MESAG;
        if (MU_FLAGS & MU_TIMER)
            count = MAKE_ULONG(MT_HICOUNT, MT_LOCOUNT);
        buparm = combine_cms(MB_CLICKS,MB_MASK,MB_STATE);
        gl_late = gl_mint;
#if CONF_WITH_MENU_EXTENSION
        ret = ev_multi((MU_FLAGS & MU_TOSVALID),
                        (MOBLK *)&MMO1_FLAGS, (MOBLK *)&MMO2_FLAGS, NULL,
                        count, buparm, (WORD *)MME_PBUFF, &EV_MX);
#else
        ret = ev_multi(MU_FLAGS, (MOBLK *)&MMO1_FLAGS, (MOBLK *)&MMO2_FLAGS,
                        count, buparm, (WORD *)MME_PBUFF, &EV_MX);
#endif
        if ((ret & MU_MESAG) && (*(WORD *)MME_PBUFF == AC_CLOSE))
            rlr->p_flags |= AP_ACCLOSE;
        break;
    case EVNT_DCLICK:
        ret = ev_dclick(EV_DCRATE, EV_DCSETIT);
        break;

    /* Menu Manager */
    case MENU_BAR:
        /* MiNT mode, AES 4.0: whose menu bar is shown? */
        if (gl_mint && (SHOW_IT == -1))
        {
            ret = mn_shown() ? gl_mnppd->p_pid : -1;
            break;
        }
#if CONF_WITH_WORKSPACES
        /* not while the user has a menu of the other one open */
        while (gl_mint && SHOW_IT && ws->ws_mndown && (rlr != ctl_pd))
            ev_timer(20L);
#endif
        if (gl_mint && SHOW_IT && mn_background((OBJECT *)MM_ITREE))
            break;
        mn_bar((OBJECT *)MM_ITREE, SHOW_IT);
        break;
    case MENU_ICHECK:
        ret = do_chg((OBJECT *)MM_ITREE, ITEM_NUM, CHECKED, CHECK_IT, FALSE, FALSE);
        break;
    case MENU_IENABLE:
        ret = do_chg((OBJECT *)MM_ITREE, (ITEM_NUM & 0x7fff), DISABLED,
                !ENABLE_IT, ((ITEM_NUM & 0x8000) != 0x0), FALSE);
        break;
    case MENU_TNORMAL:
        /* MiNT mode: draw only if this program's menu bar is the one shown */
        ret = do_chg((OBJECT *)MM_ITREE, TITLE_NUM, SELECTED, !NORMAL_IT,
                     !gl_mint || ((OBJECT *)MM_ITREE == mn_shown()), TRUE);
        break;
    case MENU_TEXT:
        tree = (OBJECT *)MM_ITREE;
        strcpy((char *)tree[ITEM_NUM].ob_spec,(char *)MM_PTEXT);
        break;
    case MENU_REGISTER:
        ret = mn_register(MM_PID, (char *)MM_PSTR);
        break;
#if CONF_WITH_MENU_EXTENSION
    case MENU_POPUP:
        ret = mn_popup((MENU *)MPOP_IN, MPOP_XPOS, MPOP_YPOS, (MENU *)MPOP_OUT);
        break;
    case MENU_ATTACH:
        ret = mn_attach(MPOP_FLAG, (OBJECT *)MPOP_IN, MPOP_ITEM, (MENU *)MPOP_OUT);
        break;
    case MENU_ISTART:
        ret = mn_istart(MPOP_FLAG, (OBJECT *)MPOP_IN, MPOP_ITEM, MPOP_ITEM2);
        break;
    case MENU_SETTINGS:
        mn_settings(MPOP_FLAG, (MN_SET *)MPOP_SET);
        break;
#endif

    /* Object Manager */
    case OBJC_ADD:
        ob_add((OBJECT *)OB_TREE, OB_PARENT, OB_CHILD);
        break;
    case OBJC_DELETE:
        ret = ob_delete((OBJECT *)OB_TREE, OB_DELOB);
        break;
    case OBJC_DRAW:
        gsx_sclip((GRECT *)&OB_XCLIP);
        ob_draw((OBJECT *)OB_TREE, OB_DRAWOB, OB_DEPTH);
        break;
    case OBJC_FIND:
        ret = ob_find((OBJECT *)OB_TREE, OB_STARTOB, OB_DEPTH, OB_MX, OB_MY);
        break;
    case OBJC_XFIND:        /* with borders and 3D edges: ours always does */
        ret = gl_mint ? ob_find((OBJECT *)OB_TREE, OB_STARTOB, OB_DEPTH, OB_MX, OB_MY) : 0;
        break;
    case OBJC_OFFSET:
        ob_offset((OBJECT *)OB_TREE, OB_OBJ, &OB_XOFF, &OB_YOFF);
        break;
    case OBJC_ORDER:
        ret = ob_order((OBJECT *)OB_TREE, OB_OBJ, OB_NEWPOS);
        break;
    case OBJC_EDIT:
        gsx_sclip(&gl_rfull);
        OB_ODX = OB_IDX;
        ret = ob_edit((OBJECT *)OB_TREE, OB_OBJ, OB_CHAR, &OB_ODX, OB_KIND);
        break;
    case OBJC_CHANGE:
        gsx_sclip((GRECT *)&OB_XCLIP);
        ob_change((OBJECT *)OB_TREE, OB_DRAWOB, OB_NEWSTATE, OB_REDRAW);
        break;
#if CONF_WITH_3D_OBJECTS
    case OBJC_SYSVAR:
        ret = ob_sysvar(OB_MODE, OB_WHICH, OB_I1, OB_I2, &OB_O1, &OB_O2);
        break;
#endif

    /* Form Manager */
    case FORM_DO:
        ret = fm_do((OBJECT *)FM_FORM, FM_START);
        break;
    case FORM_DIAL:
        late_forget();
        ret = fm_dial(FM_TYPE, (GRECT *)&FM_IX, (GRECT *)&FM_X);
        break;
    case FORM_ALERT:
        ret = fm_alert(FM_DEFBUT, (char *)FM_ASTRING);
        break;
    case FORM_ERROR:
        ret = fm_error(FM_ERRNUM);
        break;
    case FORM_CENTER:
        ob_center((OBJECT *)FM_FORM, (GRECT *)&FM_XC);
        break;
    case FORM_KEYBD:
        gsx_sclip(&gl_rfull);
        FM_OCHAR = FM_ICHAR;
        FM_ONXTOB = FM_INXTOB;
        ret = fm_keybd((OBJECT *)FM_FORM, FM_OBJ, &FM_OCHAR, &FM_ONXTOB);
        break;
    case FORM_BUTTON:
        gsx_sclip(&gl_rfull);
        ret = fm_button((OBJECT *)FM_FORM, FM_OBJ, FM_CLKS, &FM_ONXTOB);
        break;

    /* Graphics Manager */
    case GRAF_RUBBOX:
        gr_rubbox(GR_I1, GR_I2, GR_I3, GR_I4, &GR_O1, &GR_O2);
        break;
    case GRAF_RWIND:        /* AES 4: a rubber box with a second one in it */
        if (gl_mint)
            gr_rubwind(GR_I1, GR_I2, GR_I3, GR_I4, (GRECT *)&GR_I5, &GR_O1, &GR_O2);
        break;
    case GRAF_DRAGBOX:
        gr_dragbox(GR_I1, GR_I2, GR_I3, GR_I4, (GRECT *)&GR_I5, &GR_O1, &GR_O2);
        break;
    case GRAF_MBOX:
        gr_movebox(GR_I1, GR_I2, GR_I3, GR_I4, GR_I5, GR_I6);
        break;
    case GRAF_GROWBOX:
        if (gr_animates())
            gr_growbox((GRECT *)&GR_I1, (GRECT *)&GR_I5);
        break;
    case GRAF_SHRINKBOX:
        if (gr_animates())
            gr_shrinkbox((GRECT *)&GR_I1, (GRECT *)&GR_I5);
        break;
    case GRAF_WATCHBOX:
        ret = gr_watchbox((OBJECT *)GR_TREE, GR_OBJ, GR_INSTATE, GR_OUTSTATE);
        break;
    case GRAF_SLIDEBOX:
        ret = gr_slidebox((OBJECT *)GR_TREE, GR_PARENT, GR_OBJ, GR_ISVERT);
        break;
    case GRAF_HANDLE:
        GR_WCHAR = gl_wchar;
        GR_HCHAR = gl_hchar;
        GR_WBOX = gl_wbox;
        GR_HBOX = gl_hbox;
        ret = gl_handle;
        break;
    case GRAF_MOUSE:
        if (gl_ctmown)          /* if the ctlmgr owns the mouse, */
        {                       /* give up control (temporarily) */
            ct_mouse(FALSE);    /* sets gl_ctmown = FALSE as byproduct */
            gr_mouse(GR_MNUMBER, (MFORM *)GR_MADDR);
            ct_mouse(TRUE);     /* restores gl_ctmown = TRUE as byproduct */
        }
        else
            gr_mouse(GR_MNUMBER, (MFORM *)GR_MADDR);
        break;
    case GRAF_MKSTATE:
        gr_mkstate(&GR_MX, &GR_MY, &GR_MSTATE, &GR_KSTATE);
        break;

    /* Scrap Manager */
    case SCRP_READ:
        ret = sc_read((char *)SC_PATH);
        break;
    case SCRP_WRITE:
        ret = sc_write((const char *)SC_PATH);
        break;
#if CONF_WITH_PCGEM
    case SCRP_CLEAR:
        ret = sc_clear();
        break;
#endif

    /* File Selector Manager */
    case FSEL_INPUT:
        ret = fs_input((char *)FS_IPATH, (char *)FS_ISEL, &FS_BUTTON, NULL);
        break;
    case FSEL_EXINPUT:
        ret = fs_input((char *)FS_IPATH, (char *)FS_ISEL, &FS_BUTTON, (char *)FS_TITLE);
        break;

    /* Window Manager */
    case WIND_CREATE:
        ret = wm_create(WM_KIND, (GRECT *)&WM_WX);
        break;
    case WIND_OPEN:
        ret = wm_open(WM_HANDLE, (GRECT *)&WM_WX);
        break;
    case WIND_CLOSE:
        ret = wm_close(WM_HANDLE);
        break;
    case WIND_DELETE:
        ret = wm_delete(WM_HANDLE);
        break;
    case WIND_GET:
        if ((WM_WFIELD == WF_FIRSTXYWH) || (WM_WFIELD == WF_NEXTXYWH))
            rlr->p_asked = TRUE;
        ret = wm_get(WM_HANDLE, WM_WFIELD, &WM_OX, &WM_IX);
        break;
    case WIND_SET:
        ret = wm_set(WM_HANDLE, WM_WFIELD, &WM_IX);
        break;
    case WIND_FIND:
        ret = wm_find(WM_MX, WM_MY);
        /* as Atari's AES 4: the menu bar is not part of the desktop */
        if (gl_mint && (ret == DESKWH) && inside(WM_MX, WM_MY, &gl_rmenu))
            ret = -1;
        break;
    case WIND_UPDATE:
        if (gl_mint && (WM_BEGUP & WU_NOWAIT))
        {
            /* AES 4.0: only if it is free: returns 0 if it is not */
            if ((wind_spb.sy_tas && (wind_spb.sy_owner != rlr)
                 && (((WM_BEGUP & ~WU_NOWAIT) != BEG_UPDATE) || fm_alone()))
             || (((WM_BEGUP & ~WU_NOWAIT) == BEG_UPDATE) && fm_covers()))
            {
                ret = FALSE;
                break;
            }
        }
        switch(WM_BEGUP & ~WU_NOWAIT)
        {
        case BEG_UPDATE:
            fm_begin();
            break;
        case END_UPDATE:
            fm_end();
            break;
        default:
            wm_update(WM_BEGUP & ~WU_NOWAIT);
            break;
        }
        break;
    case WIND_CALC:
        wm_calc(WM_WCTYPE, WM_WCKIND, WM_WCIX, WM_WCIY, WM_WCIW, WM_WCIH,
                &WM_WCOX, &WM_WCOY, &WM_WCOW, &WM_WCOH);
        break;
    case WIND_NEW:
        wm_new();
        break;

    /* Resource Manager */
    case RSRC_LOAD:
        ret = rs_load(pglobal, (char *)RS_PFNAME);
        break;
    case RSRC_FREE:
        ret = rs_free(pglobal);
        break;
    case RSRC_RCFIX:        /* AES 4.0 */
        ret = rs_rcfix(pglobal, (RSHDR *)RS_RCHDR);
        break;
    case RSRC_GADDR:
        ret = rs_gaddr(pglobal, RS_TYPE, RS_INDEX, &ad_rso);
        break;
    case RSRC_SADDR:
        ret = rs_saddr(pglobal, RS_TYPE, RS_INDEX, (void *)RS_INADDR);
        break;
    case RSRC_OBFIX:
        rs_obfix((OBJECT *)RS_TREE, RS_OBJ);
        break;

    /* Shell Manager */
    case SHEL_READ:
        sh_read((char *)SH_PCMD, (char *)SH_PTAIL);
        break;
    case SHEL_WRITE:
#if CONF_WITH_WORKSPACES
        ret = ws_exec(SH_DOEX, SH_ISGR, SH_ISCR, (const char *)SH_PCMD, (const char *)SH_PTAIL);
#else
        ret = sh_write(SH_DOEX, SH_ISGR, SH_ISCR, (const char *)SH_PCMD, (const char *)SH_PTAIL);
#endif
        break;
    case SHEL_GET:
        ret = sh_get((void*)SH_PBUFFER, SH_LEN);
        break;
    case SHEL_PUT:
        sh_put((const void *)SH_PDATA, SH_LEN);
        break;
    case SHEL_FIND:
        ret = sh_find((char *)SH_PATH);
        break;
    case SHEL_ENVRN:
        sh_envrn((char **)SH_PATH, (const char *)SH_SRCH);
        break;
#if CONF_WITH_PCGEM
    case SHEL_RDEF:
        sh_rdef((char *)SH_LPCMD, (char *)SH_LPDIR);
        break;
    case SHEL_WDEF:
        sh_wdef((const char *)SH_LPCMD, (const char *)SH_LPDIR);
        break;
#endif
    default:
        unsupported = TRUE;
        break;
    }

    if (unsupported)
    {
        KDEBUG(("Bad AES function %d\n", opcode));
        if (opcode != 0)    /* Ignore zero since some PRGs are this call */
            fm_show(ALNOFUNC, &opcode, 1);
        ret = -1;
    }

    return ret;
}


/*
 *  Routine that copies input parameters into local buffers, calls the
 *  appropriate routine via a case statement, copies return parameters
 *  from local buffers, and returns to the routine.
 */
/*
 * Copy n WORDs / LONGs.  The binding arrays are WORD/LONG arrays, and these
 * copies are short (at most I_SIZE words), so a simple loop is much faster
 * than a byte-wise memcpy() on every AES call.  A negative count copies
 * nothing.
 */
static __inline__ void copy_words(WORD *dst, const WORD *src, WORD n)
{
    while (n-- > 0)
        *dst++ = *src++;
}

static __inline__ void copy_longs(LONG *dst, const LONG *src, WORD n)
{
    while (n-- > 0)
        *dst++ = *src++;
}

static void xif(AESPB *pcrys_blk)
{
    WORD    control[C_SIZE];
    WORD    int_in[I_SIZE];
    WORD    int_out[O_SIZE];
    LONG    addr_in[AI_SIZE];
    const WORD *pcontrol = pcrys_blk->control;

    control[0] = pcontrol[0];   /* C_SIZE == 4 */
    control[1] = pcontrol[1];
    control[2] = pcontrol[2];
    control[3] = pcontrol[3];
    if (IN_LEN)
        copy_words(int_in, pcrys_blk->intin, min(IN_LEN,I_SIZE));
    if (AIN_LEN)
        copy_longs(addr_in, (const LONG *)pcrys_blk->addrin, min(AIN_LEN,AI_SIZE));

#if CONF_WITH_LAYERS
    /* only where it waits for events: elsewhere it may be in the middle of drawing,
     * with the address of the old screen in its hand */
    if (rlr->p_goto && (OP_CODE >= 20) && (OP_CODE <= 25))
        ws_travel();
#endif
    RET_CODE = crysbind(OP_CODE, (AESGLOBAL *)pcrys_blk->global, control, int_in, int_out,
                                addr_in);

    if (OUT_LEN)
        copy_words(pcrys_blk->intout, int_out, OUT_LEN);
    if (OP_CODE == RSRC_GADDR)
        pcrys_blk->addrout[0] = (LONG)ad_rso;
}


/*
 *  Supervisor entry point, called from gemdosif.S
 */
/*
 *  MiNT mode: a program has an AESPD of its own in a process of its own, so after a call
 *  the dispatcher could only come back to it, which costs an ST more than a millisecond.
 *  Others get the AES as soon as this one has left it.  Only what has come from
 *  interrupts has to be passed on now, and the keyboard is looked at 50 times a second.
 */
static BOOL nobody_waits(void)
{
    static ULONG last;
    ULONG now = *(volatile ULONG *)0x4ba;

    if (!gl_mint || fpcnt || drl || !mint_alone(rlr) || (rlr->p_stat & WAITIN)
     || (now - last >= 4))
    {
        last = now;
        return FALSE;
    }

    return TRUE;
}


LONG super(WORD cx, AESPB *pcrys_blk)
{
    switch(cx)
    {
    case 200:
        xif(pcrys_blk);
        if (nobody_waits())
            break;
        FALLTHROUGH;
    case 201:           /* undocumented TOS feature */
        dsptch();
    }

    return 0;
}


#if CONF_DEBUG_AES_STACK

void trapaes_debug_enter(void); /* called from gemdosif.S */
void trapaes_debug_exit(void);

#define MARKER_BYTE 0xaa

UBYTE* check_min; /* Minimum stack address to check */
UBYTE* check_max; /* Maximum stack address to check */
ULONG max_usage = 0; /* Maximum stack usage for an AES call, since the beginning */
UBYTE* min_pointer = NULL; /* Minimum detected stack pointer, since the beginning */

/* Called when entering AES trap #2 */
void trapaes_debug_enter(void)
{
    UBYTE* bottom = (UBYTE*)rlr->p_uda->u_super;
    UBYTE* current = (UBYTE*)rlr->p_uda->u_spsuper;
    UBYTE* top = bottom + sizeof rlr->p_uda->u_super;

    kprintf("AES enter rlr=%p bottom=%p current=%p top=%p free=%ld\n",
        rlr, bottom, current, top, current - bottom);

    if (!min_pointer)
        min_pointer = top;

    /* Fill unused stack stack space with the marker */
    check_min = bottom;
    check_max = current;
    memset(check_min, MARKER_BYTE, check_max - check_min);
}

/* Called when exiting AES trap #2 */
void trapaes_debug_exit(void)
{
    UBYTE* bottom = (UBYTE*)rlr->p_uda->u_super;
    UBYTE* current = (UBYTE*)rlr->p_uda->u_spsuper;
    UBYTE* top = bottom + sizeof rlr->p_uda->u_super;
    UBYTE* p;
    ULONG used;
    ULONG recommended;

    /* Detect the minimum used stack pointer during this AES call */
    for (p = check_min; p < check_max && *p == MARKER_BYTE; p++);
    used = check_max - p;
    if (used > max_usage)
        max_usage = used;

    if (p < min_pointer)
        min_pointer = p;

    recommended = (top - min_pointer) + 512; /* Heuristic */

    kprintf("AES exit  rlr=%p bottom=%p current=%p top=%p free=%ld, used=%ld, max_usage=%ld, recommended AES_STACK_SIZE=%ld\n",
        rlr, bottom, current, top, current - bottom, used, max_usage, recommended/4);
}

#endif /* CONF_DEBUG_AES_STACK */
