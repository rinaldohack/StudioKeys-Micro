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
 *  - the parameter surface is the 8-knob window + ADSR (P_E0..P_E7, ATK/DEC/SUS/REL) mapped onto
 *    12 patch bytes; the rest of the 256-byte patch is reached through the patch (preset/editor);
 *  - the audio is folded to mono (L + R): the part voice renders through the mono path, so the
 *    engine's own stereo image does not survive; the firmware still pans the part;
 *  - the engine's 2-block event latency applies to notes and parameter writes alike (SY_EVQ).
 * A device arena does not fit yet (Gate D, docs/INFECT_ANALOG_PLAN.md): SKM_INFECT stays 0 there
 * until the memory decision lands. */
#include "../../vendor/infekt/engine/synth.h"
#include "../../vendor/infekt/init_patch.h"   /* INIT_PATCH: a patch with sound in it, not 256 zeros
                                             * (volume A91 and the osc levels are 0 in zeros: silence) */

#define VA_NPARAM 16u
#define VA_HELD 16u

static sy_synth va_s[NPART];
static uint8_t va_patch[NPART][256];
static uint8_t va_started[NPART];
static float va_l[NPART][SY_BLOCK], va_r[NPART][SY_BLOCK];
static uint32_t va_ph[NPART];              /* frames left in the rendered block (0: render one) */
static int16_t va_seen[NPART][VA_NPARAM];
static uint8_t va_held[NPART][VA_HELD];
static uint8_t va_nheld[NPART];

static sy_synth *va_of(track_t *t) { return &va_s[(uint32_t)(t - trk)]; }

/* the 12 firmware values -> patch bytes (ImportBay.h's map) */
static const uint8_t va_map[VA_NPARAM] = {
    17, 26, 33, 37, 40, 42, 49, 46,   /* P_E0..E7: shape, detune, balance, noise, cutoff, reso, sat, keyfollow */
    59, 60, 61, 63,                    /* ATK DEC SUS REL */
    54, 55, 56, 58                     /* E8..E11: FILTER ENV attack, decay, sustain, release (EDIT 2, TI A54..A58) */
};

static int16_t va_value(const track_t *t, uint32_t k)
{
    /* k 0..7 P_E0..P_E7; 8..11 the amp ADSR; 12..15 the engine's FATK/FDEC/FSUS/FREL (P_E8..P_E11,
     * not P_ED_FLT..: those are the envelope-to-target amounts, another thing entirely) */
    const int32_t v = k < 8u ? t->p[P_E0 + k] : k < 12u ? t->p[P_ATK + (k - 8u)] : t->p[P_E8 + (k - 12u)];
    return (int16_t)(v < 0 ? 0 : v > 127 ? 127 : v);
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
        va_started[i] = 1;
    }
    return s;
}

/* a moved firmware param -> its patch byte, through the event queue (applied at a block start) */
static void infekt_params(track_t *t)
{
    const uint32_t i = (uint32_t)(t - trk);
    sy_synth *s = va_get(t);
    uint32_t k;
    for (k = 0; k < VA_NPARAM; k++) {
        const int16_t v = va_value(t, k);
        if (v == va_seen[i][k])
            continue;
        va_seen[i][k] = v;
        va_patch[i][va_map[k]] = (uint8_t) v;
        sy_set_param_queued(s, va_map[k], v);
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

/* the whole 256-byte patch of a track (the desk's load / read-back): the bytes the 12 firmware
 * params own are re-synced so the next infekt_params does not overwrite an edit */
static void infekt_patch_load(track_t *t, const uint8_t *patch)
{
    const uint32_t i = (uint32_t)(t - trk);
    uint32_t k;
    sy_synth *s = va_get(t);
    memcpy(va_patch[i], patch, 256);
    sy_load_patch(s, va_patch[i]);
    for (k = 0; k < VA_NPARAM; k++)
        va_seen[i][k] = -1;                 /* the next block re-reads the window over the patch */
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
