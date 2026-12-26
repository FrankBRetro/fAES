/*
 * deskrez.c - handle desktop resolution change dialog
 *
 * This file was created to support desktop resolution changes
 * for the TT and Falcon.
 *
 * Copyright (C) 2012-2025 The EmuTOS development team
 *
 * Authors:
 *  RFB    Roger Burrows
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

/* #define ENABLE_KDEBUG */

#include "emutos.h"
#include "aesbind.h"
#include "obdefs.h"
#include "optimize.h"

#include "deskbind.h"
#include "deskglob.h"
#include "deskrsrc.h"
#include "gsxdefs.h"
#include "intmath.h"
#include "desk_rsc.h"
#include "deskapp.h"
#include "deskfpd.h"
#include "deskwin.h"
#include "deskinf.h"
#include "deskfun.h"
#include "macvid.h"
#include "deskrez.h"
#include "aesdefs.h"
#include "desksupp.h"
#include "nls.h"

#include "bdosbind.h"
#include "xbiosbind.h"
#include "has.h"                /* for has_videl etc */
#include "biosdefs.h"
#include "biosext.h"


#if CONF_WITH_TT_SHIFTER

/*
 * maps TT dialog buttons to resolution
 */
#define NUM_TT_BUTTONS  5
static const WORD ttrez_from_button[NUM_TT_BUTTONS] =
    { ST_LOW, ST_MEDIUM, ST_HIGH, TT_LOW, TT_MEDIUM };

#endif /* CONF_WITH_TT_SHIFTER */

#if CONF_WITH_VIDEL

/*
 * maps Falcon dialog buttons to 'base' mode
 * note: these correspond to the VGA videomode settings; the
 * VIDEL_VERTICAL bit is inverted for RGB mode (see the code)
 */
static const WORD falconmode_from_button[] =        /*     VGA           RGB     */
    { VIDEL_80COL|VIDEL_1BPP,                       /* 640x480x2     640x400x2   */
      VIDEL_80COL|VIDEL_2BPP,                       /* 640x480x4     640x400x4   */
      VIDEL_80COL|VIDEL_4BPP,                       /* 640x480x16    640x400x16  */
      VIDEL_80COL|VIDEL_8BPP,                       /* 640x480x256   640x400x256 */
      VIDEL_80COL|VIDEL_TRUECOLOR,                  /*     n/a       640x400x64K */
      VIDEL_VERTICAL|VIDEL_80COL|VIDEL_1BPP,        /* 640x240x2     640x200x2   */
      VIDEL_VERTICAL|VIDEL_80COL|VIDEL_2BPP,        /* 640x240x4     640x200x4   */
      VIDEL_VERTICAL|VIDEL_80COL|VIDEL_4BPP,        /* 640x240x16    640x200x16  */
      VIDEL_VERTICAL|VIDEL_80COL|VIDEL_8BPP,        /* 640x240x256   640x200x256 */
      VIDEL_VERTICAL|VIDEL_80COL|VIDEL_TRUECOLOR,   /*     n/a       640x200x64K */
      VIDEL_2BPP,                                   /* 320x480x4     320x400x4   */
      VIDEL_4BPP,                                   /* 320x480x16    320x400x16  */
      VIDEL_8BPP,                                   /* 320x480x256   320x400x256 */
      VIDEL_TRUECOLOR,                              /* 320x480x64K   320x400x64K */
      VIDEL_VERTICAL|VIDEL_2BPP,                    /* 320x240x4     320x200x4   */
      VIDEL_VERTICAL|VIDEL_4BPP,                    /* 320x240x16    320x200x16  */
      VIDEL_VERTICAL|VIDEL_8BPP,                    /* 320x240x256   320x200x256 */
      VIDEL_VERTICAL|VIDEL_TRUECOLOR,               /* 320x240x64K   320x200x64K */
      VIDEL_COMPAT|VIDEL_80COL|VIDEL_1BPP,                  /* ST High */
      VIDEL_COMPAT|VIDEL_VERTICAL|VIDEL_80COL|VIDEL_2BPP,   /* ST Medium */
      VIDEL_COMPAT|VIDEL_VERTICAL|VIDEL_4BPP };             /* ST Low */

#define NUM_FALCON_BUTTONS ARRAY_SIZE(falconmode_from_button)

#endif /* CONF_WITH_VIDEL */

/* the dialog is for a new workspace: it may have the resolution we have */
static BOOL for_workspace;
BOOL other_layers;                  /* the new one: not as the setting for all says */

/*
 *  change_st_rez(): change desktop ST resolution
 *  returns:    0   user cancelled change
 *              1   user wants to change; newres is updated with new resolution.
 */
static int change_st_rez(WORD *newres)
{
#if CONF_DESK_STANDALONE
    if (for_workspace)
    {
        WORD ret;

        if (Getrez() == ST_HIGH)
        {
            *newres = ST_HIGH;
            return 1;
        }
        ret = form_alert(Getrez() ? 1 : 2, (char *)_("[2][Resolution of the|new workspace:|1: 640 x 200|2: 320 x 200][  1  |  2  |Cancel]"));
        *newres = 2 - ret;
        return ret != 3;
    }
#endif
    if (fun_alert(1,STRESOL) != 1)
        return 0;

    *newres = Getrez() ? 0 : 1;
    return 1;
}

#if CONF_WITH_TT_SHIFTER
/*
 *  change_tt_rez(): change desktop TT resolution
 *  returns:    0   user cancelled change
 *              1   user wants to change; newres is updated with new resolution.
 */
static int change_tt_rez(WORD *newres)
{
OBJECT *tree, *obj;
int i, selected;
WORD oldres;

    oldres = Getrez();
    for (i = 0; i < NUM_TT_BUTTONS; i++)
        if (oldres == ttrez_from_button[i])
            break;

    selected = i;

    /* set up dialog & display */
    tree = desk_rs_trees[ADTTREZ];
    for (i = 0, obj = tree+TTREZSTL; i < NUM_TT_BUTTONS; i++, obj++) {
        if (i == selected)
            obj->ob_state |= SELECTED;
        else obj->ob_state &= ~SELECTED;
    }

    inf_show(tree,ROOT);

    if (inf_what(tree,TTREZOK) == 0)
        return 0;

    /* look for button with SELECTED state */
    i = inf_gindex(tree,TTREZSTL,NUM_TT_BUTTONS);
    if (i < 0)                  /* paranoia */
        return 0;
    if ((i == selected) && !for_workspace)      /* no change */
        return 0;

    *newres = ttrez_from_button[i];
    return 1;
}
#endif

#if CONF_WITH_MACVID || CONF_DESK_STANDALONE
/*
 * SpriNTtoMac's own screens: any size, 16 or 32 bits.  In characters, as in a
 * resource file; made here because only the desktop for that machine has it.
 */
#define MAC_SIZES       8
enum
{
    MR_ROOT, MR_TITLE, MR_SIZES, MR_SIZE, MR_BITS = MR_SIZE + MAC_SIZES, MR_16, MR_32,
    MR_LAYERS, MR_OTHER, MR_OK, MR_CANCEL, MR_OBJECTS
};

void mac_object(OBJECT *tree, WORD i, WORD parent, UWORD type, UWORD flags, LONG spec,
                        WORD x, WORD y, WORD w, WORD h)
{
    OBJECT *obj = tree + i;

    obj->ob_head = obj->ob_tail = NIL;
    obj->ob_next = parent;
    obj->ob_type = type;
    obj->ob_flags = flags;
    obj->ob_state = NORMAL;
    obj->ob_spec = spec;
    obj->ob_x = x;
    obj->ob_y = y;
    obj->ob_width = w;
    obj->ob_height = h;
    if (parent == NIL)
        return;
    if (tree[parent].ob_head == NIL)
        tree[parent].ob_head = i;
    else
        tree[tree[parent].ob_tail].ob_next = i;
    tree[parent].ob_tail = i;
    rsrc_obfix(tree, i);
}


/* returns 0: newmode is the one, -1: cancelled, 1: one of the Falcon's or the ST's */
static int change_mac_rez(WORD now, WORD *newmode)
{
    static const UWORD widths[] = MACVID_WIDTHS, heights[] = MACVID_HEIGHTS;
    static char text[MAC_SIZES][16];
    OBJECT tree[MR_OBJECTS];
    WORD i, size, mode, layers;

    mac_object(tree, MR_ROOT, NIL, G_BOX, FL3DBAK, 69888L, 0, 0, 44, 16);
    rsrc_obfix(tree, MR_ROOT);
    tree[MR_ROOT].ob_state = OUTLINED;
    mac_object(tree, MR_TITLE, MR_ROOT, G_STRING, NONE,
        (LONG)(for_workspace ? _("Screen of the new workspace") : _("Screen of this workspace")), 1, 1, 42, 1);
    tree[MR_TITLE].ob_state = 0xff00|WHITEBAK;   /* a line under it, as in the other dialogs */
    mac_object(tree, MR_SIZES, MR_ROOT, G_IBOX, NONE, 0L, 2, 3, 20, 12);
    for (i = 0; i < MAC_SIZES; i++)
    {
        if (i)
            sprintf(text[i], "%d x %d", widths[i-1], heights[i-1]);
        else
            strcpy(text[i], _("As at start"));
        mac_object(tree, MR_SIZE + i, MR_SIZES, G_BUTTON, SELECTABLE|RBUTTON|FL3DIND, (LONG)text[i],
            0, i, 18, 1);
        tree[MR_SIZE + i].ob_y = i * (gl_hchar + gl_hchar / 2);
    }
    mac_object(tree, MR_BITS, MR_ROOT, G_IBOX, NONE, 0L, 24, 3, 18, 4);
    mac_object(tree, MR_16, MR_BITS, G_BUTTON, SELECTABLE|RBUTTON|FL3DIND, (LONG)_("65,536 colours"), 0, 0, 18, 1);
    mac_object(tree, MR_32, MR_BITS, G_BUTTON, SELECTABLE|RBUTTON|FL3DIND, (LONG)_("16 million"), 0, 0, 18, 1);
    tree[MR_32].ob_y = gl_hchar + gl_hchar / 2;
    mac_object(tree, MR_LAYERS, MR_ROOT, G_BUTTON, SELECTABLE|FL3DIND, (LONG)_("Windows as layers"), 24, 8, 18, 1);
    layers = shel_write(SHW_WORKSPACE, WSO_SETTING, (AIS_LAYERS << 8) | 0xff, NULL, NULL);
    if (!for_workspace || !layers)
        tree[MR_LAYERS].ob_flags |= HIDETREE;
    if (layers & 1)
        tree[MR_LAYERS].ob_state |= SELECTED;
    mac_object(tree, MR_OTHER, MR_ROOT, G_BUTTON, SELECTABLE|EXIT|FL3DIND|FL3DBAK, (LONG)_("Falcon or ST..."), 24, 10, 18, 1);
    mac_object(tree, MR_OK, MR_ROOT, G_BUTTON, SELECTABLE|EXIT|FL3DIND|FL3DBAK|DEFAULT, (LONG)_("OK"), 24, 13, 8, 1);
    mac_object(tree, MR_CANCEL, MR_ROOT, G_BUTTON, SELECTABLE|EXIT|FL3DIND|FL3DBAK|LASTOB, (LONG)_("Cancel"), 34, 13, 8, 1);

    size = now ? (now & MACVID_SIZES) / MACVID_SIZE : 0;
    tree[MR_SIZE + size].ob_state |= SELECTED;
    tree[(now && ((now & VIDEL_BPPMASK) == VIDEL_TRUECOLOR)) ? MR_16 : MR_32].ob_state |= SELECTED;

    inf_show(tree, ROOT);
    if (tree[MR_OTHER].ob_state & SELECTED)
        return 1;
    if (!(tree[MR_OK].ob_state & SELECTED))
        return -1;

    size = inf_gindex(tree, MR_SIZE, MAC_SIZES);
    mode = MACVID_MODE | max(size, 0) * MACVID_SIZE
        | ((tree[MR_16].ob_state & SELECTED) ? VIDEL_TRUECOLOR : MACVID_32BPP);
    other_layers = layers && (((tree[MR_LAYERS].ob_state & SELECTED) != 0) != (layers & 1));
    if ((mode == now) && !for_workspace)        /* no change */
        return -1;
    *newmode = mode;

    return 0;
}
#endif

#if CONF_WITH_VIDEL
/*
 *  change_falcon_rez(): change desktop Falcon resolution
 *  returns:    0   user cancelled change
 *              1   user wants to change; newres is set to 3, and newmode
 *                  is updated with the new video mode.
 */
static int change_falcon_rez(WORD *newres,WORD *newmode)
{
OBJECT *tree, *obj;
int i, selected;
WORD oldmode, oldbase, oldoptions;
WORD mode, monitor;

    oldmode = VsetMode(-1);
#if CONF_WITH_MACVID || CONF_DESK_STANDALONE
    /* 1024x768 with 32 bits, which no Falcon has: this is SpriNTtoMac */
    if (VgetSize(MACVID_MODE | 3 * MACVID_SIZE | MACVID_32BPP) == 1024L * 768 * 4)
    {
        i = change_mac_rez((oldmode & MACVID_MODE) ? oldmode : 0, newmode);
        if (i <= 0)
        {
            *newres = FALCON_REZ;
            return i + 1;
        }
        if (oldmode & MACVID_MODE)      /* none of these is the one we have */
            oldmode = MACVID_MODE | ((VgetMonitor() == MON_VGA) ? VIDEL_VGA : 0);
    }
#endif
    oldbase = oldmode & (VIDEL_VERTICAL|VIDEL_COMPAT|VIDEL_80COL|VIDEL_BPPMASK);
    oldoptions = oldmode & (VIDEL_OVERSCAN|VIDEL_PAL|VIDEL_VGA);
    if (!(oldoptions&VIDEL_VGA))    /* if RGB mode, */
        oldbase ^= VIDEL_VERTICAL;  /* this bit has inverted meaning */

    for (i = 0; i < NUM_FALCON_BUTTONS; i++)
        if (oldbase == falconmode_from_button[i])
            break;
    selected = i;

    /* remember monitor type */
    monitor = VgetMonitor();

    /* set up dialog & display */
    tree = desk_rs_trees[ADFALREZ];

    if (monitor != MON_VGA) {       /* fix up rez descriptions if not VGA */
        for (i = 0, obj = tree+FREZNAME; i < 4; i++, obj++)
            obj->ob_spec = (LONG) desktop_str_addr(STREZ1+i);
    }

    /*
     * if we're not compiling with 16-bit support in the VDI,
     * hide the Truecolor header text
     */
#if !CONF_WITH_VDI_16BIT && !CONF_DESK_STANDALONE     /* (that has the VDI of the ROM) */
    obj = tree + FREZTEXT;          /* this hides the "TC" header text */
    obj->ob_flags |= HIDETREE;
#endif

    for (i = 0, obj = tree+FREZLIST; i < NUM_FALCON_BUTTONS; i++, obj++) {
        mode = falconmode_from_button[i];
        if ((mode&VIDEL_BPPMASK) > VIDEL_8BPP) {
            /* hide unsupported TC modes for VGA monitors */
            if ((monitor == MON_VGA) && (mode&VIDEL_80COL))
                obj->ob_flags |= HIDETREE;
            /* hide all TC modes if we're not compiling with 16-bit VDI */
#if !CONF_WITH_VDI_16BIT && !CONF_DESK_STANDALONE     /* (that has the VDI of the ROM) */
            obj->ob_flags |= HIDETREE;
#endif
        }
        if (i == selected)
            obj->ob_state |= SELECTED;
        else obj->ob_state &= ~SELECTED;
    }

    inf_show(tree,ROOT);

    if (inf_what(tree,FREZOK) == 0)
        return 0;

    /* look for button with SELECTED state */
    i = inf_gindex(tree,FREZLIST,NUM_FALCON_BUTTONS);
    if (i < 0)                  /* paranoia */
        return 0;
    if ((i == selected) && !for_workspace)      /* no change */
        return 0;

    mode = falconmode_from_button[i] | oldoptions;
    if (!(oldoptions&VIDEL_VGA))    /* if RGB mode, */
        mode ^= VIDEL_VERTICAL;     /* invert the bit returned */

    if (!for_workspace && (Srealloc(-1L) < VgetSize(mode))) {
        malloc_fail_alert();
        return 0;
    }

    *newres = FALCON_REZ;
    *newmode = mode;

    return 1;
}
#endif

#ifdef MACHINE_AMIGA
/* This assumes that inside ADAMIREZ dialog, buttons are sorted
 * left to right then top to bottom. */
static const WORD amigamode_from_button[] =
{
    VIDEL_PAL|VIDEL_1BPP|VIDEL_80COL|VIDEL_VERTICAL,    /* 640x512 */
    VIDEL_PAL|VIDEL_1BPP|VIDEL_80COL,                   /* 640x256 */
    VIDEL_PAL|VIDEL_1BPP|VIDEL_VERTICAL,                /* 320x512 */
    VIDEL_PAL|VIDEL_1BPP,                               /* 320x256 */
    VIDEL_VGA|VIDEL_1BPP|VIDEL_80COL,                   /* 640x480 */
    VIDEL_VGA|VIDEL_1BPP|VIDEL_80COL|VIDEL_VERTICAL,    /* 640x240 */
    VIDEL_VGA|VIDEL_1BPP,                               /* 320x480 */
    VIDEL_VGA|VIDEL_1BPP|VIDEL_VERTICAL,                /* 320x240 */
    -1, /* Falcon label*/
    VIDEL_1BPP|VIDEL_80COL,                             /* 640x200 */
    VIDEL_1BPP|VIDEL_VERTICAL,                          /* 320x400 */
    VIDEL_1BPP,                                         /* 320x200 */
    -1, /* ST label */
    VIDEL_COMPAT|VIDEL_1BPP|VIDEL_80COL|VIDEL_VERTICAL, /* 640x400 */
};
#define NUM_AMIGA_BUTTONS ARRAY_SIZE(amigamode_from_button)

static int change_amiga_rez(WORD *newres,WORD *newmode)
{
OBJECT *tree, *obj;
int i, selected;
WORD oldmode;

    oldmode = amiga_vgetmode();

    for (i = 0; i < NUM_AMIGA_BUTTONS; i++)
        if (oldmode == amigamode_from_button[i])
            break;
    selected = i;

    /* set up dialog & display */
    tree = desk_rs_trees[ADAMIREZ];

    for (i = 0, obj = tree+AMIREZ0; i < NUM_AMIGA_BUTTONS; i++, obj++) {
        WORD mode = amigamode_from_button[i];
        if (mode == -1) /* separator */
            continue;

        /* disable PAL modes on NTSC */
        if (amiga_is_ntsc && (mode & VIDEL_PAL))
            obj->ob_state |= DISABLED;

        if (i == selected)
            obj->ob_state |= SELECTED;
        else obj->ob_state &= ~SELECTED;
    }

    inf_show(tree,ROOT);

    if (inf_what(tree,AMREZOK) == 0)
        return 0;

    /* look for button with SELECTED state */
    i = inf_gindex(tree,AMIREZ0,NUM_AMIGA_BUTTONS);
    if (i < 0)                  /* paranoia */
        return 0;
    if (i == selected)          /* no change */
        return 0;

    *newres = FALCON_REZ;
    *newmode = amigamode_from_button[i];

    return 1;
}
#endif

/*
 *  change_resolution(): change desktop resolution
 *
 *  note: this is only called when the resolution is changeable;
 *  i.e. it is NOT called in ST high on an ST, or TT high on a TT
 *
 *  returns:    0   user cancelled change
 *              1   user wants to change; newres is updated with new resolution.
 *                  if newres is 3, then it's Falcon-style, and newmode is set
 *                  to the new videomode.
 */
int change_resolution(WORD *newres,WORD *newmode)
{
#ifdef MACHINE_AMIGA
    return change_amiga_rez(newres,newmode);
#endif

#if CONF_WITH_VIDEL
    if (has_videl)
        return change_falcon_rez(newres,newmode);
#endif

#if CONF_WITH_TT_SHIFTER
    if (has_tt_shifter)
        return change_tt_rez(newres);
#endif

    return change_st_rez(newres);
}


#if CONF_DESK_STANDALONE
/* what workspace_resolution() has returned, in up to 21 letters */
void resolution_name(WORD mode, char *s)
{
    static const UWORD widths[] = MACVID_WIDTHS, heights[] = MACVID_HEIGHTS;
    static const WORD ttcolours[] = { 16, 4, 2, 0, 16, 0, 2, 256 };
    WORD i;

    if (has_videl)
    {
        if (mode & MACVID_MODE)
        {
            i = (mode & MACVID_SIZES) / MACVID_SIZE;
            if (i)
                s += sprintf(s, "%d x %d", widths[i-1], heights[i-1]);
            else
                s += sprintf(s, "%s", _("As at start"));
            sprintf(s, _(", %d bits"), ((mode & VIDEL_BPPMASK) == VIDEL_TRUECOLOR) ? 16 : 32);
        }
        else if ((mode & VIDEL_BPPMASK) == VIDEL_TRUECOLOR)
            sprintf(s, _("%d wide, 16 bits"), (mode & VIDEL_80COL) ? 640 : 320);
        else
            sprintf(s, _("%d wide, %d colours"), (mode & VIDEL_80COL) ? 640 : 320, 1 << (1 << (mode & VIDEL_BPPMASK)));
        return;
    }
    if (has_tt_shifter)
    {
        sprintf(s, _("TT, %d colours"), ttcolours[mode & 7]);
        return;
    }
    i = mode / WSO_PLANES;
    mode &= WSO_PLANES - 1;
    if (!i)
        i = (mode == ST_LOW) ? 4 : (mode == ST_MEDIUM) ? 2 : 1;
    sprintf(s, _("%s, %d colours"), (mode == ST_LOW) ? _("Low") : (mode == ST_MEDIUM) ? _("Medium") : _("High"), 1 << i);
}


/*
 *  workspace_resolution(): which resolution is a new workspace to have?
 *
 *  returns:    -1  user cancelled
 *              else the resolution, on the Falcon the video mode
 */
WORD workspace_resolution(void)
{
    WORD newres = 0, newmode = 0, ret;

    other_layers = FALSE;
    if (has_tt_shifter && (Getrez() == TT_HIGH))
        return TT_HIGH;
    for_workspace = TRUE;
    ret = change_resolution(&newres, &newmode);
    for_workspace = FALSE;
    if (!ret)
        return -1;

    /*
     * the ST: how many of the planes?  Fewer are faster.  Buttons from the left:
     * 1, 2, or all 4 planes; in medium 1 or both
     */
    if (!has_videl && !has_tt_shifter && (newres <= ST_MEDIUM))
    {
        if (newres == ST_MEDIUM)
            ret = form_alert(2, (char *)_("[2][How many colours?|Two are faster, for text.][  2  |  4  ]"));
        else
            ret = form_alert(3, (char *)_("[2][How many colours?|Fewer are faster.][  2  |  4  |  16  ]"));
        if (ret < ((newres == ST_MEDIUM) ? 2 : 3))
            newres += ret * WSO_PLANES;
    }

    return has_videl ? newmode : newres;
}
#endif
