/*      GEMSHLIB.C      4/18/84 - 09/13/85      Lee Lorenzen            */
/*      merge High C vers. w. 2.2               8/24/87         mdf     */
/*      fix sh_envrn                            11/17/87        mdf     */

/*
*       Copyright 1999, Caldera Thin Clients, Inc.
*                 2002-2022 The EmuTOS development team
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
#include "asm.h"

#include "obdefs.h"
#include "struct.h"
#include "aesvars.h"
#include "bdosbind.h"
#include "xbiosbind.h"
#include "gemerror.h"
#include "aesdefs.h"
#include "aesext.h"
#include "gemlib.h"
#include "gem_rsc.h"
#include "biosext.h"
#include "optimize.h"

#include "gemdosif.h"
#include "gemdos.h"
#include "gemgsxif.h"
#include "gemoblib.h"
#include "gemwmlib.h"
#include "gemfmlib.h"
#include "gemfmalt.h"
#include "gempd.h"
#include "gemflag.h"
#include "geminit.h"
#include "gemaplib.h"
#include "gemmnlib.h"

#include "intmath.h"
#include "string.h"
#include "miscutil.h"

#include "gemshlib.h"
#include "geminput.h"
#include "gemqueue.h"
#include "gemmint.h"
#if WITH_DESK
#include "../desk/deskstub.h"
#else
#include "nls.h"
#endif

#if WITH_CLI
#include "../cli/clistub.h"
#endif

/*
 * clear screen value for ob_spec:
 * white border, white text, hollow pattern, white fill
 */
#define CLEAR_SCREEN    ((WHITE<<12) | (WHITE<< 8) | (IP_HOLLOW<<4) | WHITE)


/*
 * values used in sh_nextapp below
 */
#define NORMAL_APP  0
#define CONSOLE_APP 1
#define AUTORUN_APP 2
#define DESKTOP_APP 3

typedef struct
{
    WORD sh_doexec;             /* for values, see aesdefs.h */
    WORD sh_nextapp;            /* type of application to be run next (see above) */
    BOOL sh_isgem;              /* TRUE if the application to be run is a GEM */
                                /*  application; FALSE if character-mode      */
    char sh_desk[LEN_ZFNAME];   /* the name of the default startup app */
    char sh_cdir[LEN_ZPATH];    /* the current directory for the default startup app */
} SHELL;

static SHELL sh;

static char sh_apdir[LEN_ZPATH];        /* saves initial value of current directory */
                                        /* for applications run from the desktop.   */
GLOBAL char *ad_stail;

static BOOL gl_shgem;                   /* TRUE iff currently in graphics mode */

/*
 *  Resolution settings:
 *      gl_changerez: 0=no change, 1=change ST resolution, 2=change Falcon resolution
 *      gl_nextrez: stores the resolution for Setscreen()
 */
GLOBAL WORD gl_changerez;
GLOBAL WORD gl_nextrez;


void sh_read(char *pcmd, char *ptail)
{
    if (gl_mint && (rlr->p_pid >= gl_poolfirst))
    {
        /* each has its own; none if it was not started with shel_write() */
        strcpy(pcmd, rlr->p_file[0] ? rlr->p_appdir : "");
        strcat(pcmd, rlr->p_file);
        memcpy(ptail, rlr->p_tail, CMDTAILSIZE);
        return;
    }
    strcpy(pcmd, D.s_cmd);
    memcpy(ptail, ad_stail, CMDTAILSIZE);
}


static void sh_curdrvdir(char *ppath)
{
    WORD drive;

    /* remember current directory */
    drive = dos_gdrv();
    *ppath++ = drive + 'A';
    *ppath++ = DRIVESEP;
    *ppath = '\0';
    dos_gdir(drive+1, ppath);
    if (*ppath == '\0')
    {
        *ppath++ = PATHSEP;
        *ppath = '\0';
    }
}


/*
 *  shel_write: multi-purpose function
 *
 *  performs the following functions:
 *      (1) doex = 5
 *          . selects next video resolution
 *              (a) isover = 0
 *                  . indicates ST/TT-style video
 *                      isgem = 2 + value used by Getrez()/Setscreen()
 *              (b) isover = 1
 *                  . indicates Falcon-style video)
 *                      isgem = value used by Setscreen() for video mode
 *
 *      (2) doex = 4
 *          . system shutdown management
 *              isgem       ignored
 *              isover = 0  abort shutdown (not possible, ignored)
 *              isover = 1  partial shutdown (currently the same as full)
 *              isover = 2  full shutdown
 *
 *      (3) doex = 1
 *          . set the next application to run after the current one terminates
 *              isover      ignored, should currently always be 1
 *              isgem = 0   run in character mode (TOS/TTP)
 *              isgem = 1   run in graphic mode (APP/PRG)
 *
 *      (4) doex = 0
 *          . run no application after the current one terminates, i.e.
 *            just exit to desktop
 */
/*
 *  shel_write(8), MiNT mode: the environment that programs get from the AES.
 *    0: returns its size
 *    1: "NAME=value" sets a variable, "NAME=" removes it
 *    2: copies up to len bytes of it, returns how many did not fit
 */
#define ENV_SIZE    1024

static char sh_deskname[MAXPATHLEN] = DISK_DESKTOP;

static WORD env_len(const char *env)
{
    const char *p;

    for (p = env; *p; p += strlen(p) + 1)
        ;

    return p + 1 - env;
}


/*
 * The environment in a piece of memory of its own: shel_envrn() gives programs a pointer into it,
 * so they must be able to read it when memory is protected.  Now it can also be changed.
 */
#define MX_READABLE 0x40                /* MiNT: others may read it */
static char *newenv;

BOOL sh_ownenv(void)
{
    WORD size = env_len(ad_envrn);

    if (newenv)
        return TRUE;
    if (size > ENV_SIZE)
        return FALSE;
    newenv = gl_mint ? (char *)Mxalloc((LONG)ENV_SIZE, MX_PREFTTRAM | MX_READABLE) : dos_alloc_anyram((LONG)ENV_SIZE);
    if ((LONG)newenv <= 0)
        newenv = NULL;
    if (!newenv)
        return FALSE;
    memcpy(newenv, ad_envrn, size);
    ad_envrn = newenv;

    return TRUE;
}


static WORD sh_aesenv(WORD what, WORD len, char *buf)
{
    char *p, *next;
    WORD size = env_len(ad_envrn), n, m;

    switch(what)
    {
    case 0:
        return size;
    case 1:
        for (n = 0; buf[n] && (buf[n] != '='); n++)
            ;
        if (!n || !buf[n] || !sh_ownenv())
            return 0;
        for (p = newenv; *p; p = next)
        {
            next = p + strlen(p) + 1;
            if (strncmp(p, buf, n + 1) == 0)
            {
                m = next - p;
                memmove(p, next, newenv + size - next);
                size -= m;
                next = p;
            }
        }
        if (!buf[n+1])
            return 1;
        m = strlen(buf) + 1;
        if (size + m > ENV_SIZE)
            return 0;
        strcpy(newenv + size - 1, buf);
        newenv[size - 1 + m] = '\0';
        return 1;
    case 2:
        n = min(size, len);
        if (n > 0)
            memcpy(buf, ad_envrn, n);
        return size - max(n, 0);
    }

    return 0;
}


/*
 *  GEM.CNF, in the root of the boot drive, as MultiTOS has it:
 *      setenv NAME=value       for the programs started from now on
 *      run PROGRAM arguments   started before the desktop
 *      shell PROGRAM           instead of our desktop
 *  Other lines, and those that begin with '#', are left alone.
 */
#define CNF_SIZE    2048
#define CNF_RUNS    8

static char *cnf_run[CNF_RUNS];

static char *cnf_word(char *p, const char *word)
{
    while (*word)
        if (toupper(*p++) != toupper(*word++))
            return NULL;
    if ((*p != ' ') && (*p != '\t'))
        return NULL;
    while ((*p == ' ') || (*p == '\t'))
        p++;

    return *p ? p : NULL;
}


void sh_cnf(void)
{
    static char buf[CNF_SIZE];
    char *p, *q, *next, name[LEN_ROOT + 10];
    WORD fd, n = 0;
    LONG len;

    if (!gl_mint)
        return;
    sh_root(name, "\\GEM.CNF");
    fd = (WORD)dos_open(name, 0);
    if (fd < 0)
        return;
    len = dos_read(fd, CNF_SIZE - 1, buf);
    dos_close(fd);
    if (len <= 0)
        return;
    buf[len] = '\0';

    for (p = buf; *p; p = next)
    {
        for (next = p; *next && (*next != '\r') && (*next != '\n'); next++)
            ;
        for (q = next; (q > p) && ((q[-1] == ' ') || (q[-1] == '\t')); q--)
            ;
        if (*next)
            next++;
        *q = '\0';
        while ((*p == ' ') || (*p == '\t'))
            p++;
        if ((q = cnf_word(p, "setenv")) != NULL)
        {
            /* "NAME value" is allowed too */
            for (p = q; *p && (*p != '=') && (*p != ' ') && (*p != '\t'); p++)
                ;
            if (*p)
                *p = '=';
            sh_aesenv(1, 0, q);
        }
        else if ((q = cnf_word(p, "run")) != NULL)
        {
            if (n < CNF_RUNS)
                cnf_run[n++] = q;
        }
        else if ((q = cnf_word(p, "shell")) != NULL)
            strlcpy(sh_deskname, q, sizeof(sh_deskname));
    }
}


/* the programs of the "run" lines, after the accessories */
void sh_cnfrun(void)
{
    char tail[CMDTAILSIZE], *p;
    WORD i, n;

    for (i = 0; (i < CNF_RUNS) && cnf_run[i]; i++)
    {
        for (p = cnf_run[i]; *p && (*p != ' ') && (*p != '\t'); p++)
            ;
        if (*p)
            *p++ = '\0';
        while ((*p == ' ') || (*p == '\t'))
            p++;
        n = min((WORD)strlen(p), CMDTAILSIZE - 3);
        bzero(tail, sizeof(tail));
        tail[0] = n;
        memcpy(tail + 1, p, n);
        sh_write(1, 1, 0, cnf_run[i], tail);
    }
}


/*
 *  shel_write(1, graphic, 1): the arguments also as ARGV in the environment,
 *  so that they can be longer than 125 characters (then ptail[0] is 0xff)
 */
static WORD sh_argv(char *path, const char *ptail, const char *dir, BOOL isacc)
{
    char tail[CMDTAILSIZE], *env, *p;
    const char *s = ptail + 1;
    WORD len = ((UBYTE)ptail[0] == 0xff) ? strlen(s) : (UBYTE)ptail[0];
    WORD size = env_len(ad_envrn), ret, i;

    env = dos_alloc_anyram(size + strlen(path) + len + 12);
    if (!env)
        return 0;

    /* what was there, without an old ARGV, which is always the last one */
    p = env;
    for (i = 0; ad_envrn[i] && (strncmp(ad_envrn + i, "ARGV=", 5) != 0); i += strlen(ad_envrn + i) + 1)
    {
        strcpy(p, ad_envrn + i);
        p += strlen(p) + 1;
    }
    strcpy(p, "ARGV=");
    p += 6;
    strcpy(p, path);
    p += strlen(path) + 1;
    for (i = 0; i < len; )
    {
        while ((i < len) && (s[i] == ' '))
            i++;
        if ((i >= len) || !s[i])
            break;
        while ((i < len) && s[i] && (s[i] != ' '))
            *p++ = s[i++];
        *p++ = '\0';
    }
    *p = '\0';

    bzero(tail, sizeof(tail));
    tail[0] = 127;                      /* "look for ARGV" */
    memcpy(tail + 1, s, min(len, CMDTAILSIZE - 2));
    ret = mint_launch(path, sh_name(path), tail, env, dir, isacc);
    dos_free(env);                      /* the program has its own copy */

    return ret;
}


/*
 *  shel_write() in MiNT mode: the AES 4.0 (MultiTOS) modes
 *
 *  Returns -1 for a call that keeps the meaning it has without MiNT
 *  (see sh_write() below), otherwise the result of the call.
 *
 *      doex = 0 or 1, with a program name: start the program now, as
 *          its own MiNT process (Pexec(100)), concurrently with the
 *          caller; return its AES id, or 0 on error.  Mode 0 decides
 *          from the extension (environment variables GEMEXT, TOSEXT,
 *          ACCEXT, or MultiTOS's defaults); mode 1 from isgem.  The
 *          program's current directory is its own directory.  A TOS
 *          program is started through the TOSRUN program if that
 *          variable is set; otherwise it is run as without MiNT, after
 *          the caller (the desktop) exits.  The caller gets CH_EXIT
 *          when the program terminates.
 *          Extended mode (high byte of doex): pcmd points to LONGs:
 *          [0] name, [3] directory (bit 10), [4] environment (bit 11);
 *          Psetlimit and Prenice values (bits 8, 9) are ignored.
 *          isover (AES 4.0: build ARGV) is ignored: the command tail is
 *          passed as it is.
 *      doex = 3: load an accessory
 *      doex = 7: send the 16-byte message at pcmd to every process
 *          except the screen manager and the caller
 *      doex = 8: AES environment - not yet (returns 0)
 *      doex = 9: isgem bit 0 set: the caller understands AP_TERM
 *      doex = 10: message to the AES: AP_TFAIL (see shutdown below)
 *      doex = 4, 5: shutdown, resolution change: see sd_start() below
 */
#define DEF_GEMEXT  "PRG,APP,GTP"       /* MultiTOS's defaults */
#define DEF_TOSEXT  "TOS,TTP"
#define DEF_ACCEXT  "ACC"

/* TRUE if the extension of 'name' is in the comma-separated 'list' */
static BOOL sh_extin(const char *name, const char *list)
{
    const char *ext = NULL, *p;
    WORD n;

    for (p = name; *p; p++)
    {
        if (*p == '.')
            ext = p + 1;
        else if ((*p == PATHSEP) || (*p == DRIVESEP))
            ext = NULL;
    }
    if (!ext || !*ext)
        return FALSE;

    n = strlen(ext);
    for (p = list; *p; )
    {
        const char *q = p;
        WORD i;

        while (*q && (*q != ','))
            q++;
        if (q - p == n)
        {
            for (i = 0; i < n; i++)
                if (toupper(p[i]) != toupper(ext[i]))
                    break;
            if (i == n)
                return TRUE;
        }
        p = *q ? q + 1 : q;
    }

    return FALSE;
}

static const char *sh_envlist(const char *var, const char *def)
{
    char *p;

    sh_envrn(&p, var);
    return (p && *p) ? p : def;
}

/*
 *  MiNT mode: shutdown and resolution change (shel_write(4) and (5)),
 *  as in the AES 4.0 documentation:
 *
 *  - every application other than the caller must have said that it
 *    understands AP_TERM (shel_write(9)), or the call returns 0 and
 *    nothing happens;
 *  - the applications get AP_TERM (word 5: AP_TERM, or AP_RESCHG for a
 *    resolution change), the accessories AC_CLOSE (and AP_TERM after it
 *    for a complete shutdown or a resolution change); the call returns 1;
 *  - when they have all terminated (or called appl_exit()), the caller
 *    gets SHUT_COMPLETED or RESCH_COMPLETED with word 3 = 1, and the
 *    shutdown or resolution change happens when the desktop exits, as
 *    without MiNT;
 *  - if one sends AP_TFAIL (shel_write(10)), or they have not all gone
 *    after SD_TIMEOUT, the caller gets word 3 = 0, word 4 = the AES id
 *    of the one that failed, word 5 = its error code, and nothing
 *    changes; shel_write(4, 0) by the caller aborts.
 *
 *  The accessories are not waited for: they stay until the AES ends.
 *
 *  Ours: a complete shutdown with isover = 2, as our desktop and the launcher
 *  ask for it, is not refused because of a program that does not know AP_TERM.
 *  That one gets it all the same, and WM_CLOSED for each of its windows, so it
 *  can ask about what has not been saved.  STREX's REXXD would never end: it is
 *  ended when all others have gone, who may still want to tell it so.
 */
#define SD_MAX      40                  /* applications told to terminate */
#define SD_TIMEOUT  (20*200L)           /* in 200 Hz ticks: 20 s */

static struct {
    WORD    mode;                       /* 0, SHW_SHUTDOWN or SHW_RESCHNG */
    AESPD   *init;                      /* the caller */
    WORD    isgem, isover;              /* the call's parameters */
    BOOL    shell;                      /* the desktop (process 0) was told */
    WORD    n;
    WORD    pid[SD_MAX];                /* MiNT pids of the applications told */
    AESPD   *pd[SD_MAX];
    LONG    deadline;
} sd;

static LONG sd_ticks(void)              /* we run in supervisor mode */
{
    return *(volatile LONG *)0x4baL;    /* _hz_200 */
}

/* the AESPDs that are "applications" for AP_TERM: the desktop and the pool */
static BOOL sd_isapp(AESPD *p)
{
    if (!(p->p_flags & AP_OPEN) || (p->p_flags & AP_ACC))
        return FALSE;
    return (p->p_pid == 0) || ((p->p_pid >= gl_poolfirst) && (p->p_mintpid >= 0));
}

static BOOL sd_isdaemon(AESPD *p)
{
    return strncmp(p->p_name, "REXXD   ", AP_NAMELEN) == 0;
}

/* as if the user had closed all its windows */
static void sd_close(AESPD *p)
{
    WORD i, msg[8];
#if CONF_WITH_WORKSPACES
    WSPACE *mine = ws;

    if (p->p_ws)
        ws_use(p->p_ws);
#endif

    for (i = 1; i < gl_nwin; i++)
    {
        if (!(gl_win[i].w_flags & VF_ISOPEN) || (gl_win[i].w_owner != p))
            continue;
        bzero(msg, sizeof(msg));
        msg[0] = WM_CLOSED;
        msg[1] = rlr->p_pid;
        msg[3] = i;
        aq_post(p, msg);
    }
#if CONF_WITH_WORKSPACES
    ws_use(mine);
#endif
}

static void sd_finish(BOOL ok, WORD apid, WORD err)
{
    WORD msg[8];
    AESPD *p = sd.init;

    bzero(msg, sizeof(msg));
    msg[0] = (sd.mode == SHW_SHUTDOWN) ? SHUT_COMPLETED : RESCH_COMPLETED;
    msg[3] = ok ? 1 : 0;
    msg[4] = apid;
    msg[5] = err;

    if (ok)
    {
        if (sd.mode == SHW_RESCHNG)
        {
            gl_changerez = 1 + sd.isover;
            gl_nextrez = sd.isgem;
            D.s_cmd[0] = '\0';
            ad_stail[0] = '\0';
        }
#if CONF_WITH_SHUTDOWN
        else if (can_shutdown())    /* else the programs have gone, nothing more */
        {
            sh.sh_doexec = SHW_SHUTDOWN;
            sh.sh_nextapp = NORMAL_APP;
            sh.sh_isgem = FALSE;
        }
#endif
    }
    sd.mode = 0;

    if ((p->p_pid < gl_poolfirst) || (p->p_mintpid >= 0))
        aq_post(p, msg);
}

static WORD sd_start(WORD mode, WORD isgem, WORD isover)
{
    WORD i, reason;
    AESPD *p;
    BOOL full, all = (mode == SHW_SHUTDOWN) && (isgem == 2) && (isover == 2);

    if (mode == SHW_SHUTDOWN)
    {
        if (isgem == 0)                 /* abort, by the caller only */
        {
            if (sd.mode && (sd.init == rlr))
            {
                sd.mode = 0;
                return 1;
            }
            return 0;
        }
    }
    if (sd.mode)
        return 0;                       /* one at a time */

    /* everybody must understand AP_TERM */
    for (i = 0; i < totpds; i++)
    {
        p = pd_index(i);
        if (!all && (p != rlr) && sd_isapp(p) && !(p->p_flags & AP_APTERM))
            return 0;
    }

    sd.mode = mode;
    sd.init = rlr;
    sd.isgem = isgem;
    sd.isover = isover;
    sd.shell = FALSE;
    sd.n = 0;
    sd.deadline = sd_ticks() + SD_TIMEOUT;

    reason = (mode == SHW_RESCHNG) ? AP_RESCHG : AP_TERM;
    for (i = 0; i < totpds; i++)
    {
        p = pd_index(i);
        if ((p == rlr) || !sd_isapp(p))
            continue;
        if (p->p_pid == 0)
            sd.shell = TRUE;
        else if (sd.n < SD_MAX)
        {
            sd.pid[sd.n] = p->p_mintpid;
            sd.pd[sd.n++] = p;
        }
        aq_term(p, reason);
        if (all && !(p->p_flags & AP_APTERM))
            sd_close(p);
    }

    full = (mode == SHW_RESCHNG) || (isgem == 2);
    mn_acclose(full, reason);

    return 1;
}

/*
 *  check whether the applications told to terminate have gone; called
 *  from the dispatcher (dispatching off) and from sh_main().  Returns
 *  TRUE if it sent anything.
 */
BOOL sh_sdcheck(void)
{
    WORD i, left = -1, daemon = -1;

    if (!sd.mode)
        return FALSE;

    if (sd.shell && (pd_index(0)->p_flags & AP_OPEN))
        left = 0;
    for (i = 0; i < sd.n; i++)
        if ((sd.pd[i]->p_mintpid == sd.pid[i]) && mint_alive(sd.pid[i]))
        {
            if (sd_isdaemon(sd.pd[i]))
                daemon = i;
            else
                left = sd.pd[i]->p_pid;
        }
    if ((left < 0) && (daemon >= 0))
    {
        if (sd.mode == SHW_SHUTDOWN)
            mint_term(sd.pid[daemon]);
        left = sd.pd[daemon]->p_pid;
    }

    if ((left >= 0) && (sd_ticks() - sd.deadline < 0))
        return FALSE;                   /* not yet */

    sd_finish(left < 0, (left < 0) ? 0 : left, (left < 0) ? 0 : -1);
    return TRUE;
}

static WORD sh_mint_write(WORD doex, WORD isgem, WORD isover, const char *pcmd, const char *ptail)
{
    const char *name = pcmd, *env = ad_envrn, *dir = NULL;
    char path[MAXPATHLEN], dirbuf[MAXPATHLEN], tail[CMDTAILSIZE];
    char *tosrun, *p;
    WORD mode = doex & 0xff, n, i;
    WORD *msg;
    BOOL isacc = FALSE;
    LONG limit = 0;
    WORD nice = 0;

    if (doex & SHW_XMODES)
    {
        const LONG *x = (const LONG *)pcmd;

        if (doex & SHW_XLIMIT)
            limit = x[1];
        if (doex & SHW_XNICE)
            nice = (WORD)x[2];

        name = (const char *)x[0];
        if (doex & SHW_XDIR)
            dir = (const char *)x[3];
        if (doex & SHW_XENV)
            env = (const char *)x[4];
    }

    switch(mode) {
    case SHW_NOEXEC:
        if (!name || !*name)
            return -1;                  /* exit to desktop, as without MiNT */
        if (sh_extin(name, sh_envlist("GEMEXT=", DEF_GEMEXT)))
            isgem = TRUE;
        else if (sh_extin(name, sh_envlist("TOSEXT=", DEF_TOSEXT)))
            isgem = FALSE;
        else if (sh_extin(name, sh_envlist("ACCEXT=", DEF_ACCEXT)))
            isgem = isacc = TRUE;
        else
            return 0;                   /* unknown */
        FALLTHROUGH;
    case SHW_EXECACC:
    case SHW_EXEC:
        if (!name || !*name)
            return 0;
        if (mode == SHW_EXECACC)
            isgem = isacc = TRUE;
        if (strcmp(name, DEF_CONSOLE) == 0)
            return -1;                  /* EmuCON: as without MiNT */
        tosrun = NULL;
        if (!isgem)
        {
            sh_envrn(&tosrun, "TOSRUN=");
            if (!tosrun || !*tosrun)    /* no TOS handler: */
                return (rlr->p_pid < gl_poolfirst) ? -1 : 0;   /* run after the desktop */
        }

        /* find the program (the shel_find() search) */
        if (strlen(name) >= MAXPATHLEN)
            return 0;
        strcpy(path, name);
        if (!sh_find(path))
            return 0;

        /* its default directory: its own, unless given */
        if (!dir)
        {
            strcpy(dirbuf, path);
            p = sh_name(dirbuf);
            if ((p > dirbuf) && (p[-1] == PATHSEP))
                p[(p - 1 > dirbuf && p[-2] != DRIVESEP) ? -1 : 0] = '\0';
            dir = dirbuf;
        }

        if (tosrun)
        {
            /* TOSRUN program, with the TOS program's name before its tail */
            n = strlen(path);
            if (n > CMDTAILSIZE - 3)
                return 0;
            strcpy(tail + 1, path);
            if (ptail && ptail[0])
            {
                i = (UBYTE)ptail[0];
                if ((i > 125) || (n + 1 + i > CMDTAILSIZE - 3))
                    i = CMDTAILSIZE - 3 - n - 1;
                tail[1 + n] = ' ';
                memcpy(tail + 2 + n, ptail + 1, i);
                n += 1 + i;
            }
            tail[0] = (char)n;
            tail[1 + n] = '\0';
            mint_limits(limit, nice);
            return mint_launch(tosrun, sh_name(path), tail, env, dir, FALSE);
        }

        mint_limits(limit, nice);
        if (isover && ptail && ptail[0] && !(doex & SHW_XENV))
            return sh_argv(path, ptail, dir, isacc);
        if (ptail && ((UBYTE)ptail[0] > ((doex & SHW_XENV) ? 127 : 126)))  /* 127: ARGV, in the caller's environment */
            return 0;
        return mint_launch(path, sh_name(path), ptail ? ptail : "", env, dir, isacc);

    case SHW_AESENV:
        return sh_aesenv(isgem, isover, (char *)pcmd);

    case SHW_BROADCAST:
        return sh_tellall((WORD *)pcmd, rlr);

    case SHW_NEWMSG:
        rlr->p_flags &= ~(AP_APTERM|AP_LONGN|AP_SHOWN);
        if (isgem & NM_APTERM)
            rlr->p_flags |= AP_APTERM;
        if (isgem & NM_LONGNAME)
            rlr->p_flags |= AP_LONGN;
#if CONF_WITH_WORKSPACES
        if (isgem & NM_SHOWN)
        {
            rlr->p_flags |= AP_SHOWN;
            return 2;
        }
#endif
        return 1;

    case SHW_AESMSG:
        msg = (WORD *)pcmd;
        if (sd.mode && msg && (msg[0] == AP_TFAIL))
            sd_finish(FALSE, rlr->p_pid, msg[1]);
        return 1;

#if CONF_WITH_WORKSPACES
    case SHW_WORKSPACE:
        return ws_write(isgem, isover, pcmd, ptail);
#endif

    case SHW_SHUTDOWN:
    case SHW_RESCHNG:
        return sd_start(mode, isgem, isover);
    }

    return -1;
}


WORD sh_write(WORD doex, WORD isgem, WORD isover, const char *pcmd, const char *ptail)
{
    SHELL *psh = &sh;

    if (gl_mint)
    {
        WORD ret = sh_mint_write(doex, isgem, isover, pcmd, ptail);
        if (ret >= 0)
            return ret;
    }

    switch(doex) {
    case SHW_NOEXEC:    /* exit to desktop */
        strcpy(D.s_cmd, DEF_DESKTOP);
        psh->sh_doexec = doex;
        psh->sh_nextapp = DESKTOP_APP;
        psh->sh_isgem = TRUE;
        break;
    case SHW_EXEC:      /* run another program */
        strcpy(D.s_cmd, pcmd);
        memcpy(ad_stail, ptail, CMDTAILSIZE);
        psh->sh_doexec = doex;
        psh->sh_nextapp = (strcmp(pcmd, DEF_CONSOLE) == 0) ? CONSOLE_APP : NORMAL_APP;
        psh->sh_isgem = (isgem != FALSE);
        if (psh->sh_nextapp == NORMAL_APP)
            sh_curdrvdir(sh_apdir);     /* save app's current directory */
        break;
#if CONF_WITH_SHUTDOWN
    case SHW_SHUTDOWN:  /* shutdown system */
        if (can_shutdown())
        {
            psh->sh_doexec = doex;
            psh->sh_nextapp = NORMAL_APP;   /* irrelevant, I think */
            psh->sh_isgem = FALSE;
        }
        break;
#endif
    case SHW_RESCHNG:   /* change resolution */
        gl_changerez = 1 + isover;
        gl_nextrez = isgem;
        D.s_cmd[0] = '\0';
        ad_stail[0] = '\0';
        break;
    }

    return TRUE;
}


/*
 *  Used by the DESKTOP to recall up to SIZE_SHELBUF bytes worth of previously
 *  'put' desktop-context information.
 */
WORD sh_get(void *pbuffer, WORD len)
{
    /* AES 4.0: a length of -1 inquires the size of the shell buffer */
    if (len < 0)
        return (WORD)SIZE_SHELBUF;

    if (len > SIZE_SHELBUF)         /* never copy more than we have */
        len = SIZE_SHELBUF;
    memcpy(pbuffer, D.g_shelbuf, len);

    return len;                     /* AES 4.0: size of the data returned */
}


/*
 *  Used by the DESKTOP to save up to SIZE_SHELBUF bytes worth of desktop-
 *  context information.
 */
void sh_put(const void *pdata, WORD len)
{
    if (len < 0)
        return;
    if (len > SIZE_SHELBUF)         /* never overrun the shell buffer */
        len = SIZE_SHELBUF;
    memcpy(D.g_shelbuf, pdata, len);
}


/*
 *  Convert the screen to graphics-mode in preparation for the
 *  running of a GEM-based graphic application.
 */
void sh_tographic(void)
{
    /*
     * retake vectors that may have been stepped on by the character
     * application, including the critical error handler and the
     * AES trap
     */
    disable_interrupts();
    retake();
    enable_interrupts();

    gsx_graphic(TRUE);      /* convert to graphic */
    gsx_sclip(&gl_rscreen); /* set initial clip rectangle */
    gsx_malloc();           /* allocate screen space */
    ratinit();              /* start up the mouse */
    set_mouse_to_hourglass();/* put mouse to hourglass */
}


/*
 *  Convert the screen and system back to alpha-mode in preparation for
 *  the running of a DOS-based character application.
 */
static void sh_toalpha(void)
{
    set_mouse_to_arrow();   /* put mouse to arrow */

    /*
     * give back the error handler since ours is graphic
     */
    disable_interrupts();
    giveerr();
    enable_interrupts();

    ratexit();              /* turn off the mouse */
    gsx_mfree();            /* return screen space */
    gsx_graphic(FALSE);     /* close workstation */
}


/*
 * draw (part of) the desktop tree
 *
 * if 'clear' is TRUE, update the ROOT object to clear the screen,
 * and just draw the ROOT; otherwise, draw the entire tree.
 */
static void sh_draw(const char *lcmd, BOOL clear)
{
    OBJECT *tree;

    tree = ws_rsctree(DESKTOP);
    gsx_sclip(&gl_rscreen);

    if (clear)
    {
        LONG specsave = tree[ROOT].ob_spec;
        tree[ROOT].ob_spec = CLEAR_SCREEN;  /* white desktop screen */
        ob_draw(tree, ROOT, 0);
        tree[ROOT].ob_spec = specsave;
    }
    else
    {
        TEDINFO *ted = (TEDINFO *)tree[DTNAME].ob_spec;
        ted->te_ptext = (char *)lcmd;       /* text string displayed in menu bar */
        ob_draw(tree, ROOT, MAX_DEPTH);
    }
}


static void sh_show(const char *lcmd)
{
    if (!gl_shgem)
        return;
    if (gl_mint && mint_poolcount())    /* others have windows there */
        return;

    sh_draw(lcmd, FALSE);
}


/*
 *  Return a pointer to the start of the filename in a path
 *  (assumed to be the last component of the path)
 */
char *sh_name(char *ppath)
{
    char *pname = ppath;

    /*
     * note: filename_start() assumes that there is a filename separator
     * within the path, so we handle a path like X:AAAAAAAA.BBB before
     * calling the general function
     */
    if (extract_drive_number(pname) >= 0)   /* valid prefix exists */
        pname += 2;

    return filename_start(pname);
}


/*
 *  Search for a particular string in the DOS environment and return a
 *  value in the pointer pointed to by the first argument.  If the string
 *  is found, the value is a pointer to the first character after the
 *  string; otherwise it is a NULL pointer.
 */
void sh_envrn(char **ppath, const char *psrch)
{
    char *p;
    WORD len;

    len = strlen(psrch);
    *ppath = NULL;

    /*
     * scan environment string until double nul
     */
    for (p = ad_envrn; *p; )
    {
        if (strncmp(p, psrch, len) == 0)
        {
            *ppath = p + len;
            break;
        }
        while(*p++) /* skip to end of current env variable */
            ;
    }
}


/*
 *  Where our own files are: SPRINTDIR says it when SpriNT is not in the root of a
 *  drive.  name starts with a \ ; out needs LEN_ROOT bytes more than it.
 */
void sh_root(char *out, const char *name)
{
    char *p;

    sh_envrn(&p, "SPRINTDIR=");
    if (p && (strlen(p) < LEN_ROOT))
        strcpy(out, p);
    else
    {
        out[0] = 'A' + dos_gdrv();
        out[1] = DRIVESEP;
        out[2] = '\0';
    }
    strcat(out, name);
}


/*
 *  Search next style routine to pick up each path in the PATH= portion
 *  of the DOS environment.  It returns a pointer to the start of the
 *  following path until there are no more paths to find.
 */
static char *sh_path(char *src, char *dest, char *pname)
{
    char last = 0;
    char *p;

    if (!src)           /* precautionary */
        return NULL;

    /* check for end of PATH= env var */
    if (!*src)
        return NULL;

    /* copy over path */
    for (p = src; *p; )
    {
        if ((*p == ';') || (*p == ','))
            break;
        last = *p;
        *dest++ = *p++;
    }

    /* see if extra path separator is needed */
    if ((last != PATHSEP) && (last != DRIVESEP))
        *dest++ = PATHSEP;

    /* append file name */
    strcpy(dest, pname);

    /* point past terminating separator or nul */
    return p + 1;
}


/*
 *  Is there such a file?  Under MiNT it can have a long name, which
 *  Fsfirst() does not find.
 */
static BOOL file_there(char *path)
{
    LONG attr;

    if (!gl_mint)
        return dos_sfirst(path, FA_RO | FA_HIDDEN | FA_SYSTEM) == 0;

    attr = dos_chmod(path, F_GETMOD, 0);

    return (attr >= 0) && !(attr & (FA_SUBDIR | FA_VOL));
}


/*
 *  Routine to verify that a file is present.  Note that this routine
 *  tolerates the presence of wildcards in the filespec.
 *
 *  The directory search order is the same as that in TOS2/TOS3/TOS4, as
 *  deduced from tests on those systems:
 *      (1) isolate the filename portion of pspec, and search for it in the
 *          application directory; if found, return the fully-qualified
 *          name, else continue.
 *      (2) search for pspec in the current directory; if found, return
 *          with pspec unchanged, else continue.
 *      (3) search for pspec in the root directory of the current drive;
 *          if found, return pspec with '\' prefixed, else continue.
 *      (4) search for pspec in each path of the AES path string; if found,
 *          return the fully-qualified name.
 *      (5) if still not found, return with error.
 */
static WORD findfile(char *pspec)
{
    char *path;
    char *pname;

    KDEBUG(("sh_find(): input pspec='%s'\n",pspec));
    pname = sh_name(pspec);                 /* get ptr to name      */

    dos_sdta(&D.g_dta);

    /* (1) search in the application directory */
    if (rlr->p_appdir[0] != '\0')
    {
        strcpy(D.g_work, rlr->p_appdir);
        strcat(D.g_work, pname);
        if (file_there(D.g_work))   /* found */
        {
            strcpy(pspec, D.g_work);
            KDEBUG(("sh_find(1): returning pspec='%s'\n",pspec));
            return 1;
        }
    }

    /* (2) search in the current directory */
    strcpy(D.g_work, pspec);
    if (file_there(D.g_work))   /* found */
    {
        KDEBUG(("sh_find(2): returning pspec='%s'\n",pspec));
        return 1;
    }

    /* (3) search in the root directory of the current drive */
    D.g_work[0] = PATHSEP;
    strcpy(D.g_work+1, pname);
    if (file_there(D.g_work))   /* found */
    {
        strcpy(pspec, D.g_work);
        KDEBUG(("sh_find(3): returning pspec='%s'\n",pspec));
        return 1;
    }

    /* (4) search in the AES path */
    sh_envrn(&path, PATH_ENV);      /* find PATH= in the command tail */
    if (!path)
    {
        KDEBUG(("sh_find(): no AES path, '%s' not found\n",pspec));
        return 0;
    }
    if (!*path)                     /* skip nul after PATH= */
        path++;

    while(1)
    {
        path = sh_path(path, D.g_work, pname);
        if (!path)                  /* end of PATH= */
            break;
        if (file_there(D.g_work))   /* found */
        {
            strcpy(pspec, D.g_work);
            KDEBUG(("sh_find(4): returning pspec='%s'\n",pspec));
            return 1;
        }
    }

    KDEBUG(("sh_find(): '%s' not found\n",pspec));
    return 0;
}

WORD sh_find(char *pspec)
{
    DTA *save_dta;
    WORD ret;

    save_dta = dos_gdta();      /* save, findfile() modifies it */
    ret = findfile(pspec);      /* do the actual shel_find() */
    dos_sdta(save_dta);         /* restore */

    return ret;
}


#if CONF_WITH_PCGEM
/*
 *  Read the default application to invoke.
 */
void sh_rdef(char *lpcmd, char *lpdir)
{
    SHELL *psh = &sh;

    strcpy(lpcmd, psh->sh_desk);
    strcpy(lpdir, psh->sh_cdir);
}
#endif


/*
 *  Write the default application to invoke
 */
void sh_wdef(const char *lpcmd, const char *lpdir)
{
    SHELL *psh = &sh;

    strcpy(psh->sh_desk, lpcmd);
    strcpy(psh->sh_cdir, lpdir);
}


static void sh_chgrf(SHELL *psh)
{
    if (psh->sh_isgem != gl_shgem)
    {
        gl_shgem = psh->sh_isgem;
        if (gl_shgem)
            sh_tographic();
        else
            sh_toalpha();
    }
}


static void set_drvdir(char *path)
{
    WORD drive;

    drive = extract_drive_number(path);
    if (drive >= 0)         /* set default drive (if specified) */
        dos_sdrv(drive);
    dos_chdir(path);        /* and default directory */
}


static void sh_chdef(SHELL *psh)
{
    int n;

    switch(psh->sh_nextapp) {
    case NORMAL_APP:
        set_drvdir(sh_apdir);
        break;
    case CONSOLE_APP:
#if WITH_CLI
        set_drvdir(psh->sh_cdir);   /* set by EmuDesk via shel_wdef() */
#endif
        break;
    case AUTORUN_APP:
    case DESKTOP_APP:
        set_drvdir(psh->sh_cdir);
        /*
         * if not the default desktop, build a fully-qualified name
         */
        n = 0;
        if (psh->sh_nextapp == AUTORUN_APP)
        {
            strcpy(D.s_cmd, psh->sh_cdir);
            n = strlen(D.s_cmd);
            if (n)
                D.s_cmd[n++] = PATHSEP;
        }
        strcpy(D.s_cmd+n, psh->sh_desk);
        break;
    }
}


LONG aes_run_rom_program(PRG_ENTRY *entry)
{
    PD *pd;     /* this is the BDOS PD structure, not the AESPD */

    /* Create a basepage with the standard Pexec() */
    pd = (PD *) Pexec(PE_BASEPAGEFLAGS, (char*)PF_STANDARD, "", NULL);
    pd->p_tbase = (UBYTE *) entry;

    /* Run the program with dos_exec() for AES reentrancy issues */
    return dos_exec(PE_GOTHENFREE, NULL, (const char *)pd, NULL);
}


static void set_default_desktop(SHELL *psh)
{
    psh->sh_nextapp = DESKTOP_APP;
    psh->sh_isgem = TRUE;
    strcpy(psh->sh_desk, DEF_DESKTOP);
    strcpy(psh->sh_cdir, D.s_cdir);
}


char sh_desktop[MAXPATHLEN+20] = DISK_DESKTOP;

#if !WITH_DESK
/*
 * Run the desktop from disk (EMUDESK.PRG) instead of from ROM.
 *
 * Used when the AES is built without the desktop (WITH_DESK=0).  The
 * desktop is then an ordinary GEM program: it is found with the normal
 * shel_find() search (application directory, current directory, root
 * of the current drive, then the AES PATH) and started with Pexec(),
 * so it only reaches the AES through trap #2.
 */
static WORD sh_run_disk_desktop(SHELL *psh)
{
    char tail[2], *p;
    LONG ret;

    while (1)
    {
        strcpy(D.s_cmd, sh_deskname);
        if (sh_find(D.s_cmd))
        {
            /* for the desktops of other workspaces, from wherever they are opened */
            p = sh_desktop;
            if ((D.s_cmd[1] != ':') && (strlen(D.s_cmd) < 20))
            {
                *p++ = 'A' + dos_gdrv();
                *p++ = ':';
                if (D.s_cmd[0] != '\\')
                {
                    dos_gdir(0, p);
                    p += strlen(p);
                    *p++ = '\\';
                }
            }
            strcpy(p, D.s_cmd);
            break;
        }

        if (strcmp(sh_deskname, DISK_DESKTOP) != 0)     /* "shell" in GEM.CNF */
        {
            strcpy(sh_deskname, DISK_DESKTOP);
            continue;
        }
        KDEBUG(("sh_run_disk_desktop(): %s not found\n", DISK_DESKTOP));
#if WITH_CLI
        if (fm_alert(1, (char *)_("[3][The desktop (EMUDESK.PRG)|could not be found.][Retry|Console]")) == 2)
        {
            psh->sh_nextapp = CONSOLE_APP;
            psh->sh_isgem = FALSE;
            return 0;
        }
#else
        fm_alert(1, (char *)_("[3][The desktop (EMUDESK.PRG)|could not be found.][Retry]"));
#endif
    }

    sh_show("");            /* like TOS, we don't display a name */
    p_nameit(rlr, sh_name(D.s_cmd));
    p_setappdir(rlr, D.s_cmd);

    tail[0] = tail[1] = 0;  /* empty command tail */
    ret = dos_exec(PE_LOADGO, D.s_cmd, tail, ad_envrn);
    if (ret)
    {
        KDEBUG(("sh_run_disk_desktop(): desktop terminated abnormally (%ld)\n", ret));
        wm_new();           /* run wind_new() to clean up */
    }

    if (wind_spb.sy_owner == rlr)   /* if it still owns the screen */
        unsync(&wind_spb);          /*   then take it off */

    return (ret < 0) ? ret : 0;
}
#endif


/* TRUE while the desktop (the system shell) is the running program */
BOOL gl_shell_running;

static WORD sh_ldapp(SHELL *psh)
{
    char *fname = sh_name(D.s_cmd);     /* filename portion of program */
    LONG ret;

    KDEBUG(("sh_ldapp: Starting %s, sh_nextapp=%d, sh_isgem=%d\n",
            D.s_cmd,psh->sh_nextapp,psh->sh_isgem));

    if (psh->sh_nextapp == DESKTOP_APP)
    {
#if WITH_DESK
        /* Start the ROM desktop: */
        sh_show("");        /* like TOS, we don't display a name */
        p_nameit(rlr, fname);
        p_setappdir(rlr, D.s_cmd);
        gl_shell_running = TRUE;
        if (aes_run_rom_program(deskstart))
        {
            KDEBUG(("sh_ldapp(): ROM desktop terminated abnormally\n"));
            wm_new();           /* run wind_new() to clean up */
        }
        gl_shell_running = FALSE;
        return 0;
#else
        {
            WORD rc;

            gl_shell_running = TRUE;
            rc = sh_run_disk_desktop(psh);
            gl_shell_running = FALSE;
            return rc;
        }
#endif
    }

#if WITH_CLI
    if (psh->sh_nextapp == CONSOLE_APP)
    {
        /* start the EmuCON shell: */
        aes_run_rom_program(coma_start);
        set_default_desktop(psh);
        return 0;
    }
#endif

    /*
     * we are now going to run a normal application, possibly via autorun.
     * if it's being run via autorun, we should *not* invoke sh_find().
     * otherwise we do, and only attempt to run the application if it's found.
     */
    ret = (psh->sh_nextapp == AUTORUN_APP) ? 1 : sh_find(D.s_cmd);
    if (ret)
    {
        /* Run a normal or autorun application: */
        sh_show(fname);
        p_nameit(rlr, fname);
        p_setappdir(rlr, D.s_cmd);
        rlr->p_flags = 0;

        /* by default, run the desktop after a normal application */
        if (psh->sh_nextapp == NORMAL_APP)
        {
            psh->sh_nextapp = DESKTOP_APP;
            psh->sh_isgem = TRUE;
        }

        ret = dos_exec(PE_LOADGO, D.s_cmd, ad_stail, ad_envrn); /* Run the APP */

        /* if the user did an appl_init() without an appl_exit(),
         * do the important parts for him
         */
        if (rlr->p_flags&AP_OPEN)
        {
            KDEBUG(("sh_ldapp: appl_init() without appl_exit()\n"));
            mn_cleanup();
            if (rlr->p_qindex)
                ap_rdwr(MU_MESAG, rlr, rlr->p_qindex, (WORD *)D.g_valstr);
            rlr->p_flags &= ~AP_OPEN;
        }

        /* If the user ran an "autorun" application and quitted it,
         * return now to the default desktop
         */
        if (psh->sh_nextapp == AUTORUN_APP)
        {
            KDEBUG(("sh_ldapp: autorun program returning to ROM desktop\n"));
            set_default_desktop(psh);
        }

        if (wind_spb.sy_owner == rlr)   /* if he still owns screen*/
            unsync(&wind_spb);          /*   then take him off. */

        /*
         * in case the user crashed or left something screwed up,
         * we call wind_new() to do a general cleanup - but only
         * if we were running in graphics mode
         */
        if (gl_shgem)
            wm_new();

        KDEBUG(("sh_ldapp: %s exited with rc=%ld\n",D.s_cmd,ret));

        if (ret < 0)
            return ret;
        else
            return 0;
    }

    set_default_desktop(psh);   /* ensure something valid will run */
    return EFILNF;
}


/* has it ended because the machine shall be switched off? */
BOOL sh_isoff(void)
{
    return (sh.sh_doexec == SHW_SHUTDOWN) && !gl_changerez;
}


void sh_main(BOOL isauto, BOOL isgem)
{
    WORD rc = 0;
    SHELL *psh = &sh;

    psh->sh_doexec = SHW_EXEC;
    psh->sh_nextapp = isauto ? AUTORUN_APP : DESKTOP_APP;
    psh->sh_isgem = isgem;              /* may be character mode if autorun */
    strcpy(sh_apdir, D.s_cdir);         /* initialize sh_apdir  */
    gl_shgem = TRUE;

    /* Set default DESKTOP if no autorun app */
    if (psh->sh_nextapp == DESKTOP_APP)
        set_default_desktop(psh);

    /*
     * Loop until a resolution change or a shutdown
     */
    do
    {
        /*
         * MiNT mode: while a shutdown or resolution change is in
         * progress, wait for its end before starting the desktop again
         */
        if (gl_mint)
        {
            while (sd.mode)
            {
                if (!sh_sdcheck())
                    mint_nap();
            }
            if ((psh->sh_doexec == SHW_SHUTDOWN) || gl_changerez)
                break;
        }

        sh_chdef(psh);
        sh_chgrf(psh);                  /* set alpha/graphics mode */

        /*
         * the windows and the screen are cleared for the next program,
         * except in MiNT mode while other programs (with windows of their
         * own) are running
         */
        if (gl_shgem && !(gl_mint && mint_poolcount()))
        {
            wm_init();                  /* re-init windows, without resetting colours */
            ratinit();
            sh_draw(D.s_cmd, TRUE);     /* clear the screen */
        }

        if (rc && !IS_BIOS_ERROR(rc))   /* display alert for most recent error */
            fm_error(-rc-31);

        rc = sh_ldapp(psh);             /* run the desktop/console/app */

    } while((psh->sh_doexec != SHW_SHUTDOWN) && !gl_changerez);

    if (gl_shgem)                       /* if graphics mode,     */
        sh_toalpha();                   /*  switch back to alpha */
}


/*
 * a message to all programs but 'not' (or NULL), without waiting for any.  Returns 0 if
 * one of them has no room for it
 */
WORD sh_tellall(WORD *msg, AESPD *not)
{
    AESPD *pd;
    WORD i, ret = 1;

    for (i = 0; i < totpds; i++)
    {
        pd = pd_index(i);
        if ((i >= curpid) && (pd->p_mintpid < 0))
            continue;                   /* not running */
        if ((pd == ctl_pd) || (pd == not))
            continue;
        if (!aq_post(pd, msg))
            ret = 0;
    }

    return ret;
}
