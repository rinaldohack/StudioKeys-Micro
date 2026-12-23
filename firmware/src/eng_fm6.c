/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion */
/* FM6: classic 6-operator FM. The synthesis is msfa (Dexed's core), ported to integer C in fm6_core.c
 * (Apache-2.0); this file is the StudioKEYS Micro engine around it.
 *
 * The patch is the sound: every track has one (fm6_patch, the generic 155-byte single-voice layout: six
 * operators with their 4-rate / 4-level envelopes, keyboard level and rate scaling, velocity, ratio or
 * fixed frequency, detune; 32 algorithms, feedback, LFO, pitch envelope, transpose). It is edited in the
 * web editor (EDITOR_PROTOCOL.md FM6_*: a .syx voice sent to a track), loaded from the factory slots, and saved inside
 * projects (FUN8) and user presets (up_fm6.c). Whatever is loaded becomes the track's patch.
 * On the device the eight EDIT values are macros on top of it:
 *   ALG   PAT = the patch's algorithm, 1..32 another one
 *   FB    added to the patch's feedback (0..7)
 *   MLVL  the output level of every operator that is not a carrier (-36 .. +36 dB): the brightness
 *   MRAT  added to the coarse ratio of the modulators (ratio mode only)
 *   MEG   the modulators' envelope times: + slower (rates down to 40 steps), - faster
 *   VMOD  added to the modulators' velocity sensitivity (0..7)
 *   DTUN  spreads the carriers apart in pitch (up to about +-36 cents between the outer ones)
 *   SLOT  F1..F38 load a factory patch (F1..F8 the original eight, then the RJP Bank A cartridge, grouped by
 *         instrument). FM6_LOUD scales a factory slot's output; 256 leaves the voice as stored. OWN is the track's own patch: what a project, a user preset or the
 *         editor put there. A load shows F n when the patch is that factory one unchanged, else OWN (fm6_adopt).
 *         Turning SLOT from OWN to F n keeps the own patch aside; back to OWN brings it back (fm6_poll).
 *         Before 1.0.3 the values 8..34 were B1..B27, a flash bank (retired: its patches moved into
 *         the user presets, up_fm6.c). A stored project keeps its patch and shows OWN unless those bytes
 *         are a factory voice. OWN is the slot after the factory list, not 8.
 * The operator envelopes are the voice's amplitude and end it (engine_t.ownenv / done): the track's ADSR,
 * ENV DEST and the matrix's ENV do nothing here. The track's FLT moves MLVL (ENV / LFO -> FLT, the
 * matrix's CUT), SHP the feedback, PIT the pitch (bend, glide, tune: the voice's pitch and fine factor).
 * Six voices per part at most (engine_t.poly).
 *
 * State: per voice an fm6_note_t (fm6_note, 244 bytes, a side array as PHYS's slots: voice_t.s[] is too
 * small), per part the patch, the patch through the macros (fm6_eff, rebuilt in the audio ISR when either
 * changes) and the LFO (once a block). */
#include "fm6_core.c"
#include "fmx_core.c"
#include "skm_fm6.h"         /* tools/gen_fm6_patches.py: FM6_INIT, FM6_FACTORY[] */

#define ENGI_FM6 12u             /* engines.c ENGINES[] (append-only) */
#define FM6_POLY 6               /* engine_t.poly */
#define FM6_OWN FM6_NFACTORY     /* SLOT: the track's own patch (the factory slots before it) */
#define FM6_PACKED 128u
#define FMX_NFACTORY 6u

static uint8_t fm_mode[NTRK];                    /* FM_MODE_DX7 (0) or FM_MODE_FMX (1) */
static fmx_patch_t fmx_patch[NTRK];              /* main loop writes, then fmx_pgen++ */
static volatile uint32_t fmx_pgen[NTRK];
static struct {
    fmx_patch_t p;
    uint32_t gen;
    uint8_t ok;
} fmx_eff[NTRK];
static fmx_lfo_t fmx_lfo[NTRK];
static int32_t fmx_lfo_v[NTRK];
static fmx_note_t fmx_note[NTRK][FM6_POLY];

static uint8_t fm6_patch[NTRK][FP_SIZE + 1u];   /* the tracks' patches (main loop writes, then fm6_pgen) */
static volatile uint32_t fm6_pgen[NTRK];         /* +1 after each write of fm6_patch[t] (32 bits: one aligned word, a single
                                                  * store for the audio side; with fm6_eff_drop) */
static uint8_t fm6_slot[NTRK];                   /* the SLOT value last loaded (main loop); 0xFF = none */
static uint8_t fm6_own[NTRK][FM6_PACKED];        /* the own patch while SLOT shows a factory one (fm6_poll) */
static uint8_t fm6_own_ok;                       /* bit tr: fm6_own[tr] holds it */
static struct {                                  /* the patch through the macros: the audio ISR's copy */
    uint8_t p[FP_SIZE + 1u];
    uint32_t gen;                                /* fm6_pgen[t] it was made at */
    uint8_t alg, fb, ok;
    int16_t e[7];                                /* P_E0..P_E6 it was made with */
    int32_t dt[6];                               /* DTUN: per operator, Q24 log2 */
} fm6_eff[NTRK];
static fm6_lfo_t fm6_lfo[NTRK];
static int32_t fm6_lfo_v[NTRK], fm6_lfo_d[NTRK]; /* this block's LFO value and delay (Q24) */
static fm6_note_t fm6_note[NTRK][FM6_POLY];

/* ------------------------------------------------------- patch formats --- */
/* the highest value of each byte of the 155-byte voice */
static uint32_t fm6_max(uint32_t i)
{
    static const uint8_t OPMAX[21] = {99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 3, 3, 7, 3, 7, 99, 1, 31, 99, 14};
    static const uint8_t VMAX[19] = {99, 99, 99, 99, 99, 99, 99, 99, 31, 7, 1, 99, 99, 99, 99, 1, 5, 7, 48};
    if (i < 126u)
        return OPMAX[i % 21u];
    if (i < FP_NAME)
        return VMAX[i - 126u];
    return 126u;
}

/* every value inside its range (a name byte outside 32..126 becomes a space) */
static void fm6_sanitize(uint8_t *v)
{
    uint32_t i;
    for (i = 0; i < FP_SIZE; i++) {
        if (i >= FP_NAME)
            v[i] = v[i] < 32u || v[i] > 126u ? ' ' : v[i];
        else if (v[i] > fm6_max(i))
            v[i] = (uint8_t)fm6_max(i);
    }
    v[FP_SIZE] = 0;
}

/* 128-byte packed record (the 32-voice bank's) -> 155-byte voice; bits a record does not use are ignored */
static void fm6_unpack(const uint8_t *b, uint8_t *v)
{
    uint32_t k, i;
    for (k = 0; k < 6u; k++) {
        const uint8_t *o = b + k * 17u;
        uint8_t *d = v + k * FP_OP;
        for (i = 0; i < 11u; i++)
            d[i] = o[i] & 0x7Fu;
        d[FP_LC] = o[11] & 3u;
        d[FP_RC] = (o[11] >> 2) & 3u;
        d[FP_RS] = o[12] & 7u;
        d[FP_DET] = (o[12] >> 3) & 15u;
        d[FP_AMS] = o[13] & 3u;
        d[FP_KVS] = (o[13] >> 2) & 7u;
        d[FP_OL] = o[14] & 0x7Fu;
        d[FP_MODE] = o[15] & 1u;
        d[FP_FC] = (o[15] >> 1) & 31u;
        d[FP_FF] = o[16] & 0x7Fu;
    }
    for (i = 0; i < 9u; i++)
        v[FP_PR1 + i] = b[102 + i] & 0x7Fu;              /* pitch EG, algorithm */
    v[FP_ALG] &= 31u;
    v[FP_FB] = b[111] & 7u;
    v[FP_OKS] = (b[111] >> 3) & 1u;
    for (i = 0; i < 4u; i++)
        v[FP_LFS + i] = b[112 + i] & 0x7Fu;
    v[FP_LKS] = b[116] & 1u;
    v[FP_LFW] = (b[116] >> 1) & 7u;
    v[FP_LPMS] = (b[116] >> 4) & 7u;
    v[FP_TRNSP] = b[117] & 0x7Fu;
    for (i = 0; i < 10u; i++)
        v[FP_NAME + i] = b[118 + i] & 0x7Fu;
    fm6_sanitize(v);
}

/* 155-byte voice -> 128-byte packed record (7-bit bytes: it travels in SysEx as it is) */
static void fm6_pack(const uint8_t *v, uint8_t *b)
{
    uint32_t k, i;
    for (k = 0; k < 6u; k++) {
        const uint8_t *o = v + k * FP_OP;
        uint8_t *d = b + k * 17u;
        for (i = 0; i < 11u; i++)
            d[i] = o[i] & 0x7Fu;
        d[11] = (uint8_t)((o[FP_LC] & 3u) | (o[FP_RC] & 3u) << 2);
        d[12] = (uint8_t)((o[FP_RS] & 7u) | (o[FP_DET] & 15u) << 3);
        d[13] = (uint8_t)((o[FP_AMS] & 3u) | (o[FP_KVS] & 7u) << 2);
        d[14] = o[FP_OL] & 0x7Fu;
        d[15] = (uint8_t)((o[FP_MODE] & 1u) | (o[FP_FC] & 31u) << 1);
        d[16] = o[FP_FF] & 0x7Fu;
    }
    for (i = 0; i < 9u; i++)
        b[102 + i] = v[FP_PR1 + i] & 0x7Fu;
    b[110] &= 31u;
    b[111] = (uint8_t)((v[FP_FB] & 7u) | (v[FP_OKS] & 1u) << 3);
    for (i = 0; i < 4u; i++)
        b[112 + i] = v[FP_LFS + i] & 0x7Fu;
    b[116] = (uint8_t)((v[FP_LKS] & 1u) | (v[FP_LFW] & 7u) << 1 | (v[FP_LPMS] & 7u) << 4);
    b[117] = v[FP_TRNSP] & 0x7Fu;
    for (i = 0; i < 10u; i++)
        b[118 + i] = v[FP_NAME + i] & 0x7Fu;
}

/* ---------------------------------------------------- the track's patch --- */
/* track tr's patch = v (155 bytes, sanitized). Main loop: the ISR takes it at its next block */
static void fm6_set_patch(uint32_t tr, const uint8_t *v)
{
    uint8_t s[FP_SIZE + 1u];
    tr %= NTRK;
    memcpy(s, v, FP_SIZE);
    fm6_sanitize(s);                                /* not in place: fm6_sync must never copy an unsanitized byte */
    memcpy(fm6_patch[tr], s, FP_SIZE + 1u);
    RING_PUBLISH();
    fm6_pgen[tr]++;
}

/* SLOT value s < FM6_NFACTORY: that factory patch into track tr */
static void fm6_load_slot(uint32_t tr, uint32_t s)
{
    uint8_t v[FP_SIZE + 1u];
    fm6_unpack(FM6_FACTORY[s % FM6_NFACTORY], v);
    fm6_set_patch(tr, v);
    fm6_slot[tr % NTRK] = (uint8_t)(s % FM6_NFACTORY);
}

/* track tr's patch was just put in as its own (a project, a user preset, the editor, a conversion): an FM6 track's
 * SLOT shows the factory patch it equals unchanged (F n; the SLOT it had first), else OWN; nothing reloads over it
 * (fm6_poll) */
static void fm6_adopt(uint32_t tr)
{
    track_t *t = &trk[tr % NTRK];
    int32_t s = t->p[P_E7];
    tr %= NTRK;
    fm_mode[tr] = FM_MODE_DX7;
    fm6_own_ok &= (uint8_t)~(1u << tr);
    if (t->eng_req == ENGI_FM6) {
        uint8_t v[FP_SIZE + 1u];
        uint32_t k, f = s >= 0 && s < (int32_t)FM6_NFACTORY ? (uint32_t)s : 0u;
        for (k = 0; k < FM6_NFACTORY; k++) {
            fm6_unpack(FM6_FACTORY[(f + k) % FM6_NFACTORY], v);
            if (!memcmp(v, fm6_patch[tr], FP_SIZE))
                break;
        }
        s = k < FM6_NFACTORY ? (int32_t)((f + k) % FM6_NFACTORY) : (int32_t)FM6_OWN;
        t->p[P_E7] = (int16_t)s;
    }
    fm6_slot[tr] = (uint8_t)s;
}

/* ---------------------------------------------------- FM-X factory & API --- */
#if SKM_FM4
#define FM6_NDIGI_COUNT 0u
#else
#define FM6_NDIGI_COUNT 8u
#endif
#define FMX_PRESET0 (FM6_NFACTORY + FM6_NDIGI_COUNT)

static int fm6_is_factory_fmx(uint32_t preset_idx)
{
    return preset_idx >= FMX_PRESET0 && preset_idx < FMX_PRESET0 + FMX_NFACTORY;
}

static void fmx_set_patch(uint32_t tr, const fmx_patch_t *src)
{
    fmx_patch_t s;
    tr %= NTRK;
    s = *src;
    fmx_patch_sanitize(&s);
    fmx_patch[tr] = s;
    RING_PUBLISH();
    fmx_pgen[tr]++;
}

/* 6 curated FM-X factory presets showcasing 8-op FM-X algorithms, spectral forms, skirt & resonance. */
static void fmx_build_factory(uint32_t idx, fmx_patch_t *p)
{
    fmx_patch_init(p);
    switch (idx % FMX_NFACTORY) {
    case 0u: /* FMX PIANO: Alg 16 (4 carriers, fb=6), woody All1 hammer + crystalline tine */
        memcpy(p->name, "FMX PIANO", 10u);
        p->alg = 16u;
        p->feedback = 5u;
        /* Carrier op5 (tine body) modulated by op2->op3->op5 and op4->op5 */
        p->op[5].level = 94u; p->op[5].coarse = 1u; p->op[5].aeg_at = 0u; p->op[5].aeg_d1t = 42u;
        p->op[5].aeg_d1l = 65u; p->op[5].aeg_d2t = 68u; p->op[5].aeg_d2l = 0u; p->op[5].aeg_rt = 28u;
        p->op[5].level_vel_sens = 10u; p->op[5].aeg_time_kf = 3u;
        p->op[3].level = 68u; p->op[3].coarse = 1u; p->op[3].spectral_form = FMX_SPEC_ALL1; p->op[3].spectral_skirt = 2u;
        p->op[3].aeg_d1t = 28u; p->op[3].aeg_d1l = 40u; p->op[3].aeg_d2t = 48u; p->op[3].aeg_d2l = 0u; p->op[3].aeg_rt = 24u;
        p->op[3].level_vel_sens = 12u;
        p->op[2].level = 54u; p->op[2].coarse = 14u; p->op[2].aeg_d1t = 14u; p->op[2].aeg_d1l = 0u; p->op[2].aeg_d2l = 0u;
        p->op[2].level_vel_sens = 13u;
        p->op[4].level = 62u; p->op[4].coarse = 2u; p->op[4].detune = 17u;
        p->op[4].aeg_d1t = 22u; p->op[4].aeg_d1l = 30u; p->op[4].aeg_d2l = 0u; p->op[4].level_vel_sens = 11u;
        /* Carrier op7 modulated by feedback op6 (rich attack) */
        p->op[7].level = 90u; p->op[7].coarse = 1u; p->op[7].detune = 13u;
        p->op[7].aeg_d1t = 46u; p->op[7].aeg_d1l = 60u; p->op[7].aeg_d2t = 70u; p->op[7].aeg_d2l = 0u; p->op[7].aeg_rt = 30u;
        p->op[7].level_vel_sens = 9u;
        p->op[6].level = 74u; p->op[6].coarse = 1u; p->op[6].spectral_form = FMX_SPEC_ODD2; p->op[6].spectral_skirt = 1u;
        p->op[6].aeg_d1t = 20u; p->op[6].aeg_d1l = 25u; p->op[6].aeg_d2l = 0u; p->op[6].level_vel_sens = 12u;
        break;
    case 1u: /* FMX BRASS: Alg 68 (two 4-op stacks 0>1>2>3, 4>5>6>7), All1/All2 + LPF24 */
        memcpy(p->name, "FMX BRASS", 10u);
        p->alg = 68u;
        p->feedback = 5u;
        p->flt_type = 0u; p->flt_cutoff = 780u; p->flt_reso = 24u; p->flt_feg_depth = 28;
        p->flt_feg_lvl[0] = 48u; p->flt_feg_lvl[1] = 104u; p->flt_feg_lvl[2] = 88u; p->flt_feg_lvl[3] = 84u; p->flt_feg_lvl[4] = 56u;
        p->flt_feg_time[0] = 24u; p->flt_feg_time[1] = 35u; p->flt_feg_time[2] = 40u; p->flt_feg_time[3] = 26u;
        p->op[3].level = 92u; p->op[3].coarse = 1u; p->op[3].detune = 17u; p->op[3].aeg_at = 24u; p->op[3].aeg_d1l = 90u; p->op[3].aeg_d2l = 86u; p->op[3].aeg_rt = 22u;
        p->op[2].level = 76u; p->op[2].coarse = 1u; p->op[2].spectral_form = FMX_SPEC_ALL1; p->op[2].spectral_skirt = 3u; p->op[2].aeg_at = 28u; p->op[2].aeg_d1l = 82u; p->op[2].aeg_d2l = 78u; p->op[2].aeg_rt = 22u;
        p->op[1].level = 64u; p->op[1].coarse = 2u; p->op[1].aeg_at = 20u; p->op[1].aeg_d1l = 70u; p->op[1].aeg_d2l = 65u; p->op[1].aeg_rt = 20u;
        p->op[0].level = 58u; p->op[0].coarse = 1u; p->op[0].aeg_at = 18u; p->op[0].aeg_d1l = 75u; p->op[0].aeg_d2l = 70u; p->op[0].aeg_rt = 20u;
        p->op[7].level = 92u; p->op[7].coarse = 1u; p->op[7].detune = 13u; p->op[7].aeg_at = 26u; p->op[7].aeg_d1l = 90u; p->op[7].aeg_d2l = 86u; p->op[7].aeg_rt = 24u;
        p->op[6].level = 72u; p->op[6].coarse = 1u; p->op[6].spectral_form = FMX_SPEC_ALL2; p->op[6].spectral_skirt = 2u; p->op[6].aeg_at = 30u; p->op[6].aeg_d1l = 80u; p->op[6].aeg_d2l = 74u; p->op[6].aeg_rt = 24u;
        p->op[5].level = 56u; p->op[5].coarse = 3u; p->op[5].aeg_at = 22u; p->op[5].aeg_d1l = 60u; p->op[5].aeg_d2l = 52u; p->op[5].aeg_rt = 22u;
        p->op[4].level = 44u; p->op[4].coarse = 1u; p->op[4].aeg_at = 20u; p->op[4].aeg_d1l = 60u; p->op[4].aeg_d2l = 55u; p->op[4].aeg_rt = 22u;
        break;
    case 2u: /* FMX GLASS: Alg 66 (4 parallel 2-op pairs), Res1/Res2 shimmering bells */
        memcpy(p->name, "FMX GLASS", 10u);
        p->alg = 66u;
        p->feedback = 2u;
        p->lfo_wave = 0u; p->lfo_speed = 34u; p->lfo_delay = 28u; p->lfo_pmd = 10u;
        p->op[1].level = 90u; p->op[1].coarse = 1u; p->op[1].aeg_d1t = 48u; p->op[1].aeg_d1l = 60u; p->op[1].aeg_d2t = 72u; p->op[1].aeg_d2l = 0u; p->op[1].aeg_rt = 52u;
        p->op[0].level = 74u; p->op[0].coarse = 3u; p->op[0].fine = 50u; p->op[0].spectral_form = FMX_SPEC_RES1; p->op[0].spectral_skirt = 4u; p->op[0].spectral_res = 14u;
        p->op[0].aeg_d1t = 34u; p->op[0].aeg_d1l = 35u; p->op[0].aeg_d2t = 58u; p->op[0].aeg_d2l = 0u; p->op[0].aeg_rt = 46u;
        p->op[3].level = 84u; p->op[3].coarse = 2u; p->op[3].detune = 19u; p->op[3].aeg_d1t = 44u; p->op[3].aeg_d1l = 55u; p->op[3].aeg_d2t = 68u; p->op[3].aeg_d2l = 0u; p->op[3].aeg_rt = 50u;
        p->op[2].level = 68u; p->op[2].coarse = 5u; p->op[2].spectral_form = FMX_SPEC_RES2; p->op[2].spectral_skirt = 3u; p->op[2].spectral_res = 22u;
        p->op[2].aeg_d1t = 30u; p->op[2].aeg_d1l = 25u; p->op[2].aeg_d2t = 50u; p->op[2].aeg_d2l = 0u; p->op[2].aeg_rt = 44u;
        p->op[5].level = 78u; p->op[5].coarse = 4u; p->op[5].detune = 11u; p->op[5].aeg_d1t = 38u; p->op[5].aeg_d1l = 40u; p->op[5].aeg_d2t = 62u; p->op[5].aeg_d2l = 0u; p->op[5].aeg_rt = 48u;
        p->op[4].level = 60u; p->op[4].coarse = 7u; p->op[4].aeg_d1t = 22u; p->op[4].aeg_d1l = 15u; p->op[4].aeg_d2l = 0u; p->op[4].aeg_rt = 36u;
        p->op[7].level = 82u; p->op[7].coarse = 1u; p->op[7].detune = 16u; p->op[7].aeg_at = 10u; p->op[7].aeg_d1t = 54u; p->op[7].aeg_d1l = 70u; p->op[7].aeg_d2t = 76u; p->op[7].aeg_d2l = 0u; p->op[7].aeg_rt = 56u;
        p->op[6].level = 62u; p->op[6].coarse = 2u; p->op[6].spectral_form = FMX_SPEC_ODD1; p->op[6].spectral_skirt = 2u; p->op[6].aeg_d1t = 26u; p->op[6].aeg_d1l = 20u; p->op[6].aeg_d2l = 0u; p->op[6].aeg_rt = 40u;
        break;
    case 3u: /* FMX BASS: Alg 80 (sub + Odd1/Odd2 growl stacks), fast punchy PEG */
        memcpy(p->name, "FMX BASS", 9u);
        p->alg = 80u;
        p->feedback = 6u;
        p->transpose = 12u;
        p->peg_lvl[0] = 62u; p->peg_lvl[1] = 50u; p->peg_lvl[2] = 50u; p->peg_lvl[3] = 50u; p->peg_lvl[4] = 50u;
        p->peg_time[0] = 8u; p->peg_depth = 30u;
        p->op[1].level = 96u; p->op[1].coarse = 1u; p->op[1].aeg_d1t = 30u; p->op[1].aeg_d1l = 82u; p->op[1].aeg_d2l = 70u; p->op[1].aeg_rt = 16u;
        p->op[0].level = 82u; p->op[0].coarse = 1u; p->op[0].spectral_form = FMX_SPEC_ODD1; p->op[0].spectral_skirt = 3u;
        p->op[0].aeg_d1t = 22u; p->op[0].aeg_d1l = 48u; p->op[0].aeg_d2l = 32u; p->op[0].aeg_rt = 14u; p->op[0].level_vel_sens = 11u;
        p->op[4].level = 88u; p->op[4].coarse = 1u; p->op[4].detune = 17u; p->op[4].aeg_d1t = 28u; p->op[4].aeg_d1l = 74u; p->op[4].aeg_d2l = 60u; p->op[4].aeg_rt = 16u;
        p->op[3].level = 76u; p->op[3].coarse = 2u; p->op[3].spectral_form = FMX_SPEC_ODD2; p->op[3].spectral_skirt = 2u;
        p->op[3].aeg_d1t = 18u; p->op[3].aeg_d1l = 35u; p->op[3].aeg_d2l = 20u; p->op[3].aeg_rt = 14u; p->op[3].level_vel_sens = 12u;
        p->op[2].level = 64u; p->op[2].coarse = 3u; p->op[2].aeg_d1t = 12u; p->op[2].aeg_d1l = 10u; p->op[2].aeg_d2l = 0u;
        p->op[7].level = 84u; p->op[7].coarse = 0u; p->op[7].aeg_d1t = 32u; p->op[7].aeg_d1l = 86u; p->op[7].aeg_d2l = 78u; p->op[7].aeg_rt = 18u; /* sub 0.5x */
        p->op[6].level = 58u; p->op[6].coarse = 1u; p->op[6].aeg_d1t = 16u; p->op[6].aeg_d1l = 20u; p->op[6].aeg_d2l = 0u;
        break;
    case 4u: /* FMX PAD: Alg 85 (evolving Res2/All2/Odd2 spectral pad + LFO + warm LPF12) */
        memcpy(p->name, "FMX PAD", 8u);
        p->alg = 85u;
        p->feedback = 3u;
        p->fm_texture = 24;
        p->lfo_wave = 0u; p->lfo_speed = 22u; p->lfo_delay = 20u; p->lfo_amd = 36u; p->lfo_fmd = 22u;
        p->flt_type = 4u; p->flt_cutoff = 680u; p->flt_reso = 18u;
        p->op[0].level = 68u; p->op[0].coarse = 1u; p->op[0].spectral_form = FMX_SPEC_RES2; p->op[0].spectral_skirt = 3u; p->op[0].spectral_res = 10u;
        p->op[0].aeg_at = 54u; p->op[0].aeg_d1l = 90u; p->op[0].aeg_d2l = 84u; p->op[0].aeg_rt = 58u; p->op[0].ams = 3u;
        p->op[1].level = 64u; p->op[1].coarse = 2u; p->op[1].spectral_form = FMX_SPEC_ALL2; p->op[1].spectral_skirt = 2u;
        p->op[1].aeg_at = 58u; p->op[1].aeg_d1l = 88u; p->op[1].aeg_d2l = 80u; p->op[1].aeg_rt = 60u; p->op[1].ams = 2u;
        p->op[2].level = 70u; p->op[2].coarse = 1u; p->op[2].spectral_form = FMX_SPEC_ODD2; p->op[2].spectral_skirt = 1u;
        p->op[2].aeg_at = 52u; p->op[2].aeg_d1l = 92u; p->op[2].aeg_d2l = 86u; p->op[2].aeg_rt = 56u;
        p->op[3].level = 84u; p->op[3].coarse = 1u; p->op[3].detune = 10u; p->op[3].aeg_at = 56u; p->op[3].aeg_d1l = 95u; p->op[3].aeg_d2l = 92u; p->op[3].aeg_rt = 62u;
        p->op[4].level = 84u; p->op[4].coarse = 1u; p->op[4].detune = 20u; p->op[4].aeg_at = 60u; p->op[4].aeg_d1l = 95u; p->op[4].aeg_d2l = 92u; p->op[4].aeg_rt = 64u;
        p->op[5].level = 78u; p->op[5].coarse = 2u; p->op[5].detune = 13u; p->op[5].aeg_at = 64u; p->op[5].aeg_d1l = 90u; p->op[5].aeg_d2l = 86u; p->op[5].aeg_rt = 64u; p->op[5].ams = 2u;
        p->op[6].level = 74u; p->op[6].coarse = 0u; p->op[6].detune = 17u; p->op[6].aeg_at = 50u; p->op[6].aeg_d1l = 92u; p->op[6].aeg_d2l = 90u; p->op[6].aeg_rt = 60u;
        p->op[7].level = 82u; p->op[7].coarse = 1u; p->op[7].detune = 15u; p->op[7].aeg_at = 55u; p->op[7].aeg_d1l = 95u; p->op[7].aeg_d2l = 92u; p->op[7].aeg_rt = 62u;
        break;
    default: /* 5: FMX LEAD: Alg 76 (2 parallel 3-mod stacks), Res1 sync-like cutting lead */
        memcpy(p->name, "FMX LEAD", 9u);
        p->alg = 76u;
        p->feedback = 7u;
        p->lfo_wave = 0u; p->lfo_speed = 46u; p->lfo_delay = 24u; p->lfo_pmd = 14u;
        p->op[3].level = 94u; p->op[3].coarse = 1u; p->op[3].detune = 17u; p->op[3].aeg_at = 2u; p->op[3].aeg_d1l = 94u; p->op[3].aeg_d2l = 92u; p->op[3].aeg_rt = 18u;
        p->op[0].level = 82u; p->op[0].coarse = 1u; p->op[0].spectral_form = FMX_SPEC_RES1; p->op[0].spectral_skirt = 5u; p->op[0].spectral_res = 28u;
        p->op[0].aeg_at = 0u; p->op[0].aeg_d1t = 24u; p->op[0].aeg_d1l = 78u; p->op[0].aeg_d2l = 74u; p->op[0].aeg_rt = 16u;
        p->op[1].level = 72u; p->op[1].coarse = 2u; p->op[1].spectral_form = FMX_SPEC_ALL1; p->op[1].spectral_skirt = 3u;
        p->op[1].aeg_d1t = 20u; p->op[1].aeg_d1l = 66u; p->op[1].aeg_d2l = 60u; p->op[1].aeg_rt = 16u;
        p->op[2].level = 58u; p->op[2].coarse = 3u; p->op[2].aeg_d1t = 16u; p->op[2].aeg_d1l = 40u; p->op[2].aeg_d2l = 30u; p->op[2].aeg_rt = 14u;
        p->op[7].level = 92u; p->op[7].coarse = 1u; p->op[7].detune = 13u; p->op[7].aeg_at = 2u; p->op[7].aeg_d1l = 94u; p->op[7].aeg_d2l = 92u; p->op[7].aeg_rt = 18u;
        p->op[4].level = 76u; p->op[4].coarse = 1u; p->op[4].spectral_form = FMX_SPEC_RES2; p->op[4].spectral_skirt = 4u; p->op[4].spectral_res = 18u;
        p->op[4].aeg_d1t = 22u; p->op[4].aeg_d1l = 72u; p->op[4].aeg_d2l = 68u; p->op[4].aeg_rt = 16u;
        p->op[5].level = 64u; p->op[5].coarse = 4u; p->op[5].aeg_d1t = 18u; p->op[5].aeg_d1l = 50u; p->op[5].aeg_d2l = 42u; p->op[5].aeg_rt = 16u;
        p->op[6].level = 50u; p->op[6].coarse = 2u; p->op[6].aeg_d1t = 14u; p->op[6].aeg_d1l = 30u; p->op[6].aeg_d2l = 24u; p->op[6].aeg_rt = 14u;
        break;
    }
    fmx_patch_sanitize(p);
}

static void fmx_load_factory(uint32_t tr, uint32_t idx)
{
    fmx_patch_t p;
    tr %= NTRK;
    fmx_build_factory(idx, &p);
    fm_mode[tr] = FM_MODE_FMX;
    fmx_set_patch(tr, &p);
    fm6_slot[tr] = FM6_OWN;
}

/* a factory sound load put a SLOT value in (a preset, an engine change): its patch (OWN: the patch stays) */
static void fm6_track_loaded(const track_t *t)
{
    uint32_t tr = (uint32_t)(t - trk);
    if (tr < NTRK && t->eng_req == ENGI_FM6) {
        fm6_own_ok &= (uint8_t)~(1u << tr);
        if (fm6_is_factory_fmx(t->preset)) {
            fmx_load_factory(tr, (uint32_t)t->preset - FMX_PRESET0);
            return;
        }
        fm_mode[tr] = FM_MODE_DX7;
        if (t->p[P_E7] >= 0 && t->p[P_E7] < (int32_t)FM6_NFACTORY)
            fm6_load_slot(tr, (uint32_t)t->p[P_E7]);
        else
            fm6_adopt(tr);
    }
}

/* power-on: every track the init voice (what a project stores for the tracks that never played FM6) */
static void fm6_init(void)
{
    uint8_t v[FP_SIZE + 1u];
    fmx_patch_t fp;
    uint32_t tr;
    fm6_unpack(FM6_INIT, v);
    fmx_patch_init(&fp);
    for (tr = 0; tr < NTRK; tr++) {
        fm_mode[tr] = FM_MODE_DX7;
        fm6_set_patch(tr, v);
        fmx_set_patch(tr, &fp);
        fm6_slot[tr] = 0xFFu;
    }
}

/* main loop: SLOT turned (a knob, the editor, MIDI, motion) -> that factory patch; from OWN the own patch is kept
 * aside (fm6_own), and turning back to OWN brings it back. Returns bitmask of tracks whose patch changed. */
static uint32_t fm6_poll(void)
{
    uint32_t tr, bit, changed = 0u;
    for (tr = 0; tr < NTRK; tr++) {
        int32_t s = trk[tr].p[P_E7];
        if (trk[tr].eng_req != ENGI_FM6 || s == fm6_slot[tr])
            continue;
        bit = 1u << tr;
        if (s < 0 || s >= (int32_t)FM6_NFACTORY) {           /* OWN */
            if (fm_mode[tr] == FM_MODE_DX7 && (fm6_own_ok & bit)) {
                uint8_t v[FP_SIZE + 1u];
                fm6_unpack(fm6_own[tr], v);
                fm6_set_patch(tr, v);
                changed |= bit;
            }
            fm6_own_ok &= (uint8_t)~bit;
            fm6_slot[tr] = FM6_OWN;
            if (s != FM6_OWN)
                trk[tr].p[P_E7] = FM6_OWN;
            continue;
        }
        if (fm6_slot[tr] == FM6_OWN && !(fm6_own_ok & bit)) {
            fm6_pack(fm6_patch[tr], fm6_own[tr]);
            fm6_own_ok |= (uint8_t)bit;
        }
        fm_mode[tr] = FM_MODE_DX7;
        fm6_load_slot(tr, (uint32_t)s);
        changed |= bit;
    }
    return changed;
}

/* -------------------------------------------------------------- macros --- */
/* The patch/cache contract. fm6_patch/fm6_pgen are the main loop's: a write of the patch, then
 * RING_PUBLISH(), then fm6_pgen++. fm6_eff is the audio side's alone: fm6_sync copies it from
 * fm6_patch when fm6_pgen differs from the generation it was made at or the macros changed. A
 * stale copy must not outlive the time the part does not render FM6 (a switch away and back, after
 * the editor or a project load wrote a latent patch under another engine): fm6_eff_drop (voice.c
 * engine_block, audio side, every block) drops the cache of a part whose engine is not FM6, and
 * the first block on FM6 rebuilds it from the published patch (#315). */
static void fm6_eff_drop(const track_t *t)
{
    uint32_t tr = (uint32_t)(t - trk);
    if (tr < NTRK) {
        fm6_eff[tr].ok = 0;
        fmx_eff[tr].ok = 0;
    }
}

static void fmx_sync(const track_t *t)
{
    uint32_t tr = (uint32_t)(t - trk);
    if (tr >= NTRK)
        return;
    if (fmx_eff[tr].ok && fmx_eff[tr].gen == fmx_pgen[tr])
        return;
    fmx_eff[tr].gen = fmx_pgen[tr];
    RING_PUBLISH();
    fmx_eff[tr].p = fmx_patch[tr];
    fmx_lfo_reset(&fmx_lfo[tr], &fmx_eff[tr].p);
    fmx_eff[tr].ok = 1;
}

/* the patch through E0..E6 (audio ISR; cheap when nothing changed) */
static void fm6_sync(const track_t *t)
{
    uint32_t tr = (uint32_t)(t - trk), k, j, car, n = 0;
    const int16_t *e = &t->p[P_E0];
    int32_t meg, step;
    if (tr >= NTRK)
        return;
    if (fm6_eff[tr].ok && fm6_eff[tr].gen == fm6_pgen[tr]) {
        for (k = 0; k < 7u && fm6_eff[tr].e[k] == e[k]; k++)
            ;
        if (k == 7u)
            return;
    }
    fm6_eff[tr].gen = fm6_pgen[tr];
    RING_PUBLISH();                                 /* the generation first, then the patch: a write in between leaves
                                                     * the generation behind, the next block copies again */
    memcpy(fm6_eff[tr].p, fm6_patch[tr], FP_SIZE);
    for (k = 0; k < 7u; k++)
        fm6_eff[tr].e[k] = e[k];
    {
        uint8_t *p = fm6_eff[tr].p;
        uint32_t alg = e[0] >= 1 && e[0] <= 32 ? (uint32_t)e[0] - 1u : p[FP_ALG] & 31u;
        fm6_eff[tr].alg = (uint8_t)alg;
        fm6_eff[tr].fb = (uint8_t)clamp(p[FP_FB] + e[1], 0, 7);
        car = fm6_carriers(alg);
        meg = clamp(e[4], -64, 63) * 40 / 64;               /* MEG: rate steps (+ slower) */
        step = clamp(e[6], 0, 127) * (12 * 13981) / 127;    /* DTUN: up to 12 cents a step (1 cent = 13981) */
        for (k = 0; k < 6u; k++) {
            uint8_t *op = p + (5u - k) * FP_OP;              /* OP1 first: carriers in their order */
            uint32_t ki = 5u - k;
            fm6_eff[tr].dt[ki] = 0;
            if ((car >> ki) & 1u) {                          /* carriers 0, +1, -1, +2, -2, +3 steps apart */
                static const int8_t SPREAD[6] = {0, 1, -1, 2, -2, 3};
                fm6_eff[tr].dt[ki] = SPREAD[n++] * step;
                continue;
            }
            if (!op[FP_MODE])
                op[FP_FC] = (uint8_t)clamp(op[FP_FC] + e[3], 0, 31);
            for (j = 0; j < 4u; j++)
                op[FP_R1 + j] = (uint8_t)clamp(op[FP_R1 + j] - meg, 0, 99);
            op[FP_KVS] = (uint8_t)clamp(op[FP_KVS] + e[5], 0, 7);
        }
        fm6_lfo_reset(&fm6_lfo[tr], p);
    }
    fm6_eff[tr].ok = 1;
}

/* --------------------------------------------------------------- voice --- */
static fm6_note_t *fm6_note_of(track_t *t, voice_t *v)
{
    uint32_t i;
    if (t < &trk[0] || t >= &trk[NPART])
        return 0;
    i = v->sslot;
    return i < FM6_POLY ? &fm6_note[t - trk][i] : 0;
}

static fmx_note_t *fmx_note_of(track_t *t, voice_t *v)
{
    uint32_t i;
    if (t < &trk[0] || t >= &trk[NPART])
        return 0;
    i = v->sslot;
    return i < FM6_POLY ? &fmx_note[t - trk][i] : 0;
}

static void fm6_note_on(track_t *t, voice_t *v)
{
    uint32_t tr = (uint32_t)(t - trk);
    if (tr >= NTRK)
        return;
    if (fm_mode[tr] == FM_MODE_FMX) {
        fmx_note_t *n = fmx_note_of(t, v);
        if (!n)
            return;
        fmx_sync(t);
        fmx_note_init(n, &fmx_eff[tr].p, (int32_t)v->note, v->mvel ? v->mvel : v->vel,
                      (!v->env && !v->env_out) || !n->live);
        n->rgen = fmx_pgen[tr];
        fmx_lfo_key(&fmx_lfo[tr]);
        return;
    }
    {
        fm6_note_t *n = fm6_note_of(t, v);
        const uint8_t *p;
        if (!n)
            return;
        fm6_sync(t);
        p = fm6_eff[tr].p;
        fm6_note_init(n, p, (int32_t)v->note + p[FP_TRNSP] - 24, v->mvel ? v->mvel : v->vel,
                      (!v->env && !v->env_out) || !n->live);    /* from silence: phases and gains from 0 */
        fm6_lfo_key(&fm6_lfo[tr]);
    }
}

static void fm6_block(track_t *t)       /* once a block and part: the macros, the LFO */
{
    uint32_t tr = (uint32_t)(t - trk);
    if (tr >= NTRK)
        return;
    if (fm_mode[tr] == FM_MODE_FMX) {
        fmx_sync(t);
        fmx_lfo_v[tr] = fmx_lfo_sample(&fmx_lfo[tr]);
        return;
    }
    fm6_sync(t);
    fm6_lfo_v[tr] = fm6_lfo_sample(&fm6_lfo[tr]);
    fm6_lfo_d[tr] = fm6_lfo_delay(&fm6_lfo[tr]);
}

/* every carrier has gone silent for good: the voice ends (voice.c, engine_t.done) */
static int fm6_done(track_t *t, voice_t *v)
{
    uint32_t tr = (uint32_t)(t - trk);
    if (tr >= NTRK)
        return 1;
    if (fm_mode[tr] == FM_MODE_FMX) {
        fmx_note_t *n = fmx_note_of(t, v);
        if (!n || !n->live)
            return 1;
        if (!fmx_note_done(n, &fmx_eff[tr].p, -1))
            return 0;
        n->live = 0;
        return 1;
    }
    {
        fm6_note_t *n = fm6_note_of(t, v);
        if (!n || !n->live)
            return 1;
        if (!fm6_note_done(n, fm6_eff[tr].p, fm6_eff[tr].alg))
            return 0;
        n->live = 0;
        return 1;
    }
}

static void fm6_render(track_t *t, voice_t *v, int32_t *out, uint32_t len, const vmod_t *m)
{
    uint32_t tr = (uint32_t)(t - trk), i;
    int32_t bus[FM6_N], k, a, da;
    if (tr >= NTRK || len != FM6_N)
        return;
    if (fm_mode[tr] == FM_MODE_FMX) {
        fmx_note_t *n = fmx_note_of(t, v);
        const fmx_patch_t *fp;
        int32_t fb, mod_att;
        if (!n || !n->live)
            return;
        fp = &fmx_eff[tr].p;
        if (!v->gate && n->down)
            fmx_note_key(n, fp, 0);
        if (n->rgen != fmx_pgen[tr]) {
            n->rgen = fmx_pgen[tr];
            fmx_note_relatch(n, fp, (int32_t)v->note, v->mvel ? v->mvel : v->vel);
        }
        fb = clamp((int32_t)fp->feedback + t->p[P_E1] + ((m->shape - (64 << 8)) >> 11), 0, 7);
        mod_att = -(clamp(t->p[P_E2], -64, 63) * 48 + clamp(m->cutoff >> 8, -150, 150) * 24);
        if (!fmx_note_compute(n, fp, bus, fmx_lfo_v[tr], m->pitch16, m->fine, mod_att, fb, -1))
            return;
        k = t->p[P_VOICE] == V_UNISON ? VOICE_FS * 2 / 5 : VOICE_FS;
        a = mulq15(m->amp0, k);
        da = (mulq15(m->amp1, k) - a) >> FM6_LG_N;
        for (i = 0; i < FM6_N; i++) {
            int32_t x = bus[i] - n->dc;
            n->dc += x >> 10;
            a += da;
            out[i] += (int32_t)(((int64_t)x * a) >> 26);
        }
        return;
    }
    {
        fm6_note_t *n = fm6_note_of(t, v);
        const uint8_t *p;
        int32_t lf, fb, lvl;
        if (!n || !n->live)
            return;
        p = fm6_eff[tr].p;
        if (!v->gate && n->down)
            fm6_note_key(n, p, 0);
        /* the patch changed since this note latched it: refresh pitch / envelopes in place so a
         * live operator edit (Freq, Fine, Detune, EG, Level, algorithm gain) reaches a held note
         * on the next block, not only on the next key-on. */
        if (n->rgen != fm6_pgen[tr]) {
            n->rgen = fm6_pgen[tr];
            fm6_note_relatch(n, p, (int32_t)v->note + p[FP_TRNSP] - 24, v->mvel ? v->mvel : v->vel);
        }
        lf = fm6_note_logfreq(m->pitch16 + (p[FP_TRNSP] - 24) * 16, m->fine);
        fb = clamp(fm6_eff[tr].fb + ((m->shape - (64 << 8)) >> 11), 0, 7);
        lvl = clamp(t->p[P_E2], -64, 63) * 24 + clamp(m->cutoff >> 8, -150, 150) * 16;   /* microsteps */
        if (!fm6_note_compute(n, p, bus, fm6_lfo_v[tr], fm6_lfo_d[tr], lf, fm6_eff[tr].alg, fb, fm6_eff[tr].dt, lvl << 16))
            return;                                         /* every carrier below the threshold */
        /* the voice's amplitude ramp x VOICE_FS (one carrier at full: VOICE_FS / 2), six voices in unison ~ one */
        k = t->p[P_VOICE] == V_UNISON ? VOICE_FS * 2 / 5 : VOICE_FS;
        if (fm6_slot[tr] < FM6_NFACTORY)
            k = (int32_t)(((int64_t)k * FM6_LOUD[fm6_slot[tr]]) >> 8);   /* 256 = the stored voice */
        a = mulq15(m->amp0, k);
        da = (mulq15(m->amp1, k) - a) >> FM6_LG_N;
        for (i = 0; i < FM6_N; i++) {
            int32_t x = bus[i] - n->dc;
            n->dc += x >> 10;                                 /* a one-pole high-pass, ~7 Hz: FM puts sidebands at 0 Hz */
            a += da;
            out[i] += (int32_t)(((int64_t)x * a) >> 26);
        }
    }
}

/* --------------------------------------------------------- the engine --- */
static const char *const N_FM6_ALG[] = {"PAT", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13",
                                        "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25",
                                        "26", "27", "28", "29", "30", "31", "32", 0};
_Static_assert(NELEM(FM6_SLOT_NAMES) == FM6_OWN + 2u, "a SLOT name per value");

/* The retired DIGITAL (engine 1) sounds, back in the browsable list: the four-operator engine was replaced by FM6
 * in 1.0, and its eight factory sounds were only reachable by converting a stored DIGITAL sound. These rows
 * (after the cartridge) load DIGITAL preset k's values and convert them (fm4_convert.c fm4_fm6_sound): the sound
 * is the one the DIGITAL engine played, played by FM6. Their SLOT is OWN (the converted patch is the track's own);
 * with SKM_FM4 the engine is built, so DIGITAL keeps its own list and none of these rows exist. */
#if SKM_FM4
#define FM6_NDIGI 0u
#define FM6_DIGI_PRESETS
#else
#define FM6_NDIGI 8u
#define FM6_DIGI0 FM6_NFACTORY               /* (FM6_PRESETS index of DIGI 1) */
#define FM6_DIGI_PRESETS \
    {"DIGI EPIANO", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 80, 40, 60}, 0, 0, FX(0, 50, 25, 35), PAT(6)}, \
    {"DIGI BELL", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 95, 0, 85}, 0, 0, FX(0, 0, 30, 70), PAT(7)}, \
    {"DIGI BASS", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 60, 70, 25}, 0, 1, FX(0, 0, 10, 10), PAT(2)}, \
    {"DIGI BRASS", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {40, 70, 100, 40}, 20, 0, FX(0, 20, 20, 40), PAT(6)}, \
    {"DIGI ORGAN", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {2, 60, 127, 20}, 0, 0, FX(10, 40, 0, 30), PAT(6)}, \
    {"DIGI PAD", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {80, 90, 110, 95}, 0, 0, FX(0, 60, 30, 70), PAT(5)}, \
    {"DIGI MARIMBA", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 80, 0, 60}, 0, 0, FX(0, 0, 25, 40), PAT(3)}, \
    {"DIGI FUNK", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 45, 30, 30}, 0, 0, FX(0, 20, 30, 20), PAT(6)},
#endif

#define FMX_FACTORY_PRESETS \
    {"FMX PIANO", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 0, 127, 0}, 0, 0, FX(0, 35, 20, 35), PAT(6)}, \
    {"FMX BRASS", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 0, 127, 0}, 0, 0, FX(0, 25, 20, 35), PAT(4)}, \
    {"FMX GLASS", {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 0, 127, 0}, 0, 0, FX(0, 30, 35, 65), PAT(7)}, \
    {"FMX BASS",  {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 0, 127, 0}, 0, 1, FX(10, 0, 10, 10), PAT(2)}, \
    {"FMX PAD",   {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 0, 127, 0}, 0, 0, FX(0, 55, 35, 70), PAT(5)}, \
    {"FMX LEAD",  {0, 0, 0, 0, 0, 0, 0, FM6_OWN}, {0, 0, 127, 0}, 0, 1, FX(15, 20, 25, 30), PAT(4)}

/* {ALG, FB, MLVL, MRAT, MEG, VMOD, DTUN, SLOT}: the factory patch F1..F8 as it is, DTUN on the pad */
static const preset_t FM6_PRESETS[] = {
    {"TINE EP", {0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 127, 0}, 0, 0, FX(0, 45, 25, 35), PAT(6)},
    {"BELL", {0, 0, 0, 0, 0, 0, 0, 1}, {0, 0, 127, 0}, 0, 0, FX(0, 10, 30, 70), PAT(7)},
    {"FM BASS", {0, 0, 0, 0, 0, 0, 0, 2}, {0, 0, 127, 0}, 0, 1, FX(0, 0, 10, 10), PAT(2)},
    {"BRASS", {0, 0, 0, 0, 0, 0, 0, 3}, {0, 0, 127, 0}, 0, 0, FX(0, 25, 20, 40), PAT(4)},
    {"PAD", {0, 0, 0, 0, 0, 0, 30, 4}, {0, 0, 127, 0}, 0, 0, FX(0, 60, 30, 70), PAT(5)},
    {"MARIMBA", {0, 0, 0, 0, 0, 0, 0, 5}, {0, 0, 127, 0}, 0, 0, FX(0, 0, 25, 40), PAT(3)},
    {"ORGAN", {0, 0, 0, 0, 0, 0, 0, 6}, {0, 0, 127, 0}, 0, 0, FX(10, 40, 0, 30), PAT(6)},
    {"PLUCK", {0, 0, 0, 0, 0, 0, 0, 7}, {0, 0, 127, 0}, 0, 0, FX(0, 20, 35, 30), PAT(13)},
    FM6_EXTRA_PRESETS
    FM6_DIGI_PRESETS
    FMX_FACTORY_PRESETS
};

static const engine_t ENG_FM6 = {
    .name = "FM6",
    .cost = 142,          /* (preset total - 307 idle) / 8 voices: tests/cpu_baseline.txt */
    .page_title = {"OPS", "PATCH"},
    .edit = {
        {"ALG", F_INT, 0, 32, 0, N_FM6_ALG, 0},
        {"FB", F_INT, -7, 7, 0, 0, 0},
        {"MLVL", F_BIPCT, -64, 63, 0, 0, 0},
        {"MRAT", F_INT, -16, 16, 0, 0, 0},
        {"MEG", F_BIPCT, -64, 63, 0, 0, 0},
        {"VMOD", F_INT, -7, 7, 0, 0, 0},
        {"DTUN", F_PCT, 0, 127, 0, 0, 0},
        {"SLOT", F_INT, 0, FM6_OWN, 0, FM6_SLOT_NAMES, 0},
    },
    .presets = FM6_PRESETS,
    .npresets = NELEM(FM6_PRESETS),
    .note_on = fm6_note_on,
    .render = fm6_render,
    .knob = {P_E2, P_E3, P_E4, P_E7},
    .poly = FM6_POLY,
    .block = fm6_block,
    .ownenv = 1,
    .done = fm6_done,
};
