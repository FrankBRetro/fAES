/*
 * desksvg.c - icons as SVG, with all pixels of the Mac's display (SpriNTtoMac)
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * C:\ICONS has them: DISK.SVG, FOLDER.SVG and the like, those of programs with the name of
 * the program, and in C:\ICONS\GROUPS those of the launcher's groups.  A program can also
 * bring its own: NAME.SVG beside NAME.PRG.  The AES draws them (WSO_SVG) wherever an ICONBLK
 * has the ib_pdata that we give it here; on a screen where it can't, what is at that address
 * is drawn: a copy of the usual picture.
 */

#include "emutos.h"

#if CONF_WITH_WALLPAPER

#include "string.h"
#include "obdefs.h"
#include "gsxdefs.h"
#include "aesdefs.h"
#include "aesbind.h"
#include "gemdos.h"
#include "deskbind.h"
#include "deskglob.h"
#include "deskapp.h"
#include "desksupp.h"
#include "deskfpd.h"
#include "deskwin.h"
#include "desksvg.h"
#include "ctype.h"
#include "deskwall.h"

#define ICONS       "C:\\ICONS\\"
#define MOST        300
#define LEN         14
#define BITS        128                 /* 32 x 32 */

typedef struct
{
    char name[LEN];                     /* in capitals, a group's with '=' */
    BOOL filled;
    char *text;                         /* NULL: we have looked, and there is none */
    WORD data[BITS/2];                  /* this is its ib_pdata */
} SVG;

static SVG *all[MOST];
static LONG pairs[2 * MOST];
static WORD count, npairs;
static BOOL can;


/* "NAME" of a path or a file name */
static void name_of(char *to, const char *path)
{
    const char *p, *q = path;
    WORD i;

    for (p = path; *p; p++)
        if ((*p == '\\') || (*p == ':'))
            q = p + 1;
    for (i = 0; (i < LEN - 2) && *q && (*q != '.') && (*q != ' '); i++)
        *to++ = toupper(*q++);
    *to = '\0';
}


static SVG *find(const char *name)
{
    WORD i;

    for (i = 0; i < count; i++)
        if (strcmp(all[i]->name, name) == 0)
            return all[i];

    return NULL;
}


/* G.g_wdta has the length */
static SVG *load(const char *name, char *path, LONG size)
{
    SVG *s;

    if (count == MOST)
        return NULL;
    s = dos_alloc_anyram(sizeof(SVG) + size + 1);
    if (!s)
        return NULL;
    bzero(s, sizeof(SVG));
    strlcpy(s->name, name, LEN);
    all[count++] = s;
    if (size <= 0)
        return s;
    s->text = (char *)(s + 1);
    if (dos_load_file(path, size, s->text) != size)
    {
        s->text = NULL;
        return s;
    }
    s->text[size] = '\0';
    pairs[2 * npairs] = (LONG)s->data;
    pairs[2 * npairs + 1] = (LONG)s->text;
    npairs++;

    return s;
}


static void folder(const char *dir, BOOL groups)
{
    char path[80], name[LEN + 1], *end;
    WORD ret;

    strcpy(path, dir);
    end = path + strlen(path);
    strcpy(end, "*.SVG");
    dos_sdta(&G.g_wdta);
    for (ret = dos_sfirst(path, 0); ret == 0; ret = dos_snext())
    {
        if ((G.g_wdta.d_length <= 0) || (G.g_wdta.d_length > 30000L))
            continue;
        name[0] = '=';
        name_of(name + (groups ? 1 : 0), G.g_wdta.d_fname);
        strcpy(end, G.g_wdta.d_fname);
        load(name, path, G.g_wdta.d_length);
    }
}


void svg_start(void)
{
    if (count || (gl_nplanes != 32) || !shel_write(SHW_WORKSPACE, WSO_SVG, 0, NULL, NULL))
        return;
    can = TRUE;
    folder(ICONS, FALSE);
    folder(ICONS "GROUPS\\", TRUE);
    shel_write(SHW_WORKSPACE, WSO_SVG, npairs, (char *)pairs, NULL);
}


static BOOL use(SVG *s, ICONBLK *ib)
{
    if (!s || !s->text || (ib->ib_wicon != 32) || (ib->ib_hicon != 32))
        return FALSE;
    if (!s->filled)
        memcpy(s->data, ib->ib_pdata, BITS);
    s->filled = TRUE;
    ib->ib_pdata = s->data;

    return TRUE;
}


BOOL svg_name(ICONBLK *ib, const char *name)
{
    char most[LEN];
    WORD i;

    if (!can)
        return FALSE;
    /* the file of a group has at most eight letters */
    for (i = 0; (i < ((name[0] == '=') ? 9 : 8)) && name[i]; i++)
        most[i] = toupper(name[i]);
    most[i] = '\0';

    return use(find(most), ib);
}


BOOL svg_program(ICONBLK *ib, const char *dir, const char *file)
{
    char name[LEN], path[LEN_ZPATH + 16], *p;
    SVG *s;

    if (!can)
        return FALSE;
    name_of(name, file);
    s = find(name);
    if (!s)
    {
        strlcpy(path, dir ? dir : file, LEN_ZPATH);
        for (p = path + strlen(path); (p > path) && (p[-1] != '\\'); p--)
            ;
        strcpy(p, name);
        strcat(p, ".SVG");
        dos_sdta(&G.g_wdta);
        s = load(name, path, ((dos_sfirst(path, 0) == 0) && (G.g_wdta.d_length < 30000L)) ? G.g_wdta.d_length : 0);
        shel_write(SHW_WORKSPACE, WSO_SVG, npairs, (char *)pairs, NULL);
    }

    return use(s, ib);
}


void svg_builtin(ICONBLK *ib, WORD icon)
{
    static const char *const name[] = { "DISK", "FLOPPY", "FOLDER", "TRASH", "PRINTER", "REMOVE", "PROGRAM", "DOCUMENT", "HELP" };

    if ((icon >= 0) && (icon < (WORD)ARRAY_SIZE(name)))
        svg_name(ib, name[icon]);
}


/* ---- dragging: a native of host/layer.c ---- */

#define MV_GHOST    62
enum { G_ADD, G_MOVE, G_END, G_LAND };

static LONG ghost(LONG what, WORD x, WORD y, WORD w, WORD h, const char *text)
{
    return wall_native(MV_GHOST, what, MAKE_ULONG(x, y), MAKE_ULONG(w, h), text, text ? (LONG)strlen(text) : 0L);
}


static BOOL is_icon(const OBJECT *ob)
{
    WORD type = ob->ob_type & 0xff;

    return (type == G_ICON) || (type == G_CICON);
}


static const char *text_of(const ICONBLK *ib)
{
    WORD i;

    for (i = 0; i < npairs; i++)
        if (pairs[2 * i] == (LONG)ib->ib_pdata)
            return (const char *)pairs[2 * i + 1];

    return NULL;
}


BOOL svg_hold(OBJECT *tree, WORD root)
{
    const ICONBLK *ib;
    const char *text;
    WORD obj, x, y, some = 0;

    /* AIS_FLY: the user wants to see such things */
    if (!can || (shel_write(SHW_WORKSPACE, WSO_SETTING, (AIS_FLY << 8) | 0xff, NULL, NULL) != 0x101)
     || !(shel_write(SHW_WORKSPACE, WSO_LAYERS, 2, NULL, NULL) & 1))
        return FALSE;
    for (obj = tree[root].ob_head; obj > root; obj = tree[obj].ob_next)
    {
        if (!(tree[obj].ob_state & SELECTED))
            continue;
        objc_offset(tree, obj, &x, &y);
        if (!is_icon(tree + obj))
        {
            some |= ghost(G_ADD, x, y, tree[obj].ob_width, tree[obj].ob_height, NULL);
            continue;
        }
        ib = (const ICONBLK *)tree[obj].ob_spec;
        text = text_of(ib);
        some |= ghost(G_ADD, x + ib->ib_xicon, y + ib->ib_yicon, ib->ib_wicon, ib->ib_hicon, text);
        ghost(G_ADD, x + ib->ib_xtext, y + ib->ib_ytext, ib->ib_wtext, ib->ib_htext, NULL);
    }

    return some != 0;
}


void svg_move(WORD dx, WORD dy)
{
    ghost(G_MOVE, dx, dy, 0, 0, NULL);
}


void svg_release(void)
{
    ghost(G_END, 0, 0, 0, 0, NULL);
}


void svg_land(const OBJECT *tree, WORD obj)
{
    const ICONBLK *ib = (const ICONBLK *)tree[obj].ob_spec;
    const char *text = is_icon(tree + obj) ? text_of(ib) : NULL;
    WORD x, y;

    if (!text || (shel_write(SHW_WORKSPACE, WSO_SETTING, (AIS_FLY << 8) | 0xff, NULL, NULL) != 0x101))
        return;
    objc_offset((OBJECT *)tree, obj, &x, &y);
    ghost(G_LAND, x + ib->ib_xicon, y + ib->ib_yicon, ib->ib_wicon, ib->ib_hicon, text);
}

#endif /* CONF_WITH_WALLPAPER */
