/*
 * deskwall.c - a picture behind the desktop (SpriNTtoMac)
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * The pictures are in a folder of the Mac, which knows how to read them: its
 * host/wall.c gives us one in the size and with the pixels of our screen.  The AES
 * draws it, as the root of the desktop's tree is a G_PICTURE: icons and windows
 * are drawn as always.  This is for screens with 16 and 32 bits.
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
#include "desk_rsc.h"
#include "deskapp.h"
#include "deskfpd.h"
#include "deskwin.h"
#include "deskinf.h"
#include "deskdir.h"
#include "deskrez.h"
#include "desksupp.h"
#include "deskwall.h"
#include "deskext.h"
#include "biosbind.h"
#include "nls.h"
#include "intmath.h"
#include "optimize.h"

/* the natives of host/wall.c */
#define MV_WALLS    40
#define MV_WALLNAME 41
#define MV_WALL     42

enum { FIT_WIDTH, TILE, ALL_OF_IT, FILL };
enum { NONE_AT_ALL, ANY, THIS_ONE };

#define LEN_NAME    64

/* These are for workspace 1.  The AES keeps the names of the others: WSO_WALL; as long as the
 * user has not chosen one there, the Mac takes another picture for each, so that one sees
 * where one is
 */
static WORD kind = THIS_ONE;            /* what the user wants; at first the picture of this release */
static WORD how = FILL;
static char wanted[LEN_NAME] = "Whiteinch";
static WORD solid = 70;                 /* our windows, in per cent */

static FDB wall;                        /* fd_addr NULL: there is none */
static LONG is_want;                    /* what we have asked for */
static WORD is_kind, is_how;            /* what is in it */
static LONG is_n;                       /* 1 + number */

static LONG feature;                    /* the native feature SPRINTTOMAC, -1: none */

#ifdef __SPRINT64__
#define wall_nfid       nf_id
#define wall_nf         nf_call
#else
LONG wall_nfid(const char *name);
LONG wall_nf(LONG what, ...);

__asm__(
    ".text\n"
    "_wall_nfid:\n"
    "       .word   0x7300\n"
    "       rts\n"
    "_wall_nf:\n"
    "       .word   0x7301\n"
    "       rts\n"
);
#endif


BOOL wall_can(void)
{
    ULONG *jar;

    if (!feature)
    {
        feature = -1;
        jar = (ULONG *)Setexc(0x5a0/4, -1L);
        for ( ; jar && jar[0]; jar += 2)
            if (jar[0] == 0x5f5f4e46UL)     /* __NF */
                feature = wall_nfid("SPRINTTOMAC");
        /* the AES must know what a G_PICTURE is */
        if (!feature || !shel_write(SHW_WORKSPACE, WSO_PICTURE, 0, NULL, NULL))
            feature = -1;
    }

    return (feature > 0) && ((gl_nplanes == 16) || (gl_nplanes == 32));
}


/* another native of the Mac, with up to five arguments; 0 without one */
LONG wall_native(LONG what, LONG a, LONG b, LONG c, const void *d, LONG e)
{
    return wall_can() ? wall_nf(feature + what, a, b, c, d, e) : 0;
}


/* the number of the picture with that name, or -1 */
static LONG find(const char *name)
{
    char buf[LEN_NAME];
    LONG i, n = wall_nf(feature + MV_WALLS);

    for (i = 0; i < n; i++)
        if (wall_nf(feature + MV_WALLNAME, i, buf, (LONG)LEN_NAME) && (strcmp(buf, name) == 0))
            return i;

    return -1;
}


/* the picture with this name, in this size, for a G_PICTURE; its memory is to be freed.  NULL: none */
void *wall_named(const char *name, FDB *pic, WORD w, WORD h)
{
    LONG n;

    if (!wall_can() || ((n = find(name)) < 0))
        return NULL;
    pic->fd_w = w = (w + 15) & ~15;
    pic->fd_h = h;
    pic->fd_wdwidth = w / 16;
    pic->fd_stand = 0;
    pic->fd_nplanes = gl_nplanes;
    pic->fd_addr = dos_alloc_anyram((LONG)pic->fd_wdwidth * 2 * gl_nplanes * h);
    if (!pic->fd_addr)
        return NULL;
    if (!wall_nf(feature + MV_WALL, n, pic->fd_addr, (LONG)w, (LONG)h, (LONG)gl_nplanes, (LONG)FILL))
    {
        dos_free(pic->fd_addr);
        return NULL;
    }

    return pic->fd_addr;
}


/* our workspace; and the name of its picture, if it has one of its own */
static WORD own(char *name)
{
    WORD n;

    name[0] = '\0';
    n = shel_write(SHW_WORKSPACE, WSO_WALL, 0, name, NULL);

    return (n & 0x4000) ? n & 0x3fff : 1;
}


/* get it, if it is not there yet */
static void load(BOOL another)
{
    LONG n = -1, want;
    char name[LEN_NAME];
    WORD here = own(name), layout = how;

    if (((kind == NONE_AT_ALL) && !name[0]) || !wall_can())
    {
        if (wall.fd_addr)
            dos_free(wall.fd_addr);
        wall.fd_addr = NULL;
        return;
    }
    if (name[0])
        n = find(name);
    if (n >= 0)
        here = 1;                       /* this one, and not another */
    else if (kind == THIS_ONE)
    {
        n = find(wanted);
        if (n < 0)                      /* it is gone: any other */
            another = !wall.fd_addr;
    }
    if (wall.fd_addr && !another && (is_kind == kind) && (is_how == how)
     && (((kind == ANY) && (n < 0)) || (is_want == (((LONG)here << 16) | (n + 1)))))
        return;

    if (!wall.fd_addr)
    {
        wall.fd_w = gl_width;
        wall.fd_h = gl_height;
        wall.fd_wdwidth = (gl_width + 15) / 16;
        wall.fd_stand = 0;
        wall.fd_nplanes = gl_nplanes;
        wall.fd_addr = dos_alloc_anyram((LONG)wall.fd_wdwidth * 2 * gl_nplanes * gl_height);
        if (!wall.fd_addr)
            return;
    }
    /* only how it is laid out has changed: the same one again */
    if ((kind == ANY) && !another && is_n)
        n = is_n - 1;
    if (here > 1)
        layout |= here << 8;
    want = ((LONG)here << 16) | (n + 1);
    is_n = wall_nf(feature + MV_WALL, n, wall.fd_addr, (LONG)wall.fd_wdwidth * 16, (LONG)gl_height,
                   (LONG)gl_nplanes, (LONG)layout);
    is_want = want;
    is_kind = kind;
    is_how = how;
    if (!is_n)
    {
        dos_free(wall.fd_addr);
        wall.fd_addr = NULL;
    }
}


/* the root has its pattern already */
void wall_background(void)
{
    OBJECT *root = G.g_screen + DROOT;

    load(FALSE);
    root->ob_type = wall.fd_addr ? G_PICTURE : G_BOX;
    if (wall.fd_addr)
        root->ob_spec = (LONG)&wall;
}


/*
 * A program has chosen the picture of this workspace.  For the first one it is as if that
 * had been done in our dialog: so it is saved with the desktop, too.
 */
void wall_chosen(void)
{
    char name[LEN_NAME];

    if (wall_can() && (own(name) == 1) && name[0] && (find(name) >= 0))
    {
        strcpy(wanted, name);
        kind = THIS_ONE;
        shel_write(SHW_WORKSPACE, WSO_WALL, 0x4000, "", NULL);
    }
    wall_background();
}


/* the AES tells Apps, whose windows look the same */
static void tell_solid(void)
{
    shel_write(SHW_WORKSPACE, WSO_SETTING, (AIS_DESK << 8) | solid, NULL, NULL);
}


/* one sees through the background of our windows, if the AES has them as layers */
void wall_glass(WORD handle)
{
    if (wall_can())
        wind_set(handle, WF_GLASS, solid, GLASS_BLUR | GLASS_MOST, 0, 0);
}


/* ---- EMUDESK.INF: #J what how solid name@ ---- */

char *wall_read(char *pcurr)
{
    WORD i, k, h, number;
    char other[LEN_NAME], *to = wanted;

    pcurr = scan_2(pcurr, &k);
    number = k >> 4;
    if (number > 1)                     /* the name for another workspace, and nothing else */
    {
        pcurr = scan_2(pcurr, &h);
        pcurr = scan_2(pcurr, &h);
        to = other;
        goto read_name;
    }
    pcurr = scan_2(pcurr, &h);
    pcurr = scan_2(pcurr, &solid);
    if ((solid < 10) || (solid > 100))
        solid = 70;
    tell_solid();
    kind = ((k >= NONE_AT_ALL) && (k <= THIS_ONE)) ? k : ANY;
    how = ((h == TILE) || (h == FIT_WIDTH)) ? h : FILL;
read_name:
    while (*pcurr == ' ')
        pcurr++;
    for (i = 0; *pcurr && (*pcurr != '@') && (*pcurr != '\r') && (*pcurr != '\n'); pcurr++)
        if (i < LEN_NAME - 1)
            to[i++] = *pcurr;
    to[i] = '\0';
    if (number > 1)
    {
        char name[LEN_NAME];

        /* the first desktop reads it for all; later ones do not undo what has been chosen since */
        if (shel_write(SHW_WORKSPACE, WSO_WALL, number, name, NULL) && !name[0])
            shel_write(SHW_WORKSPACE, WSO_WALL, 0x4000 | number, other, NULL);
    }

    return pcurr;
}


char *wall_write(char *pcurr)
{
    char name[LEN_NAME];
    WORD i;

    pcurr += sprintf(pcurr, "#J %02X %02X %02X %s@\r\n", kind, how, solid, wanted);
    for (i = 2; i <= 9; i++)
    {
        name[0] = '\0';
        if (shel_write(SHW_WORKSPACE, WSO_WALL, i, name, NULL) && name[0])
            pcurr += sprintf(pcurr, "#J %02X %02X %02X %s@\r\n", (i << 4) | THIS_ONE, how, solid, name);
    }

    return pcurr;
}


/* ---- the dialog ---- */

#define LINES       8
#define SOLIDS      5                   /* choices for our windows */
#define SHOWN       26                  /* letters of a name */

enum
{
    WD_ROOT, WD_TITLE, WD_KINDS, WD_ANY, WD_THIS, WD_NONE,
    WD_LIST, WD_LINE, WD_UP = WD_LINE + LINES, WD_DOWN, WD_FRAME, WD_VIEW,
    WD_HOWS, WD_FILL, WD_FIT, WD_TILE, WD_TWINDOWS, WD_WINDOWS, WD_WINDOW, WD_COLOURS = WD_WINDOW + SOLIDS, WD_OK, WD_CANCEL, WD_OBJECTS
};

/* a small one to look at; NULL: there is none */
static void view(OBJECT *tree, FDB *small, LONG n)
{
    BOOL ok = small->fd_addr && (n >= 0)
        && wall_nf(feature + MV_WALL, n, small->fd_addr, (LONG)small->fd_w, (LONG)small->fd_h,
                   (LONG)gl_nplanes, (LONG)ALL_OF_IT);

    tree[WD_VIEW].ob_type = ok ? G_PICTURE : G_BOX;
    tree[WD_VIEW].ob_spec = ok ? (LONG)small : 0x00001141L;
}


static void fill_list(OBJECT *tree, char text[LINES][SHOWN + 2], LONG top, LONG chosen, LONG count)
{
    WORD i;

    for (i = 0; i < LINES; i++)
    {
        text[i][0] = ' ';
        text[i][1] = '\0';
        if (top + i < count)
            wall_nf(feature + MV_WALLNAME, top + i, text[i] + 1, (LONG)SHOWN);
        tree[WD_LINE + i].ob_state = ((top + i == chosen) && (chosen >= 0)) ? SELECTED : NORMAL;
    }
}


static void choose(OBJECT *tree, WORD first, WORD n, WORD obj)
{
    WORD i;

    for (i = first; i < first + n; i++)
        tree[i].ob_state &= ~SELECTED;
    tree[obj].ob_state |= SELECTED;
}


/* TRUE: draw the desktop again */
WORD wall_dialog(void)
{
    static char text[LINES][SHOWN + 2];
    static const WORD part[SOLIDS] = { 100, 85, 70, 55, 40 };
    static char *const label[SOLIDS] = { "100%", "85%", "70%", "55%", "40%" };
    WNODE *pw;
    OBJECT tree[WD_OBJECTS];
    FDB small;
    LONG count, chosen, top = 0;
    WORD i, obj, ret = FALSE, here;
    char name[LEN_NAME];

    here = own(name);
    count = wall_nf(feature + MV_WALLS);
    chosen = name[0] ? find(name) : (wanted[0] && (here == 1)) ? find(wanted) : -1;
    if ((chosen < 0) && is_n && (is_n <= count))
        chosen = is_n - 1;              /* the one that is there now */
    if (chosen >= 0)
        top = max(0, min(chosen - LINES / 2, count - LINES));

    mac_object(tree, WD_ROOT, NIL, G_BOX, FL3DBAK, 69888L, 0, 0, 60, 21);
    rsrc_obfix(tree, WD_ROOT);
    tree[WD_ROOT].ob_state = OUTLINED;
    mac_object(tree, WD_TITLE, WD_ROOT, G_STRING, NONE, (LONG)_("Desktop background"), 1, 1, 58, 1);
    tree[WD_TITLE].ob_state = 0xff00|WHITEBAK;
    mac_object(tree, WD_KINDS, WD_ROOT, G_IBOX, NONE, 0L, 2, 3, 56, 1);
    mac_object(tree, WD_ANY, WD_KINDS, G_BUTTON, SELECTABLE|RBUTTON|FL3DIND, (LONG)_("Any picture"), 0, 0, 17, 1);
    mac_object(tree, WD_THIS, WD_KINDS, G_BUTTON, SELECTABLE|RBUTTON|FL3DIND, (LONG)_("This picture"), 19, 0, 17, 1);
    mac_object(tree, WD_NONE, WD_KINDS, G_BUTTON, SELECTABLE|RBUTTON|FL3DIND, (LONG)_("No picture"), 38, 0, 17, 1);
    tree[(kind == ANY) ? WD_ANY : (kind == THIS_ONE) ? WD_THIS : WD_NONE].ob_state |= SELECTED;

    mac_object(tree, WD_LIST, WD_ROOT, G_BOX, NONE, 0x00ff1100L, 2, 5, SHOWN + 1, LINES);
    for (i = 0; i < LINES; i++)
        mac_object(tree, WD_LINE + i, WD_LIST, G_STRING, TOUCHEXIT, (LONG)text[i], 0, i, SHOWN + 1, 1);
    mac_object(tree, WD_UP, WD_ROOT, G_BOXCHAR, TOUCHEXIT|FL3DIND|FL3DBAK, 0x01ff1100L, SHOWN + 3, 5, 2, 1);
    mac_object(tree, WD_DOWN, WD_ROOT, G_BOXCHAR, TOUCHEXIT|FL3DIND|FL3DBAK, 0x02ff1100L, SHOWN + 3, 4 + LINES, 2, 1);
    mac_object(tree, WD_FRAME, WD_ROOT, G_BOX, NONE, 0x00ff1100L, SHOWN + 7, 5, 25, LINES);
    mac_object(tree, WD_VIEW, WD_ROOT, G_BOX, NONE, 0x00001141L, SHOWN + 7, 5, 25, LINES);

    mac_object(tree, WD_HOWS, WD_ROOT, G_IBOX, NONE, 0L, 2, 14, 56, 1);
    mac_object(tree, WD_FILL, WD_HOWS, G_BUTTON, SELECTABLE|RBUTTON|FL3DIND, (LONG)_("Fill the screen"), 0, 0, 17, 1);
    mac_object(tree, WD_FIT, WD_HOWS, G_BUTTON, SELECTABLE|RBUTTON|FL3DIND, (LONG)_("Fit to width"), 19, 0, 17, 1);
    mac_object(tree, WD_TILE, WD_HOWS, G_BUTTON, SELECTABLE|RBUTTON|FL3DIND, (LONG)_("Tile"), 38, 0, 17, 1);
    tree[(how == TILE) ? WD_TILE : (how == FIT_WIDTH) ? WD_FIT : WD_FILL].ob_state |= SELECTED;
    mac_object(tree, WD_TWINDOWS, WD_ROOT, G_STRING, NONE, (LONG)_("Windows solid:"), 2, 16, 14, 1);
    mac_object(tree, WD_WINDOWS, WD_ROOT, G_IBOX, NONE, 0L, 21, 16, 36, 1);
    for (i = 0; i < SOLIDS; i++)
    {
        mac_object(tree, WD_WINDOW + i, WD_WINDOWS, G_BUTTON, SELECTABLE|RBUTTON|FL3DIND, (LONG)label[i], i * 7, 0, 6, 1);
        if ((solid <= part[i]) && ((i == SOLIDS - 1) || (solid > part[i+1])))
            tree[WD_WINDOW + i].ob_state |= SELECTED;
    }
    mac_object(tree, WD_COLOURS, WD_ROOT, G_BUTTON, SELECTABLE|EXIT|FL3DIND|FL3DBAK, (LONG)_("Colours..."), 2, 19, 17, 1);
    mac_object(tree, WD_OK, WD_ROOT, G_BUTTON, SELECTABLE|EXIT|DEFAULT|FL3DIND|FL3DBAK, (LONG)_("OK"), 38, 19, 8, 1);
    mac_object(tree, WD_CANCEL, WD_ROOT, G_BUTTON, SELECTABLE|EXIT|FL3DIND|FL3DBAK|LASTOB, (LONG)_("Cancel"), 49, 19, 8, 1);

    /* whole words for each line of the small picture */
    small.fd_w = tree[WD_VIEW].ob_width & ~15;
    small.fd_h = tree[WD_VIEW].ob_height;
    small.fd_wdwidth = small.fd_w / 16;
    small.fd_stand = 0;
    small.fd_nplanes = gl_nplanes;
    small.fd_addr = dos_alloc_anyram((LONG)small.fd_wdwidth * 2 * gl_nplanes * small.fd_h);
    tree[WD_VIEW].ob_width = tree[WD_FRAME].ob_width = small.fd_w;

    fill_list(tree, text, top, chosen, count);
    view(tree, &small, chosen);
    start_dialog(tree);
    while (1)
    {
        obj = form_do(tree, 0) & 0x7fff;
        if ((obj == WD_OK) || (obj == WD_CANCEL) || (obj == WD_COLOURS))
            break;
        if ((obj == WD_UP) && (top > 0))
            top--;
        else if ((obj == WD_DOWN) && (top + LINES < count))
            top++;
        else if ((obj >= WD_LINE) && (obj < WD_LINE + LINES) && (top + obj - WD_LINE < count))
        {
            chosen = top + obj - WD_LINE;
            choose(tree, WD_ANY, 3, WD_THIS);
            view(tree, &small, chosen);
            draw_fld(tree, WD_VIEW);
            draw_fld(tree, WD_KINDS);
        }
        else
            continue;
        fill_list(tree, text, top, chosen, count);
        draw_fld(tree, WD_LIST);
    }
    end_dialog(tree);
    if (small.fd_addr)
        dos_free(small.fd_addr);

    if (obj == WD_COLOURS)
        return WALL_COLOURS;
    if (obj == WD_OK)
    {
        if ((here > 1) && (tree[WD_THIS].ob_state & SELECTED) && (chosen >= 0))
        {
            /* only behind this workspace */
            wall_nf(feature + MV_WALLNAME, chosen, name, (LONG)LEN_NAME);
            shel_write(SHW_WORKSPACE, WSO_WALL, 0x4000, name, NULL);
            chosen = -1;
        }
        else
        {
            if (name[0])
                shel_write(SHW_WORKSPACE, WSO_WALL, 0x4000, "", NULL);
            kind = (tree[WD_ANY].ob_state & SELECTED) ? ANY
            : ((tree[WD_THIS].ob_state & SELECTED) && (chosen >= 0)) ? THIS_ONE : NONE_AT_ALL;
        }
        for (i = 0; i < SOLIDS; i++)
            if (tree[WD_WINDOW + i].ob_state & SELECTED)
            {
                ret = (solid != part[i]);
                solid = part[i];
            }
        tell_solid();
        for (pw = G.g_wfirst; pw; pw = pw->w_next)
            if (pw->w_id)
                wall_glass(pw->w_id);
        i = (tree[WD_TILE].ob_state & SELECTED) ? TILE : (tree[WD_FIT].ob_state & SELECTED) ? FIT_WIDTH : FILL;
        if (chosen >= 0)
            wall_nf(feature + MV_WALLNAME, chosen, wanted, (LONG)LEN_NAME);
        /* "any" again, and nothing else has changed: another one */
        ret = !ret && (kind == ANY) && (is_kind == ANY) && (i == how);
        how = i;
        graf_mouse(HGLASS, NULL);
        load(ret);
        graf_mouse(ARROW, NULL);
        ret = TRUE;
    }

    return ret;
}

#endif /* CONF_WITH_WALLPAPER */
