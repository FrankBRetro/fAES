/*
 * gemmint.c - MiNT support for the AES (see doc/mint-aes-plan.txt)
 *
 * Copyright (C) 2026 Francis C Bullen
 * Parts of it: Copyright (C) 2002-2026 The EmuTOS development team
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
#include "geminput.h"
#include "gemmint.h"
#include "gemshlib.h"
#include "gemlayer.h"
#include "gemgraf.h"
#include "gemwmlib.h"
#include "gemmnlib.h"
#include "gemgsxif.h"
#include "string.h"

#define COOKIE_MINT     0x4d694e54L     /* 'MiNT' */

#define SEM_CREATE      0
#define SEM_DESTROY     1
#define SEM_LOCK        2
#define SEM_UNLOCK      3

#define AES_SEMAPHORE   0x45414553L     /* 'EAES': EmuTOS AES lock */

#define SLEEP_MS        10              /* poll interval of a waiting process */

#define COOKIE_SPRINT   0x53707254L     /* 'SprT': the SpriNT kernel */
#define SPR_SLEEP_MS    1000            /* longest wait there, to be safe: the screen */
                                        /* manager's.  For the others, of which there can */
#define SPR_LONG_MS     8000            /* be many: a look costs an ST with 8 MHz 10 ms */
#define SPR_EV_EXIT     8               /* spr_sleep(): a process has ended */

UWORD gl_mint;                  /* MiNT version, or 0 */
BOOL  gl_sprint;                /* the kernel is SpriNT, with spr_sleep() */
BOOL  gl_threads;               /* ... and has threads */
BOOL  mint_late;                /* mint_reap() had to leave a dead process for later */
WORD  gl_poolfirst;             /* index of the first pool AESPD (= totpds without MiNT) */

UDA   *gl_execuda;              /* UDA of the process calling dos_exec() */

static volatile WORD *resched;  /* SpriNT: not 0: others are waiting for the processor */
/*
 * SpriNT for one processor: the state of the lock.  Each call of the AES takes the lock and
 * gives it back, and a system call takes a millisecond on an ST.  So the kernel is only asked
 * when there is somebody to wait for, or somebody who waits.
 */
typedef struct {
    WORD    owner;              /* the number of the thread, or -1 */
    UBYTE   held, spare;        /* the top bit: it is taken */
    WORD    waiting;
} SEMWORDS;
static volatile SEMWORDS *semwords;
static volatile WORD *whoruns;  /* ... and behind that the number of the thread that runs */
#define WORDS_MAGIC     0x5354  /* what is between them if there is one */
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
    BOOL  ended;                /* it has ended, the caller has not been told yet */
    WORD  code;                 /* ... its exit code */
} CHILD;

static CHILD few_children[MINT_MAX_PDS];
static CHILD *children;                 /* gl_maxpds of them */
static WORD num_children;               /* behind these all are free */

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

/* what we add to nice values: see place_nice() */
#define NICE_ACTIVE     -5
#define NICE_MANAGER    -10

static WORD  carrier;           /* MiNT pid of the carrier */
static WORD  carrier_parent;    /* pid whose child may become carrier, or -1 */
static AESPD *carrier_cur;      /* the carrier's current AESPD */

static WORD  sm_wake, carrier_wake;     /* see wake_flag() */

/*
 * the pool's AESPDs after the first MINT_NUM_PDS, allocated by the screen
 * manager process, which lives as long as the AES, and freed by it when
 * programs have ended: they would leave the free memory in pieces (see
 * mint_grow())
 */
#define MINT_SPARE_PDS  2               /* keep this many free ones ready */
static AESPROCESS *few_ext[MINT_MAX_PDS];
static AESPROCESS **pool_ext;           /* gl_maxpds of them */
WORD  gl_maxpds;                        /* so many programs can use the AES */
static WORD  num_ext;
static WORD  acc_pds;                   /* AESPDs reserved for the accessories */
static BOOL  pool_low;                  /* time to look whether to add one */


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

static __inline__ LONG Sysconf(WORD which)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  %1,-(sp)\n\t"
        "move.w  #0x122,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #4,sp"
         : "=r"(retval)
         : "r"(which)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

#define SYSCONF_PROCS   4       /* processes per user */
#define USUAL_PROCS     64      /* what SpriNT has on the ST: tables of the usual size will do */

static __inline__ LONG Psetlimit(WORD which, LONG value)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.l  %2,-(sp)\n\t"
        "move.w  %1,-(sp)\n\t"
        "move.w  #0x11f,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #8,sp"
         : "=r"(retval)
         : "r"(which), "r"(value)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

static __inline__ LONG Prenice(WORD pid, WORD delta)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  %2,-(sp)\n\t"
        "move.w  %1,-(sp)\n\t"
        "move.w  #0x127,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #6,sp"
         : "=r"(retval)
         : "r"(pid), "r"(delta)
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

/*
 * SpriNT, 0x1fb: the number of the calling thread, that of the process if it is the
 * first one or the only one; an older SpriNT does not have it (EINVFN)
 */
static __inline__ LONG spr_thread_self(void)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  #0x1fb,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #2,sp"
         : "=r"(retval)
         :
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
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

void mint_term(WORD pid)
{
    Pkill(pid, 15);                 /* SIGTERM */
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
 * SpriNT, 0x1f0: sleep until *own or *shared is not 0, a key is waiting or
 * the shift state is not 'keys' (-1: never mind), a process has ended, or
 * 'ms' milliseconds are over.  Returns which (bits), 0 if none.
 */
static __inline__ LONG spr_sleep(WORD *own, WORD *shared, WORD keys, UWORD ms)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  %4,-(sp)\n\t"
        "move.w  %3,-(sp)\n\t"
        "move.l  %2,-(sp)\n\t"
        "move.l  %1,-(sp)\n\t"
        "move.w  #0x1f0,-(sp)\n\t"
        "trap    #1\n\t"
        "lea     14(sp),sp"
         : "=r"(retval)
         : "r"(own), "r"(shared), "r"(keys), "r"(ms)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

/* SpriNT, 0x1f1: set *own and wake the process sleeping on it */
static __inline__ void spr_wake(WORD *own)
{
    __asm__ volatile (
        "move.l  %0,-(sp)\n\t"
        "move.w  #0x1f1,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #6,sp"
         :
         : "r"(own)
         : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
}


/* SpriNT, 0x1ff: where the state of a semaphore is; an older one does not have it */
static __inline__ LONG spr_semwords(LONG id)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.l  %1,-(sp)\n\t"
        "move.w  #0x1ff,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #6,sp"
         : "=r"(retval)
         : "g"(id)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

/* SpriNT, 0x1f3: where it says that it wants to switch to another process */
static __inline__ LONG spr_resched(void)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  #0x1f3,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #2,sp"
         : "=r"(retval)
         :
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

static __inline__ void Syield(void)
{
    __asm__ volatile (
        "move.w  #0xff,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #2,sp"
         :
         :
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
 * more processes than on any Atari: tables for as many of them
 */
static void many_pds(void)
{
    LONG most = Sysconf(SYSCONF_PROCS), size;
    char *more;

    if ((most <= USUAL_PROCS) || (most > 0x7000))
        return;
    size = most * (sizeof(CHILD) + sizeof(AESPROCESS *));
    more = dos_alloc_anyram(size);
    if (!more)
        return;
    bzero(more, size);
    gl_maxpds = (WORD)most;
    pool_ext = (AESPROCESS **)more;
    children = (CHILD *)(more + most * sizeof(AESPROCESS *));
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
    semwords = NULL;
    gl_sprint = FALSE;
    resched = NULL;
    lock_depth = 0;
    num_ext = 0;
    acc_pds = 0;
    pool_low = FALSE;
    gl_maxpds = MINT_MAX_PDS;
    children = few_children;
    num_children = 0;
    pool_ext = few_ext;
    bzero(few_children, sizeof(few_children));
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
    gsx_keys(TRUE);

    /* an older SpriNT does not know the call: EINVFN */
    sm_wake = carrier_wake = 1;
    if (mint_cookie(COOKIE_SPRINT, &version) && (spr_sleep(NULL, NULL, -1, 0) >= 0))
    {
        LONG where = spr_resched();     /* an older one does not have it */

        gl_sprint = TRUE;
        sh_ownenv();
        gl_threads = spr_thread_self() > 0;
        resched = (where > 0) ? (volatile WORD *)where : NULL;
        whoruns = (resched && (resched[1] == WORDS_MAGIC)) ? resched + 2 : NULL;
        where = whoruns ? spr_semwords(AES_SEMAPHORE) : 0;
        semwords = (where > 0) ? (volatile SEMWORDS *)where : NULL;
        many_pds();
    }
}


/*
 * called once when the AES ends: release the lock
 */
void mint_exit(void)
{
    if (!gl_mint)
        return;
    gsx_keys(FALSE);
    lock_depth = 0;
    Psemaphore(SEM_UNLOCK, AES_SEMAPHORE, 0L);
    if (pool_ext != few_ext)
        dos_free(pool_ext);
    pool_ext = few_ext;
    children = few_children;
    gl_maxpds = MINT_MAX_PDS;
}


/*
 * number of AESPDs to reserve for other MiNT processes
 */
WORD mint_poolsize(void)
{
    return gl_mint ? MINT_NUM_PDS + acc_pds : 0;
}


/*
 * In MiNT mode each accessory is a MiNT process of its own, started by
 * load_accs(), with an AESPD from the pool that is marked AP_ACC.  So one
 * that crashes harms nobody else.  Called before mint_poolsize().
 */
void mint_setaccs(WORD n)
{
    acc_pds = n;
}


/* TRUE if all of them that are still alive have a bit of 'bitmask' set */
BOOL mint_accs_ready(UWORD bitmask)
{
    WORD i;
    AESPD *p;

    for (i = gl_poolfirst; i < totpds; i++)
    {
        p = pd_index(i);
        if ((p->p_mintpid >= 0) && (p->p_flags & AP_ACC) && !(p->p_flags & bitmask))
            return FALSE;
    }

    return TRUE;
}


/* the lock, if it is free: one instruction, which nothing can interrupt */
static BOOL sem_take(void)
{
    UBYTE was;

    __asm__ volatile (
        "bset    #7,%1\n\t"
        "sne     %0"
         : "=d"(was), "+m"(semwords->held)
         :
         : "cc"
        );

    return !was;
}


static void sem_give(void)
{
    if (semwords && !semwords->waiting && (semwords->owner == *whoruns))
    {
        semwords->owner = -1;
        semwords->held = 0;
        if (!semwords->waiting)
            return;
        /* somebody came just now: the kernel sees to it */
    }
    Psemaphore(SEM_UNLOCK, AES_SEMAPHORE, 0L);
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

    if (semwords)
    {
        if (semwords->owner == *whoruns)        /* only we could have made it that */
        {
            lock_depth++;
            return;
        }
        if (sem_take())
        {
            semwords->owner = *whoruns;
            lock_depth = 0;
            return;
        }
    }

    rc = Psemaphore(SEM_LOCK, AES_SEMAPHORE, -1L);
    if (rc == -1L)
        lock_depth++;
    else
        lock_depth = 0;         /* the last owner may have been killed */
}


void aes_unlock(void)
{
    if (!gl_mint)
        return;

    if (lock_depth > 0)
        lock_depth--;
    else
        sem_give();
}


/* release the lock completely; returns the nesting depth to restore */
static WORD unlock_all(void)
{
    WORD depth = lock_depth;

    lock_depth = 0;
    sem_give();

    return depth;
}


static void relock(WORD depth)
{
    aes_lock();
    lock_depth = depth;
}


/* the MiNT process that calls, whichever thread of it: what it opens is the program's */
WORD mint_getprog(void)
{
    return gl_mint ? Pgetpid() : -1;
}


/*
 * who calls: the MiNT process.  Another thread of a program is a program of
 * its own here: the first one may be waiting in evnt_multi(), and gets an
 * appl_write() from it.
 */
WORD mint_getpid(void)
{
    if (!gl_mint)
        return -1;
    if (whoruns)                /* each call of the AES asks: no trap for that */
        return *whoruns;

    return gl_threads ? (WORD)spr_thread_self() : Pgetpid();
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


/* has it a process of its own?  The shell has, once the screen manager has got one */
BOOL mint_alone(const AESPD *p)
{
    return (p->p_pid >= gl_poolfirst) ? (p->p_mintpid >= 0) : ((p->p_pid == 0) && (sm_pid >= 0));
}


/*
 * appl_find(): the AES's id of MiNT process 'id' or, if 'ours', the MiNT
 * process of the one with our id.  -1 if there is none.  Processes that have
 * called appl_exit() or not yet appl_init() do not count.
 */
WORD mint_find(WORD id, BOOL ours)
{
    WORD i;
    AESPD *p;

    if (!gl_mint)
        return -1;
    for (i = 0; i < totpds; i++)
    {
        if ((i >= curpid) && (i < gl_poolfirst))
            continue;                   /* no such accessory */
        p = pd_index(i);
        if (i >= gl_poolfirst)
        {
            if ((p->p_mintpid < 0) || !(p->p_flags & (AP_OPEN | AP_ACC)))
                continue;
        }
        if (ours ? (p->p_pid == id) : mint_owns(p, id))
        {
            if (!ours)
                return p->p_pid;
            if (i >= gl_poolfirst)
                return p->p_mintpid;
            return in_sm(p) ? sm_pid : carrier;
        }
    }

    return -1;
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
#if CONF_WITH_WORKSPACES
    ws_use(ws_of(p));
#endif
    if (rlr == p)
        return;
    if (!unlink_pd(&rlr, p))
        if (!unlink_pd(&drl, p))
            unlink_pd(&nrl, p);
    p->p_link = rlr;
    rlr = p;
}


/* the AESPD with index i, one of those added by mint_grow() */
AESPD *mint_extpd(WORD i)
{
    return &pool_ext[i-gl_poolfirst-mint_poolsize()]->a_pd;
}


static WORD pool_free(void)
{
    WORD i, n = 0;

    for (i = gl_poolfirst; i < totpds; i++)
        if (pd_index(i)->p_mintpid == -1)
            n++;

    return n;
}


/*
 * called by the dispatcher before MiNT process 'me' sleeps: if it is the
 * screen manager's and few AESPDs are free, add some to the pool.  Returns
 * TRUE if an AES process may have become ready.
 */
BOOL mint_grow(WORD me)
{
    AESPROCESS *a;
    AESPD *p;
    WORD n;

    if (me != sm_pid)
        return FALSE;
#if CONF_WITH_WORKSPACES
    if ((pool_low || ws_waiting()) && ws_service())
        return TRUE;
#endif
    if (!pool_low)
        return FALSE;
    pool_low = FALSE;

    /* give back what is not needed any more, from the end */
    while ((num_ext > 0) && (pool_free() > MINT_SPARE_PDS))
    {
        a = pool_ext[num_ext-1];
        if ((a->a_pd.p_mintpid != -1) || !ev_remove(a->a_evb, EVBS_PER_PD))
            break;
        num_ext--;
        totpds--;
        dos_free(a);
    }

    for (n = pool_free(); (n < MINT_SPARE_PDS) && (num_ext < gl_maxpds-MINT_NUM_PDS); n++)
    {
        a = dos_alloc_anyram(sizeof(AESPROCESS));
        if (!a)
            break;
        bzero(a, sizeof(AESPROCESS));
        ev_init(a->a_evb, EVBS_PER_PD);
        p = &a->a_pd;
        p->p_uda = &a->a_uda;
        p->p_cda = &a->a_cda;
        p->p_pid = 0x7fff;              /* as in mint_trap_exit() */
        p->p_mintpid = -1;
        p->p_wake = 1;
        pool_ext[num_ext++] = a;
        totpds++;
    }

    return FALSE;
}


/*
 * an AESPD was taken from the pool, or none was free: have the screen
 * manager process look after it
 */
void mint_wakesm(void)
{
    if (gl_sprint && (sm_pid >= 0) && !sm_wake)
        spr_wake(&sm_wake);
}

static void pool_check(void)
{
    pool_low = TRUE;
    mint_wakesm();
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
    pool_check();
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
#if CONF_WITH_WORKSPACES
    p->p_home = NULL;
#endif
    p->p_file[0] = '\0';
    bzero(p->p_tail, sizeof(p->p_tail));
    p->p_searchnext = 0;
    p->p_asked = p->p_direct = FALSE;
#if CONF_WITH_LAYERS
    p->p_window = FALSE;
#endif
    p->p_term = 0;
    p->p_wake = 1;
    p->p_mntree = NULL;
    p->p_title[0] = '\0';
    p->p_uda->u_spsuper = &p->p_uda->u_supstk;

    /* name: "MINT" and the pid, until the program names itself */
    memcpy(p->p_name, "MINT    ", AP_NAMELEN);
    p->p_name[4] = '0' + (pid / 100) % 10;
    p->p_name[5] = '0' + (pid / 10) % 10;
    p->p_name[6] = '0' + pid % 10;

    p->p_mintpid = pid;
    p->p_boost = 0;
    p->p_pid = i;
#if CONF_WITH_WORKSPACES
    p->p_ws = ws;               /* mint_launch(), mint_trap_enter() */
#endif

    return p;
}


/*
 * name a process that the AES did not start itself: MiNT lists it in
 * U:\PROC as NAME.pid.  It keeps the name from pool_alloc() if that fails.
 */
static void mint_name(AESPD *p, WORD pid)
{
    char spec[] = "U:\\PROC\\*.000";
    DTA dta, *old;

    spec[10] += (pid / 100) % 10;
    spec[11] += (pid / 10) % 10;
    spec[12] += pid % 10;

    old = dos_gdta();
    dos_sdta(&dta);
    if ((dos_sfirst(spec, 0x17) == 0) && (dta.d_fname[0] != '.'))
        p_nameit(p, dta.d_fname);
    dos_sdta(old);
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
    AESPD *p = NULL;
    BOOL thread = FALSE;

    aes_lock();

    pid = mint_getpid();
    if (pid == carrier)
        p = carrier_cur;
    else if (pid == sm_pid)
        p = sm_cur;
    else
    {
        for (i = gl_poolfirst; i < totpds; i++)
        {
            p = pd_index(i);
            if (p->p_mintpid == pid)
                break;
            p = NULL;
        }

        if (!p)
            thread = gl_threads && (pid != Pgetpid());
        if (!p && !thread && (carrier_parent >= 0) && (Pgetppid() == carrier_parent))
        {
            /* the program the AES is running: it becomes the carrier */
            carrier = pid;
            carrier_parent = -1;
            p = carrier_cur;
        }
        else if (!p)
        {
#if CONF_WITH_WORKSPACES
            ws = ws_caller();
#endif
            /* none free: the screen manager is adding one, wait 1 s at most */
            for (i = 0; ((p = pool_alloc(pid)) == NULL) && (i < 100) && (sm_pid >= 0); i++)
            {
                aes_unlock();
                Fselect_sleep(SLEEP_MS);
                aes_lock();
#if CONF_WITH_WORKSPACES
                ws = ws_caller();
#endif
            }
            if (p && !thread)
                mint_name(p, pid);
            else if (!p)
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
    else if (!(p->p_flags & (AP_OPEN | AP_ACC))
          && !(gl_threads && wind_spb.sy_tas && (wind_spb.sy_owner == p)))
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
        pool_check();
#if CONF_WITH_WORKSPACES
        ws_ended(ws_of(p));
#endif
    }

    aes_unlock();

    /*
     * supervisor code is not interrupted: a program that makes one AES call
     * after the other would leave little time to the rest
     */
    if (resched && *resched)
        Syield();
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
#if CONF_WITH_WORKSPACES
    WSPACE *mine = ws;
#endif

    mint_late = FALSE;
#if CONF_WITH_WORKSPACES
    ws_vwks();
#endif

    /* programs started by a process that no longer exists: no CH_EXIT */
    while (num_children && !children[num_children-1].pid)
        num_children--;
    for (i = 0; i < num_children; i++)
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
#if CONF_WITH_WORKSPACES
        ws_fullgone(p);
        ws_use(ws_of(p));
#endif
        if (wind_spb.sy_tas && (wind_spb.sy_owner != p))
        {
            mint_late = TRUE;           /* try again with the next wait */
            continue;
        }

        p->p_mintpid = -2;              /* being cleaned up */
        head = rlr;
        rlr = p;
        ap_cleanup(p);
        rlr = head;
#if CONF_WITH_LAYERS
        /*
         * a program without a window may have drawn on the desktop.  Where windows are
         * layers nothing else would cover that, and drawing it again costs nothing
         */
        if (gl_layers && !p->p_window)
        {
            w_drawdesk(&gl_rfull);
            mn_again();
        }
#endif
        if (!unlink_pd(&rlr, p))
            if (!unlink_pd(&drl, p))
                unlink_pd(&nrl, p);
        p->p_link = NULL;
        p->p_stat = 0;
        p->p_pid = 0x7fff;
        p->p_mintpid = -1;              /* free */
        pool_check();
#if CONF_WITH_WORKSPACES
        ws_ended(ws_of(p));
        ws_again();
#endif
        done = TRUE;
    }
#if CONF_WITH_WORKSPACES
    ws_use(mine);
#endif

    return done;
}


#if CONF_WITH_WORKSPACES
/* AES process p, a screen manager, is to go: with dispatching off */
void mint_forget(AESPD *p)
{
    AESPD *head = rlr;

    rlr = p;
    ap_cleanup(p);
    rlr = head;
    if (!unlink_pd(&rlr, p))
        if (!unlink_pd(&drl, p))
            unlink_pd(&nrl, p);
}
#endif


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

    for (c = children; c < children + num_children; c++)
    {
        if (!c->pid || (c->parent != me))
            continue;
        if (!c->ended)
        {
            rc = Pwaitpid_nohang(c->pid);
            if (rc == 0)
                continue;               /* still running */
            if ((rc < 0) && (Pkill_null(c->pid) >= 0))
                continue;               /* not collectable here, still exists */
            c->ended = TRUE;
            c->code = (rc > 0) ? (WORD)rc : 0;  /* exit code, if collected */
        }

        if (c->ppd && mint_owns(c->ppd, me) && (c->ppd->p_flags & AP_OPEN))
        {
            msg[0] = CH_EXIT;
            msg[1] = 0;                 /* from the AES */
            msg[2] = 0;
            msg[3] = c->apid;
            msg[4] = c->code;
            msg[5] = msg[6] = msg[7] = 0;
            if (!aq_post(c->ppd, msg))
            {
                mint_late = TRUE;       /* no room in its queue: later */
                continue;
            }
            done = TRUE;
        }
        c->pid = 0;
    }

    return done;
}


#define ACC_STACK   1024L       /* until the accessory sets its own */

/*
 * load and start an accessory.  It must get its basepage in a0 and only the
 * memory it was linked for.  A few instructions in the basepage, where the
 * command line would be, load a0 and jump to the program.
 */
static LONG acc_exec(char *path, char *name, const char *env)
{
    PD *bp;
    UWORD *code;
    LONG size, pid;

    bp = (PD *)Pexec(PE_LOAD, path, "", (char *)env);
    if ((LONG)bp <= 0)
        return (LONG)bp;

    size = sizeof(PD) + bp->p_tlen + bp->p_dlen + bp->p_blen + ACC_STACK;
    if (bp->p_hitpa - (UBYTE *)bp > size)
    {
        dos_shrink(bp, size);
        bp->p_hitpa = (UBYTE *)bp + size;
    }

    code = (UWORD *)((UBYTE *)bp + 0x82);
    code[0] = 0x41fa;                   /* lea      bp(pc),a0 */
    code[1] = -0x84;
    code[2] = 0x217c;                   /* move.l   #text,8(a0): p_tbase */
    *(LONG *)&code[3] = (LONG)bp->p_tbase;
    code[5] = 8;
    code[6] = 0x4ef9;                   /* jmp      text */
    *(LONG *)&code[7] = (LONG)bp->p_tbase;
    bp->p_tbase = (UBYTE *)code;

    pid = Pexec(106, name, (char *)bp, NULL);
    if (pid <= 0)
        dos_free(bp);

    return pid;
}


/*
 * shel_write() in MiNT mode: start a program concurrently with
 * Pexec(100) ("load, go, don't wait") in the caller's process, with
 * 'dir' (if not NULL) as its current directory, and give it an AESPD
 * from the pool now, so that its AES id can be returned.
 *
 * 'isacc': it is an accessory.
 *
 * Returns the AES id, or 0 if the program could not be started (no
 * free AESPD or CH_EXIT slot, or Pexec() failed).
 */
static LONG next_limit;
static WORD next_nice;

/* for the next mint_launch() */
void mint_limits(LONG limit, WORD nice)
{
    next_limit = limit;
    next_nice = nice;
}


WORD mint_launch(char *path, char *name, const char *tail, const char *env, const char *dir,
                 BOOL isacc)
{
    char olddir[130];      /* MiNT: up to 128 */
    WORD i, slot, olddrv = 0;
    LONG pid, limit;
    AESPD *p;

    for (slot = 0; slot < gl_maxpds; slot++)
        if (!children[slot].pid)
            break;
    /* all of them taken: the end of one that nobody wants to hear about */
    if (slot >= gl_maxpds)
        for (slot = 0; slot < gl_maxpds; slot++)
            if (children[slot].ended)
                break;
    for (i = 0; (pool_free() == 0) && (i < 100); i++)
    {
        pool_check();
        mint_nap();
    }
    if ((slot >= gl_maxpds) || (pool_free() == 0))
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

    /* the program inherits the limit */
    limit = 0;
    if (next_limit > 0)
    {
        limit = Psetlimit(3, -1L);
        Psetlimit(3, next_limit);
    }
#if CONF_WITH_LAYERS
    if (!isacc)
        gr_lift(TRUE);
#endif
    if (isacc)
        pid = acc_exec(path, name, env);
    else
        pid = Pexec(100, path, (char *)tail, (char *)env);
    if (next_limit > 0)
        Psetlimit(3, max(limit, 0L));
    /* it has inherited what we have added to that of its parent */
    if (Pgetpid() == sm_pid)
        next_nice -= gl_sprint ? NICE_MANAGER : 0;
    else
        next_nice -= rlr->p_boost;
    if (next_nice && (pid > 0))
        Prenice((WORD)pid, next_nice);
    next_limit = 0;
    next_nice = 0;

    if (dir && dir[0])
    {
        dos_sdrv(olddrv);
        dos_chdir(olddir);
    }

#if CONF_WITH_LAYERS
    if (pid <= 0)
        gr_lift(FALSE);
#endif
    if (pid <= 0)
        return 0;
#if CONF_WITH_WORKSPACES
    lay_fine((WORD)pid, !rlr->p_coarse);
    if (!isacc)
        lay_born((WORD)pid);
    rlr->p_coarse = 0;
#endif

    /* the program cannot call the AES yet: we hold the lock */
    p = pool_alloc((WORD)pid);
    if (!p)
        return 0;
    p_nameit(p, name);
    p_setappdir(p, path);
    strlcpy(p->p_file, path + strlen(p->p_appdir), sizeof(p->p_file));
    if (tail)
        memcpy(p->p_tail, tail, min((UBYTE)tail[0] + 2, sizeof(p->p_tail)));
    if (isacc)
        p->p_flags |= AP_ACC;

    children[slot].pid = (WORD)pid;
    children[slot].parent = Pgetpid();
    num_children = max(num_children, slot + 1);
    children[slot].ppd = rlr;
    children[slot].apid = p->p_pid;
    children[slot].ended = FALSE;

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
static PD *sm_bp;                       /* its basepage and stack: shared with us */

void mint_sm_start(void)
{
    PD *bp;
    AESPD *p = rlr;
    LONG pid;
    WORD n, depth;

    if (!gl_mint)
        return;

    bp = (PD *)Pexec(PE_BASEPAGEFLAGS, (char *)7L, "", NULL);   /* in alternative RAM, if there is some */
    if ((LONG)bp <= 0)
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
    sm_bp = bp;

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
    if (gl_sprint)
        Prenice(sm_pid, NICE_MANAGER);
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
    AESPD *p;
    WORD i, n;

    if (!gl_mint)
        return;

    /* the accessories first; they are our children */
    for (i = gl_poolfirst; i < totpds; i++)
    {
        p = pd_index(i);
        if ((p->p_mintpid < 0) || !(p->p_flags & AP_ACC))
            continue;
        Pkill(p->p_mintpid, 9);
        for (n = 0; (n < 50) && (Pwaitpid_nohang(p->p_mintpid) == 0); n++)
            Fselect_sleep(SLEEP_MS);
    }

    if (sm_pid < 0)
        return;

    Pkill(sm_pid, 9);           /* SIGKILL */
    for (n = 0; (n < 50) && (Pwaitpid_nohang(sm_pid) == 0); n++)
        Fselect_sleep(SLEEP_MS);
    sm_pid = -1;
    sm_cur = NULL;

    /* Pexec(104) has left the memory to us, too */
    if (sm_bp)
    {
        void *env = sm_bp->p_env;

        if (env)
            dos_free(env);
        dos_free(sm_bp);
        sm_bp = NULL;
    }
}


/*
 * SpriNT: the word that says whether the MiNT process that runs AESPD p is
 * awake (not 0) or waits in mint_sleep() (0)
 */
static WORD *wake_flag(AESPD *p)
{
    if (in_sm(p))
        return &sm_wake;
    if (p->p_pid < gl_poolfirst)
        return &carrier_wake;

    return &p->p_wake;
}


/* ... and the one of MiNT process 'me' */
static WORD *my_wake_flag(WORD me)
{
    WORD i;

    if (me == sm_pid)
        return &sm_wake;
    for (i = gl_poolfirst; i < totpds; i++)
        if (pd_index(i)->p_mintpid == me)
            return &pd_index(i)->p_wake;

    return &carrier_wake;
}


/*
 * SpriNT: AESPD p has just become ready (called by the dispatcher, with the
 * lock): if its process sleeps, wake it
 */
void mint_ready(AESPD *p)
{
    WORD *flag = wake_flag(p);

    if (*flag == 0)
        spr_wake(flag);
}


#if CONF_WITH_WORKSPACES
/*
 * The program that the user works with gets the processor before the others, and the screen
 * manager (menus, window gadgets) before that.  The kernel knows nothing of this: we lower
 * their nice values, and note by how much, so that what the user adds to them stays.
 * -20 and 20 mean something special, and are left alone.
 */

static WORD nice_of(WORD pid)
{
    return -(WORD)Prenice(pid, 0);
}

static void place_nice(AESPD *p, WORD want)
{
    WORD pid = (p->p_pid < gl_poolfirst) ? carrier : p->p_mintpid;
    WORD now, new;

    if ((pid <= 0) || (p->p_boost == want))
        return;
    if ((sm_pid < 0) || (pid == carrier_parent))    /* it waits for a program that has not come yet */
        return;
    now = nice_of(pid);
    if ((now <= -20) || (now >= 20))    /* the user's: ours is gone */
    {
        p->p_boost = 0;
        return;
    }
    new = max(now - p->p_boost + want, -19);
    p->p_boost += new - now;
    Prenice(pid, new - now);
}

static void place_active(void)
{
    static AESPD *last;
    AESPD *p;

    if (!ws_front || !(p = ws_front->ws_cowner) || in_sm(p))    /* a menu: that is of the same one */
        return;
    if (p != last)
    {
        if (last)
            place_nice(last, 0);
        last = p;
    }
    place_nice(p, NICE_ACTIVE);
}
#endif


/*
 * a process waiting in the dispatcher (disp()) with nothing of its own
 * to run: let the other MiNT processes use the AES for a while
 *
 * MiNT has nothing to wait for all the things that can happen, so we look
 * again after 10 ms.  SpriNT does: we sleep until somebody makes our AESPD
 * ready (mint_ready()), or until there is something to do that any of the
 * waiting processes can do: an event from an interrupt (fpcnt), the
 * keyboard, a process that has ended.  Of those it wakes one.
 *
 * Returns TRUE if it is time to look for processes that have ended.
 */
BOOL mint_sleep(WORD me)
{
    WORD depth, keys, *flag;
    LONG why;

    indisp = 0;
    if (!gl_sprint)
    {
        depth = unlock_all();
        Fselect_sleep(SLEEP_MS);
        relock(depth);
        indisp = 1;
        return FALSE;
    }

#if CONF_WITH_WORKSPACES
    place_active();
#endif

    /* chkkbd() leaves the keys alone in these cases */
    if (gl_play || (ws_front->ws_mowner->p_cda->c_q.c_cnt >= KBD_SIZE))
        keys = -1;
    else
        keys = kstate & 0x000f;

    flag = my_wake_flag(me);
    *flag = 0;                  /* still with the lock: nothing gets lost */
    depth = unlock_all();
    why = spr_sleep(flag, (WORD *)&fpcnt, keys, (me == sm_pid) ? SPR_SLEEP_MS : SPR_LONG_MS);
    *flag = 1;
    relock(depth);
    indisp = 1;

    /*
     * This is said once.  Our child may have ended: look now, since we may
     * have something to run when we return.  And somebody has to clean up.
     */
    if (why & SPR_EV_EXIT)
    {
        mint_children(me);
        mint_late = TRUE;
    }

    return (why == 0);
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
        p->p_title[0] = '\0';
        p->p_flags &= ~(AP_APTERM|AP_HADMENU|AP_LONGN);  /* and what it told us */
        return ret;
    }

#if CONF_WITH_WORKSPACES
    place_nice(p, 0);           /* the program would inherit it */
#endif
    me = carrier;
    carrier_cur = p;
    carrier_parent = me;
    depth = unlock_all();

    ret = dos_exec_raw(mode, pcspec, pcmdln, segenv);

    relock(depth);
    carrier = me;
    carrier_parent = -1;
    p->p_boost = 0;             /* that was the program's */
    carrier_cur = p;
#if CONF_WITH_WORKSPACES
    ws_home(p);
#endif
    make_current(p);
    p->p_mntree = NULL;         /* the program's menu bar has gone with it */
    p->p_title[0] = '\0';
    p->p_flags &= ~(AP_APTERM|AP_HADMENU|AP_LONGN);  /* and what it told us */

    return ret;
}
