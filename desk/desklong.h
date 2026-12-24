/*
 * desklong.h - long file names in the desktop
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

#ifndef _DESKLONG_H
#define _DESKLONG_H

/*
 * a private bit in d_attrib/f_attr: this is a symbolic link.  FA_SUBDIR
 * and the rest are those of what it points to.
 */
#define FA_LINK     0x40

#define LEN_LABEL   12      /* characters under an icon, normally */
#define MAX_LABEL   20      /* and in a window with long names */

/*
 * reading a folder, with long names where the drive has them: used like
 * Fsfirst()/Fsnext(), but . and .. are left out, and the DTA of the program
 * is not touched, so that several can be open at the same time
 */
typedef struct
{
    DTA     dta;            /* d_attrib, d_time, d_date, d_length */
    char    *name;          /* the name */
#if CONF_DESK_LONGNAMES
    LONG    handle;         /* of the folder */
    BOOL    is_long;        /* it is open */
    char    *mask;          /* what we look for */
    char    *fname;         /* where the name goes in ... */
    char    path[LEN_DPATH];/* ... this */
    struct
    {
        LONG index;
        char name[LEN_DNAME];
    } entry;
#endif
} DIRSCAN;

WORD dir_first(DIRSCAN *ds, char *spec, WORD attr);
WORD dir_next(DIRSCAN *ds);
void dir_close(DIRSCAN *ds);

#if CONF_DESK_LONGNAMES

BOOL has_long_names(const char *path);
BOOL fits_83(const char *name);
WORD name_match(const char *mask, const char *name);
void make_label(char *dst, const char *name, WORD len);
BOOL name_for(char *dst, const char *name, const char *path);
WORD long_exists(char *path);

/* dialogs: see desklong.c */
void name_begin(OBJECT *tree, WORD obj1, WORD obj2, const char *path);
void name_end(void);
void name_put(OBJECT *tree, WORD obj, const char *name);
void name_get(OBJECT *tree, WORD obj, char *name);

/* programs */
WORD run_with_name(WORD isgraf, char *cmd, char *tail, const char *name);

#else

#define has_long_names(path)    FALSE
#define fits_83(name)           TRUE
#define name_match(mask,name)   wildcmp(mask,name)
#define name_begin(tree,obj1,obj2,path)
#define name_end()
void name_put(OBJECT *tree, WORD obj, const char *name);
void name_get(OBJECT *tree, WORD obj, char *name);

#endif

#endif /* _DESKLONG_H */
