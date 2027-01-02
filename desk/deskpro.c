/*      DESKPRO.C       4/18/84 - 03/19/85      Lee Lorenzen            */
/*      for 3.0         3/11/86 - 01/28/87      MDF                     */
/*      merge source    5/27/87 - 5/28/87       mdf                     */

/*
*       Copyright 1999, Caldera Thin Clients, Inc.
*                 2002-2021 The EmuTOS development team
*
*       This software is licenced under the GNU Public License.
*       Please see LICENSE.TXT for further information.
*
*                  Historical Copyright
*       -------------------------------------------------------------
*       GEM Desktop                                       Version 2.3
*       Serial No.  XXXX-0000-654321              All Rights Reserved
*       Copyright (C) 1985 - 1987                       Digital Research Inc.
*       -------------------------------------------------------------
*/

/* #define ENABLE_KDEBUG */

#include "emutos.h"
#include "string.h"
#include "nls.h"

#include "aesdefs.h"
#include "obdefs.h"

#include "deskbind.h"
#include "deskglob.h"
#include "aesbind.h"
#include "desksupp.h"
#include "deskact.h"
#include "gsxdefs.h"
#include "deskpro.h"
#include "gemdos.h"
#include "deskclip.h"
#include "gembind.h"
#include "desklong.h"
#include "deskapp.h"
#include "deskmain.h"
#include "has.h"
#include "biosdefs.h"
#include "macvid.h"
#include "xbiosbind.h"
#include "optimize.h"

#if CONF_DESK_LONGNAMES
/* where in the command tail the file name is, for pro_run(); else NULL */
char *tail_name;
#endif


#if CONF_DESK_STANDALONE
UWORD pro_tosmode;
ANODE *pro_space;
BOOL pro_coarse;
BOOL pro_small;
WORD pro_nice;
#if CONF_WITH_WALLPAPER
WORD pro_cpu;
extern PD *desk_pd;                     /* see deskstart.S */
#endif


/*
 * The next program that we start goes to the workspace that it is installed for:
 * the one with that name, or a new one.  FALSE: there is no room for that.
 */
static BOOL space_enter(ANODE *pa)
{
    WORD n, mode;
    char label[16];
    const char *name = pa->a_space;
    BOOL fresh = (name[0] == '*') && !name[1];  /* another one, each time */

    mode = ((pa->a_how & SP_MODE) ? (WSO_MODE | pa->a_mode) : 0) | ((pa->a_how & SP_OTHER) ? WSO_OTHER : 0);
    /* the user may have chosen another screen for it since that one was opened */
    n = 0;
    if (fresh)
    {
        strlcpy(label, filename_start(pa->a_pappl), 13);
        if (strchr(label, '.'))
            *strchr(label, '.') = '\0';
        name = label;
    }
    else
        n = shel_write(SHW_WORKSPACE, WSO_FIND, mode, (char *)name, NULL);
    if (n <= 0)
    {
        n = shel_write(SHW_WORKSPACE, WSO_OPEN, mode, (pa->a_how & SP_DESKTOP) ? NULL : "", "");
        /* EMUDESK.INF may come from another machine: then as this one */
        if ((n <= 0) && (pa->a_how & SP_MODE))
            n = shel_write(SHW_WORKSPACE, WSO_OPEN, 0, (pa->a_how & SP_DESKTOP) ? NULL : "", "");
        if (n <= 0)
            return FALSE;
        shel_write(SHW_WORKSPACE, WSO_NAME, n, (char *)name, NULL);
    }

    return shel_write(SHW_WORKSPACE, WSO_NEXT, n, NULL, NULL) > 0;
}

/* the number of ST low, medium or high (AF_TOSxxx) for shel_write(SHW_WORKSPACE) */
static WORD tos_resolution(UWORD which)
{
    WORD mode, now;
    BOOL medium = (which == AF_TOSMED);

    if (has_videl)
    {
        now = VsetMode(-1);
        if (now & MACVID_MODE)      /* the screen of SpriNTtoMac */
            now = (VgetMonitor() == MON_VGA) ? VIDEL_VGA : 0;
        if (which == AF_TOSHIGH)
            return VIDEL_COMPAT | (now & (VIDEL_VGA|VIDEL_PAL)) | VIDEL_80COL | VIDEL_1BPP
                    | ((now & VIDEL_VGA) ? 0 : VIDEL_VERTICAL);
        mode = VIDEL_COMPAT | (now & (VIDEL_VGA|VIDEL_PAL)) | (medium ? (VIDEL_80COL|VIDEL_2BPP) : VIDEL_4BPP);
        if (now & VIDEL_VGA)
            mode |= VIDEL_VERTICAL;
        return mode;
    }
    now = Getrez();
    if ((now == 2) || (now == 6))       /* a monochrome monitor */
        return now;

    return medium;
}
#endif


/* does the AES start this program alongside us? TOS programs only with TOSRUN */
static BOOL runs_alongside(WORD isgraf)
{
    char *p = NULL;

    if ((WORD)global[1] != -1)
        return FALSE;
    if (isgraf)
        return TRUE;
    shel_envrn((char *)&p, "TOSRUN=");
    return p && *p;
}


#if CONF_DESK_STANDALONE
/* SpriNT's program for TOS programs in windows: it shows texts, too.  NULL: another one, or none */
char *text_viewer(void)
{
    static const char name[] = "SPRWIN.PRG";
    char *p = NULL, *end;
    WORD i, n = sizeof(name) - 1;

    if ((WORD)global[1] != -1)
        return NULL;
    shel_envrn((char *)&p, "TOSRUN=");
    if (!p || ((end = p + strlen(p) - n) < p))
        return NULL;
    for (i = 0; i < n; i++)
        if (toupper(end[i]) != name[i])
            return NULL;

    return p;
}
#endif


static WORD pro_exec(WORD isgraf, WORD isover, char *pcmd, char *ptail)
{
    WORD ret;
#if CONF_WITH_WALLPAPER
    char *env = NULL, *old = NULL;
#endif

    desk_busy_on();

#if CONF_DESK_STANDALONE
    if (pro_small && has_workspaces(&ret))
        shel_write(SHW_WORKSPACE, WSO_SMALL, (pro_tosmode || pro_space) ? 1 : 0, NULL, NULL);
    pro_small = FALSE;
    if (pro_tosmode && has_workspaces(&ret))
    {
        ret = shel_write(SHW_WORKSPACE, WSO_OPEN, WSO_MODE | WSO_TOS | tos_resolution(pro_tosmode),
                        pcmd, ptail);
        pro_tosmode = 0;
        desk_busy_off();
        if (!ret)
            form_alert(1, (char *)_("[1][There is not enough memory|for another workspace.][  OK  ]"));
        return FALSE;
    }
    pro_tosmode = 0;
    if (pro_space && has_workspaces(&ret) && !space_enter(pro_space))
    {
        pro_space = NULL;
        desk_busy_off();
        form_alert(1, (char *)_("[1][There is not enough memory|for another workspace.][  OK  ]"));
        return FALSE;
    }
    pro_space = NULL;
    if (pro_coarse && has_workspaces(&ret))
        shel_write(SHW_WORKSPACE, WSO_FINE, 0, NULL, NULL);
    pro_coarse = FALSE;
#endif

#if CONF_WITH_WALLPAPER
    if (pro_cpu && desk_pd)             /* run_with_name() takes it from there, too */
    {
        old = desk_pd->p_env;
        env = cpu_env(old, pro_cpu);
        if (env)
            desk_pd->p_env = env;
    }
    pro_cpu = 0;
#endif
#if CONF_DESK_LONGNAMES
    if (tail_name && isgraf && ((WORD)global[1] == -1) && strchr(tail_name, ' '))
        ret = run_with_name(isgraf, pcmd, ptail, tail_name);
    else
#endif
#if CONF_DESK_STANDALONE
#if CONF_WITH_WALLPAPER
    if (pro_nice && !env && has_workspaces(&ret))
#else
    if (pro_nice && has_workspaces(&ret))
#endif
    {
        LONG x[5];

        bzero(x, sizeof(x));
        x[0] = (LONG)pcmd;
        x[2] = pro_nice;
        ret = shel_write(SHW_EXEC|SHW_XNICE, isgraf, isover, (char *)x, ptail);
    }
    else
#endif
#if CONF_WITH_WALLPAPER
    if (env)
    {
        LONG x[5];

        bzero(x, sizeof(x));
        x[0] = (LONG)pcmd;
        x[2] = pro_nice;
        x[4] = (LONG)env;
        ret = shel_write(SHW_EXEC|SHW_XENV|(pro_nice ? SHW_XNICE : 0), isgraf, isover, (char *)x, ptail);
    }
    else
#endif
    ret = shel_write(SHW_EXEC, isgraf, isover, pcmd, ptail);
#if CONF_WITH_WALLPAPER
    if (env)
    {
        desk_pd->p_env = old;
        dos_free(env);                  /* the program has its own copy */
    }
#endif
#if CONF_DESK_STANDALONE
    pro_nice = 0;
#endif
#if CONF_DESK_LONGNAMES
    tail_name = NULL;
#endif
    if (!ret)
        desk_busy_off();
    else if (runs_alongside(isgraf))
    {
        /*
         * a multitasking AES (AES 4.0 under MiNT: global[1] = -1) has
         * started the program already, alongside us: the desktop
         * keeps running (returning FALSE means "don't exit")
         */
        desk_busy_off();
        ret = FALSE;
    }
    return ret;
}


/*
 * run a program via shel_write()
 * optionally, deselect the current icon & zoom to desktop size
 */
WORD pro_run(WORD isgraf, char *cmd, char *tail, WORD wh, WORD curr)
{
    WORD ret, len;

    tail[0] = len = strlen(tail+1);
    tail[len+2] = 0x0D;     /* follows the nul byte, just like Atari TOS */
    ret = pro_exec(isgraf, 1, cmd, tail);

#if CONF_DESK_STANDALONE
    /*
     * the program runs alongside us, so nobody is going to draw the desktop again:
     * deselect the icon on the screen, too (do_wopen() only does it in the tree)
     */
    if (!ret && (wh != -1) && (curr > 0))
        act_chg(G.g_cwin, G.g_croot, curr, &gl_rfull, FALSE, TRUE);
#endif
    if (wh != -1)
        do_wopen(FALSE, wh, curr, &G.g_desk);

    return ret;
}
