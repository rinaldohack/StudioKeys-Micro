/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* The vendored InfeKt engine reads the Virus TI single-dump layout that plugin/StudioKEYS/ImportBay.h
 * documents (page A 0-127, page B 128-255, PB = sy_int.h:30). The indices below are that external
 * spec, quoted, not the engine's own enum (which lives in synth.c and is not includable): the test
 * proves each by its effect on the render. A byte ImportBay maps that the engine does not read is
 * reported, never faked as a pass. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "synth.h"
#include "init_patch.h"

/* ImportBay.h:41-57 — page A of the TI single dump */
enum {
    TI_PORTA = 5, TI_O1_SHAPE = 17, TI_O2_DETUNE = 26, TI_BALANCE = 33, TI_NOISE = 37,
    TI_CUTOFF = 40, TI_RES = 42, TI_SAT = 49, TI_ATK = 59, TI_DEC = 60, TI_SUS = 61,
    TI_REL = 63, TI_VOL = 91, TI_KEYMODE = 94
};
#define TI_PAGE_B 128u
#define B100 (TI_PAGE_B + 100u)   /* page B 100: the distortion type the saturation curve belongs to */

static sy_synth S;                /* ~150 KB: never on the stack */

typedef struct { double e, hi, e_tail, zcr_win, spread, env_hi, env_lo; } met_t;

/* patch: the 256-byte patch (a copy; INIT_PATCH is never touched). keys/keys2: notes, keys2 struck
 * at second_at. off_at: the note-off (-1 none). zf/zt: the block window for zcr_win.
 * hi: the energy of the sample difference (a cheap high band). spread: the std of the per-block RMS
 * (beating between detuned oscillators). */
static void measure(const uint8_t *patch, const uint8_t *keys, int nk, int off_at,
                    const uint8_t *keys2, int nk2, int second_at, int blocks, int zf, int zt, met_t *m)
{
    float l[SY_BLOCK], r[SY_BLOCK];
    double prev = -1, sq = 0;
    int i, b, k, nb = 0;
    sy_init(&S, 44100.f);
    sy_load_patch(&S, patch);
    for (k = 0; k < nk; k++) sy_midi(&S, 0x90, keys[k], 100);
    memset(m, 0, sizeof *m);
    for (b = 0; b < blocks; b++) {
        double be = 0, bhi = 0, brms;
        int zc = 0;
        if (second_at >= 0 && b == second_at)
            for (k = 0; k < nk2; k++) sy_midi(&S, 0x90, keys2[k], 100);
        if (off_at >= 0 && b == off_at)
            for (k = 0; k < nk; k++) sy_midi(&S, 0x80, keys[k], 0);
        sy_render(&S, l, r, 0, 0);
        for (i = 0; i < SY_BLOCK; i++) {
            be += (double)l[i] * l[i];
            if (i) {
                double d = (double)l[i] - l[i - 1];
                bhi += d * d;
                if ((l[i - 1] < 0.f) != (l[i] < 0.f)) zc++;
            }
        }
        brms = sqrt(be / SY_BLOCK);
        m->e += be;
        m->hi += bhi;
        if (off_at >= 0 && b >= off_at) m->e_tail += be;
        if (b >= zf && b < zt) {
            m->zcr_win += zc;
            if (b == zf) { m->env_hi = m->env_lo = brms; }   /* the window's first block sets both */
            else {
                if (brms > m->env_hi) m->env_hi = brms;
                if (brms < m->env_lo) m->env_lo = brms;
            }
        }
        if (prev >= 0) { sq += (brms - prev) * (brms - prev); nb++; }
        prev = brms;
    }
    if (nb > 1) m->spread = sqrt(sq / (nb - 1));
}

static int voices_of(const uint8_t *patch, const uint8_t *keys, int nk, int blocks)
{
    int k;
    sy_init(&S, 44100.f);
    sy_load_patch(&S, patch);
    for (k = 0; k < nk; k++) sy_midi(&S, 0x90, keys[k], 100);
    for (k = 0; k < blocks; k++) { float l[SY_BLOCK], r[SY_BLOCK]; sy_render(&S, l, r, 0, 0); }
    return sy_voices_active(&S);
}

static int fails;

static void check(int ok, const char *what, const char *detail)
{
    printf("%s  %-44s %s\n", ok ? "PASS" : "FAIL", what, detail ? detail : "");
    if (!ok) fails++;
}

static void set_byte(uint8_t *p, unsigned i, uint8_t v) { p[i] = v; }

int main(void)
{
    uint8_t p[256], q[256];
    const uint8_t one = 60, two[2] = {60, 64};
    met_t a, c;
    char d[160];
    int ok, disc[256], ndisc = 0, b;
    unsigned i;

    if (SY_BLOCK != 128) { printf("FAIL  block %d, the firmware renders 128\n", SY_BLOCK); return 1; }
    if (INIT_PATCH_N != 1) { printf("FAIL  no init patch\n"); return 1; }

    /* A40 cutoff: the high band opens */
    memcpy(p, INIT_PATCH, 256); set_byte(p, TI_CUTOFF, 10);
    memcpy(q, INIT_PATCH, 256); set_byte(q, TI_CUTOFF, 120);
    measure(p, &one, 1, -1, 0, 0, -1, 20, 0, 0, &a);
    measure(q, &one, 1, -1, 0, 0, -1, 20, 0, 0, &c);
    ok = c.hi > a.hi * 1.5 && a.e > 0;
    snprintf(d, sizeof d, "hi 10:%.3g  120:%.3g  x%.2f", a.hi, c.hi, a.hi > 0 ? c.hi / a.hi : 0);
    check(ok, "A40 cutoff opens the high band", d);

    /* A91 patch volume */
    memcpy(p, INIT_PATCH, 256); set_byte(p, TI_VOL, 32);
    memcpy(q, INIT_PATCH, 256); set_byte(q, TI_VOL, 127);
    measure(p, &one, 1, -1, 0, 0, -1, 20, 0, 0, &a);
    measure(q, &one, 1, -1, 0, 0, -1, 20, 0, 0, &c);
    ok = c.e > a.e * 1.2 && a.e > 0;
    snprintf(d, sizeof d, "rms 32:%.3g  127:%.3g  x%.2f", sqrt(a.e / (20.0 * 128)), sqrt(c.e / (20.0 * 128)),
             a.e > 0 ? sqrt(c.e / a.e) : 0);
    check(ok, "A91 patch volume raises the level", d);

    /* A63 release: the tail after the note-off */
    memcpy(p, INIT_PATCH, 256); set_byte(p, TI_REL, 10);
    memcpy(q, INIT_PATCH, 256); set_byte(q, TI_REL, 127);
    measure(p, &one, 1, 10, 0, 0, -1, 50, 0, 0, &a);
    measure(q, &one, 1, 10, 0, 0, -1, 50, 0, 0, &c);
    ok = c.e_tail > a.e_tail * 1.5 && a.e_tail > 0;
    snprintf(d, sizeof d, "tail 10:%.3g  127:%.3g  x%.2f", a.e_tail, c.e_tail, a.e_tail > 0 ? c.e_tail / a.e_tail : 0);
    check(ok, "A63 release lengthens the tail", d);

    /* A94 key mode: poly 2 voices, mono 1 */
    memcpy(p, INIT_PATCH, 256); set_byte(p, TI_KEYMODE, 0);
    memcpy(q, INIT_PATCH, 256); set_byte(q, TI_KEYMODE, 1);
    {
        int vp = voices_of(p, two, 2, 8), vm = voices_of(q, two, 2, 8);
        snprintf(d, sizeof d, "voices poly:%d mono:%d", vp, vm);
        check(vp == 2 && vm == 1, "A94 key mode: poly 2, mono 1", d);
    }

    /* A37 noise: the high band rises */
    memcpy(p, INIT_PATCH, 256); set_byte(p, TI_NOISE, 0);
    memcpy(q, INIT_PATCH, 256); set_byte(q, TI_NOISE, 127);
    measure(p, &one, 1, -1, 0, 0, -1, 20, 0, 0, &a);
    measure(q, &one, 1, -1, 0, 0, -1, 20, 0, 0, &c);
    ok = c.hi > a.hi * 1.2;
    snprintf(d, sizeof d, "hi 0:%.3g  127:%.3g  x%.2f", a.hi, c.hi, a.hi > 0 ? c.hi / a.hi : 0);
    check(ok, "A37 noise adds high band", d);

    /* A26 osc2 detune. INIT has OSC_BAL (33) = 0 and the engine skips osc 2 at balance 0 (synth.c
     * o2 = p[OSC_BAL] > 0 || p[RING_VOL] > 0): centre the balance so both oscillators sound.
     * Two claims. Map: the engine reads the byte, shown at sample level (the energy of two equal
     * oscillators is ~constant under beating, so totals would hide it). Direction: envelope contrast
     * over 160 blocks, against detune 0 — the measured neutral. The curve saturates near 32-48
     * (probe: contrast 1.37 at 0, 2.49 at 32, 2.60 at 127), so a saturated-vs-saturated pair
     * (64 vs 127) measures noise; 0 vs 127 measures 1.90 and the bar below keeps margin. */
    memcpy(p, INIT_PATCH, 256); set_byte(p, TI_O2_DETUNE, 0); set_byte(p, 33, 64);
    memcpy(q, INIT_PATCH, 256); set_byte(q, TI_O2_DETUNE, 127); set_byte(q, 33, 64);
    {
        static float ref[160 * SY_BLOCK];
        float l[SY_BLOCK], r[SY_BLOCK];
        int b2, i2;
        double md = 0;
        sy_init(&S, 44100.f); sy_load_patch(&S, p); sy_midi(&S, 0x90, 60, 100);
        for (b2 = 0; b2 < 160; b2++) { sy_render(&S, l, r, 0, 0); memcpy(ref + b2 * SY_BLOCK, l, sizeof l); }
        sy_init(&S, 44100.f); sy_load_patch(&S, q); sy_midi(&S, 0x90, 60, 100);
        for (b2 = 0; b2 < 160; b2++) {
            sy_render(&S, l, r, 0, 0);
            for (i2 = 0; i2 < SY_BLOCK; i2++) {
                double dd = fabs((double)l[i2] - ref[b2 * SY_BLOCK + i2]);
                if (dd > md) md = dd;
            }
        }
        snprintf(d, sizeof d, "max sample diff %.3g", md);
        check(md > 1e-4, "A26 osc2 detune is read (render moves)", d);
    }
    measure(p, &one, 1, -1, 0, 0, -1, 160, 16, 160, &a);
    measure(q, &one, 1, -1, 0, 0, -1, 160, 16, 160, &c);
    {
        double ka = a.env_lo > 0 ? a.env_hi / a.env_lo : 0, kc = c.env_lo > 0 ? c.env_hi / c.env_lo : 0;
        snprintf(d, sizeof d, "env contrast 0:%.3f  127:%.3f  x%.2f", ka, kc, ka > 0 ? kc / ka : 0);
        check(ka > 0 && kc > ka * 1.5, "A26 osc2 detune beats", d);
    }

    /* A17 osc1 shape: the spectrum changes (non-directional: the shape order is not a promise) */
    memcpy(p, INIT_PATCH, 256); set_byte(p, TI_O1_SHAPE, 16);
    memcpy(q, INIT_PATCH, 256); set_byte(q, TI_O1_SHAPE, 110);
    measure(p, &one, 1, -1, 0, 0, -1, 20, 0, 0, &a);
    measure(q, &one, 1, -1, 0, 0, -1, 20, 0, 0, &c);
    ok = a.hi > 0 && fabs(c.hi / a.hi - 1.0) > 0.05;
    snprintf(d, sizeof d, "hi 16:%.3g  110:%.3g  ratio %.3f", a.hi, c.hi, a.hi > 0 ? c.hi / a.hi : 0);
    check(ok, "A17 osc1 shape changes the spectrum", d);

    /* A49 saturation: only with a distortion type (B100), tested as the pair */
    memcpy(p, INIT_PATCH, 256); set_byte(p, B100, 3); set_byte(p, TI_SAT, 0);
    memcpy(q, INIT_PATCH, 256); set_byte(q, B100, 3); set_byte(q, TI_SAT, 6);
    measure(p, &one, 1, -1, 0, 0, -1, 20, 0, 0, &a);
    measure(q, &one, 1, -1, 0, 0, -1, 20, 0, 0, &c);
    ok = a.hi > 0 && fabs(c.hi / a.hi - 1.0) > 0.05;
    snprintf(d, sizeof d, "hi curve 0:%.3g  6:%.3g  ratio %.3f", a.hi, c.hi, a.hi > 0 ? c.hi / a.hi : 0);
    check(ok, "A49 saturation curve changes the tone (B100 set)", d);

    /* A5 portamento: the second note arrives from the first (lower) pitch */
    memcpy(p, INIT_PATCH, 256); set_byte(p, TI_PORTA, 0);
    memcpy(q, INIT_PATCH, 256); set_byte(q, TI_PORTA, 127);
    {
        const uint8_t hi = 72;
        measure(p, &one, 1, -1, &hi, 1, 6, 20, 8, 14, &a);
        measure(q, &one, 1, -1, &hi, 1, 6, 20, 8, 14, &c);
        ok = a.zcr_win > 0 && c.zcr_win < a.zcr_win * 0.85;
        snprintf(d, sizeof d, "zcr off:%.0f  porta:%.0f  x%.2f", a.zcr_win, c.zcr_win,
                 a.zcr_win > 0 ? c.zcr_win / a.zcr_win : 0);
        check(ok, "A5 portamento glides to the second note", d);
    }

    /* Discovery: the only byte that turns two held notes from 2 voices into 1 is the key mode */
    for (i = 0; i < 256u; i++) {
        if (i == TI_KEYMODE) continue;
        memcpy(p, INIT_PATCH, 256); set_byte(p, i, 1);
        if (voices_of(p, two, 2, 6) == 1) disc[ndisc++] = (int)i;
    }
    snprintf(d, sizeof d, "unexpected: %d", ndisc);
    for (b = 0; b < ndisc && b < 8; b++)
        snprintf(d + strlen(d), sizeof d - strlen(d), " %d", disc[b]);
    check(ndisc == 0, "no byte but 94 makes two notes one voice", d);

    printf("\nlayout-only (ImportBay maps, engine does not read): B112-121 patch name\n");
    printf(fails ? "\nFAILED (%d)\n" : "\nPASS\n", fails);
    return fails ? 1 : 0;
}
