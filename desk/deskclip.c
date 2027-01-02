/*
 * deskclip.c - files and folders: cut, copy and paste, also to and from the Mac
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

/*
 * Only in the desktop of SpriNTtoMac.  What is cut or copied is kept by the
 * Mac's side (host/files.c), which also puts it on the Mac's clipboard, so all
 * desktops and the Finder have the same.  Files of the Mac are in a folder of
 * drive C while they are pasted.  The work is done as for dragged icons, with
 * the same dialog.
 */
#include "emutos.h"
#include "string.h"
#include "obdefs.h"
#include "gemdos.h"
#include "aesdefs.h"
#include "aesbind.h"
#include "deskconf.h"
#include "deskbind.h"
#include "deskapp.h"
#include "deskfpd.h"
#include "deskwin.h"
#include "deskglob.h"
#include "deskfun.h"
#include "deskdir.h"
#include "desksupp.h"
#include "deskmain.h"
#include "desk_rsc.h"
#include "cookie.h"
#include "gembind.h"
#include "biosbind.h"
#include "miscutil.h"
#include "nls.h"
#include "optimize.h"
#include "deskclip.h"
#include "deskext.h"
#include "deskpro.h"

#if CONF_WITH_WALLPAPER

#define NF_FILES    110
#define F_BEGIN     0
#define F_ADD       1
#define F_END       2
#define F_ASK       3
#define F_READY     4
#define F_NAME      5
#define F_OVER      6
#define LEN_NAME    300                 /* F_NAME writes up to that many bytes */
#define LONGEST_WAIT 60                 /* seconds: macOS may ask the user if we may look at the clipboard */

WORD clip_first;

static const char *const clip_text[CLIP_ITEMS] = { "-", "  Cut", "  Copy", "  Paste" };
static const char clip_key[CLIP_ITEMS] = { 0, 'X', 'C', 'V' };
static BOOL clip_has[CLIP_ITEMS];
static const char *const cpu_text[CPU_ITEMS] = { N_("  Open natively"), N_("  Open as 68030") };
#define CPUITEM     (clip_first+CLIP_ITEMS)
WORD cpu_items;                         /* CPU_ITEMS, or 0: only for tests, with "setenv DESKCPU 1" in SPRINT.CNF */

#ifdef __SPRINT64__
#define clip_nf_id      nf_id
#define clip_nf_call    nf_call
#else
LONG clip_nf_id(const char *name);
LONG clip_nf_call(LONG what, ...);
__asm__(
    ".text\n"
    "       .globl  _clip_nf_id, _clip_nf_call\n"
    "_clip_nf_id:\n"
    "       .word   0x7300\n"
    "       rts\n"
    "_clip_nf_call:\n"
    "       .word   0x7301\n"
    "       rts\n"
);
#endif

/* the Mac's side.  0 also if there is none */
static LONG host(LONG op, LONG a, LONG b)
{
    static LONG nf = -1;
    struct cookie *jar;

    if (nf == -1)
    {
        nf = 0;
        for (jar = (struct cookie *)Setexc(0x5a0/4, -1L); jar && jar->tag; jar++)
            if (jar->tag == 0x5f5f4e46L)        /* __NF */
                nf = clip_nf_id("SPRINTTOMAC");
    }

#ifdef __SPRINT64__
    if (nf && ((op == F_ADD) || (op == F_NAME)))    /* a text: in the machine's memory */
    {
        static char *box;
        LONG ret;

        if (!box && !(box = dos_alloc_anyram(1024)))
            return 0;
        box[0] = '\0';
        if (op == F_ADD)
            strlcpy(box, (char *)a, 1024);
        ret = nf_call(nf + NF_FILES, op, box, b);
        if (op == F_NAME)
            strlcpy((char *)a, box, LEN_NAME);
        return ret;
    }
    return nf ? nf_call(nf + NF_FILES, op, NULL, b) : 0;
#else
    return nf ? clip_nf_call(nf + NF_FILES, op, a, b) : 0;
#endif
}


/*
 *  the menu: an array of its own, as there is no room behind the one of the
 *  resource.  The items go above the line above "Delete"
 */
OBJECT *clip_menu(OBJECT *tree)
{
    OBJECT *menu, *obj;
    char *p = NULL;
    WORD i, n, box, last = MASKITEM, next = tree[MASKITEM].ob_next;

    shel_envrn((char *)&p, "DESKCPU=");
    cpu_items = (p && (*p == '1')) ? CPU_ITEMS : 0;

    for (n = 0; !(tree[n].ob_flags & LASTOB); n++)
        ;
    n++;
    menu = dos_alloc_anyram((n + CLIP_ITEMS + cpu_items) * sizeof(OBJECT));
    if (!menu)
        return tree;
    memcpy(menu, tree, n * sizeof(OBJECT));
    menu[n-1].ob_flags &= ~LASTOB;
    clip_first = n;

    for (i = OPENITEM; menu[i].ob_next > i; i = menu[i].ob_next)
        ;
    box = menu[i].ob_next;
    for (i = next; i != box; i = menu[i].ob_next)       /* what is below moves down */
        menu[i].ob_y += CLIP_ITEMS;
    menu[box].ob_height += CLIP_ITEMS;

    for (i = 0; i < CLIP_ITEMS; i++)
    {
        obj = menu + n + i;
        *obj = menu[MASKITEM];
        obj->ob_y = menu[MASKITEM].ob_y + 1 + i;
        obj->ob_flags = NONE;
        obj->ob_state = i ? NORMAL : DISABLED;
        obj->ob_spec = (LONG)clip_text[i];
        menu[last].ob_next = n + i;
        last = n + i;
    }
    menu[last].ob_next = next;

    for (i = menu[OPENITEM].ob_next; i != box; i = menu[i].ob_next)
        menu[i].ob_y += cpu_items;
    menu[box].ob_height += cpu_items;
    next = menu[OPENITEM].ob_next;
    last = OPENITEM;
    for (i = 0; i < cpu_items; i++)
    {
        obj = menu + CPUITEM + i;
        *obj = menu[OPENITEM];
        obj->ob_y += 1 + i;
        obj->ob_flags = NONE;
        obj->ob_state = DISABLED;
        obj->ob_spec = (LONG)_(cpu_text[i]);
        menu[last].ob_next = CPUITEM + i;
        last = CPUITEM + i;
    }
    menu[last].ob_next = next;
    menu[CPUITEM + cpu_items - 1].ob_flags = LASTOB;

    return menu;
}


void clip_shortcuts(OBJECT *tree)
{
    WORD i, k;
    char *p;

    for (i = 1; clip_first && (i < CLIP_ITEMS); i++)
    {
        OBJECT *obj = tree + clip_first + i;

        clip_has[i] = TRUE;
        for (k = 0; k < NUM_SHORTCUTS; k++)
            if (menu_shortcuts[k] == clip_key[i])
                clip_has[i] = FALSE;
        p = (char *)obj->ob_spec + (obj->ob_width+CHAR_WIDTH-1)/CHAR_WIDTH - SHORTCUT_SIZE;
        p[0] = clip_has[i] ? '^' : ' ';
        p[1] = clip_has[i] ? clip_key[i] : ' ';
    }
}


WORD clip_shortcut(OBJECT *tree, WORD letter)
{
    WORD i;

    for (i = 1; clip_first && (i < CLIP_ITEMS); i++)
        if (clip_has[i] && (letter == clip_key[i]))
            return (tree[clip_first+i].ob_state & DISABLED) ? -1 : clip_first + i;

    return -1;
}


/* the file that is selected, if it is one */
static BOOL selected_file(char *path)
{
    WNODE *pw = win_find(G.g_cwin);
    FNODE *fn = pw ? pn_selected(pw) : NULL;

    if (!fn || (fn->f_attr & FA_SUBDIR))
        return FALSE;
    strcpy(path, pw->w_pnode.p_spec);
    strcpy(filename_start(path), fn->f_name);

    return TRUE;
}


void clip_enable(OBJECT *tree, WORD selected, BOOL window)
{
    char path[LEN_DPATH];
    WORD i, two;

    if (!clip_first)
        return;
    two = cpu_items && (selected == 1) && selected_file(path) && fat_cpu(path);
    for (i = 0; i < cpu_items; i++)
        menu_ienable(tree, CPUITEM + i, two);
    menu_ienable(tree, CUTITEM, selected > 0);
    menu_ienable(tree, COPYITEM, selected > 0);
    menu_ienable(tree, PASTITEM, window);
}


static void take(WNODE *pw, BOOL cut)
{
    char path[LEN_DPATH];
    FNODE *fn;

    host(F_BEGIN, cut, 0);
    for (fn = pw->w_pnode.p_flist; fn; fn = fn->f_next)
    {
        if (!fnode_is_selected(fn))
            continue;
        strcpy(path, pw->w_pnode.p_spec);
        strcpy(filename_start(path), fn->f_name);
        host(F_ADD, (LONG)path, 0);
    }
    host(F_END, 0, 0);
}


static void paste(WNODE *pw)
{
    char *name = dos_alloc_anyram(LEN_NAME);
    char from[LEN_DPATH], to[LEN_DPATH];
    PNODE *pn = NULL;
    FNODE *fn;
    LONG i;
    WORD state = 0, n = 0;
    BOOL done = FALSE;

    if (!name)
    {
        malloc_fail_alert();
        return;
    }
    strcpy(to, pw->w_pnode.p_spec);

    desk_busy_on();
    host(F_ASK, 0, 0);
    for (i = 0; !state && (i < LONGEST_WAIT * 20); i++)
    {
        evnt_timer(50, 0);
        state = (WORD)host(F_READY, 0, 0);
    }

    if ((state == 2) || (state == 3))
    {
        for (i = 0; host(F_NAME, (LONG)name, i); i++)
        {
            char *p = filename_start(name);

            if (!pn)                    /* all of them are in the same folder */
            {
                if (p - name + 4 >= LEN_ZPATH)
                    break;
                memcpy(from, name, p - name);
                strcpy(from + (p - name), "*.*");
                pn = pn_open(from, NULL);
                if (!pn)
                    break;
                pn_active(pn, FALSE);
            }
            for (fn = pn->p_flist; fn; fn = fn->f_next)
                if (!fn->f_selected && !strcmp(fn->f_name, p))
                {
                    fn->f_selected = TRUE;
                    n++;
                    break;
                }
        }
    }
    desk_busy_off();

    if (n)
        done = fun_op((state == 3) ? OP_MOVE : OP_COPY, -1, pn, to);
    if (pn)
        pn_close(pn);
    host(F_OVER, done && (state == 3), 0);
    dos_free(name);

    if (done)
    {
        if (state == 3)
            fun_rebld(from);
        fun_rebld(to);
    }
    else if (state == 4)
        form_alert(1, (char *)_("[1][A drive of this machine is in|one of these folders, so they|cannot be copied to it.][  OK  ]"));
    else if (!n)
        form_alert(1, (char *)_("[1][There are no files|on the clipboard.][  OK  ]"));
}


/* ---- programs with two versions ---- */

#define FAT_FLAGS   12          /* so far from the end */
#define FAT_68030   0x100L

/* the handle, and the flags at the end of the file; or -1 */
static WORD fat_open(const char *path, WORD mode, LONG *flags)
{
    LONG32 tail[3];
    WORD h = dos_open((char *)path, mode);

    if (h < 0)
        return -1;
    if ((dos_lseek(h, 2, -FAT_FLAGS) > 28) && (dos_read(h, sizeof(tail), tail) == sizeof(tail))
     && (tail[1] == BE32(0x53505249L)) && (tail[2] == BE32(0x4e543634L)) && (BE32(tail[0]) & 2))      /* SPRINT64 */
    {
        *flags = BE32(tail[0]);
        return h;
    }
    dos_close(h);

    return -1;
}


WORD fat_cpu(const char *path)
{
    LONG flags;
    WORD h = fat_open(path, 0, &flags);

    if (h < 0)
        return 0;
    dos_close(h);

    return (flags & FAT_68030) ? CPU_68030 : CPU_NATIVE;
}


void fat_set(const char *path, WORD cpu)
{
    LONG flags;
    WORD h = fat_open(path, 2, &flags);

    if (h < 0)
        return;
    flags = (cpu == CPU_68030) ? (flags | FAT_68030) : (flags & ~FAT_68030);
    dos_lseek(h, 2, -FAT_FLAGS);
    flags = BE32(flags);
    dos_write(h, 4, &flags);
    dos_close(h);
}


char *cpu_env(const char *old, WORD cpu)
{
    const char *p;
    char *env, *q;
    LONG n = 0;

    if (old)
    {
        for (p = old; *p; p += strlen(p) + 1)
            ;
        n = p - old;
    }
    env = dos_alloc_anyram(n + 24);
    if (!env)
        return NULL;
    q = env;
    if (old)
        for (p = old; *p; p += strlen(p) + 1)
            if (strncmp(p, "SPRINT_CPU=", 11))
            {
                strcpy(q, p);
                q += strlen(q) + 1;
            }
    strcpy(q, (cpu == CPU_68030) ? "SPRINT_CPU=68030" : "SPRINT_CPU=native");
    q[strlen(q) + 1] = '\0';

    return env;
}


BOOL clip_item(WORD item, WNODE *pw)
{
    if (clip_first && (item >= CPUITEM) && (item < CPUITEM + cpu_items))
    {
        if (pw)
        {
            pro_cpu = (item == CPUITEM) ? CPU_NATIVE : CPU_68030;
            do_open(pw, win_isel(G.g_screen, G.g_croot, 0));
            pro_cpu = 0;
        }
        return TRUE;
    }
    if (!clip_first || (item < clip_first) || (item >= clip_first + CLIP_ITEMS))
        return FALSE;
    if (!pw)
        return TRUE;
    if (item == PASTITEM)
        paste(pw);
    else
        take(pw, item == CUTITEM);

    return TRUE;
}

#endif /* CONF_WITH_WALLPAPER */
