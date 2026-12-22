/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* The vendored InfeKt engine renders (vendor/infekt/engine). Gates the Stage-0 claim "engine plays a
 * known patch": INIT patch, a note on/off, a block of stereo float. Fails on silence, NaN/inf, a DC
 * offset, or a second run that differs (the engine must be deterministic). Not a golden render yet:
 * the audio is not compared against the reference (no reference exists without the unit), only the
 * physical sanity of the output is checked. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "synth.h"
#include "init_patch.h"

static sy_synth A, B;

static double run_once(sy_synth *s, double *dc, int *nan, double *peak)
{
    float l[SY_BLOCK], r[SY_BLOCK];
    double e = 0, sum = 0;
    int i, blk;
    sy_init(s, 44100.f);
    sy_load_patch(s, INIT_PATCH);
    sy_midi(s, 0x90, 60, 100);
    for (blk = 0; blk < 40; blk++) {          /* ~92 ms: the attack and part of the body */
        if (blk == 30) sy_midi(s, 0x80, 60, 0);
        sy_render(s, l, r, 0, 0);
        for (i = 0; i < SY_BLOCK; i++) {
            double x = l[i], y = r[i];
            if (!isfinite(x) || !isfinite(y)) { *nan = 1; continue; }
            if (fabs(x) > *peak) *peak = fabs(x);
            if (fabs(y) > *peak) *peak = fabs(y);
            e += x * x + y * y;
            sum += x + y;
        }
    }
    *dc = sum / (40.0 * SY_BLOCK * 2.0);
    return e;
}

/* zero crossings of a note's steady part (the attack skipped): its pitch */
static int crossings(int note)
{
    float l[SY_BLOCK], r[SY_BLOCK];
    float prev = 0;
    int i, blk, zc = 0;
    sy_init(&A, 44100.f);
    sy_load_patch(&A, INIT_PATCH);
    sy_midi(&A, 0x90, (uint8_t)note, 100);
    for (blk = 0; blk < 40; blk++) {
        sy_render(&A, l, r, 0, 0);
        if (blk < 20) { prev = l[SY_BLOCK - 1]; continue; }
        for (i = 0; i < SY_BLOCK; i++) { zc += (l[i] >= 0) != (prev >= 0); prev = l[i]; }
    }
    return zc;
}

int main(void)
{
    double dc1 = 0, dc2 = 0, peak = 0, e1, e2;
    int nan1 = 0, nan2 = 0, fail = 0;

    if (SY_BLOCK != 128) { printf("FAIL: block %d, the firmware renders 128\n", SY_BLOCK); fail = 1; }
    if (!INIT_PATCH_N) { printf("FAIL: no init patch\n"); fail = 1; }

    e1 = run_once(&A, &dc1, &nan1, &peak);
    e2 = run_once(&B, &dc2, &nan2, &peak);

    printf("energy %.6f  dc %.6f  peak %.4f  nan %d  det %.9f\n", e1, dc1, peak, nan1, fabs(e1 - e2));
    if (nan1 || nan2) { printf("FAIL: non-finite sample\n"); fail = 1; }
    if (e1 < 1e-6) { printf("FAIL: silence\n"); fail = 1; }
    if (e1 > 40.0 * SY_BLOCK * 2.0 * 4.0) { printf("FAIL: energy above full scale\n"); fail = 1; }
    if (fabs(dc1) > 0.05) { printf("FAIL: DC offset %.4f\n", dc1); fail = 1; }
    if (fabs(e1 - e2) > e1 * 1e-6) { printf("FAIL: not deterministic\n"); fail = 1; }
    if (peak < 0.01) { printf("FAIL: peak %.4f, inaudible\n", peak); fail = 1; }
    if (peak > 1.5) { printf("FAIL: peak %.4f beyond the clip range\n", peak); fail = 1; }
    /* the pitch: an octave up crosses zero about twice as often (the tuning itself, not just sound) */
    {
        const int a = crossings(60), b = crossings(72);
        const double ratio = a ? (double)b / a : 0;
        printf("crossings: note 60 %d, note 72 %d, ratio %.3f\n", a, b, ratio);
        if (!(ratio > 1.7 && ratio < 2.3)) { printf("FAIL: an octave is not 2x (%d -> %d)\n", a, b); fail = 1; }
    }

    /* SHED (the overload guard): never takes more than asked or held, and the engine keeps
     * rendering after it (it fades released and quiet voices first; with no eligible voice, 0) */
    {
        float l[SY_BLOCK], r[SY_BLOCK];
        int blk, i, taken, held, heard = 0;
        sy_init(&A, 44100.f);
        sy_load_patch(&A, INIT_PATCH);
        for (blk = 0; blk < 3; blk++) sy_midi(&A, 0x90, (uint8_t)(60 + blk * 4), 100);
        for (blk = 0; blk < 4; blk++) sy_render(&A, l, r, 0, 0);
        held = sy_voices_active(&A);
        taken = sy_shed(&A, 2, 1);
        printf("shed: %d held, %d taken\n", held, taken);
        if (!(taken >= 0 && taken <= 2 && taken <= held)) { printf("FAIL: shed took %d of 2 asked, %d held\n", taken, 2, held); fail = 1; }
        for (blk = 0; blk < 6; blk++) sy_render(&A, l, r, 0, 0);
        sy_render(&A, l, r, 0, 0);
        for (i = 0; i < SY_BLOCK; i++) heard |= l[i] != 0.f;
        if (!heard) { printf("FAIL: silent after the shed\n"); fail = 1; }
    }
    /* the integer output path (sy_render_i24: what a firmware's 24-bit output uses): the int32
     * frame is the float render clipped and scaled. Same state both ways (a copy), same block */
    {
        int32_t lr[2 * SY_BLOCK];
        float l[SY_BLOCK], r[SY_BLOCK];
        const float g = 8388608.f;
        int i, ok = 1, loud = 0, blk;
        sy_init(&A, 44100.f);
        sy_load_patch(&A, INIT_PATCH);
        sy_midi(&A, 0x90, 60, 100);
        for (blk = 0; blk < 3; blk++) sy_render(&A, l, r, 0, 0);   /* settle past the attack */
        B = A;                                                    /* the same state */
        sy_render(&B, l, r, 0, 0);
        sy_render_i24(&A, lr, g);
        for (i = 0; i < SY_BLOCK; i++) {
            const float cl = l[i] < -1.f ? -1.f : l[i] > 1.f ? 1.f : l[i];
            const float cr = r[i] < -1.f ? -1.f : r[i] > 1.f ? 1.f : r[i];
            if (lr[2 * i] != (int32_t)(cl * g) || lr[2 * i + 1] != (int32_t)(cr * g)) ok = 0;
            loud |= lr[2 * i] != 0;
        }
        printf("i24: %s\n", ok && loud ? "matches the float render" : ok ? "SILENT" : "MISMATCH");
        if (!ok || !loud) fail = 1;
    }
    /* the integer interface (no float in the caller): sy_init_hz and sy_render_s16 give the same
     * frames as the float path - L | R << 16, int16 each - from the same state */
    {
        uint32_t fr[SY_BLOCK];
        float l[SY_BLOCK], r[SY_BLOCK];
        int i, blk, ok = 1, loud = 0;
        sy_init_hz(&A, 44100u);
        sy_load_patch(&A, INIT_PATCH);
        sy_midi(&A, 0x90, 60, 100);
        for (blk = 0; blk < 3; blk++) sy_render(&A, l, r, 0, 0);
        B = A;
        sy_render(&B, l, r, 0, 0);
        sy_render_s16(&A, fr, 0);
        for (i = 0; i < SY_BLOCK; i++) {
            const float cl = l[i] < -1.f ? -1.f : l[i] > 1.f ? 1.f : l[i];
            const float cr = r[i] < -1.f ? -1.f : r[i] > 1.f ? 1.f : r[i];
            const int16_t wl = (int16_t)(cl * 32767.f), wr = (int16_t)(cr * 32767.f);   /* full scale is 32767 */
            const int32_t got = (int32_t) fr[i];
            if ((int16_t)(got & 0xFFFF) != wl || (int16_t)(got >> 16) != wr) ok = 0;
            loud |= got != 0;
        }
        printf("s16: %s\n", ok && loud ? "matches the float render" : ok ? "SILENT" : "MISMATCH");
        if (!ok || !loud) fail = 1;
    }
    /* sy_note_voices: the voices a note takes (the patch's unison count, the governor's floor), and
     * a note-on really starts that many */
    {
        uint8_t u[256];
        int n, started;
        float l[SY_BLOCK], r[SY_BLOCK];
        int blk;
        sy_init(&A, 44100.f);
        memcpy(u, INIT_PATCH, sizeof u);
        u[97] = 2;                                   /* UNISON = 2: three voices a note */
        sy_load_patch(&A, u);
        n = sy_note_voices(&A);
        sy_midi(&A, 0x90, 60, 100);
        for (blk = 0; blk < 4; blk++) sy_render(&A, l, r, 0, 0);
        started = sy_voices_active(&A);
        printf("note voices: asked %d, started %d\n", n, started);
        if (!(n == 3 && started == 3)) { printf("FAIL: note voices (%d asked, %d started)\n", n, started); fail = 1; }
    }
    printf(fail ? "FAILED\n" : "PASS\n");
    return fail;
}
