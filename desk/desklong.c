/*
 * desklong.c - long file names in the desktop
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
 * Under MiNT (or SpriNT), the drives whose Dpathconf() allows names of more
 * than 12 characters are read with Dopendir() and Dreaddir(); all others, and
 * everything without MiNT, with Fsfirst() and Fsnext() as before.
 *
 * No long name must ever get on a TOS drive: name_for() makes an 8.3 name
 * when something is copied to one.
 */

/* #define ENABLE_KDEBUG */

#include "emutos.h"
#include "string.h"
#include "obdefs.h"
#include "gsxdefs.h"
#include "gemdos.h"
#include "gemerror.h"
#include "intmath.h"
#include "optimize.h"
#include "optimopt.h"
#include "miscutil.h"

#include "aesdefs.h"
#include "deskbind.h"
#include "deskglob.h"
#include "gembind.h"
#include "aesbind.h"
#include "deskinf.h"
#include "desksupp.h"
#include "desklong.h"
#include "deskext.h"


#if CONF_DESK_LONGNAMES

extern PD *desk_pd;                 /* see deskstart.S */

#ifdef __SPRINT64__
#define Dopendir(name, flag)     d64_opendir(name, flag)
#define Dclosedir(h)             d64_closedir(h)
#define Dpathconf(name, mode)    d64_pathconf(name, mode)
#else
/* MiNT bindings, inline as in the AES */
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

#endif

#define DP_NAMEMAX  3
#define DIR_ERROR(h)    (((h) & 0xff000000L) == 0xff000000L)

/* what Fxattr() returns */
typedef struct
{
    UWORD   mode;
    LONG    index;
    UWORD   dev;
    UWORD   rdev;
    UWORD   nlink;
    UWORD   uid;
    UWORD   gid;
    LONG    size;
    LONG    blksize;
    LONG    nblocks;
    UWORD   mtime;
    UWORD   mdate;
    UWORD   atime;
    UWORD   adate;
    UWORD   ctime;
    UWORD   cdate;
    UWORD   attr;
    UWORD   reserved2;
    LONG    reserved3[2];
} XATTR;

#define S_IFMT      0xf000
#define S_IFDIR     0x4000
#define S_IFLNK     0xe000

#define MAX_LPATH   126             /* the longest path that MiNT takes */


/*
 *  Does the drive of this path have long names?
 */
BOOL has_long_names(const char *path)
{
    char root[4];

    if ((WORD)global[1] != -1)      /* no MiNT, or not with our AES */
        return FALSE;

    build_root_path(root, path[0]);

    return Dpathconf(root, DP_NAMEMAX) > 12;
}


/*
 *  Is this name possible on a TOS drive, apart from upper & lower case?
 */
BOOL fits_83(const char *name)
{
    WORD n = 0, max = 8;

    for ( ; *name; name++)
    {
        if (*name == ' ')
            return FALSE;
        if (*name == '.')
        {
            if ((max == 3) || (n == 0))
                return FALSE;
            max = 3;
            n = 0;
        }
        else if (++n > max)
            return FALSE;
    }

    return TRUE;
}


static BOOL long_match(const char *mask, const char *name)
{
    for ( ; *mask; mask++, name++)
    {
        if (*mask == '*')
        {
            for (mask++; ; name++)
            {
                if (long_match(mask, name))
                    return TRUE;
                if (!*name)
                    return FALSE;
            }
        }
        if (!*name)                 /* .* also matches no extension at all */
            return !strcmp(mask, ".*");
        if ((*mask != '?') && (toupper((UBYTE)*mask) != toupper((UBYTE)*name)))
            return FALSE;
    }

    return !*name;
}


/*
 *  Compare a name with a mask, like wildcmp(), but for any name, and a is
 *  the same as A
 */
WORD name_match(const char *mask, const char *name)
{
    char m[14], n[14];
    WORD i;

    if (!fits_83(name) || (strlen(mask) >= sizeof(m)))
        return long_match(mask, name);

    for (i = 0; (m[i] = toupper((UBYTE)mask[i])) != '\0'; i++)
        ;
    for (i = 0; (n[i] = toupper((UBYTE)name[i])) != '\0'; i++)
        ;

    return wildcmp(m, n);
}


/*
 *  Shorten a name to 'len' characters, for showing it: the end is kept,
 *  since that says what kind of file it is
 */
void make_label(char *dst, const char *name, WORD len)
{
    const char *ext;
    WORD n = strlen(name), e;

    if (n <= len)
    {
        strcpy(dst, name);
        return;
    }

    for (ext = name + n; (ext > name) && (*ext != '.'); ext--)
        ;
    e = name + n - ext;
    if ((ext == name) || (e > 5) || (e > len-4))
    {
        ext = "";
        e = 0;
    }
    n = len - e - 2;
    memcpy(dst, name, n);
    strcpy(dst+n, "..");
    strcpy(dst+n+2, ext);
}


/*
 *  Make the name that 'name' gets in the folder 'path': the same one, or one
 *  with 8.3 characters if the drive has no others.  Two names may well become
 *  the same one then: returns TRUE if it is a new name, and the caller has to
 *  ask if there is such a file already.
 */
BOOL name_for(char *dst, const char *name, const char *path)
{
    const char *ext, *p;
    char *q = dst;
    WORD n;

    if (fits_83(name) || has_long_names(path))
    {
        strcpy(dst, name);
        return FALSE;
    }

    for (ext = NULL, p = name+1; *p; p++)   /* .profile has no extension */
        if (*p == '.')
            ext = p;

    for (p = name, n = 0; *p && (p != ext) && (n < 8); p++)
    {
        if (strchr(" .*?:\\/\"<>|+=;,[]", *p))
            continue;
        *q++ = toupper((UBYTE)*p);
        n++;
    }
    if (n == 0)
        *q++ = '_';
    if (ext)
    {
        *q++ = '.';
        for (p = ext+1, n = 0; *p && (n < 3); p++)
        {
            if (strchr(" *?:\\/\"<>|+=;,[]", *p))
                continue;
            *q++ = toupper((UBYTE)*p);
            n++;
        }
        if (n == 0)
            q--;
    }
    *q = '\0';

    return TRUE;
}


/*
 *  Get the data of the file ds->path
 */
#ifdef __SPRINT64__
static LONG Fxattr(WORD flag, const char *name, XATTR *x)
{
    UWORD v[4];
    LONG ret = d64_xattr(flag, name, v, &x->size);

    x->mode = v[0];
    x->attr = v[1];
    x->mtime = v[2];
    x->mdate = v[3];

    return ret;
}
#endif

static WORD get_xattr(DIRSCAN *ds)
{
    XATTR x, link;
    WORD ret;

    ret = Fxattr(1, ds->path, &link);   /* the link itself */
    if (ret)
        return ret;
    x = link;
    if ((link.mode & S_IFMT) == S_IFLNK)
        if (Fxattr(0, ds->path, &x))
            x = link;                   /* it leads nowhere */

    ds->dta.d_attrib = x.attr & (FA_RO|FA_HIDDEN|FA_SYSTEM|FA_ARCHIVE);
    if ((x.mode & S_IFMT) == S_IFDIR)
        ds->dta.d_attrib = FA_SUBDIR;
    if ((link.mode & S_IFMT) == S_IFLNK)
        ds->dta.d_attrib |= FA_LINK;
    ds->dta.d_time = x.mtime;
    ds->dta.d_date = x.mdate;
    ds->dta.d_length = (ds->dta.d_attrib & FA_SUBDIR) ? 0L : x.size;

    return 0;
}


/*
 *  Is there a file or folder 'path' on a drive with long names?
 */
WORD long_exists(char *path)
{
    XATTR x;

    return Fxattr(1, path, &x) == 0;
}

#endif /* CONF_DESK_LONGNAMES */


static WORD dta_scan(DIRSCAN *ds, char *spec, WORD attr)
{
    DTA *save = dos_gdta();
    WORD ret;

    dos_sdta(&ds->dta);
    ret = spec ? dos_sfirst(spec, attr) : dos_snext();
    /*
     * not . and .., and not the entries in which Windows and the Mac keep
     * long names: Atari's GEMDOS takes those for files
     */
    while(!ret && ((ds->dta.d_fname[0] == '.') || ((ds->dta.d_attrib & 0x3f) == 0x0f)))
        ret = dos_snext();
    dos_sdta(save);
    ds->name = ds->dta.d_fname;

    return ret;
}


WORD dir_first(DIRSCAN *ds, char *spec, WORD attr)
{
#if CONF_DESK_LONGNAMES
    ds->is_long = FALSE;
    ds->handle = 0L;
    if (has_long_names(spec))
    {
        if (strlen(spec) >= LEN_DPATH)
            return EPTHNF;
        ds->is_long = TRUE;
        strcpy(ds->path, spec);
        ds->fname = filename_start(ds->path);
        ds->name = ds->entry.name;
        ds->mask = filename_start(spec);
        if (!strchr(ds->mask, '*') && !strchr(ds->mask, '?'))
        {
            strcpy(ds->entry.name, ds->mask);
            return get_xattr(ds) ? EFILNF : 0;
        }
        *ds->fname = '\0';
        ds->handle = Dopendir(ds->path, 0);
        if (DIR_ERROR(ds->handle))
        {
            WORD ret = (WORD)ds->handle;

            ds->handle = 0L;
            return ret;
        }
        return dir_next(ds);
    }
#endif
    return dta_scan(ds, spec, attr);
}


WORD dir_next(DIRSCAN *ds)
{
#if CONF_DESK_LONGNAMES
    if (ds->is_long)
    {
        LONG ret;

        while(ds->handle)
        {
#ifdef __SPRINT64__
            ret = d64_readdir(sizeof(ds->entry.name) + 4, ds->handle, ds->entry.name);
#else
            ret = Dreaddir(sizeof(ds->entry), ds->handle, &ds->entry);
#endif
            if (ret == ERANGE)              /* longer than any path */
                continue;
            if (ret)
            {
                dir_close(ds);
                return ret;
            }
            if (!strcmp(ds->name, ".") || !strcmp(ds->name, ".."))
                continue;
            if (!name_match(ds->mask, ds->name))
                continue;
            if (ds->fname - ds->path + strlen(ds->name) >= LEN_DPATH)
                continue;
            strcpy(ds->fname, ds->name);
            if (get_xattr(ds))
            {
                /* the path is too long for MiNT: show it, but no more */
                ds->dta.d_attrib = 0;
                ds->dta.d_time = ds->dta.d_date = 0;
                ds->dta.d_length = 0L;
            }
            return 0;
        }
        return ENMFIL;
    }
#endif
    return dta_scan(ds, NULL, 0);
}


/*
 *  must be called when dir_next() has not been used up to its end
 */
void dir_close(DIRSCAN *ds)
{
#if CONF_DESK_LONGNAMES
    if (ds->is_long && ds->handle)
        Dclosedir(ds->handle);
    ds->handle = 0L;
#endif
}


/*
 *  Names in dialogs
 *
 *  Between name_begin() and name_end(), up to two fields of a dialog take
 *  long names if the drive of 'path' has them: the 8.3 template is replaced
 *  by a longer one and the dialog is made wider.  name_put() and name_get()
 *  put a name into such a field & get it back, and they do the same for a
 *  field with an 8.3 template.
 *
 *  A name that is longer than the field is shown shortened.  If the user does
 *  not touch it, it is still the whole name that name_get() returns.
 */
#if CONF_DESK_LONGNAMES

#define LEN_FIELD   48              /* a line of the dialog */
#define WIDE_NAME   40              /* characters of the name, if they fit */

typedef struct
{
    WORD    obj;                    /* 0: not used */
    WORD    x, width;               /* as they were */
    TEDINFO ted;
    char    text[LEN_FIELD];
    char    tmplt[LEN_FIELD+32];
    char    shown[LEN_FIELD];       /* what the field shows for ... */
    char    name[LEN_DNAME];        /* ... this name */
} LFIELD;

static LFIELD lfield[2];
static OBJECT *ltree;               /* NULL: no long names in a dialog now */
static WORD lextra;                 /* the dialog has got this much wider */


static void widen(WORD dx)
{
    WORD i;

    /* everything is moved to the middle, only the names stay */
    ltree[ROOT].ob_width += dx;
    for (i = ltree[ROOT].ob_head; i > ROOT; i = ltree[i].ob_next)
        if ((i != lfield[0].obj) && (i != lfield[1].obj))
            ltree[i].ob_x += dx / 2;
}


void name_begin(OBJECT *tree, WORD obj1, WORD obj2, const char *path)
{
    LFIELD *lp;
    TEDINFO *ted;
    WORD i, n, width, cols, prefix = 0;

    ltree = NULL;
    if (!has_long_names(path))
        return;

    ltree = tree;
    lfield[0].obj = obj1;
    lfield[1].obj = obj2;

    for (i = 0, lp = lfield; i < 2; i++, lp++)
    {
        if (!lp->obj)
            continue;
        ted = (TEDINFO *)tree[lp->obj].ob_spec;
        lp->ted = *ted;
        lp->x = tree[lp->obj].ob_x;
        lp->width = tree[lp->obj].ob_width;
        for (n = 0; ted->te_ptmplt[n] && (ted->te_ptmplt[n] != '_'); n++)
            ;
        prefix = max(prefix, min(n, 30));
    }

    /* how wide can it be? */
    cols = prefix + WIDE_NAME;
    width = 2 * lfield[0].x + cols * gl_wchar;
    width = min(width, G.g_desk.g_w - 4 * gl_wchar);
    lextra = max(width - tree[ROOT].ob_width, 0);
    lextra = ((lextra / gl_wchar) & ~1) * gl_wchar;
    cols = (tree[ROOT].ob_width + lextra - 2 * lfield[0].x) / gl_wchar;
    widen(lextra);

    for (i = 0, lp = lfield; i < 2; i++, lp++)
    {
        if (!lp->obj)
            continue;
        ted = (TEDINFO *)tree[lp->obj].ob_spec;
        for (n = 0; (n < 30) && ted->te_ptmplt[n] && (ted->te_ptmplt[n] != '_'); n++)
            lp->tmplt[n] = ted->te_ptmplt[n];
        width = min(cols - n, LEN_FIELD-1);
        memset(lp->tmplt+n, '_', width);
        lp->tmplt[n+width] = '\0';
        lp->text[0] = lp->shown[0] = lp->name[0] = '\0';
        ted->te_ptext = lp->text;
        ted->te_ptmplt = lp->tmplt;
        ted->te_pvalid = "X";
        ted->te_just = TE_LEFT;
        ted->te_txtlen = width + 1;
        ted->te_tmplen = n + width + 1;
        tree[lp->obj].ob_width = (n + width) * gl_wchar;
    }
}


void name_end(void)
{
    LFIELD *lp;
    WORD i;

    if (!ltree)
        return;

    for (i = 0, lp = lfield; i < 2; i++, lp++)
    {
        if (!lp->obj)
            continue;
        *(TEDINFO *)ltree[lp->obj].ob_spec = lp->ted;
        ltree[lp->obj].ob_width = lp->width;
    }
    widen(-lextra);
    ltree = NULL;
}


static LFIELD *find_field(OBJECT *tree, WORD obj)
{
    if (tree != ltree)
        return NULL;
    if (obj == lfield[0].obj)
        return &lfield[0];
    if (obj == lfield[1].obj)
        return &lfield[1];

    return NULL;
}

#endif /* CONF_DESK_LONGNAMES */


void name_put(OBJECT *tree, WORD obj, const char *name)
{
    char temp[LEN_ZFNAME];
#if CONF_DESK_LONGNAMES
    LFIELD *lp = find_field(tree, obj);

    if (lp)
    {
        TEDINFO *ted = (TEDINFO *)tree[obj].ob_spec;

        strlcpy(lp->name, name, LEN_DNAME);
        make_label(lp->shown, lp->name, ted->te_txtlen - 1);
        strcpy(lp->text, lp->shown);
        return;
    }
#endif
    fmt_str(name, temp);
    inf_sset(tree, obj, temp);
}


void name_get(OBJECT *tree, WORD obj, char *name)
{
    char temp[LEN_ZFNAME];
#if CONF_DESK_LONGNAMES
    LFIELD *lp = find_field(tree, obj);

    if (lp)
    {
        char *p, *q;
        WORD n;

        if (!strcmp(lp->text, lp->shown))
        {
            strcpy(name, lp->name);
            return;
        }
        /* without spaces at both ends, and without \ and / */
        for (p = lp->text; *p == ' '; p++)
            ;
        for (q = name; *p; p++)
            if ((*p != '\\') && (*p != '/'))
                *q++ = *p;
        *q = '\0';
        for (n = q - name; (n > 0) && (name[n-1] == ' '); n--)
            name[n-1] = '\0';
        return;
    }
#endif
    inf_sget(tree, obj, temp);
    unfmt_str(temp, name);
}


#if CONF_DESK_LONGNAMES
/*
 *  Start a GEM program with the name of a file that has spaces in it: in the
 *  command tail this would look like several names.  So it goes into the
 *  environment as well, the ARGV way: programs made with MiNTLib and most
 *  others take their arguments from there.
 *
 *  'tail' ends with 'name'; what is before it are single words
 */
extern WORD pro_nice;                   /* deskpro.c */

WORD run_with_name(WORD isgraf, char *cmd, char *tail, const char *name)
{
    LONG x[5];
    char *env, *p, *q;
    const char *old;
    LONG len;
    WORD ret;

    old = desk_pd ? desk_pd->p_env : NULL;
    len = strlen(cmd) + strlen(tail+1) + 16;
    if (old)
    {
        for (p = (char *)old; *p; p += strlen(p) + 1)
            if (!strncmp(p, "ARGV=", 5))
                break;
        len += p - old;
    }
    env = dos_alloc_anyram(len);
    if (!env)
        return shel_write(SHW_EXEC, isgraf, 1, cmd, tail);

    q = env;
    if (old)
    {
        for (p = (char *)old; *p && strncmp(p, "ARGV=", 5); p += strlen(p) + 1)
        {
            strcpy(q, p);
            q += strlen(q) + 1;
        }
    }
    strcpy(q, "ARGV=");
    q += 6;
    strcpy(q, cmd);
    q += strlen(q) + 1;
    for (p = tail+1; p < name; )
    {
        while((p < name) && (*p == ' '))
            p++;
        if (p >= name)
            break;
        while((p < name) && (*p != ' '))
            *q++ = *p++;
        *q++ = '\0';
    }
    strcpy(q, name);
    q += strlen(q) + 1;
    *q = '\0';

    tail[0] = 127;                      /* the sign for ARGV */
    x[0] = (LONG)cmd;
    x[1] = x[2] = x[3] = 0L;
    x[4] = (LONG)env;
#if CONF_DESK_STANDALONE
    x[2] = pro_nice;
    ret = shel_write(SHW_EXEC|SHW_XENV|(pro_nice ? SHW_XNICE : 0), isgraf, 1, (char *)x, tail);
#else
    ret = shel_write(SHW_EXEC|SHW_XENV, isgraf, 1, (char *)x, tail);
#endif
    dos_free(env);

    return ret;
}
#endif
