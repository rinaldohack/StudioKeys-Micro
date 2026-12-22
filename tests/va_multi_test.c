/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* The vendored InfeKt engine's two-part path (SY_M_*): a note in LAYER reaches both parts, in
 * SINGLE only part A, and the render stays finite and bounded either way. The single engine's
 * counterpart is tests/va_engine_test.c. Host-only: the device keeps SKM_INFECT 0. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "synth.h"
#include "init_patch.h"

static sy_synth A, B;
static sy_shared_t SH;
static sy_multi_t M;
static float chA[1024 * 2], chB[1024 * 2];

static int render(int blocks, float* peak)
{
    float l[SY_BLOCK], r[SY_BLOCK];
    int blk, i, finite = 1;
    for (blk = 0; blk < blocks; blk++) {
        sy_multi_render(&M, l, r, 0, 0);
        for (i = 0; i < SY_BLOCK; i++) {
            finite &= isfinite(l[i]) && isfinite(r[i]);
            if (fabsf(l[i]) > *peak) *peak = fabsf(l[i]);
            if (fabsf(r[i]) > *peak) *peak = fabsf(r[i]);
        }
    }
    return finite;
}

int main(void)
{
    float peak = 0;
    int finite, fail = 0, heldA, heldB;
    memset(&A, 0, sizeof A);
    memset(&B, 0, sizeof B);
    memset(&SH, 0, sizeof SH);
    memset(&M, 0, sizeof M);
    sy_multi_init(&M, &A, &B, &SH, (float (*)[2048]) chA, (float (*)[2048]) chB, 0, 44100.f);
    sy_load_patch(&A, INIT_PATCH);
    sy_load_patch(&B, INIT_PATCH);

    /* SINGLE: part A alone */
    M.mode = SY_M_SINGLE;
    sy_multi_midi(&M, 0x90, 60, 100);
    finite = render(8, &peak);
    heldA = sy_voices_active(&A);
    heldB = sy_voices_active(&B);
    printf("single: A %d voices, B %d, peak %.4f\n", heldA, heldB, peak);
    if (!(heldA > 0 && heldB == 0)) { printf("FAIL: SINGLE is not part A alone\n"); fail = 1; }
    sy_multi_midi(&M, 0x80, 60, 0);
    render(4, &peak);

    /* LAYER: both parts on every key */
    M.mode = SY_M_LAYER;
    M.max_voices = SY_MAX_VOICES;
    peak = 0;
    sy_multi_midi(&M, 0x90, 64, 100);
    finite = render(8, &peak);
    heldA = sy_voices_active(&A);
    heldB = sy_voices_active(&B);
    printf("layer:  A %d voices, B %d, peak %.4f\n", heldA, heldB, peak);
    if (!(heldA > 0 && heldB > 0)) { printf("FAIL: LAYER did not reach both parts\n"); fail = 1; }
    sy_multi_midi(&M, 0x80, 64, 0);
    render(4, &peak);

    /* SPLIT: B below the split key, A from it up */
    M.mode = SY_M_SPLIT;
    M.split = 60;
    M.max_voices = SY_MAX_VOICES;
    sy_multi_midi(&M, 0x90, 50, 100);
    render(6, &peak);
    heldA = sy_voices_active(&A);
    heldB = sy_voices_active(&B);
    printf("split below: A %d, B %d\n", heldA, heldB);
    if (!(heldB > 0 && heldA == 0)) { printf("FAIL: a key below the split did not go to B alone\n"); fail = 1; }
    sy_multi_midi(&M, 0x80, 50, 0);
    render(40, &peak);                          /* let B's release finish */
    sy_multi_midi(&M, 0x90, 70, 100);
    render(6, &peak);
    heldA = sy_voices_active(&A);
    heldB = sy_voices_active(&B);
    printf("split above: A %d, B %d\n", heldA, heldB);
    if (!(heldA > 0 && heldB == 0)) { printf("FAIL: a key at or above the split did not go to A alone\n"); fail = 1; }
    sy_multi_midi(&M, 0x80, 70, 0);
    render(4, &peak);

    /* CHANNELS: part B's channel goes to B alone */
    M.mode = SY_M_CHANNELS;
    M.ch_b = 3;
    sy_multi_midi(&M, 0x93, 62, 100);
    render(6, &peak);
    heldA = sy_voices_active(&A);
    heldB = sy_voices_active(&B);
    printf("channels:  A %d, B %d (on B's channel)\n", heldA, heldB);
    if (!(heldB > 0 && heldA == 0)) { printf("FAIL: B's channel did not go to B alone\n"); fail = 1; }
    sy_multi_midi(&M, 0x83, 62, 0);
    render(4, &peak);

    if (!finite || peak > 4.f) { printf("FAIL: not finite or too loud (peak %.4f)\n", peak); fail = 1; }
    printf(fail ? "FAILED\n" : "PASS\n");
    return fail;
}
