/*      GEMOBLIB.C      03/15/84 - 05/27/85     Gregg Morris            */
/*      merge High C vers. w. 2.2               8/21/87         mdf     */

/*
*       Copyright 1999, Caldera Thin Clients, Inc.
*                 2002-2025 The EmuTOS development team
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
#include "struct.h"
#include "obdefs.h"
#include "aesext.h"
#include "gemlib.h"
#include "funcdef.h"

#include "geminit.h"
#include "gemgsxif.h"
#include "gemobjop.h"
#include "gemmint.h"
#include "gemgraf.h"
#include "optimopt.h"
#include "rectfunc.h"
#include "gemoblib.h"
#include "gemwmlib.h"
#include "gemlayer.h"
#include "intmath.h"

#include "string.h"


#if CONF_WITH_3D_OBJECTS
/*
 * 3D globals set and returned by objc_sysvar()
 */
static WORD indtxtmove;         /* 1 => indicators move text */
static WORD indcolchange;       /* 1 => indicators change colour */
static WORD acttxtmove;         /* 1 => activators move text */
static WORD actcolchange;       /* 1 => activators change colour */
#if !CONF_WITH_WORKSPACES
static WORD indbutcol;          /* indicator button colour */
static WORD actbutcol;          /* activator button colour */
WORD backgrcol;                 /* background colour - used by fm_alert() */
#endif

/*
 *  4-colour table used by xor_color():
 *
 *  Pixel value  VDI pen#   Colour       Pixel XOR    Complementary colour
 *       00         0       white            11       black
 *       01         2       red              10       green
 *       10         3       green            01       red
 *       11         1       black            00       white
 */
static const UBYTE vdi4comp[] = { BLACK, WHITE, GREEN, RED };

/*
 *  16-colour table used by xor_color():
 *
 *  Pixel value  VDI pen#   Colour       Pixel XOR    Complementary colour
 *      0000        0       white           1111      black
 *      0001        2       red             1110      light cyan
 *      0010        3       green           1101      light magenta
 *      0011        6       yellow          1100      light blue
 *      0100        4       blue            1011      light yellow
 *      0101        7       magenta         1010      light green
 *      0110        5       cyan            1001      light red
 *      0111        8       low white       1000      grey
 *      1000        9       grey            0111      low white
 *      1001       10       light red       0110      cyan
 *      1010       11       light green     0101      magenta
 *      1011       14       light yellow    0100      blue
 *      1100       12       light blue      0011      yellow
 *      1101       15       light magenta   0010      green
 *      1110       13       light cyan      0001      red
 *      1111        1       black           0000      white
 */
static const UBYTE vdi16comp[] = {
    BLACK, WHITE, LCYAN, LMAGENTA, LYELLOW, LRED, LBLUE, LGREEN,
    LBLACK, LWHITE, CYAN, MAGENTA, YELLOW, RED, BLUE, GREEN
};

/*
 * Return the complementary (XOR) colour for a specified colour.  For
 * colours beyond the maximum colour number for the current resolution,
 * or beyond 15, returns WHITE.
 */
static WORD xor_color(WORD color)
{
    if ((color >= 16) || (color >= gl_ws.ws_ncolors))
        return WHITE;

    if (gl_ws.ws_ncolors <= 4)
        return vdi4comp[color];

    return vdi16comp[color];
}

#if CONF_WITH_WORKSPACES
/*
 * A picture as the screen has it, as far as the object goes: the desktop's
 * wallpaper.  With other planes than the screen's it is not drawn
 */
static void ob_picture(FDB *src, GRECT *pt)
{
    WORD pxy[8];
    GRECT c;

    if (!src || !src->fd_addr || (src->fd_nplanes != gl_nplanes))
        return;
    rc_copy(pt, &c);
    c.g_w = min(c.g_w, src->fd_w);
    c.g_h = min(c.g_h, src->fd_h);
    if (gl_clip.g_w && gl_clip.g_h && !rc_intersect(&gl_clip, &c))
        return;
    if (!rc_intersect(&gl_rscreen, &c))
        return;
    pxy[0] = c.g_x - pt->g_x;
    pxy[1] = c.g_y - pt->g_y;
    pxy[2] = pxy[0] + c.g_w - 1;
    pxy[3] = pxy[1] + c.g_h - 1;
    pxy[4] = c.g_x;
    pxy[5] = c.g_y;
    pxy[6] = c.g_x + c.g_w - 1;
    pxy[7] = c.g_y + c.g_h - 1;
    gsx_fix_screen(&gl_dst);
    gsx_moff();
    vro_cpyfm(S_ONLY, pxy, src, &gl_dst);
    gsx_mon();
}
#endif


/*
 * Return TRUE iff it's ok to toggle an object's SELECTED state via XOR
 */
static BOOL xor_is_ok(WORD obtype, WORD obflags, LONG obspec)
{
    WORD colour_word;

    if ((obtype == G_IBOX) || (obtype == G_STRING) || (obtype == G_TITLE))
        return TRUE;

    if ((obtype == G_IMAGE) || (obflags & FL3DOBJ))
        return FALSE;

    if (gl_ws.ws_ncolors <= 16)
        return TRUE;

    /*
     * for other objects, it's ok as long as they are black & white
     */
    switch(obtype)
    {
    case G_BOXTEXT:
    case G_FBOXTEXT:
    case G_TEXT:
    case G_FTEXT:
        colour_word = ((TEDINFO *)obspec)->te_color;
        break;
    case G_BOX:
    case G_BOXCHAR:
        colour_word = LOWORD(obspec);
        break;
    default:    /* G_USERDEF, G_ICON, G_CICON */
        return TRUE;
    }

    /* check internal colour */
    if ((colour_word & 0x000f) > BLACK)
        return FALSE;

    /* check text colour */
    if (((colour_word>>8) & 0x000f) > BLACK)
        return FALSE;

    return TRUE;
}

static void box_lines(WORD x, WORD y, WORD w, WORD h)
{
    gsx_cline(x, y, x + w, y);
    gsx_cline(x, y + h, x + w, y + h);
    gsx_cline(x, y, x, y + h);
    gsx_cline(x + w, y, x + w, y + h);
}


/*
 * the window element that the system font has no character for
 */
static void draw_depth(GRECT *pt, WORD color)
{
    GRECT t;
    WORD w = pt->g_w * 6 / 16;
    WORD h = pt->g_h * 8 / 16;
    WORD dx = max(pt->g_w * 3 / 16, 2);
    WORD dy = max(pt->g_h * 2 / 16, 1);
    WORD x, y;

    /* both together in the middle: lines include their last point */
    w -= (pt->g_w - w - dx - 1) & 1;
    h -= (pt->g_h - h - dy - 1) & 1;
    x = pt->g_x + (pt->g_w - w - dx - 1) / 2;
    y = pt->g_y + (pt->g_h - h - dy - 1) / 2;

    /* two sheets as in MagiC: the one behind is black, the one in front white */
    r_set(&t, x, y, w, h);
    gr_rect(color, IP_SOLID, &t);
    x += dx;
    y += dy;
    r_set(&t, x, y, w, h);
    gr_rect(WHITE, IP_SOLID, &t);
    gsx_attr(FALSE, MD_REPLACE, color);
    box_lines(x, y, w, h);
}


/*
 * Draw outline for 3D background object
 */
static void draw_3d_outline(GRECT *pt)
{
    WORD pts[6], i;

    gsx_moff();

    gsx_attr(FALSE, MD_REPLACE, LBLACK);
    /*
     * draw 3 grey nested lines from bottom left to bottom right to top right:
     *                [4,5]
     *                  |
     *      [0,1] --- [2,3]
     */
    pts[0] = pt->g_x - 3;
    pts[1] = pt->g_y + pt->g_h + 2;
    pts[2] = pts[0] + pt->g_w + 5;
    pts[3] = pts[1];
    pts[4] = pts[2];
    pts[5] = pt->g_y - 3;
    v_pline(3, pts);

    for (i = 0; i < 2; i++)
    {
        pts[0]++;
        pts[1]--;
        pts[2]--;
        pts[3]--;
        pts[4]--;
        pts[5]++;
        v_pline(3, pts);
    }

    /*
     * draw 3 nested lines from bottom left to top left to top right:
     *      [2,3] --- [4,5]
     *        |
     *      [0,1]
     * note: the outermost is grey, the inner are white
     */
    pts[0] = pt->g_x - 3;
    pts[1] = pt->g_y + pt->g_h + 2;
    pts[2] = pts[0];
    pts[3] = pt->g_y - 3;
    pts[4] = pts[2] + pt->g_w + 5;
    pts[5] = pts[3];
    v_pline(3, pts);

    gsx_attr(FALSE, MD_REPLACE, WHITE);

    for (i = 0; i < 2; i++)
    {
        pts[0]++;
        pts[1]--;
        pts[2]++;
        pts[3]++;
        pts[4]--;
        pts[5]++;
        v_pline(3, pts);
    }

    gsx_mon();
}

/*
 * Draw highlights & shadows around a rectangle to give a 3D appearance:
 * raised if not selected, depressed if selected.
 */
static void add_3d_effect(GRECT *pt, WORD obstate, WORD th, WORD color, BOOL white)
{
    WORD pts[6], draw_color;
    GRECT r;

    gsx_moff();
    if (!gl_mint)           /* else they are that already: gsx_start(), gsx_xline() */
    {
        vsl_type(7);        /* user-defined line type */
        vsl_udsty(0xffff);  /* solid */
    }

    rc_copy(pt, &r);    /* make a local copy as a precaution */

    /* for inside border, reduce apparent object size */
    if (th > 0)
    {
        r.g_x += th;
        r.g_y += th;
        r.g_w -= 2 * th;
        r.g_h -= 2 * th;
    }

    /*
     * draw a line from bottom left to top left to top right:
     *      [2,3] --- [4,5]
     *        |
     *      [0,1]
     * note that we stop short by 1 pixel at both ends of the line
     */
    pts[0] = pts[2] = r.g_x;
    pts[3] = pts[5] = r.g_y;
    pts[1] = pts[3] + r.g_h - 2;
    pts[4] = pts[2] + r.g_w - 2;

    draw_color = (obstate & SELECTED) ? BLACK : WHITE;
    if (!white || (draw_color != WHITE))        /* else nobody would see it */
    {
        gsx_attr(FALSE, MD_REPLACE, draw_color);
        v_pline(3,pts);
    }

    /*
     * draw a line from bottom left to bottom right to top right:
     *                [4,5]
     *                  |
     *      [0,1] --- [2,3]
     * note that we stop short by 1 pixel at both ends of the line
     */
    pts[0]++;
    pts[1]++;
    pts[3] = pts[1];
    pts[4]++;
    pts[2] = pts[4];
    pts[5]++;

    draw_color = (obstate & SELECTED) ? LWHITE : LBLACK;
    if ((draw_color == color) || (gl_ws.ws_ncolors < draw_color))
        draw_color = (obstate & SELECTED) ? WHITE : BLACK;
    gsx_attr(FALSE, MD_REPLACE, draw_color);
    v_pline(3,pts);

    gsx_mon();
}
#endif

/*
 *  Routine to find the x,y offset of a particular object relative
 *  to the physical screen.  This involves accumulating the offsets
 *  of all the object's parents up to and including the root.
 */
void ob_offset(OBJECT *tree, WORD obj, WORD *pxoff, WORD *pyoff)
{
    OBJECT *treeptr = tree;

    *pxoff = *pyoff = 0;
    do
    {
        *pxoff += (treeptr+obj)->ob_x;  /* add in current object's offsets */
        *pyoff += (treeptr+obj)->ob_y;
        obj = get_par(tree, obj);       /* then get parent */
    } while (obj != NIL);
}


/*
 *  ob_relxywh: fill GRECT with x/y/w/h from object (relative x/y)
 */
void ob_relxywh(OBJECT *tree, WORD obj, GRECT *pt)
{
    OBJECT *objptr = tree + obj;

    memcpy(pt, &objptr->ob_x, sizeof(GRECT));
}


/*
 *  ob_actxywh: fill GRECT with x/y/w/h of object (absolute x/y)
 */
void ob_actxywh(OBJECT *tree, WORD obj, GRECT *pt)
{
#if CONF_WITH_3D_OBJECTS
    LONG spec;
    WORD state, type, flags, border, adjust;

    ob_offset(tree, obj, &pt->g_x, &pt->g_y);
    ob_sst(tree, obj, &spec, &state, &type, &flags, pt, &border);

    /* if 3D object, adjust position & size */
    if (flags & FL3DOBJ)
    {
        adjust = -ADJ3DSTD;
        if (state & OUTLINED)
            adjust -= ADJ3DOUT;
        gr_inside(pt, adjust);
        if ((state & SHADOWED) && (border < 0))
        {
            adjust = border * ADJ3DSHA;
            pt->g_w -= adjust;
            pt->g_h -= adjust;
        }
    }
#else
    OBJECT *objptr = tree + obj;

    ob_offset(tree, obj, &pt->g_x, &pt->g_y);
    pt->g_w = objptr->ob_width;
    pt->g_h = objptr->ob_height;
#endif
}


/*
 * ob_setxywh: copy values from GRECT into object
 */
void ob_setxywh(OBJECT *tree, WORD obj, GRECT *pt)
{
    OBJECT *objptr = tree + obj;

    memcpy(&objptr->ob_x, pt, sizeof(GRECT));
}


/*
 *  Routine to take an unformatted raw string and, based on a
 *  template string, build a formatted string.
 */
void ob_format(WORD just, char *raw_str, char *tmpl_str, char *fmt_str)
{
    char *pfbeg, *ptbeg, *prbeg;
    char *ptend, *prend;
    WORD inc, ptlen, prlen;

    if (*raw_str == '@')
        *raw_str = '\0';

    pfbeg = fmt_str;
    ptbeg = tmpl_str;
    prbeg = raw_str;

    ptlen = strlen(tmpl_str);
    prlen = strlen(raw_str);

    inc = 1;
    pfbeg[ptlen] = '\0';
    if (just == TE_RIGHT)
    {
        inc = -1;
        pfbeg = pfbeg + ptlen - 1;
        ptbeg = ptbeg + ptlen - 1;
        prbeg = prbeg + prlen - 1;
    }

    ptend = ptbeg + (inc * ptlen);
    prend = prbeg + (inc * prlen);

    while(ptbeg != ptend)
    {
        if (*ptbeg != '_')
            *pfbeg = *ptbeg;
        else
        {
            if (prbeg != prend)
            {
                *pfbeg = *prbeg;
                prbeg += inc;
            }
            else
                *pfbeg = '_';
        }

        pfbeg += inc;
        ptbeg += inc;
    }
}


static __inline__ WORD call_usercode(USERBLK *ub, PARMBLK *pb)
{
    register WORD (*ub_code)(PARMBLK *parmblock) __asm__("a0") = ub->ub_code;
    register WORD retvalue __asm__("d0");

    __asm__ volatile
    (
        "move.l  %2,-(sp)\n\t"
        "jsr     (%1)\n\t"
        "addq.l  #4,sp\n\t"
    : "=r"(retvalue)
    : "a"(ub_code), "g"(pb)
    : "d1", "d2", "a1", "a2", "memory", "cc"
    );
    return retvalue;
}


/*
 *  Routine to load up and call a user-defined object draw or change
 *  routine.
 */
static WORD ob_user(OBJECT *tree, WORD obj, GRECT *pt, LONG spec,
                    WORD curr_state, WORD new_state)
{
    PARMBLK pb;
    USERBLK *ub = (USERBLK *)spec;

    pb.pb_tree = tree;
    pb.pb_obj = obj;
    pb.pb_prevstate = curr_state;
    pb.pb_currstate = new_state;
    rc_copy(pt, (GRECT *)&pb.pb_x);     /* FIXME: Ugly typecasting */
    gsx_gclip((GRECT *)&pb.pb_xc);      /* FIXME: ditto */
    pb.pb_parm = ub->ub_parm;

    return call_usercode(ub, &pb);
}


#if CONF_WITH_NICELINES
/*
 *  Routine to determine if an object's text is all dashes
 */
static BOOL is_dashes(char *s, WORD len)
{
    while(len--)
    {
        if (*s++ != '-')
            return FALSE;
    }

    return TRUE;
}
#endif


/*
 *  Routine to draw an object from an object tree.
 */
static __attribute__((noinline)) void just_draw(OBJECT *tree, WORD obj, WORD sx, WORD sy)
{
    WORD bcol, tcol, ipat, icol, tmode, th;
    WORD state, obtype, len, flags;
    LONG spec;
    WORD tmpx, tmpy, tmpth;
    char ch;
    GRECT t, c;             /* 'c' is used as a temporary copy of 't' */
    TEDINFO edblk;
    BITBLK bi;
    ICONBLK ib;
    CICON *cicon;
#if CONF_WITH_3D_OBJECTS
    GRECT effect_grect;     /* saved copy of 't', used by add_3d_effect() */
    WORD effect_th;
    BOOL movetext, changecol;
#endif
    BOOL white = FALSE;     /* it is on a box that has been filled with white */

    ch = ob_sst(tree, obj, &spec, &state, &obtype, &flags, &t, &th);

    if (spec == -1L)
        return;

    t.g_x = sx;
    t.g_y = sy;

#if CONF_WITH_3D_OBJECTS
    effect_th = th;         /* save for add_3d_effect() at the end */

    /*
     * for 3D objects, adjust object size.  for all objects, set
     * movetext/changecol booleans.
     */
    if (flags & FL3DOBJ)
    {
        t.g_x -= ADJ3DSTD;
        t.g_y -= ADJ3DSTD;
        t.g_w += 2 * ADJ3DSTD;
        t.g_h += 2 * ADJ3DSTD;
        if ((flags & FL3DMASK) == FL3DACT)
        {
            movetext = acttxtmove;
            changecol = actcolchange;
        }
        else
        {
            movetext = indtxtmove;
            changecol = indcolchange;
        }
    }
    else
    {
        movetext = FALSE;
        changecol = !xor_is_ok(obtype, flags, spec);
    }
#endif

    /*
     * do trivial reject with full extent including outline, shadow,
     * & thickness
     */
    if (gl_clip.g_w && gl_clip.g_h)
    {
        rc_copy(&t, &c);
        if (state & OUTLINED)
            gr_inside(&c, -3);
        else
            gr_inside(&c, ((th < 0) ? (3 * th) : (-3 * th)) );

        if (!(gsx_chkclip(&c)))
            return;
    }

#if CONF_WITH_3D_OBJECTS
    rc_copy(&t, &effect_grect); /* save for add_3d_effect() at the end */
#endif

    /*
     * handle all non-string types
     */
    if (obtype != G_STRING)
    {
        tmpth = (th < 0) ? 0 : th;
        tmode = MD_REPLACE;
        tcol = BLACK;

        /*
         * for all tedinfo types, get copy of ted, crack the
         * color word and set the text color
         */
        switch(obtype)
        {
        case G_BOXTEXT:
        case G_FBOXTEXT:
        case G_TEXT:
        case G_FTEXT:
            memcpy(&edblk, (TEDINFO *)spec, sizeof(TEDINFO));
            gr_crack(edblk.te_color, &bcol,&tcol, &ipat, &icol, &tmode);
#if CONF_WITH_3D_OBJECTS
            /*
             * handle drawing the background of all text objects in colour
             *
             * when drawing in replace mode, the VDI always sets the text
             * background to white, so to draw a coloured background on
             * text objects, we need to:
             *  1) set the pattern to solid
             *  2) set the colour to the 3D background colour
             *  3) change a text mode of replace to transparent
             * additionally, for TEXT/FTEXT objects we need to:
             *  4) change them to BOXTEXT/FBOXTEXT with border thickness zero
             */
            if ((flags & FL3DMASK) && (ipat == IP_HOLLOW) && (icol == WHITE))
            {
                ipat = IP_SOLID;
                icol = backgrcol;
                if (tmode == MD_REPLACE)
                {
                    tmode = MD_TRANS;
                    if (obtype == G_TEXT)
                    {
                        obtype = G_BOXTEXT;
                        tmpth = th = 0;
                    }
                    else if (obtype == G_FTEXT)
                    {
                        obtype = G_FBOXTEXT;
                        tmpth = th = 0;
                    }
                }
            }
#endif
            break;
        }

        /*
         * handle box types: if not ted, crack the color; for all
         * box types, draw the box with border
         */
        switch(obtype)
        {
        case G_BOX:
        case G_BOXCHAR:
        case G_IBOX:
            gr_crack((UWORD)spec, &bcol, &tcol, &ipat, &icol, &tmode);
#if CONF_WITH_3D_OBJECTS
            /*
             * handle BOX/BOXCHAR colours
             */
            if ((obtype != G_IBOX) && (ipat == IP_HOLLOW) && (icol == WHITE))
            {
                switch(flags & FL3DMASK)
                {
                case FL3DIND:
                    ipat = IP_SOLID;
                    icol = indbutcol;
                    break;
                case FL3DACT:
                    ipat = IP_SOLID;
                    icol = actbutcol;
                    break;
                case FL3DBAK:
                    ipat = IP_SOLID;
                    icol = backgrcol;
                    break;
                }
            }
#endif
            FALLTHROUGH;
        case G_BUTTON:
            if (obtype == G_BUTTON)
            {
                bcol = BLACK;
#if CONF_WITH_3D_OBJECTS
                /*
                 * handle BUTTON colours
                 */
                if (flags & FL3DOBJ)
                {
                    ipat = IP_SOLID;
                    icol = ((flags&FL3DMASK)==FL3DACT) ? actbutcol : indbutcol;
                }
                else
#endif
                {
                    ipat = IP_HOLLOW;
                    icol = WHITE;
                }
            }
            FALLTHROUGH;
        case G_BOXTEXT:
        case G_FBOXTEXT:
            /* draw box's border */
            if (th != 0)
            {
                gsx_attr(FALSE, MD_REPLACE, bcol);
                gr_box(t.g_x, t.g_y, t.g_w, t.g_h, th);
            }
            /* draw filled box */
            if (obtype != G_IBOX)
            {
                gr_inside(&t, tmpth);
#if CONF_WITH_3D_OBJECTS
                /*
                 * handle BOX, BOXCHAR, BUTTON, BOXTEXT, FBOXTEXT selection
                 *
                 * if we must change colour when selected, and we are
                 * selected:
                 *  1) for a hollow box, make it solid & black
                 *  2) otherwise, set an explicit colour
                 */
                if (changecol && (state & SELECTED))
                {
                    if (ipat == IP_HOLLOW)
                    {
                        ipat = IP_SOLID;
                        icol = BLACK;
                    }
                    else
                        icol = xor_color(icol);
                }
#endif
                gr_rect(icol, ipat, &t);
                white = !gl_layers && ((ipat == IP_HOLLOW) || ((ipat == IP_SOLID) && (icol == WHITE)));
                gr_inside(&t, -tmpth);
            }
            break;
        }

#if CONF_WITH_3D_OBJECTS
        /*
         * handle text colour change for SELECTED objects
         */
        if (changecol && (state & SELECTED))
        {
            tmode = MD_TRANS;
            tcol = xor_color(tcol);
        }
#endif

        /* a character on white looks the same if its background is drawn, too: this
         * leaves the mode as it is for the boxes and lines before and after it */
        if ((obtype == G_BOXCHAR) && white && !(state & SELECTED)
         && (t.g_w >= gl_wchar + 2) && (t.g_h >= gl_hchar + 2))
            tmode = MD_REPLACE;
        if ((obtype != G_BOX) && (obtype != G_IBOX))
            gsx_attr(TRUE, tmode, tcol);

        /*
         * do what's left for all types
         */
        switch( obtype )
        {
        case G_FTEXT:
        case G_FBOXTEXT:
            strcpy(D.g_rawstr, edblk.te_ptext);
            strcpy(D.g_tmpstr, edblk.te_ptmplt);
            ob_format(edblk.te_just, D.g_rawstr, D.g_tmpstr, D.g_fmtstr);
            FALLTHROUGH; /* to gr_gtext */
        case G_BOXCHAR:
            edblk.te_ptext = D.g_fmtstr;
            if (obtype == G_BOXCHAR)
            {
                D.g_fmtstr[0] = ch;
                D.g_fmtstr[1] = '\0';
                edblk.te_just = TE_CNTR;
                edblk.te_font = IBM;
            }
            FALLTHROUGH; /* to gr_gtext */
        case G_TEXT:
        case G_BOXTEXT:
            /*
             * we need to pass a modified grect to gr_gtext(), so make a copy
             */
            rc_copy(&t, &c);
            gr_inside(&c, tmpth);
#if CONF_WITH_3D_OBJECTS
            /*
             * for TEXT/BOXTEXT/BOXCHAR/FTEXT/FBOXTEXT objects, check
             * if the text should be moved when toggling SELECTED.
             *
             * if so, assuming the 'base' position is (x,y), the
             * positions will be:
             *  unselected: (x,y-1)
             *  selected:   (x+1,y)
             */
            if (movetext)
            {
                if (state & SELECTED)
                    c.g_x++;
                else
                    c.g_y--;
            }
#endif
            if ((obtype == G_BOXCHAR) && (tree == gl_awind) && ((UBYTE)ch == SYM_DEPTH))
            {
                draw_depth(&c, tcol);
                break;
            }
            if ((obtype == G_BOXCHAR) && (tree == gl_awind))
                c.g_x--;                /* as in Atari's AES: the odd pixel is at the right */
            gr_gtext(edblk.te_just, edblk.te_font, edblk.te_ptext, &c);
            break;
        case G_IMAGE:
            bi = *((BITBLK *)spec);
#if CONF_WITH_3D_OBJECTS
            /*
             * if a G_IMAGE is selected, we can XOR the background (since
             * that is always black), then set the colour for the image
             */
            if (state & SELECTED)
            {
                bb_fill(MD_XOR, FIS_SOLID, IP_SOLID, t.g_x, t.g_y, t.g_w, t.g_h);
                bi.bi_color = xor_color(bi.bi_color);
            }
#endif
            gsx_blt((void *)bi.bi_pdata, bi.bi_x, bi.bi_y,
                    t.g_x, t.g_y, bi.bi_wb * 8,
                    bi.bi_hl, MD_TRANS, bi.bi_color, WHITE);
            break;
        case G_ICON:
            cicon = NULL;
#if CONF_WITH_COLOUR_ICONS
            FALLTHROUGH;
        case G_CICON:   /* a CICONBLK starts with an ICONBLK */
            if (obtype == G_CICON)
                cicon = ((CICONBLK *)spec)->mainlist;
#endif
            ib = *((ICONBLK *)spec);
            ib.ib_xicon += t.g_x;
            ib.ib_yicon += t.g_y;
            ib.ib_xtext += t.g_x;
            ib.ib_ytext += t.g_y;
            gr_gicon(state, &ib, cicon);
            state &= ~SELECTED;
            break;
#if CONF_WITH_WORKSPACES
        case G_PICTURE:
            ob_picture((FDB *)spec, &t);
            break;
#endif
        case G_USERDEF:
            state = ob_user(tree, obj, &t, spec, state, state);
            break;
        } /* switch type */
    }

    /*
     * draw text for string/title/button
     */
    if ((obtype == G_STRING) ||
        (obtype == G_TITLE) ||
        (obtype == G_BUTTON))
    {
        len = expand_string(intin, (char *)spec);
        if (len)
        {
            tcol = BLACK;
#if CONF_WITH_3D_OBJECTS
            /*
             * switch text colour if necessary for selected BUTTON objects
             */
            if ((obtype == G_BUTTON) && changecol && (state & SELECTED))
                tcol = WHITE;
#endif
            gsx_attr(TRUE, MD_TRANS, tcol);
            tmpx = t.g_x;
            tmpy = t.g_y + ((t.g_h-gl_hchar)/2);
            if (obtype == G_BUTTON)
            {
                tmpx += ((t.g_w-(len*gl_wchar))/2);
#if CONF_WITH_3D_OBJECTS
                /*
                 * for a BUTTON object, shift text position as required
                 */
                if (movetext && !(state & SELECTED))
                {
                    tmpx--;
                    tmpy--;
                }
#endif
            }
#if CONF_WITH_NICELINES
            /*
             * for an apparent menu separator, we replace the traditional
             * string of dashes with a drawn line for neatness
             */
            if ((obtype == G_STRING) && (state & DISABLED) && (len > 3) && is_dashes((char *)spec, len))
            {
                gsx_cline(t.g_x, t.g_y+t.g_h/2, t.g_x+t.g_w-1, t.g_y+t.g_h/2);
            }
            else
#endif
            {
                gsx_tblt(IBM, tmpx, tmpy, len);
            }
#if CONF_WITH_EXTENDED_OBJECTS
            /*
             * handle underlining for string objects
             */
            if ((obtype == G_STRING) && (state & WHITEBAK) && ((state&0xFF00) == 0xFF00))
            {
                gsx_attr(FALSE, MD_REPLACE, LBLACK);
                gsx_cline(t.g_x, t.g_y+t.g_h+2, t.g_x+t.g_w, t.g_y+t.g_h+2);
#if CONF_WITH_3D_OBJECTS
                gsx_attr(FALSE, MD_REPLACE, WHITE);
                gsx_cline(t.g_x, t.g_y+t.g_h+1, t.g_x+t.g_w, t.g_y+t.g_h+1);
#endif
            }
#endif
        }
    }

    /*
     * handle changes in appearance due to object state
     */
    if (state)
    {
        if (state & OUTLINED)
        {
#if CONF_WITH_3D_OBJECTS
            /*
             * handle OUTLINED for 3D backgrounds
             */
            if ((flags & FL3DMASK) == FL3DBAK)
            {
                draw_3d_outline(&t);
            }
            else
#endif
            {
                gsx_attr(FALSE, MD_REPLACE, BLACK);
                gr_box(t.g_x-3, t.g_y-3, t.g_w+6, t.g_h+6, 1);
                gsx_attr(FALSE, MD_REPLACE, WHITE);
                gr_box(t.g_x-2, t.g_y-2, t.g_w+4, t.g_h+4, 2);
            }
        }

        if (th > 0)
            gr_inside(&t, th);
        else
            th = -th;

        if ((state & SHADOWED) && th)
        {
            gsx_fcolor(bcol);
            bb_fill(MD_REPLACE, FIS_SOLID, 0, t.g_x, t.g_y+t.g_h+th,
                    t.g_w + th, 2*th);
            bb_fill(MD_REPLACE, FIS_SOLID, 0, t.g_x+t.g_w+th, t.g_y,
                    2*th, t.g_h+(3*th));
        }

        if (state & CHECKED)
        {
            gsx_attr(TRUE, MD_TRANS, BLACK);
            intin[0] = 0x08;                            /* a check mark */
            gsx_tblt(IBM, t.g_x+2, t.g_y, 1);
        }

        if (state & CROSSED)
        {
            gsx_attr(FALSE, MD_TRANS, WHITE);
            gsx_cline(t.g_x, t.g_y, t.g_x+t.g_w-1, t.g_y+t.g_h-1);
            gsx_cline(t.g_x, t.g_y+t.g_h-1, t.g_x+t.g_w-1, t.g_y);
        }

        if (state & DISABLED)
        {
            bcol = WHITE;
#if CONF_WITH_3D_OBJECTS
            /*
             * handle DISABLED for 3D backgrounds
             */
            if ((flags & FL3DMASK) == FL3DBAK)
                bcol = backgrcol;
#endif
            gsx_fcolor(bcol);
            bb_fill(MD_TRANS, FIS_PATTERN, IP_4PATT, t.g_x, t.g_y,
                    t.g_w, t.g_h);
        }

        if (state & SELECTED)
        {
#if CONF_WITH_3D_OBJECTS
            /*
             * handle SELECTED for non-3D objects
             */
            if (!(flags & FL3DOBJ) && !changecol)
#endif
            {
                bb_fill(MD_XOR, FIS_SOLID, IP_SOLID, t.g_x, t.g_y, t.g_w, t.g_h);
            }
        }
    }

#if CONF_WITH_3D_OBJECTS
    /*
     * do 3D effect for activators, indicators
     */
    if (flags & FL3DOBJ)
        add_3d_effect(&effect_grect, state, effect_th, icol, white);
#endif
} /* just_draw */


#if CONF_WITH_LAYERS
/*
 * The background that a program has set (WF_NEWDESK) hides the picture of the desktop.  Where
 * the user wants it (AIS_BACKDROP) one sees through it: the picture is mixed into what has just
 * been drawn, before the program's icons come on top of it
 */
static void ob_behind(OBJECT *tree, WORD obj, WORD sx, WORD sy)
{
    AESPD *p;
    OBJECT *desk;
    FDB *src;
    GRECT c;

    if ((tree != ws->ws_newdesk) || (obj != ws->ws_newroot) || (gl_setting[AIS_BACKDROP] >= 100)
     || !gl_layers || (gl_nplanes != 32))
        return;
    p = ws_desktop(ws);
    if (!p || !p->p_newdesk || (p->p_newdesk == tree))
        return;
    desk = p->p_newdesk + p->p_newroot;
    if ((desk->ob_type & 0xff) != G_PICTURE)
        return;
    src = (FDB *)desk->ob_spec;
    if (!src || !src->fd_addr || (src->fd_nplanes != gl_nplanes))
        return;
    r_set(&c, desk->ob_x, desk->ob_y, src->fd_w, src->fd_h);
    if (gl_clip.g_w && gl_clip.g_h && !rc_intersect(&gl_clip, &c))
        return;
    if (!rc_intersect(&gl_rscreen, &c))
        return;
    lay_through(src, c.g_x - desk->ob_x, c.g_y - desk->ob_y, &c, gl_setting[AIS_BACKDROP]);
}


static void draw_one(OBJECT *tree, WORD obj, WORD sx, WORD sy)
{
    just_draw(tree, obj, sx, sy);
    ob_behind(tree, obj, sx, sy);
}
#else
# define draw_one just_draw
#endif


/*
 *  everyobj() with draw_one(), but what is clearly not where we draw is left out
 *  before anything else is looked up.  A desktop has dozens of icons, of which
 *  a window that is moved uncovers one or two, and it is the same with the parts
 *  of a window's frame.  The margin is that of an outline and a 3D effect; only
 *  boxes and texts can have a thicker border than that.
 */
static void draw_tree(OBJECT *tree, WORD this, WORD last, WORD startx, WORD starty, WORD maxdep)
{
    WORD x[MAX_DEPTH+2], y[MAX_DEPTH+2];
    WORD depth = 1, next, left, top, right, bottom, sx, sy;
    OBJECT *obj;
    BOOL again = TRUE;

    left = top = right = bottom = 0;
    x[0] = startx;
    y[0] = starty;
    while (this != last)
    {
        if (again)                          /* the clipping */
        {
            if (!gl_clip.g_w || !gl_clip.g_h)
            {
                everyobj(tree, this, last, draw_one, x[depth-1], y[depth-1], maxdep);
                return;
            }
            left = gl_clip.g_x - 6;
            top = gl_clip.g_y - 6;
            right = gl_clip.g_x + gl_clip.g_w + 6;
            bottom = gl_clip.g_y + gl_clip.g_h + 6;
            again = FALSE;
        }
        obj = tree + this;
        /* most of them in the fast lane: not in sight, no children, and one beside it */
        {
            WORD x0 = x[depth-1], y0 = y[depth-1];

            for (;;)
            {
                sy = y0 + obj->ob_y;
                if ((sy < bottom) && (sy + obj->ob_height >= top))
                {
                    sx = x0 + obj->ob_x;
                    if ((sx < right) && (sx + obj->ob_width >= left))
                        break;
                }
                next = obj->ob_type & 0xff;
                if (((next != G_ICON) && (next != G_CICON) && (next != G_STRING)) || (obj->ob_head != NIL))
                    break;
                next = obj->ob_next;
                if ((next == last) || (this == ROOT))
                    return;
                obj = tree + next;
                if (obj->ob_tail == this)   /* that is its parent */
                {
                    obj = tree + this;
                    break;
                }
                this = next;
            }
        }
        x[depth] = sx = x[depth-1] + obj->ob_x;
        y[depth] = sy = y[depth-1] + obj->ob_y;
        if ((sx < right) && (sy < bottom) && (sx + obj->ob_width >= left) && (sy + obj->ob_height >= top))
            again = TRUE;
        else
        {
            next = obj->ob_type & 0xff;     /* what never is larger than it says */
            if ((next == G_BOX) || (next == G_IBOX) || (next == G_BOXCHAR))     /* a thin border */
                again = (obj->ob_flags & INDIRECT) || ((UBYTE)((((UBYTE *)&obj->ob_spec)[1]) + 1) > 2);
            else
                again = (next != G_ICON) && (next != G_CICON) && (next != G_STRING) && (next != G_IMAGE);
        }
        if (again && !(obj->ob_flags & HIDETREE))
            draw_one(tree, this, sx, sy);

        next = obj->ob_head;                /* its children */
        if ((next != NIL) && !(obj->ob_flags & HIDETREE) && (depth <= maxdep))
        {
            depth++;
            this = next;
            continue;
        }
        for (;;)                            /* the one beside it, or beside its parent */
        {
            next = tree[this].ob_next;
            if ((next == last) || (this == ROOT))
                return;
            if (tree[next].ob_tail != this)
                break;
            depth--;
            this = next;
        }
        this = next;
    }
}


/*
 *  Object draw routine that walks tree and draws appropriate objects.
 */
void ob_draw(OBJECT *tree, WORD obj, WORD depth)
{
    WORD pobj;
    WORD last = NIL;
    WORD sx, sy;

    if (obj != ROOT)
        last = tree[obj].ob_next;
    pobj = get_par(tree, obj);

    if (pobj != NIL)
        ob_offset(tree, pobj, &sx, &sy);
    else
        sx = sy = 0;

    gsx_moff();
    draw_tree(tree, obj, last, sx, sy, depth);
    gsx_mon();
}


/*
 *  Routine to find the object that is previous to us in the
 *  tree.  The idea is we get our parent and then walk down
 *  his list of children until we find a sibling who points to
 *  us.  If we are the first child or we have no parent then
 *  return NIL.
 */
static WORD get_prev(OBJECT *tree, WORD parent, WORD obj)
{
    WORD nobj, pobj;
    OBJECT *treeptr = tree;

    pobj = (treeptr+parent)->ob_head;
    if (pobj == obj)
        return NIL;

    while(TRUE)
    {
        nobj = (treeptr+pobj)->ob_next;
        if (nobj == obj)        /* next object is us,         */
            return pobj;        /*  so return previous object */

        if (nobj == parent)     /* next object is the parent,  */
            return NIL;         /*  so we're not in this chain */

        pobj = nobj;
    }
}


/*
 *  ob_find: routine to find out which object a certain mx,my value is over
 *
 *  Since each parent object contains its children the idea is to
 *  walk down the tree, limited by the depth parameter, and find
 *  the deepest object the mx,my location was over.
 *
 *  A note on ob_find() with 3D objects
 *  ===================================
 *  With non-3D objects, in a properly-constructed resource, a child
 *  object will always have its x coordinate greater than or equal to
 *  the x coordinate of the parent, and ob_find() relies on this.
 *  Since 3D objects may be expanded visually, this principle may no
 *  longer be true in certain circumstances, causing ob_find() to fail.
 *
 *  For example, consider an i-box surrounding a set of radio buttons,
 *  where the i-box has the same x coordinate as the leftmost button.
 *  The buttons will be expanded when displayed but the i-box will not.
 *  Then, if the user clicks just inside the leftmost radio button, mx/my
 *  may NOT be inside the i-box.  In this case, ob_find() will not find
 *  the radio button object, and the click will (probably) be ignored.
 *
 *  This issue also occurs with Atari TOS 4.
 */
WORD ob_find(OBJECT *tree, WORD currobj, WORD depth, WORD mx, WORD my)
{
    WORD lastfound;
    WORD dosibs, done;
    GRECT t, o;
    WORD parent, childobj, flags;
    OBJECT *objptr;

    lastfound = NIL;

    if (currobj == ROOT)
        r_set(&o, 0, 0, 0, 0);
    else
    {
        parent = get_par(tree, currobj);
        ob_actxywh(tree, parent, &o);
    }

    done = FALSE;
    dosibs = FALSE;

    while(!done)
    {
        /*
         * if inside this obj, might be inside a child, so check
         */
        objptr = tree + currobj;

#if CONF_WITH_3D_OBJECTS
        if (objptr->ob_state & SHADOWED)
        {
            ob_relxywh(tree, currobj, &t);
            t.g_x += o.g_x;
            t.g_y += o.g_y;
        }
        else
        {
            ob_actxywh(tree, currobj, &t);
        }
#else
        ob_relxywh(tree, currobj, &t);
        t.g_x += o.g_x;
        t.g_y += o.g_y;
#endif

        flags = objptr->ob_flags;
        if ( (inside(mx, my, &t)) && (!(flags & HIDETREE)) )
        {
            lastfound = currobj;

            childobj = objptr->ob_tail;
            if ((childobj != NIL) && depth)
            {
                currobj = childobj;
                depth--;
                o.g_x = t.g_x;
                o.g_y = t.g_y;
                dosibs = TRUE;
            }
            else
                done = TRUE;
        }
        else
        {
            if (dosibs && (lastfound != NIL))
            {
                currobj = get_prev(tree, lastfound, currobj);
                if (currobj == NIL)
                    done = TRUE;
            }
            else
                done = TRUE;
        }
    }

    /*
     * if no one was found, this will return NIL
     */
    return lastfound;
}


/*
 *  Routine to add a child object to a parent object.  The child
 *  is added at the end of the parent's current sibling list.
 *  It is also initialized.
 */
void ob_add(OBJECT *tree, WORD parent, WORD child)
{
    WORD lastkid;
    OBJECT *treeptr = tree;
    OBJECT *parentptr;

    if ((parent != NIL) && (child != NIL))
    {
        parentptr = treeptr + parent;

        /* initialize child */
        (treeptr+child)->ob_next = parent;

        lastkid = parentptr->ob_tail;
        if (lastkid == NIL)             /* this is parent's 1st kid, so */
            parentptr->ob_head = child; /* both head and tail point to it  */
        else
            (treeptr+lastkid)->ob_next = child; /* add kid to end of kid list */
        parentptr->ob_tail = child;
    }
}


/*
 *  Routine to delete an object from the tree.
 */
WORD ob_delete(OBJECT *tree, WORD obj)
{
    WORD parent;
    WORD prev, nextsib;
    OBJECT *treeptr = tree;
    OBJECT *parentptr, *prevptr;

    if (obj == ROOT)
        return 0;           /* can't delete the root object! */

    nextsib = tree[obj].ob_next;
    parent = get_par(tree, obj);

    parentptr = treeptr + parent;

    if (parentptr->ob_head == obj)      /* this is head child in list */
    {
        if (parentptr->ob_tail == obj)
        {
            /*
             * this is the only child in the list,
             * so fix head & tail ptrs
             */
            nextsib = NIL;
            parentptr->ob_tail = NIL;
        }

        /* move head ptr to next child in list */
        parentptr->ob_head = nextsib;
    }
    else                /* it's somewhere else, so move pnext around it */
    {
        prev = get_prev(tree, parent, obj);
        if (prev == NIL)  /* object not found */
        {
            KINFO(("objc_delete() failed: object %d not found\n",obj));
            return 0;
        }

        prevptr = treeptr + prev;
        prevptr->ob_next = nextsib;
        if (parentptr->ob_tail == obj)  /* this is last child in list, so move */
            parentptr->ob_tail = prev;  /*  tail ptr to previous child in list */
    }

    return 1;
}


/*
 *  Routine to change the order of an object relative to its
 *  siblings in the tree.  0 is the head of the list and NIL
 *  is the tail of the list.
 */
BOOL ob_order(OBJECT *tree, WORD mov_obj, WORD new_pos)
{
    WORD parent;
    WORD chg_obj, ii;
    OBJECT *treeptr = tree;
    OBJECT *parentptr, *movptr, *chgptr;

    if (mov_obj == ROOT)
        return FALSE;

    parent = get_par(tree, mov_obj);
    parentptr = treeptr + parent;
    movptr = treeptr + mov_obj;

    /* the only child: ob_delete() would leave nothing to put it after */
    if ((parentptr->ob_head == mov_obj) && (parentptr->ob_tail == mov_obj))
        return TRUE;

    ob_delete(tree, mov_obj);
    chg_obj = parentptr->ob_head;
    if (new_pos == 0)
    {
          movptr->ob_next = chg_obj;    /* put mov_obj at head of list */
          parentptr->ob_head = mov_obj;
    }
    else
    {
        /* find new_pos */
        if (new_pos == NIL)
            chg_obj = parentptr->ob_tail;
        else
        {
            for (ii = 1; ii < new_pos; ii++)
            {
                chgptr = treeptr + chg_obj;
                chg_obj = chgptr->ob_next;
            }
        }

        /* now add mov_obj after chg_obj */
        chgptr = treeptr + chg_obj;
        movptr->ob_next = chgptr->ob_next;
        chgptr->ob_next = mov_obj;
    }

    if (movptr->ob_next == parent)
        parentptr->ob_tail = mov_obj;

    return TRUE;
}


/*
 *  Routine to change the state of an object and redraw that
 *  object using the current clip rectangle.
 */
void ob_change(OBJECT *tree, WORD obj, UWORD new_state, WORD redraw)
{
    WORD flags, obtype, th;
    GRECT t;
    UWORD curr_state;
    LONG spec;
    OBJECT *objptr;

    ob_sst(tree, obj, &spec, (WORD*)&curr_state, &obtype, &flags, &t, &th);

    if ((curr_state == new_state) || (spec == -1L))
        return;

    objptr = tree + obj;
    objptr->ob_state = new_state;

    /* if no redraw, we're done */
    if (!redraw)
        return;

    ob_offset(tree, obj, &t.g_x, &t.g_y);

    gsx_moff();

    if (th < 0)
        th = 0;

    switch(obtype)
    {
    case G_USERDEF: /* just call the user's drawing routine */
        ob_user(tree, obj, &t, spec, curr_state, new_state);
        redraw = FALSE;
        break;
    case G_ICON:    /* never use XOR for icons */
        break;
    default:        /* others: handle change of SELECTED state */
#if CONF_WITH_3D_OBJECTS
        /*
         * if we can toggle selection via XOR, we use XOR and don't redraw.
         * if we have a G_IMAGE object that we're deselecting, we use XOR
         * but force a redraw (xor_is_ok() returns FALSE for G_IMAGE).
         */
        if ((new_state ^ curr_state) & SELECTED)
        {
            BOOL ok = xor_is_ok(obtype,flags, spec);
            if (ok || ((obtype == G_IMAGE) && !(new_state & SELECTED)))
            {
                bb_fill(MD_XOR, FIS_SOLID, IP_SOLID, t.g_x+th, t.g_y+th,
                        t.g_w-(2*th), t.g_h-(2*th));
                redraw = !ok;
            }
        }
#else
        /* no 3D support: always use XOR if SELECTED state has changed */
        if ((new_state ^ curr_state) & SELECTED)
        {
            bb_fill(MD_XOR, FIS_SOLID, IP_SOLID, t.g_x+th, t.g_y+th,
                    t.g_w-(2*th), t.g_h-(2*th));
            redraw = FALSE;
        }
#endif
    }

    if (redraw)
        draw_one(tree, obj, t.g_x, t.g_y);

    gsx_mon();
}


#if CONF_WITH_3D_OBJECTS
/*
 *  Initialise variables related to 3D objects
 */
void init_3d(void)
{
    indtxtmove = 0;         /* indicators: don't move text */
    indcolchange = 1;       /* ... but change colour       */

    acttxtmove = 1;         /* activators: move text       */
    actcolchange = 0;       /* ... but don't change colour */

    /* initialise button colours according to size of palette */
    if (gl_ws.ws_ncolors <= LWHITE)
    {
        actbutcol = indbutcol = backgrcol = WHITE;
    }
    else
    {
        actbutcol = indbutcol = backgrcol = LWHITE;
    }
}


/*
 *  Implements objc_sysvar(): set/get variables to control 3D object display
 */
WORD ob_sysvar(WORD mode, WORD which, WORD in1, WORD in2, WORD *out1, WORD *out2)
{
    /*
     * handle setting the variables
     */
    if (mode)
    {
        switch(which) {
        case LK3DIND:
            if (in1 != -1)
                indtxtmove = in1;
            if (in2 != -1)
                indcolchange = in2;
            break;
        case LK3DACT:
            if (in1 != -1)
                acttxtmove = in1;
            if (in2 != -1)
                actcolchange = in2;
            break;
        case INDBUTCOL:
            if (in1 >= gl_ws.ws_ncolors)
                return 0;
            indbutcol = in1;
            break;
        case ACTBUTCOL:
            if (in1 >= gl_ws.ws_ncolors)
                return 0;
            actbutcol = in1;
            break;
        case BACKGRCOL:
            if (in1 >= gl_ws.ws_ncolors)
                return 0;
            backgrcol = in1;
            break;
        default:
            return 0;
            break;
        }
        return 1;
    }

    /*
     * handle getting the variables
     */
    switch(which) {
    case LK3DIND:
        *out1 = indtxtmove;
        *out2 = indcolchange;
        break;
    case LK3DACT:
        *out1 = acttxtmove;
        *out2 = actcolchange;
        break;
    case INDBUTCOL:
        *out1 = indbutcol;
        break;
    case ACTBUTCOL:
        *out1 = actbutcol;
        break;
    case BACKGRCOL:
        *out1 = backgrcol;
        break;
    case AD3DVALUE:
        *out1 = ADJ3DSTD;
        *out2 = ADJ3DSTD;
        break;
    default:
        return 0;
        break;
    }

    return 1;
}
#endif


UWORD ob_fs(OBJECT *tree, WORD obj, WORD *pflag)
{
    OBJECT *objptr = tree + obj;

    *pflag = objptr->ob_flags;
    return objptr->ob_state;
}
