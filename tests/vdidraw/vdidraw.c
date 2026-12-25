/*
 * vdidraw.c - draws the same things every time, to compare two VDIs
 *
 * Copyright (C) 2026 Francis C Bullen
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 *
 * Fills the screen with one kind of drawing after another, in all writing
 * modes, and stops after the one with the number in VDIDRAW.ARG (1 to 5).  Take
 * pictures and compare.
 */
#include <gem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>

static short vh, W, H;
static unsigned long seed;

static short rnd(short n)
{
    seed = seed * 1103515245UL + 12345;
    return (short)((seed >> 16) & 0x7fff) % n;
}

static void start(void)
{
    short c[4];

    seed = 4711;
    c[0] = c[1] = 0;
    c[2] = W - 1;
    c[3] = H - 1;
    vs_clip(vh, 1, c);
    vswr_mode(vh, 1);
    vsf_interior(vh, 1);
    vsf_color(vh, 0);
    vsf_perimeter(vh, 0);
    v_bar(vh, c);
}

static void attributes(void)
{
    vswr_mode(vh, 1 + rnd(4));
    vsf_interior(vh, rnd(4));
    vsf_style(vh, 1 + rnd(12));
    vsf_color(vh, rnd(16));
    vsf_perimeter(vh, rnd(2));
    vsl_type(vh, 1 + rnd(6));
    vsl_color(vh, rnd(16));
}

static void points(short *p, short n)
{
    while (n-- > 0)
    {
        *p++ = rnd(W + 40) - 20;
        *p++ = rnd(H + 40) - 20;
    }
}

static void clip(void)
{
    short c[4], t;

    c[0] = rnd(W);
    c[1] = rnd(H);
    c[2] = rnd(W);
    c[3] = rnd(H);
    if (c[0] > c[2]) { t = c[0]; c[0] = c[2]; c[2] = t; }
    if (c[1] > c[3]) { t = c[1]; c[1] = c[3]; c[3] = t; }
    if (rnd(3) == 0)
    {
        c[0] = c[1] = 0;
        c[2] = W - 1;
        c[3] = H - 1;
    }
    vs_clip(vh, 1, c);
}

/* VDIDRAW.ARG may have the number of the drawing to stop at */
static short stop_at, number;

static void done(void)
{
    if (++number == stop_at || !stop_at)
        for (;;)
            evnt_timer(1000);
}

int main(void)
{
    short in[11], out[57], p[20], i, d, n;
    static char s[] = "The quick brown Fox 0123 {|}";
    MFDB scr, mem, mono;
    long size;

    appl_init();
    {
        FILE *f = fopen("C:\\APPS\\VDIDRAW.ARG", "r");

        stop_at = f ? fgetc(f) - '0' : 1;
        if (f)
            fclose(f);
    }
    for (i = 0; i < 10; i++)
        in[i] = 1;
    in[10] = 2;
    vh = graf_handle(&d, &d, &d, &d);
    v_opnvwk(in, &vh, out);
    W = out[0] + 1;
    H = out[1] + 1;
    graf_mouse(M_OFF, NULL);
    wind_update(BEG_UPDATE);

    /* 1: lines */
    start();
    for (i = 0; i < 600; i++)
    {
        if (i % 40 == 0)
            clip();
        attributes();
        vsl_width(vh, i % 10 ? 1 : 1 + 2 * rnd(5));
        n = 2 + rnd(4);
        points(p, n);
        if (i % 7 == 0) p[2] = p[0];
        if (i % 11 == 0) p[3] = p[1];
        v_pline(vh, n, p);
    }
    done();

    /* 2: filled shapes */
    start();
    for (i = 0; i < 400; i++)
    {
        if (i % 20 == 0)
            clip();
        attributes();
        points(p, 6);
        switch (i & 7)
        {
        case 0: case 1: v_bar(vh, p); break;
        case 2: v_fillarea(vh, 6, p); break;
        case 3: v_ellipse(vh, p[0], p[1], rnd(100), rnd(80)); break;
        case 4: v_circle(vh, p[0], p[1], rnd(90)); break;
        case 5: v_rfbox(vh, p); break;
        case 6: v_pieslice(vh, p[0], p[1], rnd(90), rnd(3600), rnd(3600)); break;
        case 7: vr_recfl(vh, p); break;
        }
    }
    done();

    /* 3: text */
    start();
    for (i = 0; i < 500; i++)
    {
        if (i % 25 == 0)
            clip();
        vswr_mode(vh, 1 + rnd(4));
        vst_color(vh, rnd(16));
        vst_effects(vh, i % 3 ? 0 : rnd(32));
        vst_rotation(vh, i % 5 ? 0 : 900 * rnd(4));
        vst_height(vh, i % 4 ? 13 : 4 + rnd(24), &d, &d, &d, &d);
        points(p, 1);
        if (i & 1) p[0] &= ~7;
        v_gtext(vh, p[0], p[1], s + rnd(20));
    }
    vst_effects(vh, 0);
    vst_rotation(vh, 0);
    vst_height(vh, 13, &d, &d, &d, &d);
    done();

    /* 4: bitmaps, on what is there */
    memset(&scr, 0, sizeof(scr));
    vq_extnd(vh, 1, out);
    size = 200L / 8 * 120 * out[4];
    mem.fd_addr = malloc(208L / 8 * 120 * out[4]);
    mem.fd_w = 208;
    mem.fd_h = 120;
    mem.fd_wdwidth = 13;
    mem.fd_stand = 0;
    mem.fd_nplanes = out[4];
    mem.fd_r1 = mem.fd_r2 = mem.fd_r3 = 0;
    mono = mem;
    mono.fd_nplanes = 1;
    mono.fd_addr = malloc(208L / 8 * 120);
    for (size = 0; size < 208L / 8 * 120; size++)
        ((char *)mono.fd_addr)[size] = rnd(256);
    for (i = 0; i < 200; i++)
    {
        short c[2], w = 1 + rnd(180), h = 1 + rnd(100);

        if (i % 10 == 0)
            clip();
        p[0] = rnd(208 - w); p[1] = rnd(120 - h);
        p[2] = p[0] + w; p[3] = p[1] + h;
        p[4] = rnd(W); p[5] = rnd(H);
        if (i % 3)
        {
            p[4] = rnd(W - w - 1); p[5] = rnd(H - h - 1);
        }
        p[6] = p[4] + w; p[7] = p[5] + h;
        switch (i & 3)
        {
        case 0:                             /* screen to memory, and back */
            p[4] = p[0]; p[5] = p[1]; p[6] = p[2]; p[7] = p[3];
            p[0] = rnd(W - 208); p[1] = rnd(H - 120);
            p[2] = p[0] + w; p[3] = p[1] + h;
            vro_cpyfm(vh, 3, p, &scr, &mem);
            break;
        case 1:
            vro_cpyfm(vh, rnd(16), p, &mem, &scr);
            break;
        case 2:
            c[0] = rnd(16); c[1] = rnd(16);
            vrt_cpyfm(vh, 1 + rnd(4), p, &mono, &scr, c);
            break;
        case 3:                             /* over itself */
            p[0] = rnd(W - w - 1); p[1] = rnd(H - h - 1);
            p[4] = p[0] + rnd(9) - 4; p[5] = p[1] + rnd(9) - 4;
            if (p[4] < 0) p[4] = 0;
            if (p[5] < 0) p[5] = 0;
            p[2] = p[0] + w; p[3] = p[1] + h;
            p[6] = p[4] + w; p[7] = p[5] + h;
            vro_cpyfm(vh, rnd(2) ? 3 : rnd(16), p, &scr, &scr);
            break;
        }
    }
    done();

    /* 5: contour fills, and single pixels shown as lines */
    start();
    for (i = 0; i < 60; i++)
    {
        vsl_type(vh, 1); vsl_width(vh, 1); vsl_color(vh, 1);
        points(p, 3);
        v_pline(vh, 3, p);
    }
    for (i = 0; i < 40; i++)
    {
        attributes();
        vswr_mode(vh, 1);
        points(p, 1);
        if (p[0] < 0 || p[1] < 0 || p[0] >= W || p[1] >= H) continue;
        v_contourfill(vh, p[0], p[1], i & 1 ? -1 : 1);
        v_get_pixel(vh, p[0], p[1], &n, &d);
        p[2] = p[0]; p[3] = p[1];
        vsl_color(vh, (n + d) & 15);
        p[2] = (p[2] + (d & 63)) % W;
        v_pline(vh, 2, p);
    }
    done();

    wind_update(END_UPDATE);
    graf_mouse(M_ON, NULL);
    form_dial(FMD_FINISH, 0, 0, 0, 0, 0, 0, W, H);
    v_clsvwk(vh);
    appl_exit();
    return 0;
}
