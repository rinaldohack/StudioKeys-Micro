/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion */
/* WAVETABLE (Stage 6c): the SHRUB-style wavetable engine's first slice, our own code.
 *
 * Two wavetable oscillators (8 harmonic levels each: the wave is the sum of the first 8 harmonics,
 * a frame built from them), a sine sub, one shared TPT filter for the part's voices and the amp
 * envelope. The full engine (loaded tables, the 26 warps, the Serum filter set, 16 matrix slots) grows
 * on this, docs/SHRUB_SPEC.md. */
#define WT_HARM 8u
#define WT_DET 10          /* OSC A unison spread: the u-th voice at (2u - (nu-1)) * WT_DET Q12 */
/* FMODE is mode + the LFO's shape (E11: mode = value %% 5, shape = value / 5), so every shape is
 * reachable from the knob; 0..4 are the modes alone, as stored before */
static const char *const N_WT_FMODE[] = {
    "LP", "BP", "HP", "NOTCH", "PEAK",
    "LP SIN", "BP SIN", "HP SIN", "NT SIN", "PK SIN",
    "LP TRI", "BP TRI", "HP TRI", "NT TRI", "PK TRI",
    "LP SAW", "BP SAW", "HP SAW", "NT SAW", "PK SAW"};
static const char *const N_WT_SUB[] = {"SIN", "TRI", "SQR", "SAW", "RRECT", "PULSE", "WHITE", "PINK",
                                      "BROWN", "BLUE", "CRUSH", "RADIO", "SID"};
/* the warps, in the stored order (new ones append: a stored E10 keeps its meaning).
 * The first seven are monotone or a fold; the rest follow the guide's names.
 * 11..14 read OSC B ("(B)" in the guide): the caller passes B's last sample as `other` */
static const char *const N_WT_WARP[] = {"OFF", "SYNC", "BEND+", "BEND-", "MIRR", "FOLD", "REV",
                                       "PWM", "ASYM+", "ASYM-", "QNTZ", "PD (B)", "FM (B)", "AM (B)", "RM (B)"};
#define WT_NWARP 15u

/* a phase warp (E10): the wave read at a reshaped position. ph Q32, amt 0..127 (0: ph itself).
 * The warps are the first few the SHRUB guide names; each is monotone or a fold, and wraps */
static inline uint32_t wt_warp(uint32_t warp, uint32_t ph, uint32_t amt)
{
    const int64_t a = amt;
    switch (warp % WT_NWARP) {
    case 1:                                      /* SYNC: the wave squeezed into the start, repeated */
        return (uint32_t)(((uint64_t)ph * (127u + amt) / 127u) & 0xFFFFFFFFu);
    case 2:                                      /* BEND+: the first half stretched (reads past the cycle) */
        return (uint32_t)((uint64_t)ph + (uint64_t)(ph >> 1) * amt / 127u);
    case 3:                                      /* BEND-: the second half squeezed */
        return (uint32_t)((uint64_t)ph - (uint64_t)(ph >> 1) * amt / 127u);
    case 4: {                                    /* MIRROR: the second half runs backwards */
        const int64_t tgt = ph < 0x80000000u ? ph : (int64_t)0x100000000ll - ph;
        return (uint32_t)(ph + (tgt - ph) * a / 127);
    }
    case 5: {                                    /* FOLD: past the top, back down */
        const uint32_t f = (ph & 0x7FFFFFFFu) < 0x40000000u ? ph & 0x7FFFFFFFu : 0x7FFFFFFFu - (ph & 0x7FFFFFFFu);
        return (uint32_t)(ph + ((int64_t)f - ph) * a / 127);
    }
    case 6:                                      /* REVERSE: the cycle read backwards */
        return (uint32_t)(ph + ((int64_t)0xFFFFFFFFll - 2ll * ph) * a / 127);
    case 7: {                                    /* PWM: the first half squeezed into a pulse, the rest held */
        const uint32_t w = (uint32_t)(0x80000000ll * 127 / (127 + a));   /* the pulse's width */
        return ph < w ? (uint32_t)((uint64_t)ph * 0x80000000u / w)
                      : 0x80000000u + (uint32_t)(((uint64_t)ph - w) * 0x80000000u / (0x100000000ll - w));
    }
    case 8: {                                    /* ASYM+: the rising part eased toward a square (ph^2) */
        const uint32_t sq = (uint32_t)((uint64_t)ph * ph >> 32);
        return (uint32_t)(ph + (int64_t)(sq - ph) * a / 127);
    }
    case 9: {                                    /* ASYM-: the same from the other end */
        const uint32_t q = 0xFFFFFFFFu - ph, sq = (uint32_t)((uint64_t)q * q >> 32);
        return 0xFFFFFFFFu - (uint32_t)(q + (int64_t)(sq - q) * a / 127);
    }
    case 10: {                                   /* QUANTIZE: the phase held in 8..40 steps */
        const uint32_t st = 0x100000000ll / (8u + amt / 4u);
        const uint32_t q = ph / st * st;
        return (uint32_t)(ph + (q - ph) * a / 127);   /* 0: ph itself */
    }
    default:
        return ph;
    }
}

/* the sub oscillator's shape (E5, as the SHRUB guide lists them): ph Q32, one cycle.
 * pink_state[0] is the LCG, [1] PINK's one-pole, and [1] holds BROWN / BLUE / CRUSH / RADIO's state too */
static inline int32_t wt_sub(uint32_t shape, uint32_t ph, int32_t *pink_state)
{
    switch (shape % 13u) {
    case 1: {                                     /* TRIANGLE: like the sine, 0 rising at 0 */
        const int32_t a = ((int32_t)(ph >> 16) + 16384) & 0xFFFF;   /* peak at 1/4, trough at 3/4 */
        return ((a < 32768 ? a : 65535 - a) - 16384) / 4;          /* one scale: +-4096 */
    }
    case 2: return (ph & 0x80000000u) ? -4096 : 4096;                          /* SQUARE */
    case 3: return ((int32_t)(ph >> 16) - 0x8000) / 8;                         /* SAW: -4096..4095 */
    case 4: {                                     /* ROUND RECT: the square's edges as ramps */
        const int32_t edge = 0x08000000;           /* a 1/16 cycle ramp each side */
        const int32_t q = (ph & 0x80000000u) ? -4096 : 4096;
        const int32_t d = (int32_t)(ph & 0x7FFFFFFFu), to = d < edge ? d : 0x7FFFFFFF - d;
        /* to < 2^27 and q <= 4096: the product needs 40 bits, so it is done in 64 (in 32 it overflows) */
        return to < edge ? (int32_t)((int64_t)q * to / edge) : q;
    }
    case 5: return (ph < 0x40000000u) ? 4096 : -4096;                          /* PULSE (1/4) */
    case 6:                                       /* WHITE: an LCG advanced per sample (full period) */
        *pink_state = (int32_t)((uint32_t)*pink_state * 1664525u + 1013904223u);   /* unsigned: wraps by definition */
        return (int32_t)((uint32_t)*pink_state >> 19) - 4096;
    case 7: {                                     /* PINK: white averaged down (a one-pole, per voice) */
        *pink_state = (int32_t)((uint32_t)*pink_state * 1664525u + 1013904223u);
        pink_state[1] += (((int32_t)((uint32_t)*pink_state >> 19) - 4096) - pink_state[1]) >> 2;
        return pink_state[1] * 2;
    }
    case 8: {                                     /* BROWN: an integrated (leaky) white */
        *pink_state = (int32_t)((uint32_t)*pink_state * 1664525u + 1013904223u);
        pink_state[1] = (pink_state[1] + (((int32_t)((uint32_t)*pink_state >> 19) - 4096) >> 3)) * 255 / 256;
        return pink_state[1];
    }
    case 9: {                                     /* BLUE: the difference (the high hiss) */
        const int32_t w = (int32_t)((uint32_t)*pink_state >> 19) - 4096;
        *pink_state = (int32_t)((uint32_t)*pink_state * 1664525u + 1013904223u);
        pink_state[1] = (w - pink_state[1]) / 2;
        return pink_state[1];
    }
    case 10:                                      /* CRUSH: a held, quantized sample */
        if (((uint32_t)pink_state[1]++ & 7u) == 0u)
            *pink_state = (int32_t)((uint32_t)*pink_state * 1664525u + 1013904223u);
        return ((*pink_state >> 19) & ~511) - 4096;
    case 11:                                      /* RADIO: bursts of white, gated slowly */
        *pink_state = (int32_t)((uint32_t)*pink_state * 1664525u + 1013904223u);
        return (((uint32_t)pink_state[1]++ >> 9) & 1u) ? ((int32_t)((uint32_t)*pink_state >> 19) - 4096)
                                                      : ((int32_t)((uint32_t)*pink_state >> 19) - 4096) / 16;
    case 12: {                                    /* SID: a clocked 16-bit LFSR, the chiptune crunch */
        uint32_t st = (uint32_t)pink_state[1];
        if ((st & 3u) == 0u) {
            uint32_t l = st >> 2 ? st >> 2 : 1u;   /* the LFSR is never all zeros */
            l = (l >> 1) ^ ((l & 1u) ? 0xB400u : 0u);
            st = (l << 2) | 1u;
        } else {
            st++;
        }
        pink_state[1] = (int32_t)st;
        return ((st >> 2) & 1u) ? 3072 : -3072;
    }
    default: return osc_sine(ph) >> 3;                                          /* SINE: one scale with the rest */
    }
}

/* one sample of the 8-harmonic table at phase ph (Q32), levels p[0..7] 0..127, the harmonics from
 * the low ones up to nh (band-limiting: a harmonic above the rate's half folds) */
static inline int32_t wt_sample(uint32_t ph, const int16_t *lv, uint32_t nh)
{
    int32_t s = 0;
    uint32_t k;
    for (k = 0; k < nh; k++)
        s += lv[k] * osc_sine(ph * (k + 1u));
    return s / 127;
}

/* ---- a loaded table (Gate W: the samples area, docs/SHRUB_SPEC.md)
 * Stored 8-bit at full rate in user sample slot 0, read through XIP (no RAM copy):
 *   header: "FSWT", uint16_t version (LE: 1 = 8-bit, 2 = 16-bit), uint8_t nf (1..16 or 1..8), rsv;
 *           matches smp_user_hdr_t so editor.c validates and publishes the same bytes.
 *           frame f sample i at data[f * 2048 + i] (-128..127 for v1, int16 LE for v2)
 * The data starts at offset 512, the editor upload's write window (SMP_USER_DATA): the table
 * travels the same ED_SMP_BEGIN / WRITE / END path as a sample, and END publishes the header.
 * 16 frames of 2048 is 32 KiB, inside the 36 KiB slot. Slot 0's samples and a table share it:
 * the header decides which. A scan per generation (smp_user_gen in eng_sample.c moves on an
 * upload); the check runs from the part's block hook. */
#define WT_MAGIC 0x54575346u                         /* "FSWT" */
#define WT_DATA 512u                                 /* the frames' first byte: the upload's write window */
#define WT_MAXF 16u                                  /* version 1: 8-bit frames */
#define WT_MAXF16 8u                                 /* version 2: 16-bit frames (2048 x 2 B each) */
static const uint8_t *wt_frames;                     /* 0: no loaded table (the harmonic presets play) */
static uint32_t wt_nf, wt_gen, wt_w;                 /* wt_w: bytes per sample (1 or 2) */

static void wt_scan(void)
{
    const uint8_t *h = SMP_USER_XIP(0);
    uint32_t nf, maxf;
    if (wt_gen == smp_user_gen)
        return;
    wt_gen = smp_user_gen;
    wt_frames = 0;
    wt_nf = 0;
    if (h[0] != 'F' || h[1] != 'S' || h[2] != 'W' || h[3] != 'T' || (h[4] != 1u && h[4] != 2u) || h[5] != 0u)
        return;
    wt_w = h[4] == 2u ? 2u : 1u;
    maxf = wt_w == 2u ? WT_MAXF16 : WT_MAXF;
    nf = h[6];
    if (!nf || nf > maxf || (uint32_t)nf * 2048u * wt_w > SMP_USER_SIZE - WT_DATA)
        return;
    wt_frames = h + WT_DATA;
    wt_nf = nf;
}

/* one sample of the loaded table: pos 0..1 in the cycle, frame 0..nf-1 (fractional: a crossfade),
 * linear between samples */
/* `span`: the samples a cycle lasts (from the pitch). A high note averages that many
 * neighbouring samples (a box low-pass over one cycle: the frame is periodic, so it is exact
 * at the seam) instead of reading one - the cheap anti-alias of a full-rate table. 1 = one read */
/* sample index o of the loaded table: 8-bit signed, or 16-bit little-endian (version 2), both on
 * the int8 scale (a 16-bit sample is int16 >> 8) so wt_loaded's shift stays */
static inline int32_t wt_rd(uint32_t o)
{
    if (wt_w == 2u) {
        const uint8_t *b = wt_frames + o * 2u;
        return (int32_t)(int16_t)(uint16_t)(b[0] | ((uint16_t)b[1] << 8)) >> 8;
    }
    return (int32_t)(int8_t)wt_frames[o];
}

static inline int32_t wt_loaded(float pos, float frame, uint32_t span)
{
    uint32_t f0, f1, i, j, k, n = span < 1u ? 1u : span > 8u ? 8u : span;   /* the cost cap */
    float a, x;
    int32_t acc0 = 0, acc1 = 0;
    if (frame < 0) frame = 0;
    if (frame > (float)(wt_nf - 1u)) frame = (float)(wt_nf - 1u);
    f0 = (uint32_t)frame;
    f1 = f0 + 1u < wt_nf ? f0 + 1u : f0;
    x = frame - (float)f0;
    pos -= (float)(uint32_t)pos;
    {
        float p = pos * 2048.f;
        i = (uint32_t)p;
        j = i + 1u < 2048u ? i + 1u : 0u;
        a = p - (float)i;
    }
    for (k = 0; k < n; k++) {                     /* the average over the span */
        const uint32_t ii = (i + k) & 2047u, jj = (j + k) & 2047u;
        const uint32_t o0 = f0 * 2048u, o1 = f1 * 2048u;
        const int32_t s0 = wt_rd(o0 + ii), s1 = wt_rd(o1 + ii);
        acc0 += s0 + (int32_t)((float)(wt_rd(o0 + jj) - s0) * a);
        acc1 += s1 + (int32_t)((float)(wt_rd(o1 + jj) - s1) * a);
    }
    acc0 /= (int32_t)n;
    acc1 /= (int32_t)n;
    /* 8-bit to the harmonic oscs' scale (x256: a multiply, since the value may be negative and
     * a left shift of a negative int is undefined) */
    return (acc0 + (int32_t)((float)(acc1 - acc0) * x)) * 256;
}

static void wt_block(track_t *t)
{
    (void)t;
    wt_scan();
}

/* the engine's own LFO, one sample in -4096..4096. Per voice (v->s[2] the phase, s[3] the
 * step, s[4] its held value): voices free-run apart. The shape is E11's bits 3+ (FMODE uses
 * 0..2): 0 S&H (the default, unchanged), 1 SINE, 2 TRIANGLE, 3 SAW falling */
static inline int32_t wt_lfo(voice_t *v, uint32_t rate_q16, uint32_t shape)
{
    uint32_t st;
    v->s[2] = (int32_t)((uint32_t)v->s[2] + rate_q16);   /* unsigned: the Q32 phase wraps by definition */
    st = (uint32_t)v->s[2];
    switch (shape & 3u) {
    case 1: return osc_sine(st) >> 3;                     /* the sine table is +-32767 */
    case 2: {                                            /* TRIANGLE, in phase with the sine */
        const int32_t q = (int32_t)(st >> 16);            /* 0..65535 */
        const int32_t w = q < 16384 ? q : q < 49152 ? 32768 - q : q - 65536;
        return w / 4;                                    /* -4096..4096 */
    }
    case 3: return 4096 - (int32_t)(st >> 19);            /* SAW falling */
    default:                                             /* S&H, flat within a step */
        st >>= 26;
        if ((int32_t)st != v->s[3]) {
            v->s[3] = (int32_t)st;
            uint32_t h = st * 2654435761u + 1u;           /* a hash of the step: the S&H value */
            h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 13;
            v->s[4] = (int32_t)(h & 0x1FFFu) - 4096;
        }
        return v->s[4];
    }
}

/* the highest harmonic a warp keeps below the rate's half (the host's WarpHarmCap, fixed point):
 * warp w of amt 0..127 at phase x Q32, the read position's slope between x and x + 1/64 cycle.
 * A warp that squeezes the wave (SYNC at full amount reads 2x) folds its upper harmonics unless
 * the oscillator stops at this one. 64 steps of 64-bit maths, once per block, not per sample */
static uint32_t wt_warp_cap(uint32_t w, uint32_t amt)
{
    uint32_t x, mx = 0;
    for (x = 0; x < 64u; x++) {
        const uint32_t a = x << 26, b = a + (1u << 26);   /* 1/64 of a cycle apart */
        const int32_t d = (int32_t)(wt_warp(w, b, amt) - wt_warp(w, a, amt));   /* wraps by definition */
        const uint32_t s = d < 0 ? (uint32_t)0 - (uint32_t)d : (uint32_t)d;
        mx = s > mx ? s : mx;
    }
    mx = (mx + (1u << 25)) >> 26;                           /* Q32 -> whole cycles per cycle, rounded */
    return mx < 1u ? 1u : mx;
}

static void wt_note_on(track_t *t, voice_t *v)
{
    (void)t;
    v->ph[0] = 0;
    v->ph[1] = 0x20000000u;              /* a little apart: the two oscs do not start in phase */
    v->s[0] = v->s[1] = 0;               /* the filter */
    v->s[2] = v->s[4] = v->s[5] = v->s[6] = 0;   /* the LFO's phase and held value; the noise's two words */
    v->s[3] = -1;                       /* a step number no phase has: the first sample takes one */
}

static void wt_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p;
    tsvf_t fc;
    uint32_t i;
    int32_t sub = 0, cut = m->cutoff + ((m->envq15 * p[P_E7]) >> 9);   /* ENV 2 (the amp env here) to cutoff */
    uint32_t lfo_rate = (uint32_t)((int64_t)(p[P_E9] + 1) << 18);       /* E9 speed */
    const uint32_t nu = (uint32_t)(p[P_E1] & 7) + 1u;
    const int32_t det = WT_DET << 12;
    /* the frame position: E3 sweeps the table, the matrix's SHAPE moves it too (as it moves B's
     * position on the harmonic path) - clamped by wt_loaded */
    const float frame_a = (float)clamp((int32_t)(p[P_E3] & 127) + ((m->shape - (64 << 8)) >> 9), 0, 127) *
                         (wt_nf ? (float)(wt_nf - 1u) : 0.f) / 127.f;
    /* B's offset + the shape, in pitch_inc's 0..2047 (1/16 semitone). E3 was shifted by 8, so
     * even a modest E3 went past 2047 - where pitch_inc's shift is undefined (it only worked
     * by aliasing). One E3 step is one 1/16 semitone now. */
    const uint32_t binc = tuned_inc((uint32_t)clamp(m->pitch16 + (int32_t)p[P_E3] +
                                                   ((m->shape - (64 << 8)) >> 4), 0, 2047));
    /* the harmonic cap: a cycle is 65536 / (inc >> 16) samples, so harmonic k (k cycles a cycle)
     * stays below the rate's half while k < half that; inc >> 16 of 0: an untuned voice.
     * A warp that squeezes the wave raises the read's slope, so its cap divides this one */
    const uint32_t wcap = wt_warp_cap((uint32_t)p[P_E10], 127u);
    uint32_t nh = (m->inc >> 16) ? 32768u / (m->inc >> 16) / wcap : WT_HARM;
    nh = nh < 1u ? 1u : nh > WT_HARM ? WT_HARM : nh;   /* the fundamental always plays */
    cut = clamp(cut, 0, 127 << 8);
    tsvf_coef(&fc, cut, (int32_t)p[P_E6]);
    for (i = 0; i < n; i++) {
        int32_t a = 0, b;
        /* the (B) warps (11..14) read the other osc's last sample (the host's Osc::Tick):
         * PD / FM bend the phase, AM / RM scale the output. last_a is s[7], last_b is ph[2] */
        const uint32_t wp = (uint32_t)p[P_E10] % WT_NWARP;
        uint32_t phw0 = v->ph[0], phw1 = v->ph[1];
        if (wp >= 11u && wp <= 14u) {
            if (wp <= 12u) {                       /* PD 0.5, FM 0.25 of the other's value as phase */
                const int32_t bend = wp == 11u ? v->s[7] : (int32_t)v->ph[2];
                const int64_t d = (int64_t)bend * (wp == 11u ? 0x40000000ll : 0x20000000ll) >> 16;
                phw0 += (uint32_t)d;
                phw1 += (uint32_t)d;
            }
        }
        const uint32_t pha = wt_warp(wp <= 14u && wp >= 11u ? 0u : wp, phw0, 127u),   /* the warp at its full amount */
                         phb = wt_warp(wp <= 14u && wp >= 11u ? 0u : wp, phw1, 127u);
        if (wt_frames) {    /* the loaded table (Gate W): E3 sweeps its frames */
            uint32_t u;
            const float fpos_a = (float)pha / 4294967296.f;
            /* the table samples one output sample spans: 2048 / (65536 / (inc >> 16)) = (inc >> 16) / 32,
             * times the warp's slope (a squeezed wave sweeps the table faster). Averaging over that
             * is the anti-alias; capped at 8 so a very high note stays cheap */
            const uint32_t span = ((m->inc >> 16) / 32u) * wcap;
            for (u = 0; u < nu; u++)
                a += wt_loaded(fpos_a + (float)((int32_t)(2 * u) - (int32_t)(nu - 1)) * (WT_DET / 4096.f), frame_a, span);
            a /= (int32_t)nu;
            b = wt_loaded((float)phb / 4294967296.f, frame_a, span) * p[P_E8] / 127;
        } else {    /* no loaded table: the harmonic oscs from E0 */
            uint32_t u;
            for (u = 0; u < nu; u++)
                a += wt_sample(wt_warp((uint32_t)p[P_E10], v->ph[0] + (uint32_t)((int32_t)(2 * u) - (int32_t)(nu - 1)) * (uint32_t)det, (uint32_t)(m->shape >> 8)), &p[P_E0], nh);
            a /= (int32_t)nu;
            b = wt_sample(phb, &p[P_E0], nh) * p[P_E8] / 127;   /* B: A's table at its own level */
        }
        /* the LFO's depth has no slot of its own (E10 is the warp): the top of E9's speed range
         * turns the modulation on, deep - so a preset at a low speed does not wobble */
        int32_t cutl = clamp(cut + ((wt_lfo(v, lfo_rate, (uint32_t)p[P_E11] / 5u) * (p[P_E9] > 96 ? 90 : 0)) >> 7), 0, 127 << 8);
        tsvf_coef(&fc, cutl, (int32_t)p[P_E6]);
        int32_t x = (a + b) * p[P_E2] / 256 + sub;
        {   /* the filter's mode (E11): one SVF, its taps */
            int32_t lp = tsvf_lp(&fc, x, &v->s[0], &v->s[1]);
            switch (p[P_E11] % 5) {                                   /* five modes, shape in the rest */
            case 1: out[i] = x - lp - ((x - lp) * (int32_t)p[P_E6]) / 128; break;   /* BP (the band's residue) */
            case 2: out[i] = x - lp; break;                                            /* HP */
            case 3: out[i] = x - ((x - lp) * (int32_t)p[P_E6]) / 64; break;             /* NOTCH */
            case 4: out[i] = lp - (x - lp); break;                                      /* PEAK (lp + hp = 2 lp - x) */
            default: out[i] = lp;
            }
            if (wp == 13u)                              /* AM: a unipolar multiplier (the other folded to 0..1) */
                out[i] = (int32_t)(((int64_t)out[i] * (((v->ph[2] >> 3) & 0xFFFF) + 32768)) >> 16);
            else if (wp == 14u)                         /* RM: the bipolar product, in 64 bits */
                out[i] = (int32_t)(((int64_t)out[i] * (int16_t)(v->ph[2] >> 3)) >> 15);
            v->s[7] = lp;                               /* OSC A's last (the (B) warps read it) */
        }
        v->ph[0] += m->inc;
        v->ph[1] += binc;
        v->ph[2] = (uint32_t)b;                          /* OSC B's last */
        sub = wt_sub((uint32_t)p[P_E5], v->ph[0] / 2u, &v->s[5]) * p[P_E4] / 256;   /* PINK uses s[5] and s[6] */
    }
}

/* the factory sounds: OSC A's harmonic levels, the mix, sub, offset, resonance, LFO speed/depth, mode */
/* the E block as wt_render reads it: E0 A harmonics, E1 A unison, E2 mix, E3 B offset, E4 sub level,
 * E5 sub shape, E6 resonance, E7 ENV 2 to cutoff, E8 B level, E9 LFO speed (over 96: the LFO is deep),
 * E10 warp, E11 filter mode */
#define WT_P2(n, h, mix, sub, off, res, spd, dep, mode) {n, {h, 0, mix, off, sub, 0, res, 0, 0, spd, dep, mode}, \
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
#define WT_P(n, h, mix, sub, off, res) WT_P2(n, h, mix, sub, off, res, 20, 0, 0)
static const preset_t WT_PRESETS[] = {
    WT_P("WT SAW", 127, 127, 0, 64, 40),
    WT_P("WT SQR", 100, 127, 0, 60, 40),
    WT_P("WT BELL", 90, 127, 0, 40, 60),
    WT_P2("WT WOBBLE", 127, 127, 0, 64, 50, 100, 0, 0),   /* the LFO on the cutoff, fast */
    WT_P2("WT BAND", 127, 127, 0, 40, 70, 20, 0, 1),      /* the band-pass */
    WT_P2("WT NOTCH", 127, 127, 0, 52, 60, 20, 0, 3),     /* the notch */
    {"WT SUB", {127, 0, 127, 64, 70, 2, 40, 0, 0, 20, 0, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
                                                         /* the square sub at 70 (E5 = SQR) */
    {"WT PEAK", {127, 0, 127, 64, 0, 0, 110, 0, 100, 20, 0, 4}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
                                                         /* the resonant peak (E11 = PEAK) */
    {"WT SYNC", {127, 0, 127, 64, 0, 0, 40, 0, 0, 20, 1, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
                                                         /* the SYNC warp (E10 = SYNC) */
    {"WT BEND-", {127, 0, 127, 64, 0, 0, 40, 0, 0, 20, 3, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
                                                         /* BEND- (E10 = 3) */
    {"WT FOLD", {127, 0, 127, 64, 0, 0, 40, 0, 0, 20, 5, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
                                                         /* the FOLD warp (E10 = 5) */
    {"WT PWM", {127, 0, 127, 64, 0, 0, 40, 0, 0, 20, 7, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
                                                         /* PWM (E10 = 7) */
    {"WT PD FM", {127, 0, 127, 64, 0, 0, 40, 0, 100, 20, 11, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
                                                         /* PD (B) with OSC B audible (E10 = 11) */
};

static const engine_t ENG_WT = {
    .name = "WTABLE",
    .cost = 150,
    .page_title = {"WT", "TONE"},
    .edit = {
        {"A H1", F_PCT, 0, 127, 127, 0, 0},   /* E0: the 8 harmonic levels of OSC A (E0-E7 are the table) */
        {"A UNI", F_INT, 1, 8, 1, 0, 0},      /* E1 */
        {"MIX", F_PCT, 0, 127, 127, 0, 0},     /* E2 */
        {"B OFF", F_PCT, 0, 127, 60, 0, 0},    /* E3 */
        {"SUB", F_PCT, 0, 127, 0, 0, 0},       /* E4 */
        {"SUB SH", F_ENUM, 0, 12, 0, N_WT_SUB, 0},  /* E5 (6+: the noise colours) */
        {"RES", F_PCT, 0, 127, 40, 0, 0},      /* E6 */
        {"ENV>F", F_PCT, 0, 127, 0, 0, 0},     /* E7: ENV 2 to cutoff */
        {"B LVL", F_PCT, 0, 127, 127, 0, 0},   /* E8: OSC B's level (B plays A's table) */
        {"LFO SPD", F_PCT, 0, 127, 20, 0, 0},  /* E9 */
        {"WARP", F_ENUM, 0, 14, 0, N_WT_WARP, 0},   /* E10 (the LFO's depth is fixed now) */
        {"FMODE", F_ENUM, 0, 19, 0, N_WT_FMODE, 0},   /* E11 */
    },
    .presets = WT_PRESETS,
    .npresets = NELEM(WT_PRESETS),
    .poly = 8,
    .note_on = wt_note_on,
    .render = wt_render,
    .block = wt_block,
    .knob = {P_E0, P_E2, P_E4, P_E6},
};
