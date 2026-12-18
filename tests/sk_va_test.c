/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* host/sk_va.c: the engine wrapper the desk and the host builds use. The wrapper must add nothing:
 * its render is compared bit for bit with a direct sy_synth render of the same patch and MIDI. Also
 * the patch round trip, a byte set while playing, and two parts not hearing each other. */
#include <stdio.h>
#include <string.h>
#include "sk_va.h"
#include "synth.h"
#include "init_patch.h"

static sy_synth ref;

int main(void)
{
    float al[SK_VA_BLOCK], ar[SK_VA_BLOCK], bl[SK_VA_BLOCK], br[SK_VA_BLOCK];
    uint8_t p[256];
    int i, b, fail = 0, moved = 0;

    sk_va_init(44100.f);
    sk_va_patch(0, INIT_PATCH);
    sk_va_patch(1, INIT_PATCH);
    if (!sk_va_get_patch(0, p) || memcmp(p, INIT_PATCH, 256) != 0) {
        printf("FAIL: the patch does not round-trip\n");
        fail = 1;
    }

    /* the reference: the engine directly, the same patch and messages */
    memset(&ref, 0, sizeof ref);
    sy_init(&ref, 44100.f);
    sy_load_patch(&ref, INIT_PATCH);
    sk_va_midi(0, 0x90, 60, 100);
    sy_midi(&ref, 0x90, 60, 100);
    for (b = 0; b < 20; b++) {
        sk_va_render(0, al, ar);
        sy_render(&ref, bl, br, 0, 0);
        if (memcmp(al, bl, sizeof al) != 0 || memcmp(ar, br, sizeof ar) != 0) {
            printf("FAIL: block %d differs from a direct render\n", b);
            fail = 1;
            break;
        }
    }
    if (sk_va_voices(0) <= 0) { printf("FAIL: no voice after a note on\n"); fail = 1; }

    /* part 1 got no note: silent, and part 0's note did not leak into it */
    sk_va_render(1, bl, br);
    for (i = 0; i < SK_VA_BLOCK; i++) if (bl[i] != 0.f) { fail = 1; printf("FAIL: part 1 is not silent\n"); break; }

    /* a byte set while the note runs reaches the render. sy_set_param_queued has the engine's
     * event latency (SY_EVQ, 2 blocks), so: two fresh parts with the same history, one byte set
     * at block 8, compared at the same time points from block 12 on; then the read-back. */
    {
        float xl[SK_VA_BLOCK], xr[SK_VA_BLOCK], yl[SK_VA_BLOCK], yr[SK_VA_BLOCK];
        int diff = 0;
        sk_va_patch(2, INIT_PATCH);
        sk_va_patch(3, INIT_PATCH);
        sk_va_midi(2, 0x90, 60, 100);
        sk_va_midi(3, 0x90, 60, 100);
        for (b = 0; b < 24; b++) {
            if (b == 8) sk_va_set_byte(3, 40, 10);    /* cutoff down, part 3 only */
            sk_va_render(2, xl, xr);
            sk_va_render(3, yl, yr);
            if (b >= 12 && (memcmp(xl, yl, sizeof xl) != 0 || memcmp(xr, yr, sizeof xr) != 0)) diff = 1;
        }
        if (!diff) { printf("FAIL: a cutoff change did not reach the render\n"); fail = 1; }
        else moved = 1;
        sk_va_get_patch(3, p);
        if (p[40] != 10) { printf("FAIL: the byte did not read back (%d)\n", p[40]); fail = 1; }
        sk_va_get_patch(2, p);
        if (p[40] != INIT_PATCH[40]) { printf("FAIL: part 2's byte changed too (%d)\n", p[40]); fail = 1; }
    }

    printf("wrapper bit-identical to a direct render, patch round-trip, parts isolated, byte %s\n",
           moved ? "set while playing" : "NOT set");
    printf(fail ? "FAILED\n" : "PASS\n");
    return fail;
}
