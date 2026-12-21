/*
 * gemmint.c - MiNT support for the AES (see doc/mint-aes-plan.txt)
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
 * The MiNT-aware AES: detecting MiNT, the AES lock, and running AES
 * calls from several MiNT processes (phases 1 and 3).
 *
 * MiNT is detected through its cookie, read from the cookie jar through
 * the public interface (the jar pointer at 0x5a0, read with Setexc()).
 * The MiNT calls used are those documented for MultiTOS 1.0 in The Atari
 * Compendium: Psemaphore() (opcode 0x134, MiNT 0.92 and later),
 * Pgetpid() (0x10B), Pgetppid() (0x10C) and Fselect() (0x11D).
 *
 * The bindings below are inline: the shared trap1() helper in
 * util/miscasm.S saves its return address in a static variable and is
 * not re-entrant, which matters once several MiNT processes run AES code.
 */

#include "emutos.h"
#include "struct.h"
#include "aesvars.h"
#include "obdefs.h"
#include "gemlib.h"
#include "biosbind.h"
#include "gemdos.h"
#include "geminit.h"
#include "gempd.h"
#include "gemsuper.h"
#include "gemaplib.h"
#include "gemflag.h"
#include "gemqueue.h"
#include "aesdefs.h"
#include "bdosbind.h"
#include "bdosdefs.h"
#include "intmath.h"
#include "gemdisp.h"
#include "gemasm.h"
#include "gemmint.h"
#include "string.h"

#define COOKIE_MINT     0x4d694e54L     /* 'MiNT' */

#define SEM_CREATE      0
#define SEM_DESTROY     1
#define SEM_LOCK        2
#define SEM_UNLOCK      3

#define AES_SEMAPHORE   0x45414553L     /* 'EAES': EmuTOS AES lock */

#define SLEEP_MS        10              /* poll interval of a waiting process */

UWORD gl_mint;                  /* MiNT version, or 0 */
WORD  gl_poolfirst;             /* index of the first pool AESPD (= totpds without MiNT) */

UDA   *gl_execuda;              /* UDA of the process calling dos_exec() */

static WORD lock_depth;         /* nested aes_lock() calls by the owner */

/*
 * The "carrier": the MiNT process that runs the AES's own processes
 * (the shell process 0, the screen manager, the accessories), switched
 * by the AES's own dispatcher exactly as without MiNT.  It starts as the
 * process that started the AES; while the AES runs a program with
 * Pexec() (dos_exec()), that program becomes the carrier when it first
 * calls the AES, as it would be the running program under TOS.
 *
 * Every other MiNT process that calls the AES gets an AESPD from the
 * pool of its own (p_mintpid = its MiNT pid), see mint_trap_enter().
 */
/*
 * programs started by shel_write() in MiNT mode, for CH_EXIT: the AES
 * runs in the caller's process, so the program is a child of the
 * caller, and only the caller's process can collect its exit code
 * (Pwaitpid()), which it does while it waits in the dispatcher
 */
typedef struct {
    WORD  pid;                  /* MiNT pid of the program, 0 = free slot */
    WORD  parent;               /* MiNT pid of the shel_write() caller */
    AESPD *ppd;                 /* AESPD of the caller, gets CH_EXIT */
    WORD  apid;                 /* AES id given to the program */
} CHILD;

#define NUM_CHILDREN    16
static CHILD children[NUM_CHILDREN];

/*
 * The screen manager process (phase 4d): a MiNT process of its own, started
 * by the AES, that runs the screen manager (ctl_pd: menus, window frames)
 * and the accessories, switched by the AES's dispatcher as before.  So
 * they keep working while every program, the desktop included, is busy.
 * The carrier then runs only the shell process (0).  sm_pid is -1 until
 * it runs (and without MiNT), and everything is then as before.
 */
static WORD  sm_pid;            /* MiNT pid of the screen manager process */
static AESPD *sm_cur;           /* its current AESPD */

static WORD  carrier;           /* MiNT pid of the carrier */
static WORD  carrier_parent;    /* pid whose child may become carrier, or -1 */
static AESPD *carrier_cur;      /* the carrier's current AESPD */


/*
 * MiNT bindings (inline: util's trap1() is not re-entrant, and some of
 * these are used before the AES lock is held)
 */
static __inline__ LONG Psemaphore(WORD mode, LONG id, LONG timeout)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.l  %3,-(sp)\n\t"
        "move.l  %2,-(sp)\n\t"
        "move.w  %1,-(sp)\n\t"
        "move.w  #0x134,-(sp)\n\t"
        "trap    #1\n\t"
        "lea     12(sp),sp"
         : "=r"(retval)
         : "r"(mode), "r"(id), "r"(timeout)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

static __inline__ WORD Pgetpid(void)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  #0x10b,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #2,sp"
         : "=r"(retval)
         :
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return (WORD)retval;
}

static __inline__ WORD Pgetppid(void)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  #0x10c,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #2,sp"
         : "=r"(retval)
         :
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return (WORD)retval;
}

/* Pkill(pid, sig) */
static __inline__ LONG Pkill(WORD pid, WORD sig)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  %2,-(sp)\n\t"
        "move.w  %1,-(sp)\n\t"
        "move.w  #0x111,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #6,sp"
         : "=r"(retval)
         : "r"(pid), "r"(sig)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

/* Pkill(pid, SIGNULL): < 0 if there is no such process */
static __inline__ LONG Pkill_null(WORD pid)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "clr.w   -(sp)\n\t"
        "move.w  %1,-(sp)\n\t"
        "move.w  #0x111,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #6,sp"
         : "=r"(retval)
         : "r"(pid)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

/* Pwaitpid(pid, WNOHANG, NULL): 0 if still running, else pid << 16 | exit code */
static __inline__ LONG Pwaitpid_nohang(WORD pid)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "clr.l   -(sp)\n\t"
        "move.w  #1,-(sp)\n\t"
        "move.w  %1,-(sp)\n\t"
        "move.w  #0x13a,-(sp)\n\t"
        "trap    #1\n\t"
        "lea     10(sp),sp"
         : "=r"(retval)
         : "r"(pid)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

/* Fselect(timeout, NULL, NULL, NULL): sleep for 'ms' milliseconds */
static __inline__ void Fselect_sleep(UWORD ms)
{
    __asm__ volatile (
        "clr.l   -(sp)\n\t"
        "clr.l   -(sp)\n\t"
        "clr.l   -(sp)\n\t"
        "move.w  %0,-(sp)\n\t"
        "move.w  #0x11d,-(sp)\n\t"
        "trap    #1\n\t"
        "lea     16(sp),sp"
         :
         : "r"(ms)
         : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
}


/*
 * look up a cookie through the public interface
 */
static BOOL mint_cookie(ULONG tag, ULONG *pvalue)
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
 * called once when the AES starts: detect MiNT and create the AES lock
 *
 * If MiNT is too old for the calls we need, or the lock cannot be
 * created, the AES stays in single-tasking mode (gl_mint = 0).
 *
 * In MiNT mode the calling process keeps the lock: it is now running
 * AES code.  It also becomes the carrier (see above).
 */
void mint_init(void)
{
    ULONG version;

    gl_mint = 0;
    lock_depth = 0;
    bzero(children, sizeof(children));
    sm_pid = -1;
    sm_cur = NULL;
    carrier = -1;
    carrier_parent = -1;
    carrier_cur = NULL;

    if (!mint_cookie(COOKIE_MINT, &version))
        return;
    if ((UWORD)version < MINT_MIN_VERSION)
        return;

    /*
     * the semaphore may survive an AES restart (a resolution change):
     * create it (which makes us the owner), or take over the existing one
     */
    if (Psemaphore(SEM_CREATE, AES_SEMAPHORE, 0L) < 0)
    {
        if (Psemaphore(SEM_LOCK, AES_SEMAPHORE, 0L) < 0)
            return;             /* owned by someone else: stay single-tasking */
    }

    carrier = Pgetpid();
    gl_mint = (UWORD)version;
}


/*
 * called once when the AES ends: release the lock
 */
void mint_exit(void)
{
    if (!gl_mint)
        return;
    lock_depth = 0;
    Psemaphore(SEM_UNLOCK, AES_SEMAPHORE, 0L);
}


/*
 * number of AESPDs to reserve for other MiNT processes
 */
WORD mint_poolsize(void)
{
    return gl_mint ? MINT_NUM_PDS : 0;
}


/*
 * take the AES lock, waiting as long as necessary
 *
 * Psemaphore() returns ERROR (-1) if the caller already owns the
 * semaphore: that is a nested call, which we count.
 */
void aes_lock(void)
{
    LONG rc;

    if (!gl_mint)
        return;

    rc = Psemaphore(SEM_LOCK, AES_SEMAPHORE, -1L);
    if (rc == -1L)
        lock_depth++;
}


void aes_unlock(void)
{
    if (!gl_mint)
        return;

    if (lock_depth > 0)
        lock_depth--;
    else
        Psemaphore(SEM_UNLOCK, AES_SEMAPHORE, 0L);
}


/* release the lock completely; returns the nesting depth to restore */
static WORD unlock_all(void)
{
    WORD depth = lock_depth;

    lock_depth = 0;
    Psemaphore(SEM_UNLOCK, AES_SEMAPHORE, 0L);

    return depth;
}


static void relock(WORD depth)
{
    aes_lock();
    lock_depth = depth;
}


WORD mint_getpid(void)
{
    return gl_mint ? Pgetpid() : -1;
}


/* TRUE if MiNT process 'pid' still exists */
BOOL mint_alive(WORD pid)
{
    return Pkill_null(pid) >= 0;
}


/* number of AESPDs of the pool in use (other MiNT processes using the AES) */
WORD mint_poolcount(void)
{
    WORD i, n = 0;

    for (i = gl_poolfirst; i < totpds; i++)
        if (pd_index(i)->p_mintpid >= 0)
            n++;

    return n;
}


/*
 * TRUE if AESPD p belongs to MiNT process 'pid': the carrier owns the
 * AES's own processes, any other process its pool AESPD
 */
/* TRUE if AESPD p is run by the screen manager process */
static BOOL in_sm(AESPD *p)
{
    return (sm_pid >= 0) && (p->p_pid != 0) && (p->p_pid < gl_poolfirst);
}

BOOL mint_owns(AESPD *p, WORD pid)
{
    if (pid == sm_pid)
        return in_sm(p);
    if (pid == carrier)
        return (p->p_pid < gl_poolfirst) && !in_sm(p);

    return (p->p_pid >= gl_poolfirst) && (p->p_mintpid == pid);
}


/* remove p from a process list; TRUE if it was there */
static BOOL unlink_pd(AESPD **root, AESPD *p)
{
    AESPD *q;

    for ( ; (q = *root) != NULL; root = &q->p_link)
    {
        if (q == p)
        {
            *root = p->p_link;
            return TRUE;
        }
    }

    return FALSE;
}


/*
 * make p the running process: the head of rlr
 *
 * A process that left the AES to run its own code is still on rlr; if
 * it is not (it should be), take it from wherever it is.
 */
static void make_current(AESPD *p)
{
    if (rlr == p)
        return;
    if (!unlink_pd(&rlr, p))
        if (!unlink_pd(&drl, p))
            unlink_pd(&nrl, p);
    p->p_link = rlr;
    rlr = p;
}


/*
 * give a free pool AESPD to MiNT process 'pid'; NULL if none is free
 */
static AESPD *pool_alloc(WORD pid)
{
    AESPD *p;
    WORD i;

    for (i = gl_poolfirst; i < totpds; i++)
    {
        p = pd_index(i);
        if (p->p_mintpid == -1)
            break;
    }
    if (i >= totpds)
        return NULL;

    /* the same initial state as the AES's own processes (gem_main()) */
    bzero(p->p_cda, sizeof(CDA));
    p->p_link = NULL;
    p->p_thread = NULL;
    p->p_ldaddr = 0L;
    p->p_stat = 0;
    p->p_evwait = p->p_evflg = 0;
    p->p_flags = 0;
    p->p_evlist = p->p_qdq = p->p_qnq = NULL;
    p->p_msg.action = -1;
    p->p_qaddr = p->p_queue;
    p->p_qindex = 0;
    p->p_appdir[0] = '\0';
    p->p_searchnext = 0;
    p->p_mntree = NULL;
    p->p_uda->u_spsuper = &p->p_uda->u_supstk;

    /* name: "MINT" and the pid, until the program names itself */
    memcpy(p->p_name, "MINT    ", AP_NAMELEN);
    p->p_name[4] = '0' + (pid / 100) % 10;
    p->p_name[5] = '0' + (pid / 10) % 10;
    p->p_name[6] = '0' + pid % 10;

    p->p_mintpid = pid;
    p->p_pid = i;

    return p;
}


/*
 * entry to the AES trap in MiNT mode, called by gemdosif.S on the
 * caller's own supervisor stack before anything else
 *
 * Takes the AES lock and makes the caller's AESPD the running process
 * (rlr).  Returns FALSE if the caller cannot have an AESPD (the pool is
 * full): the call then fails, with int_out[0] = -1 for appl_init() and
 * 0 for anything else.
 */
WORD mint_trap_enter(WORD opcode, AESPB *pb)
{
    WORD pid, i;
    AESPD *p;

    aes_lock();

    pid = Pgetpid();
    if (pid == carrier)
        p = carrier_cur;
    else if (pid == sm_pid)
        p = sm_cur;
    else
    {
        for (p = NULL, i = gl_poolfirst; i < totpds; i++)
        {
            if (pd_index(i)->p_mintpid == pid)
            {
                p = pd_index(i);
                break;
            }
        }

        if (!p && (carrier_parent >= 0) && (Pgetppid() == carrier_parent))
        {
            /* the program the AES is running: it becomes the carrier */
            carrier = pid;
            carrier_parent = -1;
            p = carrier_cur;
        }
        else if (!p)
        {
            p = pool_alloc(pid);
            if (!p)
            {
                pb->intout[0] = (opcode == 200 && pb->control[0] == 10) ? -1 : 0;
                aes_unlock();
                return FALSE;
            }
        }
    }

    if (!p)                     /* should not happen */
        p = pd_index(0);

    make_current(p);

    return TRUE;
}


/*
 * exit from the AES trap in MiNT mode, called by gemdosif.S on the
 * caller's own supervisor stack after everything else
 */
void mint_trap_exit(void)
{
    AESPD *p = rlr;

    if (in_sm(p))
        sm_cur = p;
    else if (p->p_pid < gl_poolfirst)
        carrier_cur = p;
    else if (!(p->p_flags & AP_OPEN))
    {
        /*
         * a pool AESPD after appl_exit() (or a call before appl_init()):
         * free it
         */
        rlr = p->p_link;
        p->p_link = NULL;
        p->p_stat = 0;
        p->p_mintpid = -1;
        p->p_pid = 0x7fff;      /* not found by fpdnm(NULL, pid) */
    }

    aes_unlock();
}


/*
 * an AES process goes to its own code in user mode (gotopgm(): an
 * accessory starts) in MiNT mode: release the lock
 */
void mint_to_user(void)
{
    if (!gl_mint)
        return;

    if (in_sm(rlr))
        sm_cur = rlr;
    else
        carrier_cur = rlr;
    aes_unlock();
}


/*
 * the process started by gem_main() with dos_exec() to run the
 * accessories and the desktop (run_accs_and_desktop()) does not call
 * the AES through the trap: it takes the lock and becomes the carrier here
 */
void mint_claim(void)
{
    if (!gl_mint)
        return;

    aes_lock();
    carrier = Pgetpid();
    carrier_parent = -1;
    make_current(carrier_cur);
}


/* ... and releases it here before it terminates */
void mint_release(void)
{
    if (!gl_mint)
        return;

    carrier_cur = rlr;
    aes_unlock();
}


/*
 * clean up after processes with a pool AESPD that terminated without
 * appl_exit(): called by the dispatcher (disp(), dispatching off) every
 * few waits.  Returns TRUE if it did anything.
 *
 * A dead process that is not the screen's owner while someone else
 * holds the screen (wind_update()) is left for a later call, since
 * closing its windows needs the screen.
 */
BOOL mint_reap(void)
{
    AESPD *p, *head;
    WORD i;
    BOOL done = FALSE;

    /* programs started by a process that no longer exists: no CH_EXIT */
    for (i = 0; i < NUM_CHILDREN; i++)
    {
        if (children[i].pid && (Pkill_null(children[i].parent) < 0))
            children[i].pid = 0;
    }

    for (i = gl_poolfirst; i < totpds; i++)
    {
        p = pd_index(i);
        if (p->p_mintpid < 0)
            continue;
        if (Pkill_null(p->p_mintpid) >= 0)
            continue;                   /* still running */
        if (wind_spb.sy_tas && (wind_spb.sy_owner != p))
            continue;                   /* try again later */

        p->p_mintpid = -2;              /* being cleaned up */
        head = rlr;
        rlr = p;
        ap_cleanup(p);
        rlr = head;
        if (!unlink_pd(&rlr, p))
            if (!unlink_pd(&drl, p))
                unlink_pd(&nrl, p);
        p->p_link = NULL;
        p->p_stat = 0;
        p->p_pid = 0x7fff;
        p->p_mintpid = -1;              /* free */
        done = TRUE;
    }

    return done;
}


/*
 * CH_EXIT: collect the programs that MiNT process 'me' started with
 * shel_write() and that have terminated, and tell the caller.  Called
 * by the dispatcher (disp(), dispatching off) in the caller's process.
 * Returns TRUE if it sent anything.
 */
BOOL mint_children(WORD me)
{
    CHILD *c;
    LONG rc;
    WORD msg[8];
    BOOL done = FALSE;

    for (c = children; c < children + NUM_CHILDREN; c++)
    {
        if (!c->pid || (c->parent != me))
            continue;
        rc = Pwaitpid_nohang(c->pid);
        if (rc == 0)
            continue;                   /* still running */
        if ((rc < 0) && (Pkill_null(c->pid) >= 0))
            continue;                   /* not collectable here, still exists */

        if (mint_owns(c->ppd, me) && (c->ppd->p_flags & AP_OPEN))
        {
            msg[0] = CH_EXIT;
            msg[1] = 0;                 /* from the AES */
            msg[2] = 0;
            msg[3] = c->apid;
            msg[4] = (rc > 0) ? (WORD)rc : 0;   /* exit code, if collected */
            msg[5] = msg[6] = msg[7] = 0;
            aq_post(c->ppd, msg);
            done = TRUE;
        }
        c->pid = 0;
    }

    return done;
}


/*
 * shel_write() in MiNT mode: start a program concurrently with
 * Pexec(100) ("load, go, don't wait") in the caller's process, with
 * 'dir' (if not NULL) as its current directory, and give it an AESPD
 * from the pool now, so that its AES id can be returned.
 *
 * Returns the AES id, or 0 if the program could not be started (no
 * free AESPD or CH_EXIT slot, or Pexec() failed).
 */
WORD mint_launch(char *path, char *name, const char *tail, const char *env, const char *dir)
{
    char olddir[LEN_ZPATH];
    WORD i, slot, olddrv = 0;
    LONG pid;
    AESPD *p;

    for (slot = 0; slot < NUM_CHILDREN; slot++)
        if (!children[slot].pid)
            break;
    for (i = gl_poolfirst; i < totpds; i++)
        if (pd_index(i)->p_mintpid == -1)
            break;
    if ((slot >= NUM_CHILDREN) || (i >= totpds))
        return 0;

    if (dir && dir[0])
    {
        olddrv = dos_gdrv();
        olddir[0] = PATHSEP;
        dos_gdir(0, olddir);
        if (!olddir[0])
            strcpy(olddir, "\\");
        if (dir[1] == DRIVESEP)
            dos_sdrv(toupper(dir[0]) - 'A');
        dos_chdir((char *)dir);
    }

    pid = Pexec(100, path, (char *)tail, (char *)env);

    if (dir && dir[0])
    {
        dos_sdrv(olddrv);
        dos_chdir(olddir);
    }

    if (pid <= 0)
        return 0;

    /* the program cannot call the AES yet: we hold the lock */
    p = pool_alloc((WORD)pid);
    if (!p)
        return 0;
    p_nameit(p, name);
    p_setappdir(p, path);

    children[slot].pid = (WORD)pid;
    children[slot].parent = Pgetpid();
    children[slot].ppd = rlr;
    children[slot].apid = p->p_pid;

    return p->p_pid;
}


/*
 * let other MiNT processes use the AES for a while, from AES code (not
 * the dispatcher): used while waiting for the accessories, which run in
 * the screen manager process
 */
void mint_nap(void)
{
    AESPD *p = rlr;
    WORD depth;

    depth = unlock_all();
    Fselect_sleep(SLEEP_MS);
    relock(depth);
    make_current(p);
}


/*
 * start the screen manager process: called once by the process that
 * runs the accessories and the desktop (run_accs_and_desktop()), with
 * the lock, before the first dispatch, so before the screen manager or
 * any accessory has run.
 *
 * Pexec(5) makes a basepage in the largest free block, which is shrunk
 * to the basepage and a small stack; Pexec(104) ("just go, don't
 * wait") starts it at sm_start (gemstart.S), which goes to supervisor
 * mode and calls mint_sm_main().  We wait (with the lock released) until
 * it has taken over the screen manager and the accessories.
 */
void mint_sm_start(void)
{
    PD *bp;
    AESPD *p = rlr;
    LONG pid;
    WORD n, depth;

    if (!gl_mint)
        return;

    bp = (PD *)Pexec(PE_BASEPAGE, NULL, "", NULL);
    if ((LONG)bp <= 0)
        return;
    dos_shrink(bp, MINT_SM_BLOCK);
    bp->p_hitpa = (UBYTE *)bp + MINT_SM_BLOCK;
    bp->p_tbase = (UBYTE *)sm_start;
    bp->p_tlen = bp->p_dlen = bp->p_blen = 0L;

    pid = Pexec(104, "SCRENMGR", (char *)bp, NULL);
    if (pid <= 0)
    {
        dos_free(bp);
        return;
    }

    for (n = 0; (n < 200) && (sm_pid < 0); n++)  /* 2 s at most */
    {
        depth = unlock_all();
        Fselect_sleep(SLEEP_MS);
        relock(depth);
    }
    make_current(p);
}


/*
 * the screen manager process, in supervisor mode (from sm_start in
 * gemstart.S): take the lock, take over the screen manager and the
 * accessories, and run them for ever with the dispatcher
 */
void mint_sm_main(void)
{
    aes_lock();
    sm_pid = Pgetpid();
    sm_cur = NULL;
    indisp = 1;
    mint_dispatch(sm_pid);
}


/*
 * end the screen manager process when the AES ends (shutdown, change of
 * resolution): called with the lock, so it is not running AES code
 */
void mint_sm_stop(void)
{
    if (!gl_mint || (sm_pid < 0))
        return;

    Pkill(sm_pid, 9);           /* SIGKILL */
    sm_pid = -1;
    sm_cur = NULL;
}


/*
 * a process waiting in the dispatcher (disp()) with nothing of its own
 * to run: let the other MiNT processes use the AES for a while
 */
void mint_sleep(void)
{
    WORD depth;

    indisp = 0;
    depth = unlock_all();
    Fselect_sleep(SLEEP_MS);
    relock(depth);
    indisp = 1;
}


/*
 * dos_exec(): Pexec() for the AES (the desktop, applications, ROM programs)
 *
 * In MiNT mode the program runs as a child MiNT process while this one
 * waits in Pexec(), so the lock must be released, and the child becomes
 * the carrier of the current AES process when it first calls the AES.
 */
LONG dos_exec(WORD mode, const char *pcspec, const char *pcmdln, const char *segenv)
{
    AESPD *p;
    WORD me, depth;
    LONG ret;

    p = rlr;
    gl_execuda = p->p_uda;      /* see dos_exec_raw in gemstart.S */

    if (!gl_mint)
    {
        ret = dos_exec_raw(mode, pcspec, pcmdln, segenv);
        p->p_mntree = NULL;     /* the program's menu bar has gone with it */
        p->p_flags &= ~AP_APTERM;   /* and what it told us */
        return ret;
    }

    me = carrier;
    carrier_cur = p;
    carrier_parent = me;
    depth = unlock_all();

    ret = dos_exec_raw(mode, pcspec, pcmdln, segenv);

    relock(depth);
    carrier = me;
    carrier_parent = -1;
    carrier_cur = p;
    make_current(p);
    p->p_mntree = NULL;         /* the program's menu bar has gone with it */
    p->p_flags &= ~AP_APTERM;   /* and what it told us */

    return ret;
}
