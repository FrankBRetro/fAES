/*
 * deskdrop.c - icons that are dropped on another program's window: AP_DRAGDROP
 *
 * The drag and drop of MultiTOS: a message to the program, with the name of a pipe;
 * there it says which kinds of data it likes, and gets "ARGS", the paths.
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#include "emutos.h"
#include "string.h"
#include "obdefs.h"
#include "gemdos.h"
#include "bdosbind.h"
#include "aesbind.h"
#include "deskconf.h"
#include "aesdefs.h"
#include "deskbind.h"
#include "deskglob.h"
#include "deskapp.h"
#include "deskfpd.h"
#include "deskwin.h"
#include "deskfun.h"
#include "desksupp.h"
#include "optimize.h"
#include "deskmain.h"
#include "deskdrop.h"

#define AP_DRAGDROP 63
#define DD_WAIT     80                  /* times 50 ms: 4 seconds for an answer */

/* TRUE: so many bytes are there to be read */
#ifdef __SPRINT64__
#define FINSTAT(h)          d64_dos(0x105, "w", (int)(h))
#define PIPESIGNAL(what)    (-1L)       /* a write says it */
#define WIRE                PACKED
#else
#define FINSTAT(h)          trap1(0x105, h)
#define PIPESIGNAL(what)    trap1(0x112, 13, what)
#define WIRE
#endif

static BOOL dd_wait(WORD h, LONG n)
{
    WORD i;
    LONG have;

    for (i = 0; i < DD_WAIT; i++)
    {
        have = FINSTAT(h);
        if (have >= n)
            return TRUE;
        if (have < 0)
            return FALSE;
        evnt_timer(50, 0);
    }

    return FALSE;
}


static BOOL dd_yes(WORD h)
{
    char c;

    return dd_wait(h, 1) && (Fread(h, 1L, &c) == 1) && (c == 0);
}


/*
 * one more path, after the n characters that are there: a blank between them, single
 * quotes around one with blanks, and a quote in a name twice; to NULL: only count
 */
static LONG dd_put(char *to, LONG n, const char *path, BOOL folder)
{
    const char *s;
    BOOL quote = strchr(path, ' ') || strchr(path, '\'');

#define PUT(c)  do { if (to) to[n] = (c); n++; } while (0)
    if (n)
        PUT(' ');
    if (quote)
        PUT('\'');
    for (s = path; *s; s++)
    {
        if (*s == '\'')
            PUT('\'');
        PUT(*s);
    }
    if (folder && (s > path) && (s[-1] != '\\'))
        PUT('\\');                      /* a folder ends with a backslash */
    if (quote)
        PUT('\'');
#undef PUT

    return n;
}


/* the paths of all that is selected in window src, or on the desktop */
static LONG dd_paths(WORD src, char *to)
{
    char path[LEN_DPATH];
    WNODE *pw = win_find(src);
    FNODE *fn;
    ANODE *pa;
    WORD obj;
    LONG n = 0;

    if (src != DESKWH)
    {
        for (fn = pw ? pw->w_pnode.p_flist : NULL; fn; fn = fn->f_next)
        {
            if (!fnode_is_selected(fn))
                continue;
            strcpy(path, pw->w_pnode.p_spec);           /* C:\MUSIC\*.* */
            strcpy(filename_start(path), fn->f_name);
            n = dd_put(to, n, path, fn->f_attr & FA_SUBDIR);
        }
    }
    else
    {
        for (obj = G.g_screen[DROOT].ob_head; obj > DROOT; obj = G.g_screen[obj].ob_next)
        {
            if (!(G.g_screen[obj].ob_state & SELECTED))
                continue;
            pa = app_afind_by_id(obj);
            if (!pa)
                continue;
            if (pa->a_type == AT_ISDISK)
            {
                strcpy(path, "A:\\");
                path[0] = pa->a_letter;
                n = dd_put(to, n, path, FALSE);
            }
            else if ((pa->a_type == AT_ISFILE) || (pa->a_type == AT_ISFOLD))
                n = dd_put(to, n, pa->a_pappl, pa->a_type == AT_ISFOLD);
        }
    }
    if (n)
    {
        if (to)
            to[n] = '\0';
        n++;
    }

    return n;
}


/*
 * What is selected in window src (or DESKWH) has been dropped on window wh of another
 * program.  TRUE: it has taken that.  Without MiNT there is no U:\PIPE
 */
BOOL desk_drop(WORD wh, WORD src)
{
    static char pair[2] = { 'A', 'A' };
    char name[24], like[32], *text;
    struct { WORD len; char kind[4]; LONG32 size; char name[8]; } WIRE head;
    WORD msg[8], who, junk, i, h = -1;
    LONG n, old;
    BOOL ok = FALSE;

    if (!wind_get(wh, WF_OWNER, &who, &junk, &junk, &junk) || (who < 0) || (who == gl_apid))
        return FALSE;
    n = dd_paths(src, NULL);
    if (!n)
        return FALSE;
    text = dos_alloc_anyram(n);
    if (!text)
        return FALSE;
    dd_paths(src, text);

    strcpy(name, "U:\\PIPE\\DRAGDROP.AA");
    for (i = 0; (i < 26) && (h < 0); i++)
    {
        pair[1] = (pair[1] == 'Z') ? 'A' : pair[1] + 1;
        name[17] = pair[0];
        name[18] = pair[1];
        h = (WORD)Fcreate(name, 2);     /* 2: it goes when nobody has it open */
    }
    if (h >= 0)
    {
        old = PIPESIGNAL(1L);           /* Psignal(SIGPIPE, SIG_IGN): the other one may hang up */
        bzero(msg, sizeof(msg));
        msg[0] = AP_DRAGDROP;
        msg[1] = gl_apid;
        msg[3] = wh;
        graf_mkstate(&msg[4], &msg[5], &junk, &msg[6]);
        msg[7] = (pair[0] << 8) | pair[1];
        /* it says 0 (yes) and 32 letters: the kinds that it likes; ARGS is what we have */
        if (appl_write(who, sizeof(msg), msg) && dd_yes(h)
         && dd_wait(h, 32) && (Fread(h, 32L, like) == 32))
        {
            bzero(&head, sizeof(head));
            head.len = BE16(sizeof(head) - 2);
            memcpy(head.kind, "ARGS", 4);
            head.size = BE32(n);
            strcpy(head.name, "Files");         /* and an empty file name after it */
            if ((Fwrite(h, sizeof(head), &head) == sizeof(head)) && dd_yes(h))
                ok = (Fwrite(h, n, text) == n);
        }
        Fclose(h);
        if (old >= 0)
            PIPESIGNAL(old);
    }
    dos_free(text);

    return ok;
}
