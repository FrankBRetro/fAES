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

    return nf ? clip_nf_call(nf + NF_FILES, op, a, b) : 0;
}


/*
 *  the menu: an array of its own, as there is no room behind the one of the
 *  resource.  The items go above the line above "Delete"
 */
OBJECT *clip_menu(OBJECT *tree)
{
    OBJECT *menu, *obj;
    WORD i, n, box, last = MASKITEM, next = tree[MASKITEM].ob_next;

    for (n = 0; !(tree[n].ob_flags & LASTOB); n++)
        ;
    n++;
    menu = dos_alloc_anyram((n + CLIP_ITEMS) * sizeof(OBJECT));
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
    menu[last].ob_flags = LASTOB;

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


void clip_enable(OBJECT *tree, WORD selected, BOOL window)
{
    if (!clip_first)
        return;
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


BOOL clip_item(WORD item, WNODE *pw)
{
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
