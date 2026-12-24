/*
 * fseltest.c - the file selector with long names: says that it takes them,
 * and writes what comes back to C:\FSEL.TXT, until Cancel is clicked.
 * With SHORT in FSELTEST.ARG it does not say so, to see 8.3 names.
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */
#include <stdio.h>
#include <string.h>
#include <osbind.h>

static short contrl[5], global[15], intin[16], intout[16];
static void *addrin[4], *addrout[2];

static short aes(short op, short nin, short nout, short nain)
{
    static void *pb[6] = { contrl, global, intin, intout, addrin, addrout };
    register long d0 __asm__("d0") = 200;
    register void *d1 __asm__("d1") = pb;

    contrl[0] = op;
    contrl[1] = nin;
    contrl[2] = nout;
    contrl[3] = nain;
    contrl[4] = 0;
    __asm__ volatile ("trap #2" : "+r"(d0), "+r"(d1) : : "d2", "a0", "a1", "a2", "cc", "memory");

    return intout[0];
}


int main(void)
{
    static char path[256] = "E:\\*.*", name[256], word[16], file[512];
    FILE *f, *g;
    char *p;
    short ret, button;

    aes(10, 0, 1, 0);                       /* appl_init() */
    intin[0] = 0;
    aes(78, 1, 1, 1);                       /* graf_mouse(ARROW) */

    f = fopen("C:\\FSELTEST.ARG", "r");
    if (f)
    {
        fgets(word, sizeof(word), f);
        fclose(f);
    }
    /*
     * only AES 4 and up: TOS 1.04 and 2.06 take the 9 for "start this
     * program", and try to when we end
     */
    if ((global[0] >= 0x0400) && strncmp(word, "SHORT", 5))
    {
        intin[0] = 9;                       /* shel_write(): what we understand */
        intin[1] = 0x100;                   /* long names in the file selector */
        intin[2] = 0;
        addrin[0] = addrin[1] = NULL;
        aes(121, 3, 1, 2);
    }

    if (!(Drvmap() & (1L << 4)))            /* no E: */
        path[0] = 'C';

    f = fopen("C:\\FSEL.TXT", "w");
    do
    {
        addrin[0] = path;
        addrin[1] = name;
        addrin[2] = "Pick a file, or Cancel to end";
        ret = aes(91, 0, 2, 3);             /* fsel_exinput() */
        button = intout[1];
        strcpy(file, path);
        p = strrchr(file, '\\');
        strcpy(p ? p + 1 : file, name);
        g = fopen(file, "r");
        fprintf(f, "%d %d [%s] [%s] %s\r\n", ret, button, path, name, g ? "opened" : "no such file");
        if (g)
            fclose(g);
        fflush(f);
    } while (ret && button);
    fclose(f);
    aes(19, 0, 1, 0);

    return 0;
}
