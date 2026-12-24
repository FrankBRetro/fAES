/*
 * cicon.c - shows colour icons (CICON.RSC, made by mkcicon.py), to compare
 * the AES with TOS 4's: plain, selected, with data of their own for
 * 'selected' and with a coloured background, on white and on green.
 * Any key ends it.
 *
 * Copyright (C) 2026 The EmuTOS development team
 *
 * Authors:
 *  FCB   Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */
typedef struct
{
    short ob_next, ob_head, ob_tail;
    unsigned short ob_type, ob_flags, ob_state;
    long ob_spec;
    short ob_x, ob_y, ob_width, ob_height;
} OBJECT;

static short contrl[5], global[15], intin[16], intout[16];
static void *addrin[4], *addrout[2];

static short aes(short op, short nin, short nout, short nain, short naout)
{
    static void *pb[6] = { contrl, global, intin, intout, addrin, addrout };
    register long d0 __asm__("d0") = 200;
    register void *d1 __asm__("d1") = pb;

    contrl[0] = op;
    contrl[1] = nin;
    contrl[2] = nout;
    contrl[3] = nain;
    contrl[4] = naout;
    __asm__ volatile ("trap #2" : "+r"(d0), "+r"(d1) : : "d2", "a0", "a1", "a2", "cc", "memory");

    return intout[0];
}


static void place(OBJECT *o, short x, short y, short w, short h)
{
    o->ob_x = x;
    o->ob_y = y;
    o->ob_width = w;
    o->ob_height = h;
}


int main(void)
{
    OBJECT *t;
    short i;

    aes(10, 0, 1, 0, 0);                    /* appl_init() */
    intin[0] = 0;
    aes(78, 1, 1, 1, 0);                    /* graf_mouse(ARROW) */
    addrin[0] = "CICON.RSC";
    if (!aes(110, 0, 1, 1, 0))              /* rsrc_load() */
    {
        intin[0] = 1;
        addrin[0] = "[1][CICON.RSC not found.][ OK ]";
        aes(52, 1, 1, 1, 0);
        aes(19, 0, 1, 0, 0);
        return 1;
    }
    intin[0] = intin[1] = 0;
    aes(112, 2, 1, 0, 1);                   /* rsrc_gaddr() */
    t = addrout[0];

    place(t, 0, 20, 320, 200);
    for (i = 0; i < 2; i++)
        place(t + 1 + i, 0, i * 100, 320, 100);
    for (i = 0; i < 16; i++)
        place(t + 3 + i, 4 + (i & 3) * 78, 2 + ((i >> 2) & 1) * 48, 72, 44);

    intin[0] = 1;
    aes(107, 1, 1, 0, 0);                   /* wind_update(BEG_UPDATE) */
    intin[0] = 0;
    intin[1] = 8;
    intin[2] = intin[3] = 0;
    intin[4] = 640;
    intin[5] = 480;
    addrin[0] = t;
    aes(42, 6, 1, 1, 0);                    /* objc_draw() */
    aes(20, 0, 1, 0, 0);                 /* evnt_keybd() */
    intin[0] = 0;
    aes(107, 1, 1, 0, 0);
    aes(111, 0, 1, 0, 0);                   /* rsrc_free() */
    aes(19, 0, 1, 0, 0);

    return 0;
}
