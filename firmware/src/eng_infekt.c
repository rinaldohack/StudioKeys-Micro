/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* INFECT: the ANALOG engine as the vendored InfeKt VA engine (vendor/infekt/engine, GPL-3.0,
 * upstream commit in vendor/infekt/UPSTREAM.txt). Included by engines.c after eng_analog.c, whose
 * static tables (ANALOG_PRESETS, N_ANALOG_WAVE) it reuses; only SKM_INFECT=1 puts it in ENGINES[0].
 *
 * The engine owns its polyphony: a track gets one firmware part voice (poly 1) that drains the
 * engine's 128-frame block in the 32-frame chunks the mixer renders, while sy_midi sees the notes
 * and sy_shed fades engine voices under the budget.
 *
 * Three limits the code lives with rather than hides:
 *  - the parameter surface is the 8-knob window + amp/filter ADSR (P_E0..P_E7, ATK/DEC/SUS/REL,
 *    P_E8..P_E11) plus preset/track FENV/KEY_MODE/PORTA mapped onto the InfeKt 256-byte patch; the
 *    rest of the patch is reached through the patch (preset/editor);
 *  - the audio is folded to mono (L + R): the part voice renders through the mono path, so the
 *    engine's own stereo image does not survive; the firmware still pans the part;
 *  - the engine's 2-block event latency applies to notes and parameter writes alike (SY_EVQ).
 * SKM_INFECT stays 0 on device until XIP flash budget permits (Gate D, docs/INFECT_ANALOG_PLAN.md). */
#include "../../vendor/infekt/engine/synth.h"
#include "../../vendor/infekt/init_patch.h"   /* INIT_PATCH: a patch with sound in it, not 256 zeros
                                             * (volume A91 and the osc levels are 0 in zeros: silence) */

#define VA_NPARAM 16u
#define VA_NXPARAM 3u
#define VA_HELD 16u

/* Patch byte indices used by the ANALOG -> InfeKt mapping (vendor/infekt/engine/synth.c:67-86). */
enum {
    VA_PORTA = 5,
    VA_O1_SHAPE = 17, VA_O1_PW = 18, VA_O1_WAVE = 19,
    VA_O2_SHAPE = 22, VA_O2_PW = 23, VA_O2_WAVE = 24, VA_O2_DET = 26, VA_O2_SYNC = 28,
    VA_OSC_BAL = 33, VA_SUB_VOL = 34, VA_OSC_VOL = 36, VA_NOISE_VOL = 37, VA_RING_VOL = 38,
    VA_CUT1 = 40, VA_RESO1 = 42, VA_FENV1 = 44, VA_FKF1 = 46, VA_SAT_TYPE = 49, VA_F1_MODE = 51,
    VA_FE_A = 54, VA_FE_D = 55, VA_FE_S = 56, VA_FE_R = 58,
    VA_AE_A = 59, VA_AE_D = 60, VA_AE_S = 61, VA_AE_R = 63,
    VA_KEY_MODE = 94, VA_UNISON = 97, VA_UNI_DET = 98, VA_UNI_SPREAD = 99
};

#if defined(SKM_ON_DEVICE)
#define VA_POOL __attribute__((section(".pool")))
#else
#define VA_POOL
#endif

static sy_synth va_s[NPART] VA_POOL;
static uint8_t va_patch[NPART][256];
static uint8_t va_started[NPART];
static float va_l[NPART][SY_BLOCK], va_r[NPART][SY_BLOCK];
static uint32_t va_ph[NPART];              /* frames left in the rendered block (0: render one) */
static int16_t va_seen[NPART][VA_NPARAM];
static int16_t va_seen_x[NPART][VA_NXPARAM];
static uint8_t va_held[NPART][VA_HELD];
static uint8_t va_nheld[NPART];

static sy_synth *va_of(track_t *t) { return &va_s[(uint32_t)(t - trk)]; }

/* Direct single-byte targets for non-wave params (wave/dtn/mix/nois/drv go through va_apply_wave). */
static const uint8_t va_map[VA_NPARAM] = {
    VA_O1_SHAPE, VA_O2_DET, VA_OSC_BAL, VA_NOISE_VOL,
    VA_CUT1, VA_RESO1, VA_SAT_TYPE, VA_FKF1,
    VA_AE_A, VA_AE_D, VA_AE_S, VA_AE_R,    /* ATK DEC SUS REL */
    VA_FE_A, VA_FE_D, VA_FE_S, VA_FE_R     /* E8..E11: FILTER ENV attack, decay, sustain, release */
};

static const uint8_t va_xmap[VA_NXPARAM] = { VA_FENV1, VA_KEY_MODE, VA_PORTA };

static int16_t va_clamp127(int32_t v)
{
    return (int16_t)(v < 0 ? 0 : v > 127 ? 127 : v);
}

static int16_t va_value(const track_t *t, uint32_t k)
{
    /* k 0..7 P_E0..P_E7; 8..11 the amp ADSR; 12..15 the engine's FATK/FDEC/FSUS/FREL (P_E8..P_E11,
     * not P_ED_FLT..: those are the envelope-to-target amounts, another thing entirely) */
    const int32_t v = k < 8u ? t->p[P_E0 + k] : k < 12u ? t->p[P_ATK + (k - 8u)] : t->p[P_E8 + (k - 12u)];
    return va_clamp127(v);
}

static int16_t va_xvalue(const track_t *t, uint32_t k)
{
    /* Extra preset/track params: 0 = filter env depth (FENV1), 1 = key mode (mono/legato), 2 = glide */
    if (k == 0u) return va_clamp127(t->p[P_ED_FLT]);
    if (k == 1u) return (t->p[P_VOICE] == V_MONO || t->p[P_VOICE] == V_LEGATO) ? 1 : 0;
    return va_clamp127(t->p[P_GLIDE]);
}

/* Emit a patch byte write only when the value actually changes (keeps SY_EVQ bounded). */
static void va_put(sy_synth *s, uint8_t *patch, uint8_t idx, int16_t val)
{
    const uint8_t b = (uint8_t)va_clamp127(val);
    if (patch[idx] == b)
        return;
    patch[idx] = b;
    sy_set_param_queued(s, idx, b);
}

/* Map ANALOG WAVE (0..8: SAW/SQR/TRI/SIN/PWM/SUP/SYNC/RING/HYPE) plus DTN/MIX/NOIS/DRV onto
 * InfeKt's classic Virus B/C patch bytes so SAW is a saw (O1_SHAPE=64), not a sine (0), DRV drives
 * SAT_TYPE=1 + OSC_VOL 65..127 (instead of disabling SAT_TYPE above 14), and SUP/SYNC/RING/HYPE
 * activate UNISON+UNI_DET, O2_SYNC, RING_VOL (A38), SUB_VOL (A34), and F1_MODE (A51). */
static void va_apply_wave(sy_synth *s, uint8_t *patch, int16_t wave, int16_t det, int16_t mix,
                          int16_t nois, int16_t drv)
{
    int16_t o1_shape = 64, o2_shape = 64, o1_wave = 0, o2_wave = 0;
    int16_t o1_pw = 0, o2_pw = 0, o2_sync = 0, o2_det = det;
    int16_t bal = mix, sub = 0, nvol = nois, ring = 0;
    int16_t unison = 0, uni_det = 0, uni_spread = 0;
    int16_t f1_mode = 0, sat_type = 0, osc_vol = 64;

    switch (wave) {
    case 0: /* SAW */
        o1_shape = 64; o2_shape = 64;
        break;
    case 1: /* SQR */
        o1_shape = 127; o2_shape = 127;
        break;
    case 2: /* TRI (O1_WAVE=1 is triangle in sy_voice.c wave_at) */
        o1_wave = 1; o2_wave = 1; o1_shape = 0; o2_shape = 0;
        break;
    case 3: /* SIN */
        o1_shape = 0; o2_shape = 0;
        break;
    case 4: /* PWM: pulse wave with offset duty (0.5 + pw/254) */
        o1_shape = 127; o2_shape = 127; o1_pw = 32; o2_pw = 96;
        break;
    case 5: /* SUP: 7-voice unison saw stack; NOIS knob = sub; DRV knob = filter mode */
        o1_shape = 64; o2_shape = 64;
        unison = 6; uni_det = det; uni_spread = 0;
        bal = 0; o2_det = 0; sub = nois; nvol = 0;
        break;
    case 6: /* SYNC: hard-synced osc2 saw; DRV knob = filter mode */
        o1_shape = 64; o2_shape = 64; o2_sync = 1;
        break;
    case 7: /* RING: two sines, MIX blends ring mod (A38 RING_VOL); DRV knob = filter mode */
        o1_shape = 0; o2_shape = 0; bal = 0; ring = mix;
        break;
    case 8: /* HYPE: wider 7-voice unison saw stack; NOIS knob = sub; DRV knob = filter mode */
        o1_shape = 64; o2_shape = 64;
        unison = 6; uni_det = va_clamp127((det * 3) / 2); uni_spread = 0;
        bal = 0; o2_det = 0; sub = nois; nvol = 0;
        break;
    default:
        break;
    }

    if (wave >= 5) {
        /* eng_analog.c mode knob: 0..31 LP, 32..63 LP24 (InfeKt ladder 7), 64..95 BP (2), 96..127 HP (1) */
        f1_mode = drv < 32 ? 0 : drv < 64 ? 7 : drv < 96 ? 2 : 1;
        sat_type = 0;
        osc_vol = 64;
    } else if (drv > 0) {
        /* InfeKt saturation: SAT_TYPE 1..14 selects curve; OSC_VOL 64..127 supplies drive. */
        f1_mode = 0;
        sat_type = 1;
        osc_vol = (int16_t)(64 + (drv * 63 + 63) / 127);
    }

    va_put(s, patch, VA_O1_WAVE, o1_wave);
    va_put(s, patch, VA_O2_WAVE, o2_wave);
    va_put(s, patch, VA_O1_SHAPE, o1_shape);
    va_put(s, patch, VA_O2_SHAPE, o2_shape);
    va_put(s, patch, VA_O1_PW, o1_pw);
    va_put(s, patch, VA_O2_PW, o2_pw);
    va_put(s, patch, VA_O2_SYNC, o2_sync);
    va_put(s, patch, VA_O2_DET, o2_det);
    va_put(s, patch, VA_OSC_BAL, bal);
    va_put(s, patch, VA_SUB_VOL, sub);
    va_put(s, patch, VA_NOISE_VOL, nvol);
    va_put(s, patch, VA_RING_VOL, ring);
    va_put(s, patch, VA_UNISON, unison);
    va_put(s, patch, VA_UNI_DET, uni_det);
    va_put(s, patch, VA_UNI_SPREAD, uni_spread);
    va_put(s, patch, VA_F1_MODE, f1_mode);
    va_put(s, patch, VA_SAT_TYPE, sat_type);
    va_put(s, patch, VA_OSC_VOL, osc_vol);
}

/* Apply all 16 window params + 3 preset params from track t onto (s, patch) (used by tests/va_fw_test.c). */
static void va_apply_all(sy_synth *s, uint8_t *patch, const track_t *t)
{
    uint32_t k;
    va_apply_wave(s, patch, va_value(t, 0), va_value(t, 1), va_value(t, 2), va_value(t, 3), va_value(t, 6));
    for (k = 0; k < VA_NPARAM; k++) {
        if (k == 0u || k == 1u || k == 2u || k == 3u || k == 6u)
            continue;
        va_put(s, patch, va_map[k], va_value(t, k));
    }
    for (k = 0; k < VA_NXPARAM; k++)
        va_put(s, patch, va_xmap[k], va_xvalue(t, k));
}

/* lazy start of a track's instance */
static sy_synth *va_get(track_t *t)
{
    const uint32_t i = (uint32_t)(t - trk);
    sy_synth *s = &va_s[i];
    uint32_t k;
    if (!va_started[i]) {
        sy_init(s, 44100.f);
        memcpy(va_patch[i], INIT_PATCH, sizeof va_patch[i]);
        sy_load_patch(s, va_patch[i]);
        for (k = 0; k < VA_NPARAM; k++)
            va_seen[i][k] = -1;
        for (k = 0; k < VA_NXPARAM; k++)
            va_seen_x[i][k] = -1;
        va_started[i] = 1;
    }
    return s;
}

/* a moved firmware param -> its patch byte(s), through the event queue (applied at a block start) */
static void infekt_params(track_t *t)
{
    const uint32_t i = (uint32_t)(t - trk);
    sy_synth *s = va_get(t);
    uint32_t k;
    int wave_dirty = 0;
    for (k = 0; k < VA_NPARAM; k++) {
        const int16_t v = va_value(t, k);
        if (v == va_seen[i][k])
            continue;
        va_seen[i][k] = v;
        if (k == 0u || k == 1u || k == 2u || k == 3u || k == 6u)
            wave_dirty = 1;
        else
            va_put(s, va_patch[i], va_map[k], v);
    }
    if (wave_dirty)
        va_apply_wave(s, va_patch[i], va_seen[i][0], va_seen[i][1], va_seen[i][2], va_seen[i][3], va_seen[i][6]);
    for (k = 0; k < VA_NXPARAM; k++) {
        const int16_t v = va_xvalue(t, k);
        if (v == va_seen_x[i][k])
            continue;
        va_seen_x[i][k] = v;
        va_put(s, va_patch[i], va_xmap[k], v);
    }
}

static void infekt_note_on(track_t *t, voice_t *v)
{
    const uint32_t i = (uint32_t)(t - trk);
    sy_synth *s = va_get(t);
    uint32_t k;
    sy_midi(s, 0x90, v->note, v->vel);
    for (k = 0; k < va_nheld[i]; k++)
        if (va_held[i][k] == v->note)
            return;
    if (va_nheld[i] < VA_HELD)
        va_held[i][va_nheld[i]++] = v->note;
}

static void infekt_note_off(track_t *t, uint32_t note)
{
    const uint32_t i = (uint32_t)(t - trk);
    uint32_t k = 0, j;
    sy_midi(&va_s[i], 0x80, (uint8_t) note, 0);
    for (j = 0; j < va_nheld[i]; j++)
        if (va_held[i][j] != note)
            va_held[i][k++] = va_held[i][j];
    va_nheld[i] = (uint8_t) k;
}

static void infekt_panic(track_t *t)
{
    sy_all_off(va_of(t));
    va_nheld[t - trk] = 0;
}

static void infekt_shed1(track_t *t) { sy_shed(va_of(t), 1, 1); }

/* once per 32-frame chunk, before the part's voices: render a 128-frame block when due */
static void infekt_block(track_t *t)
{
    const uint32_t i = (uint32_t)(t - trk);
    sy_synth *s = va_get(t);
    infekt_params(t);
    if (va_ph[i] < CTL) {
        sy_render(s, va_l[i], va_r[i], 0, 0);
        va_ph[i] = SY_BLOCK;
    }
}

/* the part voice drains the block into the mixer's Q15 (mono fold) */
static void infekt_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const uint32_t i = (uint32_t)(t - trk), o = SY_BLOCK - va_ph[i];
    uint32_t k;
    (void) v;
    (void) m;
    for (k = 0; k < n && va_ph[i]; k++, va_ph[i]--) {
        int32_t x = (int32_t)((va_l[i][o + k] + va_r[i][o + k]) * 16384.f);
        out[k] += x < -32768 ? -32768 : x > 32767 ? 32767 : x;
    }
}

static int infekt_done(track_t *t, voice_t *v)
{
    (void) v;
    return va_nheld[t - trk] == 0 && sy_voices_active(va_of(t)) <= 0;
}

/* the whole 256-byte patch of a track (the desk's load / read-back): sync va_seen/va_seen_x to the
 * current firmware window so the next infekt_block() preserves all 256 bytes until a knob moves */
static void infekt_patch_load(track_t *t, const uint8_t *patch)
{
    const uint32_t i = (uint32_t)(t - trk);
    uint32_t k;
    sy_synth *s = va_get(t);
    memcpy(va_patch[i], patch, 256);
    sy_load_patch(s, va_patch[i]);
    for (k = 0; k < VA_NPARAM; k++)
        va_seen[i][k] = va_value(t, k);
    for (k = 0; k < VA_NXPARAM; k++)
        va_seen_x[i][k] = va_xvalue(t, k);
}

static int infekt_patch_get(track_t *t, uint8_t *patch)
{
    if (!t || !patch)
        return 0;
    va_get(t);                         /* an unstarted instance holds zeros: a silent patch */
    memcpy(patch, va_patch[(uint32_t)(t - trk)], 256);
    return 1;
}

static uint16_t infekt_cost_of(const track_t *t)
{
    (void) t;
    return 526;                        /* one engine block ~ a supersaw voice; re-measured by target_budget */
}

static const engine_t ENG_INFECT = {
    .name = "ANALOG",
    .page_title = {"OSC", "FLT"},
    .edit = {
        {"WAVE", F_ENUM, 0, 8, 0, N_ANALOG_WAVE, 0},
        {"DTN", F_INT, 0, 127, 64, 0, 0},
        {"MIX", F_INT, 0, 127, 64, 0, 0},
        {"NOIS", F_INT, 0, 127, 0, 0, 0},
        {"CUT", F_CUTOFF, 0, 127, 127, 0, 0},
        {"RES", F_INT, 0, 127, 0, 0, 0},
        {"DRV", F_INT, 0, 127, 0, 0, 0},
        {"KTR", F_INT, 0, 127, 64, 0, 0},
        {"FATK", F_PCT, 0, 127, 0, 0, 0},
        {"FDEC", F_PCT, 0, 127, 46, 0, 0},
        {"FSUS", F_PCT, 0, 127, 0, 0, 0},
        {"FREL", F_PCT, 0, 127, 127, 0, 0},
    },
    .presets = ANALOG_PRESETS,
    .npresets = (uint8_t) NELEM(ANALOG_PRESETS),
    .poly = 1,                         /* one firmware part voice: the engine owns the polyphony */
    .knob = {P_E4, P_E5, P_ATK, P_REL},
    .note_on = infekt_note_on,
    .render = infekt_render,
    .block = infekt_block,
    .ownenv = 1,
    .done = infekt_done,
    .cost = 526,
    .cost_of = infekt_cost_of,
    .note_off = infekt_note_off,
    .shed1 = infekt_shed1,
    .panic = infekt_panic,
};
