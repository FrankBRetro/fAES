/*
 * gemfslib.c - the file selector
 *
 * Copyright 1999, Caldera Thin Clients, Inc.
 *           2002-2022 The EmuTOS development team
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#include "emutos.h"
#include "aesprg.h"
#include "biosbind.h"
#include "struct.h"
#include "obdefs.h"
#include "tosvars.h"
#include "aesdefs.h"
#include "aesext.h"
#include "gemlib.h"
#include "gem_rsc.h"

#include "gemdos.h"
#include "gemoblib.h"
#include "gemfmlib.h"
#include "gemgsxif.h"
#include "gemgrlib.h"
#include "geminit.h"
#include "gemfslib.h"
#include "gemrslib.h"
#include "optimize.h"
#include "rectfunc.h"
#include "gemerror.h"
#include "gemmint.h"
#include "geminit.h"
#include "gempd.h"
#include "aesvars.h"
#include "gemobed.h"
#include "string.h"
#include "intmath.h"
#include "asm.h"
#include "miscutil.h"
#include "gemwmlib.h"
#include "gemflag.h"
#include "gemevlib.h"

#define NM_NAMES (F9NAME-F1NAME+1)      /* in the resource */
#define FSOBJS   53                     /* objects of FSELECTR in the resource */
#define NAME_OFFSET F1NAME
#define NM_DRIVES (FSLSTDRV-FS1STDRV+1)
#define DRIVE_OFFSET FS1STDRV
#define DRIVE_ROWS   9              /* (3 columns of buttons for the standard 26 drives) */

#define LEN_FSNAME (LEN_ZFNAME+1)   /* includes leading flag byte & trailing nul */
#define LEN_FSPATH  300             /* room for a path and a long name */
#define LEN_FSWORK  (3*LEN_FSPATH)  /* total workarea length in fs_input() */
#define MAX_FSPATH  126             /* the longest that MiNT takes */
#define MAX_FSFILES 3000L           /* MiNT mode: don't take all the memory */

#if !CONF_WITH_WORKSPACES
static GRECT gl_rfs;
#endif

#define LEN_LNAME   256
#define LEN_LCOLS   128             /* a line of the dialog */
#define MAX_EXTRA   80              /* columns that it can get wider */
#define BIG_EXTRA   30              /* and that it is as long as the user has not said anything */

/*
 * MiNT mode: the box at the lower right makes the dialog larger, for more names
 * at once, and longer ones.  It is a copy of the one in the resource then, with
 * more lines behind the last object: see fs_copy().
 */
#define MAX_ROWS    40
#define NM_TREE     (FSOBJS+MAX_ROWS-NM_NAMES+1)
#define FSSIZER     (NM_TREE-1)
#define NM_ROWS     (ws->ws_fsrows)     /* lines in the list */

typedef struct
{
    OBJECT  tree[NM_TREE];
    TEDINFO ted[MAX_ROWS-NM_NAMES];
    char    text[MAX_ROWS-NM_NAMES][LEN_LCOLS];
} FSBOX;

static WORD kept_rows = NM_NAMES;       /* as the user has made it */
static WORD kept_extra = -1;

/* the object of a line of the list, 0 is the first one */
#define ROWOB(i)    (((i) < NM_NAMES) ? F1NAME+(i) : FSOBJS+(i)-NM_NAMES)

static const char gl_fsobj[4] = {FTITLE, FILEBOX, SCRLBAR, 0x0};

#define ad_fsnames  (ws->ws_fsnames)    /* holds filenames in currently-displayed directory */
#define g_fslist    (ws->ws_fslist)      /* offsets of filenames within ad_fsnames */
#define nm_files    (ws->ws_nmfiles)       /* total number of slots in g_fslist[] */
#define fs_size     (ws->ws_fssize)        /* bytes at ad_fsnames */

/*
 * MiNT mode, long names: for programs that have said with shel_write(9)
 * that they take them (AP_LONGN).  Their buffers must have LEN_LNAME bytes
 * for the path and for the name.  (Pdomain(1) says nothing: MiNTLib calls it
 * for every program, also for those with 13 bytes for a name.)
 *
 * The dialog is made wider where the screen has room for that; fs_long()
 * prepares it and fs_short() puts everything back.
 */
#define NM_LTED     (NM_NAMES+3)    /* TEDINFOs that are changed */

typedef struct
{
    TEDINFO ted[NM_LTED];           /* as they were */
    WORD    extra;                  /* columns added */
    WORD    width;                  /* characters of a name in the list */
    WORD    shift;                  /* the first one that is shown */
    WORD    longest;                /* the longest name of the folder */
    BOOL    drive83;                /* this drive has only 8.3 names */
    WORD    selwidth;               /* characters in the selection field */
    char    line[NM_LTED][LEN_LCOLS];
    char    tmplt[2][LEN_LCOLS];
    char    name[LEN_LNAME];        /* the selected name */
    char    shown[LEN_LCOLS];       /* and what the field shows for it */
    char    path[LEN_FSPATH];
    struct
    {
        LONG index;
        char name[LEN_LNAME];
    } entry;                        /* for Dreaddir() */
    UWORD   xattr[32];
} FSLONG;

#define lf  ((FSLONG *)ws->ws_fslong)                  /* NULL: 8.3 names */

static const char fs_lobj[NM_LTED] =
{
    FSDIRECT, FSSELECT, FTITLE,
    F1NAME, F2NAME, F3NAME, F4NAME, F5NAME, F6NAME, F7NAME, F8NAME, F9NAME
};


/* MiNT bindings, inline as in gemmint.c */
static __inline__ LONG Dopendir(const char *name, WORD flag)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  %2,-(sp)\n\t"
        "move.l  %1,-(sp)\n\t"
        "move.w  #0x128,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #8,sp"
         : "=r"(retval)
         : "r"(name), "r"(flag)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

static __inline__ LONG Dreaddir(WORD len, LONG handle, void *buf)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.l  %3,-(sp)\n\t"
        "move.l  %2,-(sp)\n\t"
        "move.w  %1,-(sp)\n\t"
        "move.w  #0x129,-(sp)\n\t"
        "trap    #1\n\t"
        "lea     12(sp),sp"
         : "=r"(retval)
         : "r"(len), "r"(handle), "r"(buf)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

static __inline__ LONG Dclosedir(LONG handle)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.l  %1,-(sp)\n\t"
        "move.w  #0x12b,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #6,sp"
         : "=r"(retval)
         : "r"(handle)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

static __inline__ LONG Fxattr(WORD flag, const char *name, void *xattr)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.l  %3,-(sp)\n\t"
        "move.l  %2,-(sp)\n\t"
        "move.w  %1,-(sp)\n\t"
        "move.w  #0x12c,-(sp)\n\t"
        "trap    #1\n\t"
        "lea     12(sp),sp"
         : "=r"(retval)
         : "r"(flag), "r"(name), "r"(xattr)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

static __inline__ LONG Dpathconf(const char *name, WORD mode)
{
    register LONG retval __asm__("d0");

    __asm__ volatile (
        "move.w  %2,-(sp)\n\t"
        "move.l  %1,-(sp)\n\t"
        "move.w  #0x124,-(sp)\n\t"
        "trap    #1\n\t"
        "addq.l  #8,sp"
         : "=r"(retval)
         : "r"(name), "r"(mode)
         : "d1", "d2", "a0", "a1", "a2", "memory", "cc"
        );
    return retval;
}

#define DP_NAMEMAX  3
#define DIR_ERROR(h)    (((h) & 0xff000000L) == 0xff000000L)


/*
 *  initialise the file selector
 */
void fs_start(void)
{
#if CONF_WITH_3D_OBJECTS
    OBJECT *obj, *tree = ws_rsctree(FSELECTR);
    TEDINFO *ted;
    WORD i, row;

    /*
     * adjust the positions and/or dimensions of all the objects within
     * FILEAREA (the IBOX that contains the closer, title, scroll bar,
     * and filenames), plus FILEAREA itself
     *
     * at the same time, we set any 3D object bits required
     */
    tree[FCLSBOX].ob_flags |= FL3DACT;
    tree[FCLSBOX].ob_x += ADJ3DSTD;
    tree[FCLSBOX].ob_y += ADJ3DSTD;

    tree[FTITLE].ob_flags |= FL3DBAK;
    tree[FTITLE].ob_x += 2*ADJ3DSTD-1;
    tree[FTITLE].ob_height += 2*ADJ3DSTD;
    /* use pattern 4, just like TOS4 */
    ted = (TEDINFO *)tree[FTITLE].ob_spec;
    ted->te_color = (ted->te_color & 0xff8f) | (IP_4PATT<<4);

    tree[FILEBOX].ob_y += 3*ADJ3DSTD-1;
    tree[FILEBOX].ob_width += ADJ3DSTD;

    tree[SCRLBAR].ob_x += 2*ADJ3DSTD-1;
    tree[SCRLBAR].ob_y += 3*ADJ3DSTD-1;

    tree[FUPAROW].ob_flags |= FL3DACT;
    tree[FUPAROW].ob_x += ADJ3DSTD;
    tree[FUPAROW].ob_y += ADJ3DSTD;
    tree[FUPAROW].ob_width -= 2*ADJ3DSTD;

    tree[FSVSLID].ob_y += 3*ADJ3DSTD;
    tree[FSVSLID].ob_height -= 6*ADJ3DSTD;

    /* use pattern 4, just like TOS4 */
    tree[FSVSLID].ob_spec = (tree[FSVSLID].ob_spec & 0xffffff8fL) | (IP_4PATT<<4);

    /* we only adjust x/w of FSVELEV here, because y/h are set dynamically */
    tree[FSVELEV].ob_flags |= FL3DACT;
    tree[FSVELEV].ob_x += ADJ3DSTD;
    tree[FSVELEV].ob_width -= 2*ADJ3DSTD;

    tree[FDNAROW].ob_flags |= FL3DACT;
    tree[FDNAROW].ob_x += ADJ3DSTD;
    tree[FDNAROW].ob_y -= ADJ3DSTD;
    tree[FDNAROW].ob_width -= 2*ADJ3DSTD;

    tree[FILEAREA].ob_y -= 6;       /* squeeze things together vertically */
    tree[FILEAREA].ob_width += 2*ADJ3DSTD - 1;
    tree[FILEAREA].ob_height += 3*ADJ3DSTD - 1;

    /*
     * adjust the position of all the drive-letter boxes, plus FSDRIVES
     * (the IBOX that includes them)
     *
     * at the same time we mark them as 3D indicators
     */
    for (i = 0, obj = tree+DRIVE_OFFSET, row = 0; i < NM_DRIVES; i++, obj++, row++)
    {
        if (row >= DRIVE_ROWS)
            row = 0;
        obj->ob_flags |= FL3DIND;
        obj->ob_x += 2*ADJ3DSTD;
        obj->ob_y += 2*ADJ3DSTD + row*(3*ADJ3DSTD-1);
    }

    tree[FSDRIVES].ob_height += 2*ADJ3DSTD + DRIVE_ROWS*(3*ADJ3DSTD-1);
    tree[FSDRIVES].ob_width += 4*ADJ3DSTD;

    /*
     * finally, handle the remaining objects that have ROOT as a parent, plus ROOT
     *
     * FSOK/FSCANCEL must move left to avoid interfering with FSDRIVES in lower resolutions
     */
    tree[FSDIRECT].ob_flags |= FL3DBAK;
    tree[FSSELECT].ob_flags |= FL3DBAK;
    tree[FSDRVTXT].ob_flags |= FL3DBAK;

    tree[FSOK].ob_flags |= FL3DACT;
    tree[FSOK].ob_x = tree[FILEAREA].ob_x;
    tree[FSOK].ob_y += ADJ3DSTD;

    tree[FSCANCEL].ob_flags |= FL3DACT;
    tree[FSCANCEL].ob_x = tree[FILEAREA].ob_x + tree[FILEAREA].ob_width - tree[FSCANCEL].ob_width;
    tree[FSCANCEL].ob_y = tree[FSOK].ob_y;

    tree[ROOT].ob_flags |= FL3DBAK;
    tree[ROOT].ob_height += 2*ADJ3DSTD;

    ob_center(tree, &gl_rfs);
#else
    OBJECT *tree = ws_rsctree(FSELECTR);
    WORD diff;

    ob_center(tree, &gl_rfs);

    /*
     * for cosmetic reasons, we make the vertical slider width equal to
     * the standard box width in the current resolution.  since the FTITLE
     * object overhangs the vertical slider, we must adjust its width too.
     */
    diff = tree[SCRLBAR].ob_width - gl_wbox;
    tree[FTITLE].ob_width -= diff;
    tree[SCRLBAR].ob_width = gl_wbox;
    tree[FUPAROW].ob_width = gl_wbox;
    tree[FDNAROW].ob_width = gl_wbox;
    tree[FSVSLID].ob_width = gl_wbox;
    tree[FSVELEV].ob_width = gl_wbox;
#endif
}


/*
 *  centre specified G_STRING in the root object
 */
static void centre_title(OBJECT *tree,WORD objnum)
{
    OBJECT *root = tree;
    OBJECT *str = root+objnum;

    str->ob_x = (root->ob_width - strlen((char *)str->ob_spec)*gl_wchar) / 2;
}


/*
 *  Routine to back off the end of a path string, stopping at either
 *  the first path separator or at the colon preceding the drive specifier.
 *  The second argument specifies the end of the string; if NULL, the
 *  end is determined via strlen().  If the scan is stopped by a colon,
 *  the routine inserts a path separator in the string immediately following
 *  the colon.
 *
 *  Returns a pointer to the beginning of the string (if no colon or
 *  backslash found), or to the last path separator.
 */
static char *fs_back(char *pstr, char *pend)
{
    char *p;

    if (!pend)
        pend = pstr + strlen(pstr);

    /* back off to last path separator (or colon) */
    for (p = pend; p != pstr; p--)
    {
        if (*p == PATHSEP)
            break;
        if (*p == DRIVESEP)
        {
            if (p == pstr+1)    /* X: at the start of the string */
            {
                ins_char(++p,0,PATHSEP,LEN_ZPATH-3);
                break;
            }
        }
    }

    return p;
}


/*
 *  Routine to back up a path and return the pointer to the beginning
 *  of the file specification part
 */
static char *fs_pspec(char *pstr, char *pend)
{
    pend = fs_back(pstr, pend);
    if (*pend == PATHSEP)
        pend++;

    return pend;
}


/*
 *  Routine to compare files based on name
 *  Note: folders always sort lowest because the first character is \007
 */
static WORD fs_comp(char *name1, char *name2)
{
    WORD c1, c2;

    if (!lf)
        return strcmp(name1, name2);

    do                              /* long names: a is the same as A */
    {
        c1 = toupper((UBYTE)*name1++);
        c2 = toupper((UBYTE)*name2++);
    } while(c1 && (c1 == c2));

    return c1 - c2;
}


static LONG fs_add(WORD thefile, LONG fs_index, const char *name, BOOL isfolder)
{
    WORD len;

    g_fslist[thefile] = fs_index;
    ad_fsnames[fs_index++] = isfolder ? 0x07 : ' ';
    len = strlencpy(ad_fsnames+fs_index,name);
    fs_index += len + 1;
    if (lf && (len > lf->longest))
        lf->longest = len;
    return fs_index;
}


/*
 *  Compare a long name with a mask: * is any number of characters, dots
 *  too, and *.* is everything
 */
static BOOL fs_match(const char *mask, const char *name)
{
    if (!strcmp(mask, "*.*"))
        return TRUE;

    for ( ; *mask; mask++, name++)
    {
        if (*mask == '*')
        {
            for (mask++; ; name++)
            {
                if (fs_match(mask, name))
                    return TRUE;
                if (!*name)
                    return FALSE;
            }
        }
        if (!*name || ((*mask != '?') && (toupper((UBYTE)*mask) != toupper((UBYTE)*name))))
            return FALSE;
    }

    return !*name;
}


/*
 *  Read a folder of a drive with long names.  'path' ends where the name
 *  has to go ('fname').  Returns ENMFIL at the end, like dos_snext(), or
 *  an error; EINVFN if the drive has only 8.3 names.
 */
static WORD fs_readlong(char *path, char *fname, char *pspec, LONG *pfile)
{
    LONG handle, ret, fs_index = 0L, thefile = 0L;
    char *name = lf->entry.name;
    BOOL isfolder;

    *fname = '\0';
    if (Dpathconf(path, DP_NAMEMAX) <= 12)
        return EINVFN;
    handle = Dopendir(path, 0);
    if (DIR_ERROR(handle))
        return handle;

    while((thefile < nm_files) && (fs_index < fs_size-LEN_LNAME-2))
    {
        ret = Dreaddir(sizeof(lf->entry), handle, &lf->entry);
        if (ret == ENMFIL)
            break;
        if (ret)                    /* a name that is too long for us */
        {
            if (ret == ERANGE)
                continue;
            break;
        }
        if (!strcmp(name, ".") || !strcmp(name, ".."))
            continue;
        if (fname - path + strlen(name) > MAX_FSPATH)
            continue;               /* nobody could open it */
        strcpy(fname, name);
        isfolder = (Fxattr(0, path, lf->xattr) == 0) && ((lf->xattr[0] & 0xf000) == 0x4000);
        if (isfolder || fs_match(pspec, name))
        {
            fs_index = fs_add(thefile, fs_index, name, isfolder);
            thefile++;
        }
    }
    Dclosedir(handle);
    *pfile = thefile;

    return ENMFIL;
}


/*
 *  The user may have typed a long name for a drive with 8.3 names.  Puts what
 *  is possible of it into 'to', and returns FALSE if that is the same
 */
static BOOL fs_shorten(char *to, const char *name)
{
    const char *p, *ext = NULL;
    char c, buf[LEN_ZFNAME];
    WORD n = 0, most = 8;
    BOOL changed = FALSE;

    for (p = name; *p; p++)
        if ((*p == '.') && (p != name))
            ext = p;
    for (p = name; *p; p++)
    {
        c = *p;
        if (p == ext)
        {
            buf[n++] = '.';
            most = n + 3;
            continue;
        }
        if (n >= most)
        {
            changed = TRUE;
            continue;
        }
        if ((c == ' ') || (c == '.') || (c & 0x80))
        {
            c = '_';
            changed = TRUE;
        }
        buf[n++] = toupper((UBYTE)c);
    }
    buf[n] = '\0';
    if (changed)
        strcpy(to, buf);

    return changed;
}


/*
 *  Is there a file of this name in the folder?  'path' ends with a mask.  Such
 *  a name is to stay as it is: a drive with 8.3 names may have some with
 *  spaces (the Mac's folder does, when longer names are cut)
 */
static BOOL fs_there(const char *path, const char *name)
{
    char all[LEN_ZPATH+1];
    DTA mine, *user_dta;
    const char *p, *end = path;
    LONG ret;

    for (p = path; *p; p++)
        if (*p == '\\')
            end = p + 1;
    if ((end - path) + strlen(name) > LEN_ZPATH)
        return FALSE;
    memcpy(all, path, end - path);
    strcpy(all + (end - path), name);

    user_dta = dos_gdta();
    dos_sdta(&mine);
    ret = dos_sfirst(all, 0);
    dos_sdta(user_dta);

    return ret == 0;
}


/*
 *  Make a particular path the active path.  This involves
 *  reading its directory, initializing a file list, and filling
 *  out the information in the path node.  Then sort the files.
 *
 *  Returns FALSE iff error occurred
 */
static WORD fs_active(char *ppath, char *pspec, WORD *pcount)
{
    WORD ret;
    LONG thefile, fs_index, temp;
    WORD i, j, gap;
    char *fname, shortpath[LEN_ZPATH+1], *allpath = shortpath;
    DTA *user_dta;

    set_mouse_to_hourglass();

    thefile = 0L;
    fs_index = 0L;

    if (lf)
    {
        allpath = lf->path;
        lf->longest = lf->shift = 0;
    }
    strcpy(allpath, ppath);         /* 'allpath' gets all files */
    fname = fs_pspec(allpath,NULL);
    if (lf)
    {
        ret = fs_readlong(allpath, fname, pspec, &thefile);
        lf->drive83 = (ret == EINVFN);
        if (ret != EINVFN)
            goto sort;
    }
    set_all_files(fname);

    user_dta = dos_gdta();          /* remember user's DTA */
    dos_sdta(&D.g_dta);
    ret = dos_sfirst(allpath, FA_SUBDIR);

    /*
     * like Atari TOS, we silently ignore any filenames that we don't
     * have room for.  this should be an extremely rare occurrence.
     */
    while((ret == 0) && (thefile < nm_files))
    {
        /* if it is a real file or directory then save it and set
         * the first byte to tell which
         */
        if (D.g_dta.d_fname[0] != '.')
        {
            if ((D.g_dta.d_attrib & FA_SUBDIR) || (wildcmp(pspec, D.g_dta.d_fname)))
            {
                fs_index = fs_add(thefile, fs_index, D.g_dta.d_fname,
                                    (D.g_dta.d_attrib & FA_SUBDIR) != 0);
                thefile++;
            }
        }
        ret = dos_snext();
    }

    dos_sdta(user_dta);             /* restore user DTA */

sort:
    *pcount = thefile;

    /* sort files using shell sort from page 108 of K&R C Prog. Lang. */
    for (gap = thefile/2; gap > 0; gap /= 2)
    {
        for (i = gap; i < thefile; i++)
        {
            for (j = i-gap; j >= 0; j -= gap)
            {
                if (fs_comp(ad_fsnames+g_fslist[j],ad_fsnames+g_fslist[j+gap]) <= 0)
                    break;
                temp = g_fslist[j];
                g_fslist[j] = g_fslist[j+gap];
                g_fslist[j+gap] = temp;
            }
        }
    }

    set_mouse_to_arrow();

    if ((ret == EFILNF) || (ret == ENMFIL))
        return TRUE;

    if (!IS_BIOS_ERROR(ret))    /* if BDOS error, issue message via form_error(): */
        fm_error(-ret-31);      /* (need to convert to 'MS-DOS error code')       */

    return FALSE;
}


/*
 *  Routine to adjust the scroll counters by one in either
 *  direction, being careful not to overrun or underrun the
 *  tail and head of the list
 */
static WORD fs_1scroll(WORD curr, WORD count, WORD touchob)
{
    WORD newcurr;

    newcurr = (touchob == FUPAROW) ? (curr - 1) : (curr + 1);
    if (newcurr < 0)
        newcurr++;
    if ((count - newcurr) < NM_ROWS)
        newcurr--;
    return (count > NM_ROWS) ? newcurr : curr;
}


/*
 *  Long names: make a line of the list.  Names that are wider than the list
 *  can be scrolled sideways, until their end is in sight; arrows say that
 *  there is more.
 */
static void fs_line(char *line, const char *entry)
{
    WORD hidden = strlen(entry+1) - lf->width;
    WORD shift = max(0, min(lf->shift, hidden));

    *line++ = *entry++;
    *line++ = ' ';
    strlcpy(line, entry+shift, lf->width+1);
    if (shift > 0)
        line[0] = '\4';
    if (hidden > shift)
        line[lf->width-1] = '\3';
}


/*
 *  Long names: the title of the list is the mask, with arrows to click on if
 *  some names are wider than the list
 */
static void fs_title(const char *mask)
{
    char *p = lf->line[2];

    if (lf->longest > lf->width)
    {
        *p++ = '\4';
        *p++ = ' ';
        p += strlencpy(p, mask);
        *p++ = ' ';
        *p++ = '\3';
        *p = '\0';
    }
    else
        strcpy(p, mask);
}


static void fs_format(OBJECT *tree, WORD currtop, WORD count);


/*
 *  Long names: a click on the left or right half of the title scrolls
 *  sideways
 */
static void fs_sideways(OBJECT *tree, WORD mx, WORD curr, WORD count, WORD sel)
{
    WORD shift, step = lf->width / 2, most = lf->longest - lf->width;
    GRECT t;

    if (most <= 0)
        return;
    ob_actxywh(tree, FTITLE, &t);
    shift = lf->shift + ((mx < t.g_x + t.g_w/2) ? -step : step);
    shift = max(0, min(shift, most));
    if (shift == lf->shift)
        return;
    lf->shift = shift;
    fs_format(tree, curr, count);
    if (sel)
        tree[ROWOB(sel-1)].ob_state = SELECTED;
    ob_draw(tree, FILEBOX, MAX_DEPTH);
}


/*
 *  Long names: show the selected name; one that is too long for the field
 *  loses its middle.  See fs_getname().
 */
static void fs_putname(OBJECT *tree)
{
    TEDINFO *ted = (TEDINFO *)(tree+FSSELECT)->ob_spec;
    WORD len = strlen(lf->name), w = lf->selwidth, head;

    if (len > w)
    {
        head = (w - 3) / 2;
        memcpy(lf->shown, lf->name, head);
        strcpy(lf->shown+head, "...");
        strcpy(lf->shown+head+3, lf->name+len-(w-3-head));
    }
    else
        strcpy(lf->shown, lf->name);
    strcpy(ted->te_ptext, lf->shown);
}


/*
 *  ... and the name that is in the field, unless it has not been edited
 */
static char *fs_getname(char *field)
{
    return strcmp(field, lf->shown) ? field : lf->name;
}


/*
 *  Make the dialog wider by some columns, or narrower
 */
static void fs_widen(OBJECT *tree, WORD columns)
{
    WORD w = columns * gl_wchar, i;

    tree[ROOT].ob_width += w;
    tree[FSDIRECT].ob_width += w;
    tree[FSDRVTXT].ob_x += w;
    tree[FSDRIVES].ob_x += w;
    tree[FILEAREA].ob_width += w;
    tree[FTITLE].ob_width += w;
    tree[SCRLBAR].ob_x += w;
    tree[FILEBOX].ob_width += w;
    for (i = 0; i < MAX_ROWS; i++)
        tree[ROWOB(i)].ob_width += w;
    tree[FSCANCEL].ob_x += w;
    tree[FSSIZER].ob_x += w;
}


/*
 *  Long names: the lines for the path and for the selection, as wide as the
 *  dialog is now
 */
static void fs_fields(OBJECT *tree)
{
    TEDINFO *ted;
    WORD j, len;
    char *p;

    lf->width = tree[F1NAME].ob_width / gl_wchar - 2;

    /* the path */
    ted = (TEDINFO *)tree[FSDIRECT].ob_spec;
    len = lf->ted[0].te_txtlen - 1 + lf->extra;
    memset(lf->tmplt[0], '_', len);
    lf->tmplt[0][len] = '\0';
    ted->te_ptmplt = lf->tmplt[0];
    ted->te_pvalid = "X";
    ted->te_txtlen = ted->te_tmplen = len + 1;

    /* the selection: up to where 'Drive:' starts */
    ted = (TEDINFO *)tree[FSSELECT].ob_spec;
    p = lf->tmplt[1];
    strcpy(p, lf->ted[1].te_ptmplt);
    for (j = 0; p[j] && (p[j] != '_'); j++)
        ;
    lf->selwidth = (tree[FSDRVTXT].ob_x - tree[FSSELECT].ob_x) / gl_wchar - 1 - j;
    memset(p+j, '_', lf->selwidth);
    p[j+lf->selwidth] = '\0';
    ted->te_ptmplt = p;
    ted->te_pvalid = "X";
    ted->te_txtlen = lf->selwidth + 1;
    ted->te_tmplen = j + lf->selwidth + 1;
    tree[FSSELECT].ob_width = (j + lf->selwidth) * gl_wchar;
}


/*
 *  Prepare the dialog for long names
 */
static void fs_long(OBJECT *tree)
{
    TEDINFO *ted;
    WORD i;

    for (i = 0; i < NM_LTED; i++)
    {
        ted = (TEDINFO *)tree[(WORD)fs_lobj[i]].ob_spec;
        lf->ted[i] = *ted;
        ted->te_ptext = lf->line[i];
    }

    /* an even number, so that nothing is off by half a character */
    lf->extra = (gl_width - tree[ROOT].ob_width) / gl_wchar - 2;
    lf->extra = min(max(lf->extra, 0), (kept_extra < 0) ? BIG_EXTRA : kept_extra) & ~1;
    fs_widen(tree, lf->extra);
    for (i = 0; i < MAX_ROWS; i++)
    {
        tree[ROWOB(i)].ob_x -= gl_wchar;        /* the margins, too */
        tree[ROWOB(i)].ob_width += 2*gl_wchar;
        ted = (TEDINFO *)tree[ROWOB(i)].ob_spec;
        ted->te_txtlen = LEN_LCOLS;
    }
    fs_fields(tree);
}


static void fs_short(OBJECT *tree)
{
    WORD i;
    TEDINFO *ted;

    for (i = 0; i < NM_LTED; i++)
    {
        ted = (TEDINFO *)tree[(WORD)fs_lobj[i]].ob_spec;
        *ted = lf->ted[i];
    }
}


/*
 *  The list with this many lines
 */
static void fs_height(OBJECT *tree, WORD rows)
{
    WORD h = (rows - NM_ROWS) * tree[F1NAME].ob_height, i;

    NM_ROWS = rows;
    tree[ROOT].ob_height += h;
    tree[FILEAREA].ob_height += h;
    tree[FILEBOX].ob_height += h;
    tree[SCRLBAR].ob_height += h;
    tree[FSVSLID].ob_height += h;
    tree[FDNAROW].ob_y += h;
    tree[FSOK].ob_y += h;
    tree[FSCANCEL].ob_y += h;
    tree[FSSIZER].ob_y += h;
    for (i = NM_NAMES-1; i < rows-1; i++)
        tree[ROWOB(i)].ob_next = ROWOB(i+1);
    tree[ROWOB(rows-1)].ob_next = FILEBOX;
    tree[FILEBOX].ob_tail = ROWOB(rows-1);
}


/*
 *  A copy of the dialog, with more lines and the box that changes its size
 */
static OBJECT *fs_copy(FSBOX *box)
{
    OBJECT *tree = box->tree, *obj;
    TEDINFO *ted;
    WORD i, rows;

    memcpy(tree, ws_rsctree(FSELECTR), FSOBJS*sizeof(OBJECT));
    ted = (TEDINFO *)tree[F9NAME].ob_spec;
    for (i = NM_NAMES; i < MAX_ROWS; i++)
    {
        obj = tree + ROWOB(i);
        *obj = tree[F9NAME];
        obj->ob_y += (i - NM_NAMES + 1) * obj->ob_height;
        box->ted[i-NM_NAMES] = *ted;
        box->ted[i-NM_NAMES].te_ptext = box->text[i-NM_NAMES];
        box->text[i-NM_NAMES][0] = '\0';
        obj->ob_spec = (LONG)&box->ted[i-NM_NAMES];
    }
    tree[FSOBJS-1].ob_flags &= ~LASTOB;

    obj = tree + FSSIZER;
    obj->ob_next = ROOT;
    obj->ob_head = obj->ob_tail = NIL;
    obj->ob_type = G_BOXCHAR;
    obj->ob_flags = TOUCHEXIT | LASTOB;
    obj->ob_state = NORMAL;
    obj->ob_spec = 0x06011100L;
    obj->ob_width = gl_wbox;
    obj->ob_height = gl_hbox;
    obj->ob_x = tree[ROOT].ob_width - obj->ob_width;
    obj->ob_y = tree[ROOT].ob_height - obj->ob_height;
    tree[tree[ROOT].ob_tail].ob_next = FSSIZER;
    tree[ROOT].ob_tail = FSSIZER;

    /* the mouse can move it, see fs_drag() */
    tree[ROOT].ob_flags |= TOUCHEXIT;
    tree[FSTITLE].ob_flags |= TOUCHEXIT;

    rows = NM_NAMES + (gl_height - gl_hbox - tree[ROOT].ob_height) / tree[F1NAME].ob_height;
    fs_height(tree, max(NM_NAMES, min(rows, kept_rows)));

    return tree;
}


/*
 *  Routine to take the filenames that will appear in the window,
 *  based on the current scrolled position, and point at them
 *  with the sub-tree of G_STRINGs that makes up the window box.
 */
static void fs_format(OBJECT *tree, WORD currtop, WORD count)
{
    WORD i, cnt;
    WORD y, h, th;
    char   *p, name[LEN_FSNAME];
    OBJECT *obj, *treeptr = tree;

    /* build in real text strings */
    cnt = min(NM_ROWS, count - currtop);
    for (i = 0; i < NM_ROWS; i++)
    {
        obj = treeptr + ROWOB(i);
        if (i < cnt)
        {
            p = ad_fsnames + g_fslist[currtop+i];
            if (lf)
            {
                fs_line(((TEDINFO *)obj->ob_spec)->te_ptext, p);
                obj->ob_type = G_BOXTEXT;
                obj->ob_state = NORMAL;
                continue;
            }
            fmt_str(p+1, name+1);       /* format file/folder name */
            name[0] = p[0];             /* copy file/folder indicator */
        }
        else
        {
            name[0] = ' ';
            name[1] = '\0';
        }
        inf_sset(treeptr, ROWOB(i), name);
        obj->ob_type = lf ? G_BOXTEXT : G_FBOXTEXT;
        obj->ob_state = NORMAL;
    }

    /* size and position the elevator */
    y = 0;
    obj = treeptr + FSVSLID;
    th = h = obj->ob_height;
    if (count > NM_ROWS)
    {
        h = mul_div_round(NM_ROWS, h, count);
        h = max(gl_hbox, h);            /* min size elevator */
        y = mul_div_round(currtop, th-h, count-NM_ROWS);
    }
#if CONF_WITH_3D_OBJECTS
    y += ADJ3DSTD;
    h -= 2 * ADJ3DSTD;      /* we assume that 2*ADJ3DSTD < gl_hbox */
#endif
    obj = treeptr + FSVELEV;
    obj->ob_y = y;
    obj->ob_height = h;
}


/*
 *  Routine to select or deselect a file name in the scrollable list.
 */
static void fs_sel(OBJECT *tree, WORD sel, WORD state)
{
    if (sel)
        ob_change(tree, ROWOB(sel-1), state, TRUE);
}


/*
 *  Routine to handle scrolling the directory window a certain number
 *  of file names.
 */
static WORD fs_nscroll(OBJECT *tree, WORD *psel, WORD curr, WORD count,
                       WORD touchob, WORD n)
{
    WORD i, newcurr, diffcurr;
    WORD sy, dy, neg;
    GRECT r[2];

    /* single scroll n times */
    newcurr = curr;
    for (i = 0; i < n; i++)
        newcurr = fs_1scroll(newcurr, count, touchob);

    /* if things changed then redraw */
    diffcurr = newcurr - curr;
    if (diffcurr)
    {
        curr = newcurr;
        fs_sel(tree, *psel, NORMAL);
        *psel = 0;
        fs_format(tree, curr, count);
        gsx_gclip(&r[1]);
        ob_actxywh(tree, F1NAME, r);

        if ((neg = (diffcurr < 0)) != 0)
            diffcurr = -diffcurr;

        if (diffcurr < NM_ROWS)
        {
            sy = r[0].g_y + (r[0].g_h * diffcurr);
            dy = r[0].g_y;

            if (neg)
            {
                dy = sy;
                sy = r[0].g_y;
            }

            bb_screen(r[0].g_x, sy, r[0].g_x, dy, r[0].g_w, r[0].g_h * (NM_ROWS - diffcurr) );
            if (!neg)
                r[0].g_y += r[0].g_h * (NM_ROWS - diffcurr);
        }
        else
            diffcurr = NM_ROWS;

        r[0].g_h *= diffcurr;

        for (i = 0; i < 2; i++)
        {
            gsx_sclip(&r[i]);
            ob_draw(tree, ((i) ? FSVSLID : FILEBOX), MAX_DEPTH);
        }
    }

    return curr;
}


/*
 *  Routine to call when a new directory has been specified.  This
 *  will activate the directory, format it, and display it.
 *
 *  Returns FALSE iff error occurred
 */
static WORD fs_newdir(char *fpath, char *pspec, OBJECT *tree, WORD *pcount)
{
    const char *ptmp;
    OBJECT *obj;
    TEDINFO *tedinfo;

    /* load the filenames matching pspec, sort them, and insert
     * the names in the file selector scroll box
     */
    ob_draw(tree, FSDIRECT, MAX_DEPTH);
    if (!fs_active(fpath, pspec, pcount))
        return FALSE;           /* e.g. path does not exist */

    fs_format(tree, 0, *pcount);

    obj = tree + FTITLE;        /* update FTITLE with ptr to mask */
    tedinfo = (TEDINFO *)obj->ob_spec;
    if (lf)
        fs_title(pspec);
    else
        tedinfo->te_ptext = pspec;

    ptmp = gl_fsobj;            /* redraw file selector objects */
    while(*ptmp)
        ob_draw(tree, *ptmp++, MAX_DEPTH);

    return TRUE;
}


/*
 *  sets wildcard mask from string
 *  if no mask, uses default *.* & adds it to string
 *
 *  note: although the mask ought to be no longer than LEN_ZFNAME bytes,
 *  the user can enter a string of arbitrary length in the file selector
 *  dialog.  we must preserve this for display and comparison purposes
 *  (so path_changed() can detect a change properly).  therefore we allow
 *  up to LEN_ZPATH bytes.
 */
static void set_mask(char *mask, char *path)
{
    char *pend;

    pend = fs_pspec(path, NULL);
    if (!*pend)                 /* if there's no mask, add one */
        set_all_files(pend);
    strlcpy(mask, pend, LEN_ZPATH);
}


/*
 *  Marks object corresponding to specified drive as selected,
 *  and all others as deselected.  Optionally, if the selected
 *  drive has changed, the affected drive buttons are redrawn.
 */
static void select_drive(OBJECT *treeaddr, WORD drive, WORD redraw)
{
    WORD i, olddrive = -1;
    OBJECT *obj, *start = treeaddr+DRIVE_OFFSET;

    if ((drive < 0) || (drive >= NM_DRIVES))    /* invalid, don't change selected */
        return;

    for (i = 0, obj = start; i < NM_DRIVES; i++, obj++)
    {
        if (obj->ob_state & SELECTED)
        {
            obj->ob_state &= ~SELECTED;
            olddrive = i;
        }
    }
    (start+drive)->ob_state |= SELECTED;

    if (redraw && (drive != olddrive))
    {
        if (olddrive >= 0)
            ob_draw(treeaddr,olddrive+DRIVE_OFFSET,MAX_DEPTH);
        ob_draw(treeaddr,drive+DRIVE_OFFSET,MAX_DEPTH);
    }
}


/*
 *  Compares specified path to FSDIRECT TEDINFO text and
 *  returns 1 iff it is different in the first n characters,
 *  where n is the maximum text length from the TEDINFO.
 */
static WORD path_changed(OBJECT *tree, char *path)
{
    OBJECT *obj;
    TEDINFO *ted;

    obj = tree + FSDIRECT;
    ted = (TEDINFO *)obj->ob_spec;

    if (strncmp(path,ted->te_ptext,ted->te_txtlen-1))
        return 1;

    return 0;
}


/*
 *  get drive number from specified path (if possible) or default
 */
static WORD get_drive(char *path)
{
    WORD drive;

    drive = extract_drive_number(path);
    if (drive >= 0)
        return drive;

    return dos_gdrv();
}


/*
 *  MiNT mode: the other programs go on while the file selector is there, but in
 *  640x200 it covers nearly all of them.  So the mouse can take it by its title,
 *  or where it is empty, and put it aside: also partly below the lower or the
 *  right edge of the screen.
 */
static void fs_drag(OBJECT *tree, GRECT *here)
{
    GRECT room;
    WORD x, y;

    room.g_x = gl_rscreen.g_x;
    room.g_y = gl_hbox;                     /* below the menu bar */
    room.g_w = gl_rscreen.g_w + here->g_w - 8 * gl_wchar;
    room.g_h = gl_rscreen.g_h + here->g_h - 3 * gl_hchar;
    fm_own(TRUE);
    gr_dragbox(here->g_w, here->g_h, here->g_x, here->g_y, &room, &x, &y);
    fm_own(FALSE);
    if ((x == here->g_x) && (y == here->g_y))
        return;

    fm_dial(FMD_FINISH, &gl_rcenter, here);
    tree->ob_x += x - here->g_x;
    tree->ob_y += y - here->g_y;
    here->g_x = x;
    here->g_y = y;
    fm_dial(FMD_START, &gl_rcenter, here);
    gsx_sclip(&gl_rscreen);
    ob_draw(tree, ROOT, MAX_DEPTH);
}


/*
 *  The box at the lower right: another size, as far as it makes sense.  Names
 *  of 8.3 don't need more room, so that dialog only gets higher.
 */
static void fs_resize(OBJECT *tree, GRECT *here)
{
    WORD line = tree[F1NAME].ob_height, w0, h0, w, h, rows, extra;

    h0 = here->g_h - (NM_ROWS - NM_NAMES) * line;       /* the smallest one */
    w0 = here->g_w - (lf ? lf->extra * gl_wchar : 0);
    fm_own(TRUE);
    gr_rubbox(here->g_x, here->g_y, w0, h0, &w, &h);
    fm_own(FALSE);
    rows = max(NM_NAMES, min(NM_NAMES + (h - h0 + line/2) / line, MAX_ROWS));
    here->g_h += (rows - NM_ROWS) * line;
    fs_height(tree, rows);
    kept_rows = rows;
    if (lf)
    {
        extra = max(0, min((w - w0 + gl_wchar/2) / gl_wchar, MAX_EXTRA)) & ~1;
        here->g_w += (extra - lf->extra) * gl_wchar;
        fs_widen(tree, extra - lf->extra);
        lf->extra = kept_extra = extra;
        fs_fields(tree);
    }
}


/*
 *  File Selector input routine that takes control of the mouse
 *  and keyboard, searches and sorts the directory, draws the file
 *  selector, interacts with the user to determine a selection
 *  or change of path, and returns to the application with
 *  the selected path, filename, and exit button.
 */
static WORD fs_run(char *pipath, char *pisel, WORD *pbutton, char *pilabel)
{
    BOOL cont, newlist, newsel, newdrive;
    WORD drive, dclkret, error;
    WORD touchob, value, fnum;
    WORD curr, count, sel;
    WORD mx, my;
    OBJECT *tree;
    ULONG bitmask;
    char *ad_fpath, *ad_fname;
    char *pstr = NULL;
    GRECT pt, here;
    FSBOX *box = NULL;
    WORD i;
    char *memblk, *locstr, *locold, *mask;
    char selname[LEN_FSNAME];
    LONG size;
    OBJECT *obj;
    TEDINFO *tedinfo;

    curr = 0;
    count = 0;

    /* get out quick if path is nullptr */
    if (pipath == NULL)
        return FALSE;

    /* if path string is empty, set reasonable default */
    if (*pipath == '\0')
    {
        strcpy(pipath,"A:\\*.*");
        *pipath += dos_gdrv();
    }

    /*
     * get memory for the filename array & the array that points to it:
     * we must have enough memory for the first page of directory names.
     *
     * also get memory for some pathname workareas to save stack space
     * (this also happily reduces code size).
     *
     * the order of data within the gotten area is:
     *  filename pointers
     *  filename array
     *  locstr
     *  locold
     *  mask
     */
    memblk = NULL;
    ws->ws_fslong = NULL;
    size = LEN_FSWORK;
    if (gl_mint && (rlr->p_flags & AP_LONGN))
        size += sizeof(FSLONG);
    if (gl_mint)
        size += sizeof(FSBOX);
    fs_size = (gl_mint && (rlr->p_flags & AP_LONGN)) ? 32 : LEN_FSNAME;    /* for each name, about */
    nm_files = (dos_avail_anyram()-size) / (fs_size+sizeof(char *));
    if (gl_mint)
        nm_files = min(nm_files, MAX_FSFILES);
    fs_size *= nm_files;
    if (nm_files >= NM_NAMES)
        memblk = dos_alloc_anyram(nm_files*sizeof(char *)+fs_size+size);
    if (!memblk)
    {
        fm_show(ALFSMEM, NULL, 1);
        return FALSE;
    }

    g_fslist = (LONG *)memblk;
    ad_fsnames = (char *)(g_fslist+nm_files);
    locstr = ad_fsnames + fs_size;
    locold = locstr + LEN_FSPATH;
    mask = locold + LEN_FSPATH;
    if (gl_mint)
    {
        box = (FSBOX *)(mask + LEN_FSPATH);
        if (rlr->p_flags & AP_LONGN)
        {
            ws->ws_fslong = (FSLONG *)(box + 1);
            bzero(lf, sizeof(FSLONG));
        }
    }

    strcpy(locstr, pipath);
    strcpy(locold,locstr);

    /* init strings in form */
    NM_ROWS = NM_NAMES;
    tree = box ? fs_copy(box) : ws_rsctree(FSELECTR);
    if (lf)
        fs_long(tree);
    rc_copy(&gl_rfs, &here);
    if (box)
        ob_center(tree, &here);
    obj = tree + FTITLE;
    tedinfo = (TEDINFO *)obj->ob_spec;
    set_mask(mask, locstr);             /* save caller's mask */
    if (lf)
        fs_title(mask);
    else
        tedinfo->te_ptext = mask;       /*  & point title line at it */

    obj = tree + FSDIRECT;
    tedinfo = (TEDINFO *)obj->ob_spec;
    ad_fpath = tedinfo->te_ptext;
    inf_sset(tree, FSDIRECT, locstr);

    obj = tree + FSSELECT;
    tedinfo = (TEDINFO *)obj->ob_spec;
    ad_fname = tedinfo->te_ptext;
    if (lf)
    {
        strlcpy(lf->name, pisel, LEN_LNAME);
        fs_putname(tree);
    }
    else
    {
        fmt_str(pisel, selname);        /* selname[] is without dot */
        inf_sset(tree, FSSELECT, selname);
    }

    obj = tree + FSTITLE;
    obj->ob_spec = pilabel ? (LONG)pilabel : (LONG)rs_str(ITEMSLCT);
    centre_title(tree,FSTITLE);

    /* set drive buttons */
    obj = tree + DRIVE_OFFSET;
    for (drive = 0, bitmask = 1; drive < NM_DRIVES; drive++, bitmask <<= 1, obj++)
    {
#if CONF_AES_LOADABLE
        if (Drvmap() & bitmask)
#else
        if (drvbits & bitmask)
#endif
            obj->ob_state &= ~DISABLED;
        else
            obj->ob_state |= DISABLED;
    }
    select_drive(tree,get_drive(locstr),0);

    /* set clip and start form fill-in by drawing the form */
    gsx_sclip(&here);
    fm_dial(FMD_START, &gl_rcenter, &here);
    if (gl_mint)                    /* fm_do() gives it up while it waits */
        wm_update(BEG_UPDATE);
    ob_draw(tree, ROOT, 2);

    /* init for while loop by forcing initial fs_newdir call */
    sel = 0;
    newsel = newdrive = FALSE;
    cont = newlist = TRUE;
    error = 0;      /* consecutive error count */
    while(cont)
    {
        touchob = (newlist) ? 0x0 : fm_do(tree, FSSELECT);
        gsx_mxmy(&mx, &my);
        if (!newlist && gl_mint && (((touchob & 0x7fff) == ROOT) || ((touchob & 0x7fff) == FSTITLE)))
        {
            fs_drag(tree, &here);
            continue;
        }
        if (box && ((touchob & 0x7fff) == FSSIZER))
        {
            BOOL edited = path_changed(tree, locstr);

            if (lf)
                strcpy(lf->name, fs_getname(ad_fname));
            fm_dial(FMD_FINISH, &gl_rcenter, &here);
            sel += curr;                /* (from 1, in the whole list) */
            i = curr;
            fs_resize(tree, &here);
            centre_title(tree, FSTITLE);
            curr = max(0, min(curr, count - NM_ROWS));
            sel = (sel == i) ? 0 : sel - curr;
            if ((sel < 0) || (sel > NM_ROWS))
                sel = 0;
            if (lf)
            {
                lf->shift = max(0, min(lf->shift, lf->longest - lf->width));
                fs_title(mask);
                fs_putname(tree);
                if (!edited)
                    inf_sset(tree, FSDIRECT, locstr);
            }
            fs_format(tree, curr, count);
            if (sel)
                tree[ROWOB(sel-1)].ob_state = SELECTED;
            fm_dial(FMD_START, &gl_rcenter, &here);
            gsx_sclip(&gl_rscreen);
            ob_draw(tree, ROOT, MAX_DEPTH);
            continue;
        }

        if (newlist)
        {
            fs_sel(tree, sel, NORMAL);
            inf_sset(tree, FSDIRECT, locstr);
            pstr = fs_pspec(locstr, NULL);
            strcpy(pstr, mask);
            curr = 0;
            sel = 0;
            newlist = FALSE;
            if (fs_newdir(locstr, mask, tree, &count))  /* ok reading dir */
                error = 0;
            else ++error;
            if (error == 1)     /* only retry once; this avoids continual retries */
            {                   /* due to e.g. missing/unformatted floppy disk    */
                /*
                 * if we have an error & the path was changed, reset it;
                 * otherwise the initial path must have been wrong, so set it
                 * to the root of the current drive.  retry in either case.
                 */
                newlist = TRUE;                     /* make it retry */
                if (strcmp(locstr,locold) != 0)     /* path was changed */
                {                                   /* so try to recover */
                    strcpy(locstr,locold);
                }
                else
                {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wrestrict"
                    sprintf(locstr,"%c:\\%s",'A'+dos_gdrv(),mask);
#pragma GCC diagnostic pop
                }
                select_drive(tree,get_drive(locstr),TRUE);
            }
            strcpy(locold,locstr);
        }

        value = 0;
        dclkret = ((touchob & 0x8000) != 0);
        touchob &= 0x7fff;
        fnum = 0;                       /* a line of the list, 1 is the first */
        if ((touchob >= F1NAME) && (touchob <= F9NAME))
            fnum = touchob - F1NAME + 1;
        else if (box && (touchob >= FSOBJS) && (touchob < FSSIZER))
        {
            fnum = touchob - FSOBJS + NM_NAMES + 1;
            touchob = F1NAME;
        }
        switch(touchob)
        {
        case FSOK:
            if (path_changed(tree, locstr))   /* just like TOS, if user has edited */
            {                           /*  the mask, 'OK' does not exit     */
                ob_change(tree,FSOK,NORMAL,TRUE);/* (so deselect the button) */
                break;
            }
            if (lf && lf->drive83 && !fs_there(locstr, fs_getname(ad_fname)) && fs_shorten(lf->name, fs_getname(ad_fname)))
            {                           /* the drive would cut it off: show what */
                fs_putname(tree);       /*  is left of it, for another OK        */
                ob_draw(tree, FSSELECT, MAX_DEPTH);
                ob_change(tree, FSOK, NORMAL, TRUE);
                Bconout(2, 0x07);
                break;
            }
            FALLTHROUGH;
        case FSCANCEL:
            cont = FALSE;
            break;
        case FTITLE:
            if (lf)
                fs_sideways(tree, mx, curr, count, sel);
            break;
        case FUPAROW:
        case FDNAROW:
            value = 1;
            break;
        case FSVSLID:
            ob_actxywh(tree, FSVELEV, &pt);
            /* anemic slidebars
                pt.g_x -= 3;
                pt.g_w += 6;
            */
            if (!inside(mx, my, &pt))
            {
                touchob = (my <= pt.g_y) ? FUPAROW : FDNAROW;
                value = NM_ROWS;
                break;
            }
            FALLTHROUGH;
        case FSVELEV:
            fm_own(TRUE);
            value = gr_slidebox(tree, FSVSLID, FSVELEV, TRUE);
            fm_own(FALSE);
            value = curr - mul_div_round(value, count-NM_ROWS, 1000);
            if (value >= 0)
                touchob = FUPAROW;
            else
            {
                touchob = FDNAROW;
                value = -value;
            }
            break;
        case F1NAME:
        case F2NAME:
        case F3NAME:
        case F4NAME:
        case F5NAME:
        case F6NAME:
        case F7NAME:
        case F8NAME:
        case F9NAME:
            if (fnum > count)
                break;
            if (sel && (sel != fnum))
                fs_sel(tree, sel, NORMAL);
            if (sel != fnum)
            {
                sel = fnum;
                fs_sel(tree, sel, SELECTED);
            }
            /* get string and see if file or folder */
            if (lf)
            {
                pstr = ad_fsnames + g_fslist[curr+fnum-1];
                selname[0] = pstr[0];
                if (selname[0] == ' ')
                    strcpy(lf->name, pstr+1);
            }
            else
                inf_sget(tree, ROWOB(fnum-1), selname);
            if (selname[0] == ' ')          /* a file was selected  */
            {                               /* copy to selection    */
                newsel = TRUE;
                if (dclkret)
                    cont = FALSE;
            }
            else                            /* a folder was selected:  */
            {                               /* insert name before mask */
                char *folder = pstr;        /* long names only */

                pstr = fs_pspec(locstr, NULL);
                if (lf)
                {
                    if (pstr - locstr + strlen(folder+1) + strlen(mask) > MAX_FSPATH)
                        break;
                    strcpy(pstr, folder+1);
                }
                else
                    unfmt_str(selname+1, pstr);
                pstr += strlen(pstr);
                *pstr++ = PATHSEP;
                strcpy(pstr, mask);
                newlist = TRUE;
            }
            break;
        case FCLSBOX:
            pstr = fs_back(locstr, NULL);
            if (pstr == locstr)             /* we have a locstr like '*.*',  */
                break;                      /*  so do nothing, just like TOS */
            if (*--pstr == DRIVESEP)        /* at root of drive, */
                break;                      /*  so nothing to do */
            pstr = fs_pspec(locstr, pstr);  /* back up past folder */
            strcpy(pstr, mask);
            newlist = TRUE;
            break;
        default:
            drive = touchob - DRIVE_OFFSET;
            if ((drive < 0) || (drive >= NM_DRIVES))/* not for us */
                break;
            if (drive == get_drive(locstr))         /* no change */
                break;
            if (path_changed(tree, locstr))       /* like TOS, if user edited mask, */
                break;                      /*  ignore drive change           */
            obj = tree + touchob;
            if (obj->ob_state & DISABLED)           /* non-existent drive */
                break;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wrestrict"
            sprintf(locstr,"%c:\\%s",'A'+drive,mask);
#pragma GCC diagnostic pop
            newdrive = TRUE;
            break;
        }

        /* exit immediately if cancel */
        if (touchob == FSCANCEL)
            break;

        if (!newlist && !newdrive && path_changed(tree, locstr))  /* path changed manually */
        {
            if (get_drive(ad_fpath) != get_drive(locstr))   /* drive has changed */
                newdrive = TRUE;
            else
                newlist = TRUE;
            strcpy(locstr, ad_fpath);
        }

        if (newdrive)
        {
            select_drive(tree, touchob-DRIVE_OFFSET,1);
            newdrive = FALSE;
            newlist = TRUE;
        }

        if (newlist)
        {
            inf_sset(tree, FSDIRECT, locstr);
            set_mask(mask, locstr);             /* set mask */
            if (!error)                         /* if newlist is NOT due to an error, */
            {
                selname[1] = '\0';              /* clear out the selection            */
                if (lf)
                    lf->name[0] = '\0';
                newsel = TRUE;
            }
        }

        if (newsel)
        {
            if (lf)
                fs_putname(tree);
            else
                strcpy(ad_fname, selname + 1);
            ob_draw(tree, FSSELECT, MAX_DEPTH);
            if (!cont)
                ob_change(tree, FSOK, SELECTED, TRUE);
            newsel = FALSE;
        }

        if (value)
            curr = fs_nscroll(tree, &sel, curr, count, touchob, value);
    }

    /* return path and file name to caller */
    strcpy(pipath, locstr);
    if (lf)
        strcpy(pisel, fs_getname(ad_fname));
    else
    {
        unfmt_str(ad_fname, selname);
        strcpy(pisel, selname);
    }

    /* start the redraw */
    if (gl_mint)
        wm_update(END_UPDATE);
    fm_dial(FMD_FINISH, &gl_rcenter, &here);

    /* return exit button */
    *pbutton = inf_what(tree, FSOK);
    if (lf)
        fs_short(tree);
    ws->ws_fslong = NULL;
    dos_free(memblk);

    return TRUE;
}


/*
 *  MiNT mode: another program may call it meanwhile.  There is one only in a
 *  workspace, so that one waits; it must not have the screen then.
 */
WORD fs_input(char *pipath, char *pisel, WORD *pbutton, char *pilabel)
{
    WORD ret, ml = 0, upd = 0;

    if (!gl_mint)
        return fs_run(pipath, pisel, pbutton, pilabel);

    if (!tak_flag(&fs_spb))
    {
        fm_suspend(&ml, &upd);
        ev_block(MU_MUTEX, (LONG)&fs_spb);
        fm_resume(ml, upd);
    }
    ret = fs_run(pipath, pisel, pbutton, pilabel);
    unsync(&fs_spb);

    return ret;
}
