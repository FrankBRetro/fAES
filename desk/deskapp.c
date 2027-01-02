/*       DESKAPP.C      06/11/84 - 07/11/85             Lee Lorenzen    */
/*      for 3.0         3/6/86   - 5/6/86               MDF             */
/*      for 2.3         9/25/87                         mdf             */

/*
*       Copyright 1999, Caldera Thin Clients, Inc.
*       Copyright (C) 2002-2022 The EmuTOS development team
*
*       This software is licenced under the GNU Public License.
*       Please see LICENSE.TXT for further information.
*
*                  Historical Copyright
*       -------------------------------------------------------------
*       GEM Desktop                                       Version 2.3
*       Serial No.  XXXX-0000-654321              All Rights Reserved
*       Copyright (C) 1987                      Digital Research Inc.
*       -------------------------------------------------------------
*/

/* #define ENABLE_KDEBUG */

#include "emutos.h"
#include "string.h"
#include "obdefs.h"
#include "rsdefs.h"
#include "aesdefs.h"
#include "aesext.h"
#include "intmath.h"
#include "gsxdefs.h"
#include "gemdos.h"
#include "gemerror.h"
#include "optimize.h"

#include "deskbind.h"
#include "deskglob.h"
#include "deskapp.h"
#include "deskwall.h"
#include "desksvg.h"
#include "deskcicn.h"
#include "deskext.h"
#include "deskfpd.h"
#include "deskwin.h"
#include "gembind.h"
#include "aesbind.h"
#include "deskrsrc.h"
#include "deskfun.h"
#include "deskobj.h"
#include "deskmain.h"
#include "deskdir.h"
#include "deskins.h"
#include "desksupp.h"
#include "icons.h"
#include "xbiosbind.h"
#include "nls.h"
#include "biosext.h"


/*
 *  width of drag box (in characters) when dragging a file displayed as text
 *  (the same as Atari TOS 2/3/4)
 */
#define DRAG_BOX_WIDTH  (2 + LEN_ZNODE + 1 + LEN_ZEXT)


/*
 *  maximum number of different desktop icons
 *
 *  this is limited by the lesser of:
 *  . the 2 hex digits used to store the icon number in EMUDESK.INF
 *  . the maximum size of an old-style .RSC file (if we assume that every
 *    ICONBLK has a unique data & mask, this gives a limit of 225)
 */
#define MAX_ICONS       256


/*
 *  maximum allowed text width for icons (excluding trailing null)
 */
#define MAX_ICONTEXT_WIDTH  12


/*
 *  standard ob_spec value for desktop/window border & text colours
 */
#define BORDER_TEXT_COLOURS ((BLACK << 12) | (BLACK << 8))


/*
 *  the following bit masks apply to EMUDESK.INF
 */
                            /* 'E' byte 1 */
#define INF_E1_VIEWTEXT 0x80    /* 1 => view folder contents as text */
#define INF_E1_SORTMASK 0x60    /* mask for folder contents sort (0-3 are valid) */
#define INF_E1_CONFDEL  0x10    /* 1 => confirm deletes */
#define INF_E1_CONFCPY  0x08    /* 1 => confirm copies */
#define INF_E1_DCMASK   0x07    /* mask for double-click speed (0-4 are valid) */
#define INF_E1_DEFAULT  (INF_E1_CONFDEL|INF_E1_CONFCPY|2)   /* default if no .INF */

                            /* 'E' byte 2 */
#define INF_E2_BLITTER  0x80    /* 1 => blitter is enabled */
#define INF_E2_IDTDATE  0x40    /* 1 => get date format from _IDT (ignore INF_E2_DAYMONTH bit) */
#define INF_E2_IDTTIME  0x20    /* 1 => get time format from _IDT (ignore INF_E2_24HCLOCK bit) */
#define INF_E2_ALLOWOVW 0x10    /* 1 => allow overwrites (yes, it's backwards) */
                                /* 0x08 was INF_E2_MNUCLICK: 1 => click to drop down menus */
#define INF_E2_DAYMONTH 0x04    /* 1 => day before month */
#define INF_E2_24HCLOCK 0x02    /* 1 => 24 hour clock */
                                /* following are defaults if no .INF */
#define INF_E2_DEFAULT  (INF_E2_BLITTER|INF_E2_IDTDATE|INF_E2_IDTTIME)

                            /* 'E' bytes 3-4 are video mode (see process_inf1() in aes/geminit.c) */

                            /* 'E' byte 5 */
#define INF_E5_NOSORT   0x80    /* 1 => do not sort folder contents (overrides INF_E1_SORTMASK) */
    /* the next 2 apply when launching an application that is not an 'installed application' */
#define INF_E5_APPDIR   0x40    /* 1 => set current dir to app's dir (else to top window dir) */
#define INF_E5_ISFULL   0x20    /* 1 => pass full path in args (else filename only) */
#define INF_AT_TOSLOW   0x04    /* TOS mode, in ST low */
#define INF_AT_TOSMED   0x08    /* TOS mode, in ST medium */
#define INF_AT_ATARI    0x0c    /* both: in an Atari of its own */
#define INF_E5_NOSIZE   0x10    /* 1 => disable 'size to fit' for windows */
#define INF_E5_NOCACHE  0x08    /* 1 => disable cache */
                                /* following are defaults if no .INF */
#define INF_E5_DEFAULT  (INF_E5_APPDIR|INF_E5_ISFULL)

                            /* 'Q' bytes 1-6 (default desktop/window pattern/colour values) */
#define INF_Q1_DEFAULT  (IP_4PATT << 4) | BLACK     /* desktop, 1 plane */
#define INF_Q2_DEFAULT  (IP_4PATT << 4) | WHITE     /* window, 1 plane */
#define INF_Q3_DEFAULT  (IP_4PATT << 4) | GREEN     /* desktop, 2 planes */
#define INF_Q4_DEFAULT  (IP_4PATT << 4) | WHITE     /* window, 2 planes */
#define INF_Q5_DEFAULT  (IP_4PATT << 4) | GREEN     /* desktop, >2 planes */
#define INF_Q6_DEFAULT  (IP_4PATT << 4) | WHITE     /* window, >2 planes */

                            /* application type entries (F/G/P/Y): first byte of 3-byte string */
#define INF_AT_APPDIR   0x01    /* 1 => set current dir to app's dir (else to top window dir) */
#define INF_AT_ISFULL   0x02    /* 1 => pass full path in args (else filename only) */

#define INF_REV_LEVEL   0x02    /* revision level when creating EMUDESK.INF */

/*
 * the following defines the number of bytes reserved for control panel
 * use at the start of the shell buffer.  these bytes are not modified
 * by EmuDesk, and are (currently) not saved to the EMUDESK.INF file.
 */
#define CPDATA_LEN      128

/*
 * the maximum size of an EMUDESK.INF line (see app_save())
 */
#define MAX_SIZE_INF_LINE   (LEN_DPATH+100)    /* conservative */


static WORD     inf_rev_level;  /* revision level of current EMUDESK.INF */

static char     *atextptr;      /* current pointer within ANODE text buffer */


static char root[LEN_ROOT];
static char launcher_name[LEN_ROOT+12], launcher_at[LEN_ROOT+13], launch_icons[LEN_ROOT+12];

/*
 * Where our own files are: SPRINTDIR says it when SpriNT is in a folder.  Otherwise that is
 * the root of the drive we were started from.
 */
void root_start(void)
{
    char *p = NULL;

    shel_envrn((char *)&p, "SPRINTDIR=");
    if (p && (strlen(p) < LEN_ROOT))
        strcpy(root, p);
    else
    {
        root[0] = 'A' + G.g_stdrv;
        root[1] = ':';
        root[2] = '\0';
    }
    in_root(launcher_name, "\\LAUNCH.ACC");
    in_root(launcher_at, "\\LAUNCH.ACC@");
    in_root(launch_icons, "\\LAUNCH.ICN");
}

/* name starts with a \ ; out needs LEN_ROOT bytes more than it */
void in_root(char *out, const char *name)
{
    strcpy(out, root);
    strcat(out, name);
}

/* When we can't get EMUDESK.INF via shel_get() or by reading from
 * the disk, we create one dynamically from three sources:
 *  desk_inf_data1 below, for the #R, #E, #Q and #W lines
 *  the drivemask, for #M lines
 *  desk_inf_data2 below, for most of the remaining lines
 * The #T line is added at the end.
 *
 * NOTES re desk_inf_data1:
 *  1. this is essentially the standard starting set of lines for all
 *     EMUDESK.INF files
 *  2. if an auto-run program is defined, the corresponding #Z line will
 *     be created between the #R and the #E lines.
 *  3. the #Z and #E lines must be completely contained within the first
 *     INF_SIZE (currently 300) bytes of EMUDESK.INF - see geminit.c.
 *
 * NOTES re desk_inf_data2:
 *  1. the icon numbers MUST correspond to those in deskapp.h & the
 *     icon.rsc file itself.
 *  2. the first 'F' entry (for *.*) exists for compatibility between
 *     versions of EmuTOS up to 0.9.6 and versions from 0.9.7 on; it is
 *     not otherwise necessary.
 */
static const char desk_inf_data1[] =
    "#R 02\r\n"                         /* INF_REV_LEVEL */
    "#E 1A E0 00 00 60\r\n"             /* INF_E1_DEFAULT, INF_E2_DEFAULT, INF_E5_DEFAULT */
#if CONF_WITH_BACKGROUNDS
    "#Q 41 40 43 40 43 40\r\n"          /* INF_Q1_DEFAULT -> INF_Q6_DEFAULT */
#endif
    "#W 00 00 02 06 26 0C 00 @\r\n"
    "#W 00 00 02 08 26 0C 00 @\r\n"
    "#W 00 00 02 0A 26 0C 00 @\r\n"
    "#W 00 00 02 0D 26 0C 00 @\r\n";
static const char desk_inf_data2[] =
    "#F FF 07 @ *.*@\r\n"               /* 07 = IG_DOCU => document (see note above) */
    "#N FF 07 @ *.*@\r\n"               /* 07 = IG_DOCU => document */
    "#D FF 02 @ *.*@\r\n"               /* 02 = IG_FOLDER => folder */
    "#Y 06 FF *.GTP@ @\r\n"             /* 06 = IG_APPL => application */
    "#G 06 FF *.APP@ @\r\n"
    "#G 06 FF *.PRG@ @\r\n"
    "#P 06 FF *.TTP@ @\r\n"
    "#F 06 FF *.TOS@ @\r\n";


/*
 *  Issue the desktop "out of memory" alert in an infinite loop
 */
void nomem_alert(void)
{
    while(1)
        fun_alert(1,STNOMEM);
}


/*
 *  Allocate an application object
 *
 *  Issues an alert if there are none available
 */
ANODE *app_alloc(void)
{
    ANODE *pa;

    pa = G.g_aavail;
    if (pa)
    {
        G.g_aavail = pa->a_next;
        pa->a_next = G.g_ahead;
        G.g_ahead = pa;
#if CONF_DESK_STANDALONE
        pa->a_group = NULL;
#endif
    }
    else
        fun_alert(1, STAPGONE);

    return pa;
}


/*
 *  Free an application object
 */
void app_free(ANODE *pa)
{
    ANODE *ptmpa;

    if (G.g_ahead == pa)
        G.g_ahead = pa->a_next;
    else
    {
        ptmpa = G.g_ahead;
        while(ptmpa && (ptmpa->a_next != pa))
            ptmpa = ptmpa->a_next;
        if (ptmpa)
            ptmpa->a_next = pa->a_next;
    }
    pa->a_next = G.g_aavail;
    G.g_aavail = pa;
}


/*
 *  Scans a string into a buffer used for ANODE text (currently G.g_atext[])
 *  and ups the string pointer for next time.
 *
 *  Leading spaces are ignored; the scan is terminated by @, '\r',
 *  '\n' (a file from another system may have no '\r'), or the null character.
 *
 *  Returns a pointer to the next character to scan: if the scan was
 *  terminated by one of the first three, this is the following character; otherwise
 *  this is the terminating character (null).
 */
char *scan_str(char *pcurr, char **ppstr)
{
    char *dest = atextptr;
    char *end = G.g_atext + SIZE_BUFF - 1;

    *ppstr = dest;              /* return ptr to start of string in buffer */

    while(*pcurr == ' ')        /* skip over leading spaces */
        pcurr++;

    for ( ; *pcurr; pcurr++)    /* copy string */
    {
        /* check for end markers */
        if ((*pcurr == '\r') || (*pcurr == '\n') || (*pcurr == '@'))
        {
            pcurr++;
            break;
        }
        /* check for buffer overflow */
        if (dest < end)
            *dest++ = *pcurr;
    }
    *dest = '\0';               /* terminate copy */

    if (dest < end)
        dest++;
    else
        KDEBUG(("scan_str(): ANODE string buffer is too small\n"));
    atextptr = dest;            /* update buffer ptr for next time */

    return pcurr;               /* next input character */
}


#if CONF_WITH_DESKTOP_INF_FALLBACK
/*
 * Convert a DESKTOP.INF icon index to EMUDESK.INF
 */
static UWORD desktop_inf_icon(WORD i)
{
    static const UWORD DESKTOP_INF_ICON_CONVERT[12] = {
        IG_FLOPPY,
        IG_FOLDER,
        IG_TRASH,
        IG_APPL,
        IG_DOCU,
        /* TOS 2.xx */
        IG_PRINT,
        IG_PRINT, /* laser printer */
        IG_REMOV, /* CD ROM */
        IG_REMOV, /* cartridge */
        IG_FLOPPY,
        IG_DOCU, /* TOS document */
        IG_HARD,
    };
    if (i < 0)
        return i;
    if (i >= 12)
        return IG_DOCU;
    return DESKTOP_INF_ICON_CONVERT[i];
}


/*
 * If the next token is a 3 digit hex number, skip over it,
 * otherwise return the starting position.
 */
static char *scan_skip3(char *pcurr)
{
    int i;
    char *pskip = pcurr;

    while(*pskip == ' ')
        pskip++;
    for (i = 0; i < 3; i++)
    {
        if ((*pskip < '0' || *pskip > '9') && (*pskip < 'A' || *pskip > 'F'))
            return pcurr;   /* desktop.inf assumed */
        pskip++;
    }
    if (*pskip == ' ')
        return pskip;       /* newdesk.inf 000 skipped */
    return pcurr;           /* desktop.inf assumed */
}
#endif /* CONF_WITH_DESKTOP_INF_FALLBACK */


/*
 *  Parse a single line from the EMUDESK.INF file
 */
static char *app_parse(char *pcurr, ANODE *pa)
{
    WORD temp;

    pa->a_flags = 0;

    switch(*pcurr)
    {
    case 'T':                             /* Trash */
        pa->a_type  = AT_ISTRSH;
        pa->a_flags = AF_ISDESK;
        break;
    case 'M':                             /* Storage Media        */
        pa->a_type = AT_ISDISK;
        pa->a_flags = AF_ISDESK;
        break;
    case 'Y':                             /* GEM App needs parms  */
        pa->a_flags = AF_ISPARM;
        FALLTHROUGH;
    case 'G':                             /* GEM App no parms     */
        pa->a_type = AT_ISFILE;
        pa->a_flags |= AF_ISCRYS;
        break;
    case 'P':                             /* TOS App needs parms  */
        pa->a_flags = AF_ISPARM;
        FALLTHROUGH;
    case 'F':                             /* TOS App no parms     */
        pa->a_type = AT_ISFILE;
        break;
    case 'D':                             /* Directory (Folder)   */
        pa->a_type = AT_ISFOLD;
        break;
    case 'I':                             /* Executable file      */
        pa->a_flags = AF_ISEXEC;
        FALLTHROUGH;
    case 'N':                             /* Non-executable file  */
        pa->a_type = AT_ISFILE;
        pa->a_flags |= AF_WINDOW;
        break;
#if CONF_WITH_DESKTOP_SHORTCUTS
    case 'X':                           /* File shortcut on desktop */
        pa->a_type = AT_ISFILE;
        pa->a_flags = AF_ISDESK;
        break;
    case 'V':                           /* Directory shortcut on desktop */
        pa->a_type = AT_ISFOLD;
        pa->a_flags = AF_ISDESK;
        break;
#endif
#if CONF_WITH_PRINTER_ICON
    case 'O':                           /* Printer */
        pa->a_type  = AT_ISPRNT;
        pa->a_flags = AF_ISDESK;
        break;
#endif
    }
    pcurr++;

    if (pa->a_flags & AF_ISDESK)
    {
        pcurr = scan_2(pcurr, &pa->a_xspot);
        pcurr = scan_2(pcurr, &pa->a_yspot);
    }

    pcurr = scan_2(pcurr, &pa->a_aicon);
    pcurr = scan_2(pcurr, &pa->a_dicon);
#if CONF_WITH_DESKTOP_INF_FALLBACK
    /* convert icon numbers in DESKTOP.INF */
    if (inf_rev_level < 0)
    {
        pa->a_aicon = desktop_inf_icon(pa->a_aicon);
        pa->a_dicon = desktop_inf_icon(pa->a_dicon);
    }
#endif
    if (pa->a_aicon >= G.g_numiblks)
        pa->a_aicon = IG_APPL;
    if (pa->a_dicon >= G.g_numiblks)
        pa->a_dicon = IG_DOCU;
    pcurr++;

#if CONF_DESK_STANDALONE
    /* the first launcher (LAUNCH.ACC) wrote a printer for programs, and a program for documents */
    if ((inf_rev_level > 0) && !(pa->a_flags & AF_ISDESK) && (pa->a_aicon == IG_PRINT) && (pa->a_dicon == IG_APPL))
    {
        pa->a_aicon = IG_APPL;
        pa->a_dicon = IG_DOCU;
    }
#endif

    /* convert icon numbers in EMUDESK.INF revision 0 */
    if (inf_rev_level == 0)
    {
        if (pa->a_aicon == IG_APPL_REV0)
            pa->a_aicon = IG_APPL;
        if (pa->a_dicon == IG_DOCU_REV0)
            pa->a_dicon = IG_DOCU;
    }

#if CONF_WITH_DESKTOP_INF_FALLBACK
    if ((inf_rev_level < 0) && !(pa->a_flags & AF_ISDESK))
    {
        /* newdesk.inf contains a 3 digit hex entry here,
         * which was used for keyboard shortcut assignment
         * in fields DFGINPY. */
        pcurr = scan_skip3(pcurr);
    }
#endif

    if (pa->a_flags & AF_ISDESK)
    {
        pa->a_letter = (*pcurr == ' ') ? '\0' : *pcurr;
        pcurr += 2;
    }
    pcurr = scan_str(pcurr, &pa->a_pappl);
    pcurr = scan_str(pcurr, &pa->a_pdata);

#if CONF_WITH_DESKTOP_INF_FALLBACK
    if (inf_rev_level >= 0)   /* -1 is desktop.inf */
#endif
    if (*pcurr == ' ')          /* new format */
    {
        pcurr++;
        if (*pcurr & INF_AT_APPDIR)
            pa->a_flags |= AF_APPDIR;
        if (*pcurr & INF_AT_ISFULL)
            pa->a_flags |= AF_ISFULL;
        /* '4' to '7' or '8' to 'B' */
        if ((*pcurr >= '4') && (*pcurr <= '7'))
            pa->a_flags |= AF_TOSLOW;
        else if (*pcurr >= '8')
        {
            pa->a_flags &= ~(AF_APPDIR|AF_ISFULL);
            temp = (*pcurr <= '9') ? *pcurr - '0' : (*pcurr & 0x0f) + 9;
            if (temp & INF_AT_APPDIR)
                pa->a_flags |= AF_APPDIR;
            if (temp & INF_AT_ISFULL)
                pa->a_flags |= AF_ISFULL;
            pa->a_flags |= ((temp & INF_AT_ATARI) == INF_AT_ATARI) ? AF_ATARI : AF_TOSMED;
        }
        pcurr = scan_2(pcurr+1, &temp);
        pa->a_funkey = temp;
        pcurr++;
    }
    pcurr = scan_str(pcurr, &pa->a_pargs);
#if CONF_DESK_STANDALONE
    if ((pa->a_type == AT_ISFILE) && !(pa->a_flags & (AF_ISDESK|AF_WINDOW)) && (*pcurr == ' '))
    {
        WORD high;

        /* its workspace: resolution, SP_xxx, name */
        pcurr = scan_2(pcurr, &high);
        pcurr = scan_2(pcurr, &pa->a_mode);
        pa->a_mode |= high << 8;
        pcurr = scan_2(pcurr, &pa->a_how);
        pcurr = scan_str(pcurr, &pa->a_space);
        if (*pcurr == ' ')
            pcurr = scan_str(pcurr, &pa->a_group);
        if (pa->a_space[0])
            pa->a_flags |= AF_SPACE;
        if (pa->a_how & SP_COARSE)
            pa->a_flags |= AF_COARSE;
        if (pa->a_how & SP_WINDOW)
            pa->a_flags |= AF_SMALL;
        if ((pa->a_how & SP_HIGH) && (pa->a_flags & AF_TOSLOW))
            pa->a_flags |= AF_TOSHIGH;
        pa->a_how &= ~(SP_COARSE|SP_WINDOW|SP_HIGH);
    }
#endif

#if CONF_WITH_VIEWER_SUPPORT
    if (is_viewer(pa))
    {
        pa->a_flags |= AF_VIEWER;   /* mark app as default viewer if appropriate */
        KDEBUG(("Found default viewer %s when parsing EMUDESK.INF\n",pa->a_pappl));
    }
#endif

#if CONF_WITH_DESKTOP_SHORTCUTS
    if (pa->a_flags & AF_ISDESK)
    {
        char *temp;
        /*
         * fix up old format of desktop icon entries if necessary
         */
        switch(pa->a_type)
        {
        case AT_ISFILE:
        case AT_ISFOLD:
#if CONF_WITH_DESKTOP_INF_FALLBACK
            if (inf_rev_level >= 0)   /* -1 is desktop.inf */
#endif
            if (inf_rev_level < 2)
            {
                temp = pa->a_pappl;
                pa->a_pappl = pa->a_pdata;
                pa->a_pdata = temp;
            }
        }

        /*
         * mark desktop shortcuts as executable based on file extension
         */
        if ((pa->a_type == AT_ISFILE) && is_executable(pa->a_pappl))
        {
            pa->a_flags |= AF_ISEXEC;
        }
    }
#endif

    return pcurr;
}


void app_tran(WORD bi_num)
{
    BITBLK lb;

    lb = desk_rs_bitblk[bi_num];

#ifndef __SPRINT64__                     /* there they are copied each time, and have one plane */
    gsx_trans(lb.bi_pdata, lb.bi_wb, lb.bi_hl);
#endif
}


/*
 * set up ICONBLK stuff - all the hard work is done here
 *
 * returns -1 iff insufficient memory
 */
static WORD setup_iconblks(const ICONBLK *ibstart, WORD count)
{
    char *maskstart, *datastart, *allocmem;
    char *p;
    WORD i, iwb, ih;
    LONG num_bytes, offset;

    /*
     * Calculate the icon width and size in bytes.  We assume that the width
     * in pixels is a multiple of 8, and that all icons have the same width &
     * height as the first
     */
    iwb = ibstart->ib_wicon / 8;
    ih = ibstart->ib_hicon;
    num_bytes = iwb * ih;

    /*
     * Allocate memory for:
     *  ICONBLKs
     *  icon masks
     *  icon data
     */
    allocmem = dos_alloc_anyram(count*(sizeof(ICONBLK)+2*num_bytes));
    if (!allocmem)
    {
        KDEBUG(("insufficient memory for %d desktop icons\n",count));
        malloc_fail_alert();
        return -1;
    }

    G.g_iblist = (ICONBLK*)allocmem;
    allocmem += count * sizeof(ICONBLK);
    maskstart = allocmem;
    allocmem += count * num_bytes;
    datastart = allocmem;

    /* initialise the count of ICONBLKs */
    G.g_numiblks = count;

    /*
     * Next, we copy the ICONBLKs to the g_iblist[] array:
     *  g_iblist[] points to the transformed data/transformed mask
     *  & is referenced by act_chkobj() in deskact.c, insa_icon()
     *  in deskins.c, and win_bldview() in deskwin.c
     */
    memcpy(G.g_iblist, ibstart, count*sizeof(ICONBLK));

    /*
     * Copy the icons' mask/data
     */
    for (i = 0, p = maskstart; i < count; i++, p += num_bytes)
        memcpy(p, ibstart[i].ib_pmask, num_bytes);
    for (i = 0, p = datastart; i < count; i++, p += num_bytes)
        memcpy(p, ibstart[i].ib_pdata, num_bytes);

#ifdef __SPRINT64__
    /* the words of our own ones: the machine has the high byte first.  Those of a file are right */
    for (i = 0; i < count; i++)
        if (!ADDRESS(ibstart[i].ib_pmask))
        {
            TURN(maskstart + i * num_bytes, num_bytes);
            TURN(datastart + i * num_bytes, num_bytes);
        }
#endif

    /*
     * Fix up the ICONBLKs
     */
    for (i = 0, offset = 0; i < count; i++, offset += num_bytes)
    {
        G.g_iblist[i].ib_pmask = (WORD *)(maskstart + offset);
        G.g_iblist[i].ib_pdata = (WORD *)(datastart + offset);
        G.g_iblist[i].ib_ptext = "";        /* precautionary */
        G.g_iblist[i].ib_char &= 0xff00;    /* strip any existing char */
        G.g_iblist[i].ib_ytext = ih;
        G.g_iblist[i].ib_wtext = MAX_ICONTEXT_WIDTH * gl_wschar;
        G.g_iblist[i].ib_htext = gl_hschar + 2;
    }

    /*
     * Finally we do the transforms
     */
    for (i = 0, p = maskstart; i < count; i++, p += num_bytes)
        gsx_trans(p, iwb, ih);
    for (i = 0, p = datastart; i < count; i++, p += num_bytes)
        gsx_trans(p, iwb, ih);

    return 0;
}

#if CONF_DESK_STANDALONE
/*
 * The built-in icons in colour, on a screen with 16 colours or more.  With 16 and
 * 32 bits they have colours of their own, else the nearest of the first 16 pens.
 * The AES draws them, as those of a resource file; the masks are other ones than
 * those of the icons in black and white.
 */
static UWORD nearest(const UBYTE *c, WORD planes)
{
    /* what the VDI's pens 0 - 15 look like at first, and their bits on the screen */
    static const UBYTE pens[16][3] =
    {
        { 255, 255, 255 }, { 0, 0, 0 }, { 255, 0, 0 }, { 0, 255, 0 },
        { 0, 0, 255 }, { 0, 255, 255 }, { 255, 255, 0 }, { 255, 0, 255 },
        { 187, 187, 187 }, { 136, 136, 136 }, { 170, 0, 0 }, { 0, 170, 0 },
        { 0, 0, 170 }, { 0, 170, 170 }, { 170, 170, 0 }, { 170, 0, 170 }
    };
    static const UBYTE bits[16] = { 0, 15, 1, 2, 4, 6, 3, 5, 7, 8, 9, 10, 12, 14, 11, 13 };
    LONG d, best = 0x7fffffffL;
    WORD i, k, v, found = 0;

    for (i = 0; i < 16; i++)
    {
        for (k = 0, d = 0; k < 3; k++)
        {
            v = c[k] - pens[i][k];
            d += muls(v, v);
        }
        if (d < best)
        {
            best = d;
            found = i;
        }
    }

    return ((found == 1) && (planes == 8)) ? 255 : bits[found];
}


/*
 * With 16 and 32 bits: a colour of an icon as the user's colours want it.  The
 * greys and pale colours go with the pens 1, 9, 8 and 0, which are those of a
 * theme, too; the others with the pen that is like them.  With the colours that a
 * computer starts with nothing changes.
 */
static WORD icon_pens[16][3];           /* how much the pens differ from those, -255 to 255 */

static BOOL look_at_pens(void)
{
    /* those of an ST and a Falcon, and what the control panel calls Atari's */
    static const WORD std[3][16][3] =
    {
        { { 1000, 1000, 1000 }, { 0, 0, 0 }, { 1000, 0, 0 }, { 0, 1000, 0 },
          { 0, 0, 1000 }, { 0, 1000, 1000 }, { 1000, 1000, 0 }, { 1000, 0, 1000 },
          { 733, 733, 733 }, { 533, 533, 533 }, { 667, 0, 0 }, { 0, 667, 0 },
          { 0, 0, 667 }, { 0, 667, 667 }, { 667, 667, 0 }, { 667, 0, 667 } },
        { { 1000, 1000, 1000 }, { 0, 0, 0 }, { 1000, 0, 0 }, { 0, 1000, 0 },
          { 0, 0, 1000 }, { 0, 1000, 1000 }, { 1000, 1000, 0 }, { 1000, 0, 1000 },
          { 714, 714, 714 }, { 428, 428, 428 }, { 1000, 428, 428 }, { 428, 1000, 428 },
          { 428, 428, 1000 }, { 428, 1000, 1000 }, { 1000, 1000, 428 }, { 1000, 428, 1000 } },
        { { 1000, 1000, 1000 }, { 0, 0, 0 }, { 1000, 0, 0 }, { 0, 1000, 0 },
          { 0, 0, 1000 }, { 0, 1000, 1000 }, { 1000, 1000, 0 }, { 1000, 0, 1000 },
          { 667, 667, 667 }, { 400, 400, 400 }, { 1000, 600, 600 }, { 600, 1000, 600 },
          { 600, 600, 1000 }, { 600, 1000, 1000 }, { 1000, 1000, 600 }, { 1000, 600, 1000 } }
    };
    WORD now[16][3], i, k, n, v;
    BOOL changed = FALSE;

    aes_pens(now);
    for (i = 0; i < 16; i++)
    {
        for (n = 0; n < 3; n++)
        {
            for (k = 0; k < 3; k++)
            {
                v = now[i][k] - std[n][i][k];
                if ((v < -20) || (v > 20))      /* 20: as exact as an ST can be asked for */
                    break;
            }
            if (k == 3)
                break;
        }
        for (k = 0; k < 3; k++)
        {
            v = (n < 3) ? 0 : (WORD)((now[i][k] * 255L + 500) / 1000 - (std[0][i][k] * 255L + 500) / 1000);
            if (icon_pens[i][k] != v)
                changed = TRUE;
            icon_pens[i][k] = v;
        }
    }

    return changed;
}


static void with_pens(const UBYTE *c, UBYTE *to)
{
    static const WORD level[4] = { 0, 136, 187, 255 };
    static const UBYTE grey[4] = { 1, 9, 8, 0 };
    /* the pens with a colour: the direction is what matters, so only the full ones */
    static const UBYTE hue[6][3] =
    {
        { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 0, 255, 255 }, { 255, 255, 0 }, { 255, 0, 255 }
    };
    WORD low, high, i, k, v, light, pen;
    LONG d, best;

    low = min(c[0], min(c[1], c[2]));
    high = max(c[0], max(c[1], c[2]));
    if (high - low <= 64)
    {
        light = (c[0] + 2 * c[1] + c[2]) / 4;
        for (i = 1; (i < 3) && (light > level[i]); i++)
            ;
        for (k = 0; k < 3; k++)
        {
            v = c[k] + icon_pens[grey[i-1]][k]
                + (WORD)(muls(icon_pens[grey[i]][k] - icon_pens[grey[i-1]][k], light - level[i-1])
                         / (level[i] - level[i-1]));
            to[k] = max(0, min(255, v));
        }
        return;
    }

    for (i = 0, pen = 2, best = 0x7fffffffL; i < 6; i++)
    {
        for (k = 0, d = 0; k < 3; k++)
        {
            v = (WORD)(muls(c[k] - low, 255) / (high - low)) - hue[i][k];
            d += muls(v, v);
        }
        if (d < best)
        {
            best = d;
            pen = i + 2;
        }
    }
    for (k = 0; k < 3; k++)
    {
        v = c[k] + icon_pens[pen][k];
        to[k] = max(0, min(255, v));
    }
}


/* the launcher's icons have a black drawing on one colour: here with some light from above */
static WORD icn_count;                  /* how many we have, from g_iblist[NUM_CICN] on */
static WORD cicn_count;                 /* all icons in colour */

static void launcher_icon(const ICONBLK *ib, CICNDATA *to)
{
    static const UBYTE base[16][3] =    /* pens */
    {
        { 236, 239, 246 }, { 60, 60, 60 }, { 233, 84, 72 }, { 92, 192, 96 }, { 92, 134, 230 },
        { 88, 200, 214 }, { 250, 206, 84 }, { 214, 112, 210 }, { 196, 198, 206 }
    };
    static const UBYTE full[16][3] =
    {
        { 255, 255, 255 }, { 0, 0, 0 }, { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 },
        { 0, 255, 255 }, { 255, 255, 0 }, { 255, 0, 255 }, { 187, 187, 187 }
    };
    const UWORD *mask = (const UWORD *)ib->ib_pmask, *data = (const UWORD *)ib->ib_pdata;
    WORD x, y, k, i, v, dot, pen = (ib->ib_char >> 8) & 0x0f;
    UWORD bit;
    UBYTE *d = to->dots;

    if (pen > 8)
        pen = 8;
    bzero(to, sizeof(CICNDATA));        /* the first one is black */
    for (i = 1; i < 9; i++)
        for (k = 0; k < 3; k++)
        {
            v = full[pen][k];
            if (gl_nplanes > 8)
            {
                v = base[pen][k];
                v += (WORD)(muls(255 - v, 8 - i) / 9);
            }
            to->colour[i][k] = v;
        }
    for (y = 0; y < CICN_SIZE; y++, mask += 2, data += 2)
        for (x = 0; x < CICN_SIZE; x++)
        {
            bit = 0x8000 >> (x & 15);
            if (!(BE16(mask[x / 16]) & bit))
                dot = 0;
            else
                dot = (BE16(data[x / 16]) & bit) ? 1 : 2 + y / 4;
            if (x & 1)
                *d++ |= dot;
            else
                *d = dot << 4;
        }
}


static void setup_colour_icons(void)
{
    const CICNDATA *src;
    CICNDATA *made = NULL;
    CICON *ci;
    UBYTE *mem;
    LONG size;
    WORD i, k, x, y, p, dot, words = CICN_SIZE / 16;
    UWORD value[16], dark[16], *data, *sel, *mask, bit;
    ULONG32 value32[16], dark32[16];
    const UBYTE *c;
    CICON *old = G.g_cicons;        /* the same again in other colours: in the same place */

    G.g_cicons = NULL;
    if ((gl_nplanes < 4) || (G.g_iblist[0].ib_wicon != CICN_SIZE) || (G.g_iblist[0].ib_hicon != CICN_SIZE))
        return;
    size = (LONG)CICN_SIZE * words * sizeof(WORD);                  /* one plane */
    if (!old)
        cicn_count = NUM_CICN + icn_count;
    if (cicn_count > NUM_CICN)
        made = dos_alloc_anyram(sizeof(CICNDATA));
    if (!made && !old)
        cicn_count = NUM_CICN;
    mem = old ? (UBYTE *)old : dos_alloc_anyram(cicn_count * (sizeof(CICON) + size * (2 * gl_nplanes + 1)));
    if (!mem)
    {
        if (made)
            dos_free(made);
        return;                     /* then without */
    }
    G.g_cicons = (CICON *)mem;
    mem += cicn_count * sizeof(CICON);
    for (i = 0; i < cicn_count; i++)
    {
        src = &cicn_data[i];
        if (i >= NUM_CICN)
        {
            if (!made)
                break;
            launcher_icon(&G.g_iblist[i], made);
            src = made;
        }
        ci = &G.g_cicons[i];
        ci->num_planes = gl_nplanes;
        ci->col_data = (WORD *)mem;
        mem += size * gl_nplanes;
        ci->sel_data = (WORD *)mem;
        mem += size * gl_nplanes;
        ci->col_mask = ci->sel_mask = (WORD *)mem;
        mem += size;
        ci->next_res = NULL;

        /* nothing: white, as the AES wants it with more than 8 planes */
        value[0] = dark[0] = (gl_nplanes == 16) ? 0xffff : 0;
        value32[0] = dark32[0] = 0x00ffffffUL;
        for (k = 1; k < 16; k++)
        {
            UBYTE d[3], e[3];

            c = src->colour[k-1];
            if (gl_nplanes > 8)
            {
                with_pens(c, e);
                c = e;
            }
            /* one that is selected: darker, and blue */
            d[0] = c[0] / 2;
            d[1] = c[1] / 2 + 16;
            d[2] = c[2] / 2 + 60;
            if (gl_nplanes == 32)
            {
                value32[k] = ((ULONG)c[0] << 16) | ((UWORD)c[1] << 8) | c[2];
                dark32[k] = ((ULONG)d[0] << 16) | ((UWORD)d[1] << 8) | d[2];
            }
            else if (gl_nplanes == 16)
            {
                value[k] = ((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3);
                dark[k] = ((d[0] >> 3) << 11) | ((d[1] >> 2) << 5) | (d[2] >> 3);
            }
            else
            {
                value[k] = nearest(c, gl_nplanes);
                dark[k] = nearest(d, gl_nplanes);
            }
        }

#ifdef __SPRINT64__
        for (k = 0; (gl_nplanes > 8) && (k < 16); k++)      /* as the machine reads them */
        {
            value[k] = BE16(value[k]);
            dark[k] = BE16(dark[k]);
            value32[k] = BE32(value32[k]);
            dark32[k] = BE32(dark32[k]);
        }
#endif
        data = (UWORD *)ci->col_data;
        sel = (UWORD *)ci->sel_data;
        mask = (UWORD *)ci->col_mask;
        if (gl_nplanes <= 8)
            bzero(data, size * gl_nplanes * 2);
        bzero(mask, size);
        c = src->dots;
        for (y = 0; y < CICN_SIZE; y++)
            for (x = 0; x < CICN_SIZE; x++)
            {
                dot = (x & 1) ? (*c++ & 0x0f) : (*c >> 4);
                bit = 0x8000 >> (x & 15);
                if (dot)
                    mask[y * words + x / 16] |= BE16(bit);
                if (gl_nplanes == 32)
                {
                    *(ULONG32 *)data = value32[dot];
                    data += 2;
                    *(ULONG32 *)sel = dark32[dot];
                    sel += 2;
                }
                else if (gl_nplanes == 16)
                {
                    *data++ = value[dot];
                    *sel++ = dark[dot];
                }
                else
                {
                    for (p = 0; p < gl_nplanes; p++)
                    {
                        if (value[dot] & (1 << p))
                            data[p] |= BE16(bit);
                        if (dark[dot] & (1 << p))
                            sel[p] |= BE16(bit);
                    }
                    if ((x & 15) == 15)
                    {
                        data += gl_nplanes;
                        sel += gl_nplanes;
                    }
                }
            }
    }
    if (made)
        dos_free(made);
}


/* the type of an object with this icon, and what goes behind its ICONBLK */
/* the user has changed the colours, perhaps: TRUE if the icons are other ones now */
BOOL app_newcolours(void)
{
    if (!G.g_cicons || (gl_nplanes <= 8) || !look_at_pens())
        return FALSE;
    setup_colour_icons();

    return TRUE;
}


WORD app_icontype(WORD index, CICON **pcolour)
{
    *pcolour = (G.g_cicons && (index >= 0) && (index < cicn_count)) ? &G.g_cicons[index] : NULL;

    return *pcolour ? G_CICON : G_ICON;
}
#endif


/*
 * try to load user-supplied resource
 */
static WORD load_icon_file(void)
{
    char icon_rsc_name[sizeof(ICON_RSC_NAME)];

    /* Do not load user icons if Control was held on startup */
    if (bootflags & BOOTFLAG_SKIP_AUTO_ACC)
        return -1;

    /*
     * note: since the icons must be in the root of the boot drive, we
     * make sure that they are there before calling rsrc_load(), which
     * could otherwise search in multiple directories, taking longer
     * and potentially causing useless form alerts
     */
    strcpy(icon_rsc_name, ICON_RSC_NAME);
    icon_rsc_name[0] += G.g_stdrv;  /* Adjust drive letter  */
    if (dos_sfirst(icon_rsc_name, FA_RO|FA_SYSTEM) == 0)
        if (rsrc_load(icon_rsc_name))
            return 0;

    KDEBUG(("can't load user desktop icon file %s\n",icon_rsc_name));
    return -1;
}


/*
 * try to set up mono icons
 */
static WORD setup_mono_icons(void)
{
    RSHDR *hdr;
    ICONBLK *ibptr, *ib;
    WORD i, n, rc, w, h;

#ifdef __SPRINT64__
    static RSHDR head;

    hdr = POINTER(global[7], global[8]);
    if (!hdr)
        return -1;
    memcpy(&head, hdr, sizeof(head));
    TURN(&head, sizeof(head));
    ibptr = d64_icons(hdr, min(head.rsh_nib,MAX_ICONS));
    hdr = &head;
    if (!ibptr)
        return -1;
#else
    hdr = (RSHDR *)(AP_1RESV);
#endif
    if (hdr->rsh_nib < NUM_GEM_IBLKS)   /* must have at least the minimum set */
    {
        KDEBUG(("too few user desktop mono icons (%d)\n",hdr->rsh_nib));
        rsrc_free();
        return -1;
    }
    n = min(hdr->rsh_nib,MAX_ICONS);    /* clamp count */

    /* get pointer to start of ICONBLKs in the resource
     * and validate their size
     */
#ifndef __SPRINT64__
    ibptr = (ICONBLK *)((char *)hdr + hdr->rsh_iconblk);
#endif
    w = icon_rs_iconblk[0].ib_wicon;    /* width/height from builtin */
    h = icon_rs_iconblk[0].ib_hicon;

    for (i = 0, ib = ibptr; i < n; i++, ib++)
    {
        if ((ib->ib_wicon != w) || (ib->ib_hicon != h))
        {
            KDEBUG(("user desktop mono icon %d has wrong size (%dx%d)\n",
                    i,ib->ib_wicon,ib->ib_hicon));
            rsrc_free();
            return -1;
        }
    }

    rc = setup_iconblks(ibptr, n);

    rsrc_free();

    return rc;
}


/*
 *  Initialise everything related to ANODEs
 *
 *  Returns -1 for failure (lack of memory)
 */
static WORD initialise_anodes(void)
{
    WORD i;

    /*
     * allocate buffer for ANODE text
     */
    atextptr = G.g_atext = dos_alloc_anyram(SIZE_BUFF);
    if (!G.g_atext)
    {
        KDEBUG(("insufficient memory for anode text buffer (need %ld bytes)\n",SIZE_BUFF));
        return -1;
    }

    /*
     * allocate space for ANODEs, chain the ANODEs together,
     * and set up the pointers
     */
    G.g_alist = dos_alloc_anyram(NUM_ANODES*sizeof(ANODE));
    if (!G.g_alist)
    {
        KDEBUG(("insufficient memory for %ld anodes\n",NUM_ANODES));
        return -1;
    }
    bzero(G.g_alist,NUM_ANODES*sizeof(ANODE));

    for (i = 0; i < NUM_ANODES-1; i++)
        G.g_alist[i].a_next = &G.g_alist[i+1];
    G.g_alist[i].a_next = (ANODE *) NULL;

    G.g_ahead = (ANODE *) NULL;
    G.g_aavail = G.g_alist;

    return 0;
}


/************************************************************************/
/* a p p _ r d i c o n                                                  */
/************************************************************************/
#if CONF_DESK_STANDALONE
/*
 * The launcher (LAUNCH.ACC: "Apps"), if it is there: an icon for itself and one for each
 * group of installed programs, which opens the window of that group.  It draws its icons
 * from a file; we take those of the groups from it, and with many colours all of them:
 * then a program that is put on the desktop has its own one, too.
 */
#define LAUNCHER     launcher_name
#define LAUNCH_ICONS launch_icons
#define APPS         "Apps"
#define RECENT       "Recent"
#define ICN_FIRST    6                          /* 'ICN1', how many */
#define ICN_SIZE     (14 + 2 + 2 * 128)         /* name, colour, mask, picture */
#define MAX_GROUPS   20

static char (*icn_name)[14];                    /* of those from BUILTIN_IBLKS + 1 on */
static char groups_known[MAX_GROUPS * 13];      /* Apps/Office/...: these have had an icon */


/* the file, with room for all the ICONBLKs that we are going to have before it, or NULL */
static char *group_icons(ICONBLK **pall, WORD *pcount)
{
    ICONBLK *ib;
    char *mem, *p;
    LONG size, room;
    WORD i, n, all;

    if (icn_name)
        dos_free(icn_name);
    icn_name = NULL;
    icn_count = 0;
    dos_sdta(&G.g_wdta);
    if (dos_sfirst(LAUNCH_ICONS, 0) != 0)
        return NULL;
    size = G.g_wdta.d_length;
    n = (size - ICN_FIRST) / ICN_SIZE;
    if ((n <= 0) || (n > 200))
        return NULL;
    room = (BUILTIN_IBLKS + 1 + n) * (LONG)sizeof(ICONBLK);
    mem = dos_alloc_anyram(room + size + 1);
    if (!mem)
        return NULL;
    p = mem + room;
    if ((dos_load_file(LAUNCH_ICONS, size, p) != size) || memcmp(p, "ICN1", 4))
    {
        dos_free(mem);
        return NULL;
    }
    all = (gl_nplanes > 8);
    icn_name = dos_alloc_anyram(n * 14L);
    ib = (ICONBLK *)mem + BUILTIN_IBLKS + 1;
    for (i = 0, p += ICN_FIRST; icn_name && (i < n); i++, p += ICN_SIZE)
    {
        if (!all && (p[0] != '='))
            continue;
        if ((G.g_desk.g_w < 480) && strcmp(p, "=APPS"))
            continue;                   /* ST low: there is only room for this one */
        *ib = help_icon;
        ib->ib_pmask = (WORD *)(p + 16);
        ib->ib_pdata = (WORD *)(p + 16 + 128);
        ib->ib_char = 0x1000 | ((gl_nplanes >= 4) ? ((p[15] & 0x0f) << 8) : 0);
        ib++;
        memcpy(icn_name[icn_count++], p, 14);
    }
    *pall = (ICONBLK *)mem;
    *pcount = icn_count;

    return mem;
}


static WORD icn_find(const char *name)
{
    WORD i;

    for (i = 0; i < icn_count; i++)
        if (strcmp(icn_name[i], name) == 0)
            return BUILTIN_IBLKS + 1 + i;

    return -1;
}


/* is it the icon of a group?  Then the text below it is its name */
BOOL app_isgroup(const ANODE *pa)
{
    return (pa->a_flags & AF_ISDESK) && (strcmp(pa->a_pappl, LAUNCHER) == 0);
}


/* the icon of something on the desktop, unless the user has chosen one */
static WORD own_icon(const ANODE *pa, WORD icon)
{
    char name[LEN_DPATH], *p;
    const char *q;
    WORD i;

    if (!icn_count || (pa->a_type != AT_ISFILE) || (pa->a_aicon != IG_APPL))
        return icon;
    p = name;
    if (app_isgroup(pa))
    {
        *p++ = '=';
        q = pa->a_pdata;
    }
    else
        q = filename_start(pa->a_pappl);
    for (i = 0; (i < 12) && *q && (*q != '.'); i++)
        *p++ = toupper(*q++);
    *p = '\0';
    i = icn_find(name);
    if ((i < 0) && (name[0] == '='))
        i = icn_find("=*");

    return (i < 0) ? icon : i;
}


/* the same with all pixels of the display, if there is one */
static void own_svg(const ANODE *pa, WORD icon, ICONBLK *ib)
{
    char name[16];

    if (icon > BUILTIN_IBLKS)
    {
        if (app_isgroup(pa))
        {
            strcpy(name, icn_name[icon - BUILTIN_IBLKS - 1]);
            if (!svg_name(ib, name))
                svg_name(ib, "=GROUP");
            return;
        }
        svg_program(ib, NULL, pa->a_pappl);
    }
    else if ((icon == IG_APPL) && (pa->a_type == AT_ISFILE) && svg_program(ib, NULL, pa->a_pappl))
        return;
    else
        svg_builtin(ib, icon);
}


/* opens the window of a group, or all of them; the launcher starts if it is not there */
void app_opengroup(const ANODE *pa)
{
    const char *name = strcmp(pa->a_pdata, APPS) ? pa->a_pdata : "";
    WORD i;

    if (has_workspaces(&i))
    {
        if (shel_write(SHW_WORKSPACE, WSO_LAUNCHER, 3, (char *)name, NULL) > 0)
            return;
        desk_busy_on();
        if (shel_write(SHW_EXECACC, 1, 0, LAUNCHER, "") > 0)
        {
            for (i = 0; i < 60; i++)
            {
                evnt_timer(50, 0);
                if (shel_write(SHW_WORKSPACE, WSO_LAUNCHER, 3, (char *)name, NULL) > 0)
                    break;
            }
            desk_busy_off();
            if (i < 60)
                return;
        }
        else
            desk_busy_off();
    }
    form_alert(1, (char *)_("[1][The launcher cannot be started.|It is LAUNCH.ACC, and it needs|the AES of SpriNT.][  OK  ]"));
}


/* the column and line of an icon on the desktop: pixels when app_start() has finished */
static BOOL spots_are_pixels;

/* a free place, from the lowest line on, or FALSE */
static BOOL free_spot(WORD *px, WORD *py)
{
    ANODE *pa;
    WORD x, y, ox, oy, cols, lines;

    cols = G.g_desk.g_w / G.g_icw;
    lines = G.g_desk.g_h / G.g_ich;
    for (y = lines - 1; y >= 0; y--)
        for (x = 0; x < cols; x++)
        {
            for (pa = G.g_ahead; pa; pa = pa->a_next)
            {
                if (!(pa->a_flags & AF_ISDESK))
                    continue;
                ox = pa->a_xspot;
                oy = pa->a_yspot;
                if (spots_are_pixels)
                {
                    ox = (ox + G.g_icw / 2) / G.g_icw;
                    oy = (oy - G.g_desk.g_y + G.g_ich / 2) / G.g_ich;
                }
                /* other screens have more of them */
                if ((min(ox, cols - 1) == x) && (min(oy, lines - 1) == y))
                    break;
            }
            if (!pa)
            {
                *px = x;
                *py = y;
                return TRUE;
            }
        }

    return FALSE;
}


/* "a/b/c": is this one of them?  'n' letters */
static BOOL group_known(const char *name, WORD n)
{
    const char *p;

    for (p = groups_known; *p; p++)
    {
        if (!strncasecmp(p, name, n) && ((p[n] == '/') || !p[n]))
            return TRUE;
        while (*p && (*p != '/'))
            p++;
        if (!*p)
            break;
    }

    return FALSE;
}


static BOOL group_icon(const char *name, WORD n)
{
    ANODE *pa;
    char text[14], *p;
    WORD x, y;

    if ((n <= 0) || (n > 12) || group_known(name, n))
        return FALSE;
    if (strlen(groups_known) + n + 2 > sizeof(groups_known))
        return FALSE;
    if (!free_spot(&x, &y))
        return FALSE;
    pa = app_alloc();
    if (!pa)
        return FALSE;
    p = groups_known + strlen(groups_known);
    if (p != groups_known)
        *p++ = '/';
    strlcpy(p, name, n + 1);
    strlcpy(text, name, n + 1);
    strcat(text, "@");
    pa->a_type = AT_ISFILE;
    pa->a_flags = AF_ISDESK;
    pa->a_funkey = 0;
    pa->a_letter = '\0';
    pa->a_obid = 0;
    pa->a_aicon = IG_APPL;
    pa->a_dicon = NIL;
    pa->a_pargs = "";
    if (spots_are_pixels)
        snap_icon(x * G.g_icw, y * G.g_ich + G.g_desk.g_y, &x, &y, 0, 0);
    pa->a_xspot = x;
    pa->a_yspot = y;
    scan_str(launcher_at, &pa->a_pappl);
    scan_str(text, &pa->a_pdata);

    return TRUE;
}


/*
 * An icon for each group that has had none yet.  Once: who removes one, and saves the
 * desktop, does not get it again.  TRUE if there are new ones.
 */
static BOOL groups_add(void)
{
    static const char other[] = "Programs";
    ANODE *pa;
    const char *p, *first;
    WORD n, len = 0;
    BOOL ret;

    if (dos_sfirst(LAUNCHER, 0) != 0)
        return FALSE;
    ret = group_icon(APPS, sizeof(APPS) - 1);
    if (G.g_desk.g_w / G.g_icw < 6)
        return ret;                     /* ST low: there is only room for that one */
    do                                  /* in the order of the alphabet */
    {
        first = NULL;
        for (pa = G.g_ahead; pa; pa = pa->a_next)
        {
            if ((pa->a_type != AT_ISFILE) || (pa->a_flags & (AF_ISDESK|AF_WINDOW)) || !is_installed(pa))
                continue;
            p = (pa->a_group && pa->a_group[0]) ? pa->a_group : other;
            for (n = 0; p[n] && (p[n] != '/'); n++)
                ;
            if ((n > 0) && (n <= 12) && !group_known(p, n) && (!first || (strncasecmp(p, first, 12) < 0)))
            {
                first = p;
                len = n;
            }
        }
        if (!first || !group_icon(first, len))
            break;
        ret = TRUE;
    } while (first);

    return group_icon(RECENT, sizeof(RECENT) - 1) || ret;
}


/* the launcher puts something here: what it is, see PLACE in launch.c */
typedef struct
{
    WORD kind;                          /* 'G', 'P', 'D' */
    WORD x, y;
    char name[13];
    char app[13];
    char path[128];
} SHORTCUT;

void app_shortcut(const void *what, WORD x, WORD y)
{
    const SHORTCUT *s = what;
    ANODE *pa;
#ifdef __SPRINT64__
    SHORTCUT copy = *s;

    TURN(&copy, 6);
    s = &copy;
#endif

    pa = app_alloc();
    if (!pa)
        return;
    pa->a_type = AT_ISFILE;
    pa->a_flags = AF_ISDESK;
    pa->a_funkey = 0;
    pa->a_letter = '\0';
    pa->a_obid = 0;
    pa->a_pargs = "";
    pa->a_aicon = NIL;
    pa->a_dicon = IG_DOCU;
    if (s->kind != 'D')
    {
        pa->a_aicon = IG_APPL;
        pa->a_dicon = NIL;
        if (s->kind == 'P')
            pa->a_flags |= AF_ISEXEC;
    }
    scan_str((char *)((s->kind == 'G') ? LAUNCHER : s->path), &pa->a_pappl);
    scan_str((char *)s->name, &pa->a_pdata);
    snap_icon(x, y, &pa->a_xspot, &pa->a_yspot, 0, 0);
    app_blddesk();
}


#endif

/* Note: this file originally loaded the icon data from a file (deskhi.icn
   or desklo.icn). But due to endianness problems and for ROM-ing the desktop,
   I changed this behaviour so that the icons are included in the program
   file now. Hope there aren't too much faults in this new version of this
   function. See icons.c, too.  - THH
   Note 2: this function was greatly rewritten in 2012 to use "real" ICONBLKs
   in icons.c, so that they can be generated by a resource editor - RFB
   Note 3: as of december 2016, EmuTOS now loads icons from the resource
   EMUICON.RSC in the root of the boot drive; if this is not available,
   it falls back to a minimal built-in set - RFB
*/
static WORD app_rdicon(void)
{
    /*
     * try to load user icons; if that fails, use builtin
     */
    if (load_icon_file() == 0)
    {
        if (setup_mono_icons() == 0)
            return 0;
    }

#if CONF_DESK_STANDALONE
    {
        ICONBLK few[BUILTIN_IBLKS + 1], *all;
        char *file;
        WORD n;

        file = group_icons(&all, &n);
        if (!file)
        {
            all = few;
            n = 0;
        }
        memcpy(all, icon_rs_iconblk, BUILTIN_IBLKS * sizeof(ICONBLK));
        all[BUILTIN_IBLKS] = help_icon;
        n = setup_iconblks(all, BUILTIN_IBLKS + 1 + n);
        if (file)
            dos_free(file);
        if (n < 0)
            return -1;
    }
    if (gl_nplanes > 8)
        look_at_pens();
    setup_colour_icons();

    return 0;
#else
    return setup_iconblks(icon_rs_iconblk, BUILTIN_IBLKS);
#endif
}


/*
 *  Read in the EMUDESK.INF file
 */
static void read_inf_file(char *infbuf)
{
    LONG ret;
    char inf_file_name[LEN_ROOT+16];

    in_root(inf_file_name, INF_FILE_NAME+2);

    ret = dos_load_file(inf_file_name, SIZE_SHELBUF-CPDATA_LEN-1, infbuf);

#if !CONF_WITH_DESKTOP_INF_FALLBACK
    if (ret < 0L)
        ret = 0L;
    infbuf[ret] = '\0';
#else
    if (ret >= 0L)
    {
        infbuf[ret] = '\0';
        return;               /* emudesk.inf */
    }
    else                      /* not found, try ST desktop.inf instead */
    {
        strcpy(inf_file_name, INF_FILE_ALT2);
        inf_file_name[0] += G.g_stdrv;
        ret = dos_load_file(inf_file_name, SIZE_SHELBUF-CPDATA_LEN-1, infbuf);
        if (ret >= 0)
        {
            infbuf[ret] = '\0';
            inf_rev_level = -1;
            return;           /* newdesk.inf */
        }

        strcpy(inf_file_name, INF_FILE_ALT1);
        inf_file_name[0] += G.g_stdrv;
        ret = dos_load_file(inf_file_name, SIZE_SHELBUF-CPDATA_LEN-1, infbuf);
        if (ret >= 0)
        {
            infbuf[ret] = '\0';
            inf_rev_level = -1;
            return;           /* desktop.inf */
        }
    }
    infbuf[0] = '\0';         /* no file */
#endif
}


/*
 *  Create a default minimal internal EMUDESK.INF
 */
static void build_inf(char *infbuf, WORD xcnt, WORD ycnt)
{
    LONG drivemask;
    char *p, *text;
    int icon_index = 0;
    int drive_x = 0, drive_y = 0;
    int icon_x, icon_y;
    int icon_type;
    char drive_letter;
    int i;

    /* Environment and Windows */
    strcpy(infbuf, desk_inf_data1);
    p = infbuf + sizeof(desk_inf_data1) - 1;

    /* Scan for valid drives: */
    drivemask = dos_sdrv(dos_gdrv());
    for (i = 0; i < BLKDEVNUM; i++)
    {
        if (drivemask&(1L<<i))
        {
            drive_x = icon_index % xcnt; /* x position */
            drive_y = icon_index / xcnt; /* y position */
            icon_type = (i > 1) ? IG_HARD : IG_FLOPPY;
            drive_letter = 'A' + i;
            text = desktop_str_addr(STDISK);
            p += sprintf(p, "#M %02X %02X %02X FF %c %s %c@ @\r\n",
                    drive_x, drive_y, icon_type, drive_letter, text, drive_letter);
            icon_index++;
        }
    }

    /* Copy core data part 2 */
    strcpy(p, desk_inf_data2);
    p += sizeof(desk_inf_data2) - 1;

    /* add Trash icon to end */
    icon_x = 0;             /* Left */
    icon_y = ycnt - 1;      /* Bottom */
    if (drive_y >= icon_y)  /* if the last drive icon overflows over */
        icon_x = xcnt - 1;  /*  the trash row, force trash to right  */
    text = desktop_str_addr(STTRASH);
    p += sprintf(p, "#T %02X %02X %02X FF   %s@ @\r\n",
            icon_x, icon_y, IG_TRASH, text);

#if CONF_WITH_PRINTER_ICON
    /* add Printer icon, if room */
    if (icon_x == 0)        /* trash at left of bottom row */
    {
        icon_x = xcnt - 1;
        text = desktop_str_addr(STPRINT);
        sprintf(p, "#O %02X %02X %02X FF   %s@ @\r\n",
                icon_x, icon_y, IG_PRINT, text);
    }
#endif
}


/*
 *  Allocate a temporary buffer
 *
 *  Note: if the buffer cannot be allocated, we never return!
 */
static char *must_alloc_buf(LONG size)
{
    char *buf;

    buf = dos_alloc_anyram(size);
    if (!buf)
    {
        KDEBUG(("insufficient memory for temporary EMUDESK.INF buffer (need %ld bytes)\n",size));
        nomem_alert();          /* infinite loop */
    }

    return buf;
}


#if CONF_DESK_STANDALONE && CONF_WITH_DESKTOP_SHORTCUTS
/*
 * An icon for help, when there is somebody who gives it (SpriNTtoMac has him).  It is put
 * there once: who removes it, and saves the desktop, does not get it again.
 */
#define HELP_FOLDER "C:\\STAPLEY\\"
#define HELP_FILE   "STAPLEY.APP"
static BOOL help_known;

static void help_add(void)
{
    ANODE *pa, *other;
    WORD x, y;

    if (help_known || (dos_sfirst(HELP_FOLDER HELP_FILE, 0) != 0))
        return;
    help_known = TRUE;
    for (pa = G.g_ahead; pa; pa = pa->a_next)
        if (strcmp(pa->a_pappl, HELP_FOLDER HELP_FILE) == 0)
            return;                     /* the user has made one */
    for (y = 3; y >= 0; y--)            /* near the trash, if there is a place */
        for (x = 1; x < 7; x++)
        {
            for (other = G.g_ahead; other; other = other->a_next)
                if ((other->a_flags & AF_ISDESK) && (other->a_xspot == x) && (other->a_yspot == y))
                    break;
            if (!other)
                goto found;
        }
    return;
found:
    pa = app_alloc();
    if (!pa)
        return;
    pa->a_type = AT_ISFILE;
    pa->a_flags = AF_ISDESK;
    pa->a_xspot = x;
    pa->a_yspot = y;
    pa->a_aicon = (G.g_numiblks > BUILTIN_IBLKS) ? IG_HELP : IG_APPL;
    pa->a_dicon = NIL;
    pa->a_letter = '\0';
    scan_str(HELP_FOLDER HELP_FILE "@", &pa->a_pappl);
    scan_str("Help@", &pa->a_pdata);
}
#endif



/*
 *  Initialize the application list by reading in the EMUDESK.INF
 *  file, either from memory or from the disk if the shel_get
 *  indicates no message is there.
 */
void app_start(void)
{
    WORD i, x, y;
    ANODE *pa;
    WSAVE *pws;
    CSAVE *cnxsave = G.g_cnxsave;
    char *buf, *inf_data;
    char *pcurr, *ptmp, *pauto = NULL;
    WORD envr, xcnt, ycnt, xcent, wincnt, dummy;

    MAYBE_UNUSED(i);

    /* initialise the ANODE stuff */
    if (initialise_anodes() < 0)
    {
        /* initialize_anodes() has already issued a KDEBUG() */
        nomem_alert();          /* infinite loop */
    }

    /* load the user or builtin icons */
    if (app_rdicon() < 0)
    {
        /* app_rdicon() has already issued a KDEBUG() */
        nomem_alert();          /* infinite loop */
    }

    svg_start();

    /* allocate a temporary buffer for EMUDESK.INF */
    buf = must_alloc_buf(SIZE_SHELBUF);

    G.g_wicon = (MAX_ICONTEXT_WIDTH * gl_wschar) + (2 * G.g_iblist[0].ib_xtext);
    G.g_hicon = G.g_iblist[0].ib_hicon + gl_hschar + 2;

    xcnt = G.g_desk.g_w / (G.g_wicon+MIN_WINT); /* icon count */
    G.g_icw = G.g_desk.g_w / xcnt;              /* width */

    ycnt = G.g_desk.g_h / (G.g_hicon+MIN_HINT); /* icon count */
    G.g_ich = G.g_desk.g_h / ycnt;              /* height */

#if CONF_WITH_BACKGROUNDS
    /*
     * set up the default background pattern/colours, in case
     * we have an old saved EMUDESK.INF (without a 'Q' line)
     */
    G.g_patcol[0].desktop = INF_Q1_DEFAULT;
    G.g_patcol[0].window = INF_Q2_DEFAULT;
    G.g_patcol[1].desktop = INF_Q3_DEFAULT;
    G.g_patcol[1].window = INF_Q4_DEFAULT;
    G.g_patcol[2].desktop = INF_Q5_DEFAULT;
    G.g_patcol[2].window = INF_Q6_DEFAULT;
#endif

    /* make sure there isn't old data in our allocated buffer */
    buf[0] = '\0';
    buf[CPDATA_LEN] = '\0';
    inf_rev_level = 0;

    shel_get(buf, SIZE_SHELBUF);
    inf_data = buf + CPDATA_LEN;
    if (!(bootflags & BOOTFLAG_SKIP_AUTO_ACC)
     && (inf_data[0] != '#'))               /* invalid signature    */
        read_inf_file(inf_data);            /*   so read from disk  */

    /* If there's still no EMUDESK.INF data, build one now */
    if (inf_data[0] != '#')
        build_inf(inf_data, xcnt, ycnt);

    wincnt = 0;
    pcurr = inf_data;

    while(*pcurr)
    {
        if (*pcurr++ != '#')            /* look for start of line */
            continue;

        switch(*pcurr)
        {
        case 'R':                       /* revision level */
            pcurr++;
            pcurr = scan_2(pcurr,&inf_rev_level);
            break;
#if CONF_DESK_STANDALONE
        case 'H':                       /* the icon for help was there before: ours */
            help_known = TRUE;
            break;
        case 'L':                       /* the groups that have had an icon: ours */
            for (pcurr++; *pcurr == ' '; pcurr++)
                ;
            for (i = 0; *pcurr && (*pcurr != '@') && (*pcurr != '\r') && (*pcurr != '\n'); pcurr++)
                if (i < (WORD)sizeof(groups_known) - 1)
                    groups_known[i++] = *pcurr;
            groups_known[i] = '\0';
            break;
#endif
        case 'Z':                       /* autorun: Z nn pathname@ */
            pcurr = scan_str(pcurr+5,&pauto);   /* save pathname in buffer */
            break;                              /* (a bit wasteful)        */
        case 'T':                       /* Trash */
        case 'M':                       /* Media (Hard/Floppy)  */
        case 'G':                       /* GEM Application      */
        case 'Y':                       /* GEM App. with parms  */
        case 'F':                       /* File (DOS w/o parms) */
        case 'P':                       /* Parm (DOS w/ parms)  */
        case 'D':                       /* Directory            */
        case 'I':                       /* Executable file icon     */
        case 'N':                       /* Non-executable file icon */
#if CONF_WITH_DESKTOP_SHORTCUTS
        case 'X':                       /* File shortcut on desktop */
        case 'V':                       /* Directory shortcut on desktop */
#endif
#if CONF_WITH_PRINTER_ICON
        case 'O':                       /* Printer */
#endif
            pa = app_alloc();
            if (!pa)                    /* paranoia */
                return;
            pcurr = app_parse(pcurr, pa);
            if ((pa->a_type == AT_ISFILE) && pauto)
            {                           /* autorun exists & not yet merged */
                if (strcmp(pauto,pa->a_pappl) == 0)
                {
                    pa->a_flags |= AF_AUTORUN;  /* it's this program */
                    pauto = NULL;               /*  (and no other)   */
                }
            }
            break;
        case 'W':                       /* Window               */
            pcurr++;
            if (wincnt < NUM_WNODES)
            {
                pws = &cnxsave->cs_wnode[wincnt];
                pcurr = scan_2(pcurr, &pws->hsl_save);
                pcurr = scan_2(pcurr, &pws->vsl_save);
/* BugFix       */
                pcurr = scan_2(pcurr, &pws->x_save);
                pcurr = scan_2(pcurr, &pws->y_save);
                pcurr = scan_2(pcurr, &pws->w_save);
                pcurr = scan_2(pcurr, &pws->h_save);
#if CONF_WITH_DESKTOP_INF_FALLBACK
                if (inf_rev_level < 0 && pws->w_save >= 10)
                {
                    /* emutos file windows have no horizontal scroll,
                    * compensate to show the correct icon, if possible.
                    * every 10 width adds another icon to the row. */
                    pws->vsl_save += pws->hsl_save / (pws->w_save / 10);
                    pws->hsl_save = 0;
                }
#endif
                pws->x_save *= gl_wchar;
                pws->y_save *= gl_hchar;
                pws->w_save *= gl_wchar;
                pws->h_save *= gl_hchar;
/* */
                pcurr += 4;             /* skip no-longer-used field */
                ptmp = pws->pth_save;
                while(*pcurr != '@')
                    *ptmp++ = *pcurr++;
                *ptmp = '\0';
                wincnt += 1;
            }
            break;
        case 'E':                       /* Environment */
            pcurr++;
            pcurr = scan_2(pcurr, &envr);
#if CONF_WITH_DESKTOP_INF_FALLBACK
            if (inf_rev_level < 0)
                envr &= 0xF8; /* low 3 bits used differently by emudesk (double click), default 0 */
#endif
            cnxsave->cs_view = (envr & INF_E1_VIEWTEXT) ? V_TEXT : V_ICON;
            cnxsave->cs_sort = ( (envr & INF_E1_SORTMASK) >> 5);
            cnxsave->cs_confdel = ( (envr & INF_E1_CONFDEL) != 0);
            cnxsave->cs_confcpy = ( (envr & INF_E1_CONFCPY) != 0);
            cnxsave->cs_dblclick = envr & INF_E1_DCMASK;

            pcurr = scan_2(pcurr, &envr);
#if CONF_WITH_DESKTOP_INF_FALLBACK
            if (inf_rev_level < 0) /* only blitter setting bit is compatible */
                envr = (INF_E2_DEFAULT & ~INF_E2_BLITTER) | (envr & INF_E2_BLITTER);
#endif
            cnxsave->cs_blitter = ( (envr & INF_E2_BLITTER) != 0);
            cnxsave->cs_confovwr = ( (envr & INF_E2_ALLOWOVW) == 0);
            if (envr & INF_E2_IDTDATE)
                cnxsave->cs_datefmt = DATEFORM_IDT;
            else
                cnxsave->cs_datefmt = (envr & INF_E2_DAYMONTH) ? DATEFORM_DMY : DATEFORM_MDY;
            if (envr & INF_E2_IDTTIME)
                cnxsave->cs_timefmt = TIMEFORM_IDT;
            else
                cnxsave->cs_timefmt = (envr & INF_E2_24HCLOCK) ? TIMEFORM_24H : TIMEFORM_12H;

            pcurr = scan_2(pcurr, &dummy);  /* skip video stuff */
            pcurr = scan_2(pcurr, &dummy);

            pcurr = scan_2(pcurr, &envr);
#if CONF_WITH_DESKTOP_INF_FALLBACK
            if (inf_rev_level < 0)
                envr = INF_E5_DEFAULT; /* no compatible data */
#endif
            if (envr & INF_E5_NOSORT)
                cnxsave->cs_sort = CS_NOSORT;
#if CONF_WITH_DESKTOP_CONFIG
            cnxsave->cs_appdir = ((envr & INF_E5_APPDIR) != 0);
            cnxsave->cs_fullpath = ((envr & INF_E5_ISFULL) != 0);
#endif
#if CONF_WITH_SIZE_TO_FIT
            cnxsave->cs_sizefit = ((envr & INF_E5_NOSIZE) == 0);
#endif
#if CONF_WITH_CACHE_CONTROL
            cnxsave->cs_cache = ((envr & INF_E5_NOCACHE) == 0);
#endif
            break;
#if CONF_WITH_BACKGROUNDS
        case 'Q':                       /* desktop/window pattern/colour */
            pcurr++;
            for (i = 0; i < 3; i++)
            {
                pcurr = scan_2(pcurr, &G.g_patcol[i].desktop);
                pcurr = scan_2(pcurr, &G.g_patcol[i].window);
            }
            break;
#endif
        /*
         * Menu item shortcuts can only be saved to EMUDESK.INF if
         * CONF_WITH_DESKTOP_CONFIG is enabled.  However, we allow all
         * versions of the ROM to _load_ menu item shortcuts.
         */
#if CONF_DESK_STANDALONE
        case 'J':                       /* the picture behind it: ours */
            pcurr = wall_read(pcurr+1);
            break;
#endif
        case 'K':                       /* menu item shortcuts */
#if CONF_WITH_DESKTOP_INF_FALLBACK
            if (inf_rev_level < 0)
                break;                  /* not compatible with emudesk */
#endif
            pcurr++;
            for (i = 0; i < NUM_SHORTCUTS; i++)
            {
                WORD temp;
                pcurr = scan_2(pcurr, &temp);
                menu_shortcuts[i] = (UBYTE)temp;
            }
            break;
        default:                        /* ignore unknown line types */
            break;
        }
    }

#if CONF_DESK_STANDALONE
    help_add();
    groups_add();
#endif
    for (pa = G.g_ahead; pa; pa = pa->a_next)
    {
        if (pa->a_flags & AF_ISDESK)
        {
            x = pa->a_xspot * G.g_icw;
            y = pa->a_yspot * G.g_ich + G.g_desk.g_y;
            snap_icon(x, y, &pa->a_xspot, &pa->a_yspot, 0, 0);
        }
    }
#if CONF_DESK_STANDALONE
    spots_are_pixels = TRUE;
#endif

    /* set up outlines for dragging files displayed as icons */
    bzero(G.g_xyicon, sizeof(G.g_xyicon));
    xcent = (G.g_wicon - G.g_iblist[0].ib_wicon) / 2;
    G.g_xyicon[0].x = xcent;
    G.g_xyicon[1].x = xcent;
    G.g_xyicon[1].y = G.g_hicon-gl_hschar-2;
    G.g_xyicon[2].y = G.g_hicon-gl_hschar-2;
    G.g_xyicon[3].y = G.g_hicon;
    G.g_xyicon[4].x = G.g_wicon;
    G.g_xyicon[4].y = G.g_hicon;
    G.g_xyicon[5].x = G.g_wicon;
    G.g_xyicon[5].y = G.g_hicon-gl_hschar-2;
    G.g_xyicon[6].x = G.g_wicon-xcent;
    G.g_xyicon[6].y = G.g_hicon-gl_hschar-2;
    G.g_xyicon[7].x = G.g_wicon-xcent;
    G.g_xyicon[8].x = xcent;

    /* set up outlines for dragging files displayed as text */
    bzero(G.g_xytext, sizeof(G.g_xytext));
    G.g_xytext[1].x = gl_wchar * DRAG_BOX_WIDTH;
    G.g_xytext[2].x = gl_wchar * DRAG_BOX_WIDTH;
    G.g_xytext[2].y = gl_hchar;
    G.g_xytext[3].y = gl_hchar;

    dos_free(buf);
}

/*
 *  Reverse the list of ANODEs
 */
static void app_revit(void)
{
    ANODE *pa;
    ANODE *pnxtpa;

    /* reverse list */
    pa = G.g_ahead;
    G.g_ahead = (ANODE *) NULL;
    while(pa)
    {
        pnxtpa = pa->a_next;
        pa->a_next = G.g_ahead;
        G.g_ahead = pa;
        pa = pnxtpa;
    }
}


/*
 *  Perform the actual save of the EMUDESK.INF file
 */
static void save_to_disk(char *buf, WORD len)
{
    LONG ret;
    char inf_file_name[LEN_ROOT+16];

    /* make sure user really wants to save the desktop */
    if (fun_alert(1, STSVINF) != 1)
        return;

    in_root(inf_file_name, INF_FILE_NAME+2);

    while(1)
    {
        ret = dos_create(inf_file_name, 0);
        if (ret >= 0L)
        {
            WORD fh = (WORD) ret;
            ret = dos_write(fh, len, buf);
            dos_close(fh);
            if (ret != len)             /* write error */
                ret = -1L;
            else ret = 0L;
        }
        if (ret == 0L)
            break;
        /* error - prompt user */
        if (fun_alert_merge(1, STCRTFIL, filename_start(inf_file_name)) != 2)
            return;                     /* if not retrying, return now */
    }

    /*
     * we can only be here if the file was created successfully, so update
     * any open windows for the directory containing the saved file
     */
    del_fname(inf_file_name);   /* convert to pathname ending in *.* */
    fun_rebld(inf_file_name);   /* rebuild all matching open windows */
}


/*
 * Get video mode to store into EMUDESK.INF
 */
static WORD desk_get_videomode(void)
{
    WORD mode;

#ifdef MACHINE_AMIGA
    mode = amiga_vgetmode();
#else

#if CONF_WITH_VIDEL
    mode = get_videl_mode();
    if (!mode)                      /* i.e. not videl */
#endif
        mode = 0xff00 | Getrez();

#endif /* MACHINE_AMIGA */

    return mode;
}

/*
 *  Save the current state of all the desktop options/icons/windows
 *  etc to memory and, optionally, to a file called EMUDESK.INF
 */
void app_save(WORD todisk)
{
    WORD i, len;
    WORD env1, env2, mode, env5;
    char type;
    char *outbuf, *inf_data, *pcurr, *ptmp;
    ANODE *pa;
    WSAVE *pws;
    CSAVE *cnxsave = G.g_cnxsave;

    /*
     * allocate a temporary buffer: we make it larger than the size of
     * the shell buffer by at least the length of one line, so that we
     * only need to check for buffer overflow at the end of each line
     */
    outbuf = must_alloc_buf(SIZE_SHELBUF+MAX_SIZE_INF_LINE);

    shel_get(outbuf, CPDATA_LEN);
    inf_data = outbuf + CPDATA_LEN;
    pcurr = inf_data;

    /* save revision level */
    pcurr += sprintf(pcurr,"#R %02X\r\n",INF_REV_LEVEL);

    /* save autorun (if any) */
    for (pa = G.g_ahead; pa; pa = pa->a_next)
        if (pa->a_flags & AF_AUTORUN)
            pcurr += sprintf(pcurr,"#Z %02X %s@\r\n",pa->a_flags&AF_ISCRYS,pa->a_pappl);

    /* save environment */
    env1 = (cnxsave->cs_view == V_TEXT) ? INF_E1_VIEWTEXT : 0x00;
    env1 |= ((cnxsave->cs_sort) << 5) & INF_E1_SORTMASK;
    env1 |= (cnxsave->cs_confdel) ? INF_E1_CONFDEL : 0x00;
    env1 |= (cnxsave->cs_confcpy) ? INF_E1_CONFCPY : 0x00;
    env1 |= cnxsave->cs_dblclick & INF_E1_DCMASK;
    env2 = (cnxsave->cs_blitter) ? INF_E2_BLITTER : 0x00;
    env2 |= (cnxsave->cs_confovwr) ? 0x00 : INF_E2_ALLOWOVW;
    switch(cnxsave->cs_datefmt)
    {
    case DATEFORM_IDT:
        env2 |= INF_E2_IDTDATE;
        break;
    case DATEFORM_DMY:
        env2 |= INF_E2_DAYMONTH;
        break;
    }
    switch(cnxsave->cs_timefmt)
    {
    case TIMEFORM_IDT:
        env2 |= INF_E2_IDTTIME;
        break;
    case TIMEFORM_24H:
        env2 |= INF_E2_24HCLOCK;
        break;
    }
    mode = desk_get_videomode();
    env5 = (cnxsave->cs_sort == CS_NOSORT) ? INF_E5_NOSORT : 0;
#if CONF_WITH_DESKTOP_CONFIG
    env5 |= cnxsave->cs_appdir ? INF_E5_APPDIR : 0;
    env5 |= cnxsave->cs_fullpath ? INF_E5_ISFULL : 0;
#endif
#if CONF_WITH_SIZE_TO_FIT
    env5 |= (cnxsave->cs_sizefit) ? 0 : INF_E5_NOSIZE;
#endif
#if CONF_WITH_CACHE_CONTROL
    env5 |= (cnxsave->cs_cache) ? 0 : INF_E5_NOCACHE;
#endif
    pcurr += sprintf(pcurr,"#E %02X %02X %02X %02X %02X\r\n",
                    env1,env2,HIBYTE(mode),LOBYTE(mode),env5);

#if CONF_WITH_BACKGROUNDS
    /* save desktop/window colour/patterns */
    pcurr += sprintf(pcurr,"#Q %02X %02X %02X %02X %02X %02X\r\n",
                    G.g_patcol[0].desktop,G.g_patcol[0].window,
                    G.g_patcol[1].desktop,G.g_patcol[1].window,
                    G.g_patcol[2].desktop,G.g_patcol[2].window);
#endif
#if CONF_DESK_STANDALONE
    pcurr = wall_write(pcurr);
    if (help_known)
        pcurr += sprintf(pcurr,"#H 01\r\n");
    if (groups_known[0])
        pcurr += sprintf(pcurr,"#L %s@\r\n",groups_known);
#endif

#if CONF_WITH_DESKTOP_CONFIG
    /* save menu item shortcuts */
    *pcurr++ = '#';
    *pcurr++ = 'K';
    for (i = 0; i < NUM_SHORTCUTS; i++)
        pcurr += sprintf(pcurr," %02X", menu_shortcuts[i]);
    *pcurr++= '\r';
    *pcurr++= '\n';
#endif

    /* save windows */
    for (i = 0; i < NUM_WNODES; i++)
    {
        pws = &cnxsave->cs_wnode[i];
        ptmp = pws->pth_save;
#if CONF_DESK_STANDALONE
        if ((i >= FEW_WNODES) && ((i >= 16) || !*ptmp))
            break;                  /* the file has only so much room */
#endif
        pcurr += sprintf(pcurr,"#W %02X %02X %02X %02X %02X %02X %02X",
                        pws->hsl_save,pws->vsl_save,pws->x_save/gl_wchar,
                        pws->y_save/gl_hchar,pws->w_save/gl_wchar,
                        pws->h_save/gl_hchar,0);
        pcurr += sprintf(pcurr," %s@\r\n",(*ptmp!='@')?ptmp:"");
    }

    /*
     * reverse the ANODE list before we write it.  this ensures
     * that the generic ANODEs are written ahead of the ones
     * created for installed applications.  when we read it back
     * in, using app_alloc() to allocate the ANODEs, the
     * generic ANODEs will once again be at the end of the list.
     */
    app_revit();

    /* save ANODE list */
    for (pa = G.g_ahead; pa; pa = pa->a_next)
    {
        switch(pa->a_type)
        {
        case AT_ISDISK:
            type = 'M';
            break;
        case AT_ISFILE:
#if CONF_WITH_DESKTOP_SHORTCUTS
            if (pa->a_flags & AF_ISDESK)
                type = 'X';
            else
#endif
            {
                if (pa->a_flags & AF_WINDOW)
                    type = (pa->a_flags & AF_ISEXEC) ? 'I' : 'N';
                else if (pa->a_flags & AF_ISCRYS)
                    type = (pa->a_flags & AF_ISPARM) ? 'Y' : 'G';
                else
                    type = (pa->a_flags & AF_ISPARM) ? 'P' : 'F';
            }
            break;
        case AT_ISFOLD:
#if CONF_WITH_DESKTOP_SHORTCUTS
            if (pa->a_flags & AF_ISDESK)
                type = 'V';
            else
#endif
                type = 'D';
            break;
        case AT_ISTRSH:     /* Trash */
            type = 'T';
            break;
#if CONF_WITH_PRINTER_ICON
        case AT_ISPRNT:     /* Printer */
            type = 'O';
            break;
#endif
        default:
            type = ' ';
        }
        pcurr += sprintf(pcurr,"#%c",type);
        if (pa->a_flags & AF_ISDESK)
            pcurr += sprintf(pcurr," %02X %02X",(pa->a_xspot/G.g_icw)&0x00ff,
                            (max(0,(pa->a_yspot-G.g_desk.g_y))/G.g_ich)&0x00ff);
        pcurr += sprintf(pcurr," %02X %02X",pa->a_aicon&0x00ff,pa->a_dicon&0x00ff);
        if (pa->a_flags & AF_ISDESK)
            pcurr += sprintf(pcurr," %c",pa->a_letter?pa->a_letter:' ');
        pcurr += sprintf(pcurr," %s@ %s@",pa->a_pappl,pa->a_pdata);
        if ((pa->a_type == AT_ISFILE) && !(pa->a_flags & AF_ISDESK))
        {
#if CONF_DESK_STANDALONE
            WORD more;
#endif
            type = 0;
            if (pa->a_flags & AF_APPDIR)
                type |= INF_AT_APPDIR;
            if (pa->a_flags & AF_ISFULL)
                type |= INF_AT_ISFULL;
            if (pa->a_flags & AF_TOSLOW)
                type |= INF_AT_TOSLOW;
            else if (pa->a_flags & AF_TOSMED)
                type |= INF_AT_TOSMED;
            else if (pa->a_flags & AF_ATARI)
                type |= INF_AT_ATARI;
            pcurr += sprintf(pcurr," %X%02X %s@",type,pa->a_funkey,pa->a_pargs);
#if CONF_DESK_STANDALONE
            more = ((pa->a_flags & AF_COARSE) ? SP_COARSE : 0) | ((pa->a_flags & AF_SMALL) ? SP_WINDOW : 0)
                    | (((pa->a_flags & AF_TOSHIGH) == AF_TOSHIGH) ? SP_HIGH : 0) | (pa->a_how & SP_PLAIN);
            if (pa->a_flags & AF_SPACE)
                pcurr += sprintf(pcurr," %02X %02X %02X %s@",(pa->a_mode>>8)&0x00ff,
                                pa->a_mode&0x00ff,(pa->a_how|more)&0x00ff,pa->a_space);
            else if (more || (pa->a_group && pa->a_group[0]))
                pcurr += sprintf(pcurr," 00 00 %02X @",more);
            if (pa->a_group && pa->a_group[0])
                pcurr += sprintf(pcurr," %s@",pa->a_group);
#endif
        }
        *pcurr++ = '\r';
        *pcurr++ = '\n';
        if (pcurr-outbuf >= SIZE_SHELBUF)   /* overflow check */
        {
            for (pcurr -= 2; *pcurr != '\n'; pcurr--)
                ;
            pcurr++;        /* point after previous line */
            break;
        }
    }
    *pcurr = 0x00;

    /* reverse list back */
    app_revit();

    /* calculate size */
    len = pcurr - outbuf;

    /* save in memory */
    shel_put(outbuf, len+1);  /* also save terminating NUL */

    /* save to disk */
    if (todisk)
        save_to_disk(inf_data, len-CPDATA_LEN);

    dos_free(outbuf);
}


/*
 *  Set desktop (& window) background pattern/colour
 */
static void set_background(void)
{
#if CONF_WITH_BACKGROUNDS
    int i, n;
    OBJECT *tree;

    switch(gl_nplanes)
    {
    case 1:
        n = 0;
        break;
    case 2:
        n = 1;
        break;
    default:
        n = 2;
        break;
    }

    for (i = DROOT+1, tree = G.g_screen+i; i < WOBS_START; i++, tree++)
        tree->ob_spec = G.g_patcol[n].window | BORDER_TEXT_COLOURS;
    G.g_screen[DROOT].ob_spec = G.g_patcol[n].desktop | BORDER_TEXT_COLOURS;
#else
    G.g_screen[DROOT].ob_spec = AP_PRIVATE;
#endif
#if CONF_DESK_STANDALONE
    G.g_deskspec = G.g_screen[DROOT].ob_spec;
#ifdef __SPRINT64__
    G.g_screen[DROOT].ob_type = G_BOX;  /* not the picture any more: the tree is copied for the AES at once */
#endif
    wall_background();
#endif
}


/*
 *  Build and redraw the desktop list of objects
 */
void app_blddesk(void)
{
    WORD obid, icon;
    ANODE *pa;
    OBJECT *pob;
    SCREENINFO *si;
    ICONBLK *pic;

#if CONF_DESK_STANDALONE
    WORD docked = (gl_nplanes > 8) && has_workspaces(&icon) && (shel_write(SHW_WORKSPACE, WSO_LAUNCHER, 7, NULL, NULL) == 1);
#endif

    /* free all this window's kids and set size  */
    obj_wfree(DROOT, 0, 0, gl_width, gl_height);

    /* set background pattern/colours */
    set_background();

    /*
     * reverse the order of the ANODEs, so that the disk icons will be
     * allocated in the same sequence as they appear on the desktop.
     * this is important for 'Show info'.
     */
    app_revit();

    for(pa = G.g_ahead; pa; pa = pa->a_next)
    {
        if (pa->a_flags & AF_ISDESK)
        {
#if CONF_DESK_STANDALONE
            /* the launcher's dock has the groups: only what opens all of them stays */
            if (docked && app_isgroup(pa) && strcmp(pa->a_pdata, APPS))
                continue;
#endif
            obid = obj_ialloc(DROOT, pa->a_xspot, pa->a_yspot,
                                        G.g_wicon, G.g_hicon);
            if (!obid)      /* can't allocate item object */
            {
                KDEBUG(("app_blddesk(): can't create desktop item object\n"));
                break;
            }

            /* remember it */
            pa->a_obid = obid;

            /* choose appropriate icon */
            if ((pa->a_dicon < 0)
             || ((pa->a_type == AT_ISFILE) && (pa->a_flags & AF_ISEXEC)))
                icon = pa->a_aicon;
            else
                icon = pa->a_dicon;
#if CONF_DESK_STANDALONE
            icon = own_icon(pa, icon);
#endif

            /* build object */
            pob = &G.g_screen[obid];
            pob->ob_state = NORMAL;
            pob->ob_flags = NONE;
            si = &G.g_screeninfo[obid];
            pob->ob_type = app_icontype(icon, &si->u.icon.colour);
            si->fnptr = NULL;
            si->u.icon.index = icon;
            pic = &si->u.icon.block;
            pob->ob_spec = (LONG)pic;
            memcpy(pic, &G.g_iblist[icon], sizeof(ICONBLK));
#if CONF_DESK_STANDALONE
            own_svg(pa, icon, pic);
#endif
#if CONF_DESK_STANDALONE
            if (si->u.icon.colour)
                pic->ib_char = 0x1000;  /* the text below it is always black on white */
#endif
            pic->ib_xicon = ((G.g_wicon - pic->ib_wicon) / 2);
            /* the label position varies */
            if ((pa->a_type == AT_ISFILE) || (pa->a_type == AT_ISFOLD))
                pic->ib_ptext = pa->a_pdata;
            else
                pic->ib_ptext = pa->a_pappl;
            pic->ib_char |= pa->a_letter;
        }
    }

    app_revit();    /* back to normal ... */

    do_wredraw(DESKWH, &G.g_desk);
}


/*
 *  Find ANODE by object id
 */
ANODE *app_afind_by_id(WORD obid)
{
    ANODE *pa;

    if (obid < WOBS_START)      /* validate obid */
        return NULL;

    for (pa = G.g_ahead; pa; pa = pa->a_next)
    {
        if (pa->a_obid == obid)
            return pa;
    }

    return NULL;
}


/*
 *  Find ANODE by name & type
 *
 *  Note: ANODEs with a flag bit matching the 'ignore' parameter are
 *  ignored during the search.
 *
 *  Returns match type in *pisapp:
 *      TRUE if name matches application name
 *      FALSE if name matches data name
 */
ANODE *app_afind_by_name(WORD atype, WORD ignore, char *pspec, char *pname, BOOL *pisapp)
{
    ANODE *pa;
    WORD match;
    char pathname[LEN_DPATH];

    strcpy(pathname,pspec);                 /* build full pathname */
    strcpy(filename_start(pathname),pname);

    for (pa = G.g_ahead; pa; pa = pa->a_next)
    {
        if (pa->a_flags & ignore)
            continue;
        if (pa->a_type == atype)
        {
            if (name_match(pa->a_pdata, pname))
            {
                *pisapp = FALSE;
                return pa;
            }
            if ((pa->a_pappl[0] == '*') || (pa->a_pappl[0] == '?'))
                match = name_match(pa->a_pappl, pname);
            else match = !strcmp(pa->a_pappl, pathname);
            if (match)
            {
                *pisapp = TRUE;
                return pa;
            }
        }
    }

    return NULL;
}


#if CONF_WITH_VIEWER_SUPPORT
ANODE *app_afind_viewer(void)
{
    ANODE *pa;

    for (pa = G.g_ahead; pa; pa = pa->a_next)
        if (pa->a_flags & AF_VIEWER)
            break;

    return pa;
}
#endif


#if CONF_WITH_READ_INF
/*
 *  Implements "Read .INF file" function
 *
 *  Returns TRUE iff file was successfully read into shell buffer
 */
BOOL app_read_inf(void)
{
    LONG rc;
    WORD button;
    BOOL ret = FALSE;
    char *p, *buf;
    char path[LEN_DPATH], fname[LEN_ZFNAME];

    /* prompt for filename */
    in_root(path, INF_FILE_WILD+2);
    strcpy(fname, INF_FILE_NAME+3);     /* excluding "X:\" */
    p = desktop_str_addr(STRDINF);
    rc = fsel_exinput(path, fname, &button, p);
    if ((rc == 0) || (button == 0))
        return FALSE;
    strcpy(filename_start(path), fname);

    /* allocate temporary buffer */
    buf = dos_alloc_anyram(SIZE_SHELBUF);
    if (!buf)
    {
        malloc_fail_alert();
        return FALSE;
    }

    /* load in file & validate contents */
    p = buf + CPDATA_LEN;
    rc = dos_load_file(path, SIZE_SHELBUF-CPDATA_LEN-1, p);
    if (rc > 0L)
    {
        if ((*p == '#')     /* must start with #R or #E */
         && ((*(p+1) == 'R') || (*(p+1) == 'E')))
            ;
        else rc = 0L;
        p[rc] = '\0';
    }

    if (rc > 0L)            /* still OK: merge contents into shell buffer */
    {
        shel_get(buf, CPDATA_LEN);
        shel_put(buf, CPDATA_LEN+rc+1); /* also save terminating nul */
        ret = TRUE;
    }
    else if (rc == EFILNF)  /* issue alert for file not found */
    {
        fun_alert_merge(1, STFILENF, fname);
    }
    else                    /* issue alert for invalid inf file */
    {
        fun_alert(1, STINVINF);
    }

    dos_free(buf);

    return ret;
}
#endif


#if CONF_DESK_STANDALONE
#define INST_MAGIC  0x494e5354L     /* INST */

void app_describe(INSTALLED *i, const ANODE *pa, const char *olddata)
{
    bzero(i, sizeof(INSTALLED));
    i->i_flags = pa->a_flags;
    i->i_funkey = pa->a_funkey;
    i->i_mode = pa->a_mode;
    i->i_how = pa->a_how;
    strlcpy(i->i_appl, pa->a_pappl, sizeof(i->i_appl));
    strlcpy(i->i_olddata, olddata, sizeof(i->i_olddata));
    strlcpy(i->i_data, pa->a_pdata, sizeof(i->i_data));
    strlcpy(i->i_args, pa->a_pargs, sizeof(i->i_args));
    if (pa->a_flags & AF_SPACE)
        strlcpy(i->i_space, pa->a_space, sizeof(i->i_space));
    if (pa->a_group)
        strlcpy(i->i_group, pa->a_group, sizeof(i->i_group));
}


/* is it one of those that the user has installed? */
static BOOL inst_one(ANODE *pa)
{
    return (pa->a_type == AT_ISFILE) && !(pa->a_flags & (AF_ISDESK|AF_WINDOW)) && is_installed(pa);
}


#ifdef __SPRINT64__
/* its words: as another program has them, or back */
static void inst_turn(INSTBLOCK *b, WORD n)
{
    WORD i;

    TURN(&b->from, 6);
    for (i = 0; i < n; i++)
        TURN(&b->app[i].i_remove, 10);
}
#else
#define inst_turn(b, n)
#endif

BOOL app_share(WORD to, const INSTALLED *one)
{
    INSTBLOCK *b;
    ANODE *pa;
    WORD msg[8], n = 1;

    if (!one)
        for (pa = G.g_ahead; pa; pa = pa->a_next)
            if (inst_one(pa))
                n++;
    b = dos_alloc_anyram(sizeof(INSTBLOCK) + n * (LONG)sizeof(INSTALLED));
    if (!b)
        return FALSE;
    b->magic = BE32(INST_MAGIC);
    b->from = gl_apid;
    b->all = !one;
    b->count = 0;
    if (one)
        memcpy(&b->app[b->count++], one, sizeof(INSTALLED));
    else
        for (pa = G.g_ahead; pa; pa = pa->a_next)
            if (inst_one(pa))
                app_describe(&b->app[b->count++], pa, pa->a_pdata);

    inst_turn(b, b->count);
    bzero(msg, sizeof(msg));
    msg[0] = MS_INSTALLED;
    msg[1] = gl_apid;
    msg[3] = HIWORD(ADDRESS(b));
    msg[4] = LOWORD(ADDRESS(b));
    if (appl_write(to, sizeof(msg), msg))
        return TRUE;
    dos_free(b);

    return FALSE;
}


static ANODE *inst_find(const char *appl, const char *data)
{
    ANODE *pa;

    for (pa = G.g_ahead; pa; pa = pa->a_next)
        if (inst_one(pa) && (strcmp(pa->a_pappl, appl) == 0) && (strcmp(pa->a_pdata, data) == 0))
            break;

    return pa;
}


/* (the room for texts does not come back: only if it is another one) */
static void inst_text(const char *text, char **pp)
{
    if (!*pp || strcmp(*pp, text))
        scan_str((char *)text, pp);
}


BOOL app_shared(const INSTBLOCK *b)
{
    const INSTALLED *i;
    ANODE *pa, *next, *q;
    WORD n;

    if (b->magic != BE32(INST_MAGIC))
        return FALSE;
#ifdef __SPRINT64__
    {
        static INSTBLOCK *own;              /* not in the memory of the other one */
        WORD k = BE16(b->count);
        LONG size = sizeof(INSTBLOCK) + k * (LONG)sizeof(INSTALLED);

        if (own)
            dos_free(own);
        own = dos_alloc_anyram(size);
        if (!own)
            return FALSE;
        memcpy(own, b, size - sizeof(INSTALLED));
        inst_turn(own, k);
        b = own;
    }
#endif

    if (b->all)                         /* those that EMUDESK.INF still has */
    {
        for (pa = G.g_ahead; pa; pa = next)
        {
            next = pa->a_next;
            if (!inst_one(pa))
                continue;
            for (n = 0; n < b->count; n++)
                if (!strcmp(pa->a_pappl, b->app[n].i_appl) && !strcmp(pa->a_pdata, b->app[n].i_data))
                    break;
            if (n == b->count)
                app_free(pa);
        }
    }

    /* the first one in the list counts: they keep their order */
    for (n = b->count - 1; n >= 0; n--)
    {
        i = &b->app[n];
        pa = inst_find(i->i_appl, i->i_olddata);
        if (i->i_remove)
        {
            if (pa)
                app_free(pa);
            continue;
        }
        if (!pa)
        {
            pa = app_alloc();
            if (!pa)
                break;
            pa->a_pappl = pa->a_pdata = pa->a_pargs = pa->a_space = pa->a_group = NULL;
        }
        for (q = G.g_ahead; q; q = q->a_next)
        {
            if (q == pa)
                continue;
            if (i->i_funkey && (q->a_funkey == i->i_funkey))
                q->a_funkey = 0;
            if (i->i_flags & AF_AUTORUN)
                q->a_flags &= ~AF_AUTORUN;
        }
        pa->a_flags = i->i_flags;
        pa->a_funkey = i->i_funkey;
        pa->a_letter = '\0';
        pa->a_type = AT_ISFILE;
        pa->a_obid = NIL;
        pa->a_mode = i->i_mode;
        pa->a_how = i->i_how;
        inst_text(i->i_appl, &pa->a_pappl);
        inst_text(i->i_data, &pa->a_pdata);
        inst_text(i->i_args, &pa->a_pargs);
        if (i->i_flags & AF_SPACE)
            inst_text(i->i_space, &pa->a_space);
        inst_text(i->i_group, &pa->a_group);
        pa->a_aicon = IG_APPL;
        pa->a_dicon = IG_DOCU;
        pa->a_xspot = pa->a_yspot = 0;
    }
    if (groups_add())
        app_blddesk();

    return TRUE;
}
#endif
