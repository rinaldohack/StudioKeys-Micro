/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion */
/* WAVETABLE (Stage 6c+): reference-inspired clean-room wavetable engine.
 *
 * Dual wavetable oscillators (8 clean-room built-in multi-frame tables + XIP FSWT v1/v2 user table
 * in sample slot 0), unison (up to 8 on A, 4 on B) with detune/blend/stereo width, 26 phase & cross-
 * modulation warps, simultaneous SUB + NOISE generators, 9-mode filter (SVF LP12/BP12/HP12/NOTCH/
 * PEAK, 24 dB MG LP24, ACID ladder, damped COMB+/COMB-) with drive/fat/keytrack/routing/mix,
 * ENV 2 mod envelope, dual LFOs (FREE/RETRIG/ENV, 7 shapes, smooth, depth, dest), and 4 mod slots.
 * All per-sample DSP is integer/fixed-point (docs/WAVETABLE_REFERENCE.md). */

#define WT_POLY 8u
#define WT_HARM 8u
#define WT_NBUILTIN 16u
#define WT_NTABLE 17u            /* 0 = FSWT if loaded else BASIC, 1..16 = built-in 0..15 */
#define WT_NWARP 32u             /* 0..25 core + cross-mod, 26..31 REMAP curves */
#define WT_NFILT 12u             /* 0..8 core + comb, 9..11 LP6 / ALLPASS / FLANGE */
#define WT_NSUB 6u
#define WT_NNOISE 7u
#define WT_NLFO_SH 7u
#define WT_NLFO_MODE 3u
#define WT_NMOD_SRC 10u          /* 0..7 core, 8=CHAOS, 9=BEND */
#define WT_NMOD_DST 10u          /* 0..7 core, 8=WARP B, 9=PAN */
#define WT_PATCH_SIZE 64u
#define WT_COMB_LEN 64u

static const char *const N_WT_TABLES[WT_NTABLE] = {
    "FSWT/BSC", "BASIC", "ANALOG", "FORMANT", "FM BELL", "ACID", "PWM DIGI", "ORGAN", "FOLD",
    "HARMONIC", "VOCAL AI", "METALLIC", "SUPERSAW", "SUB HARM", "BIT STEP", "WAVEFOLD", "RESO SWP"
};

/* E11 legacy labels (kept for params.c / desk fallback compatibility; 0..4 = LP/BP/HP/NOTCH/PEAK). */
static const char *const N_WT_FMODE[] = {
    "LP", "BP", "HP", "NOTCH", "PEAK",
    "LP SIN", "BP SIN", "HP SIN", "NT SIN", "PK SIN",
    "LP TRI", "BP TRI", "HP TRI", "NT TRI", "PK TRI",
    "LP SAW", "BP SAW", "HP SAW", "NT SAW", "PK SAW"
};

/* Extended 12-mode filter names (wt_patch_t.flt_type). */
static const char *const N_WT_FILT[WT_NFILT] = {
    "MG LP 12", "MG LP 24", "BP 12", "HP 12", "NOTCH", "PEAK", "ACID", "COMB+", "COMB-",
    "LP 6", "ALLPASS", "FLANGE"
};

static const char *const N_WT_SUB[] = {
    "SIN", "TRI", "SQR", "SAW", "RRECT", "PULSE",
    "WHITE", "PINK", "BROWN", "BLUE", "CRUSH", "RADIO", "SID"
};

static const char *const N_WT_NOISE[WT_NNOISE] = {
    "WHITE", "PINK", "BROWN", "BLUE", "CRUSH", "RADIO", "SID"
};

/* The 32 warps, in stored order (0..14 Stage 6c, 15..25 extended, 26..31 REMAP curves). */
static const char *const N_WT_WARP[WT_NWARP] = {
    "OFF", "SYNC", "BEND+", "BEND-", "MIRR", "FOLD", "REV",
    "PWM", "ASYM+", "ASYM-", "QNTZ", "PD (B)", "FM (B)", "AM (B)", "RM (B)",
    "SYNC WIN", "SYNC 1/2", "BEND+/-", "ASYM+/-", "FLIP",
    "FM (SUB)", "AM (SUB)", "RM (SUB)", "FM (NOIS)", "AM (NOIS)", "RM (NOIS)",
    "RMAP 4SW", "RMAP 4TR", "RMAP KNE", "RMAP PK", "RMAP HLD", "RMAP SQR"
};

static const char *const N_WT_LFO_SH[WT_NLFO_SH] = {
    "SIN", "TRI", "SAW DN", "SAW UP", "SQR", "S&H", "EXP"
};

static const char *const N_WT_LFO_MODE[WT_NLFO_MODE] = {"FREE", "RETRIG", "ENV"};

static const char *const N_WT_MOD_SRC[WT_NMOD_SRC] = {
    "NONE", "ENV2", "LFO1", "LFO2", "VEL", "NOTE", "RAND", "MODW", "CHAOS", "BEND"
};

static const char *const N_WT_MOD_DST[WT_NMOD_DST] = {
    "NONE", "CUTOFF", "WT A", "WT B", "WARP", "PITCH", "RES", "LEVEL", "WARP B", "PAN"
};

/* ----------------------------------------------------- 64-byte patch --- */
typedef struct {
    uint8_t ver;            /* 0: 1 */
    uint8_t flags;          /* 1: bit0 = flt_keytrk, bit1 = sub_direct, bits 2..7 = base cutoff * 2 (0..126) */
    /* OSC A (2..15) */
    uint8_t a_table;        /* 2: 0..8 (0 = FSWT if loaded else built-in BASIC) */
    uint8_t a_pos;          /* 3: 0..127 */
    uint8_t a_warp;         /* 4: 0..25 */
    uint8_t a_warp_amt;     /* 5: 0..127 */
    uint8_t a_uni;          /* 6: 1..8 */
    uint8_t a_detune;       /* 7: 0..127 */
    uint8_t a_blend;        /* 8: 0..127 */
    uint8_t a_width;        /* 9: 0..127 */
    int8_t  a_oct;          /* 10: -4..+4 */
    int8_t  a_semi;         /* 11: -12..+12 */
    int8_t  a_fine;         /* 12: -64..+63 */
    int8_t  a_pan;          /* 13: -64..+63 */
    uint8_t a_level;        /* 14: 0..127 */
    uint8_t a_rand;         /* 15: 0..127 */
    /* OSC B (16..26) */
    uint8_t b_table;        /* 16: 0..8 */
    uint8_t b_pos;          /* 17: 0..127 */
    uint8_t b_warp;         /* 18: 0..25 */
    uint8_t b_warp_amt;     /* 19: 0..127 */
    uint8_t b_uni;          /* 20: 1..4 */
    uint8_t b_detune;       /* 21: 0..127 */
    int8_t  b_oct;          /* 22: -4..+4 */
    int8_t  b_semi;         /* 23: -12..+12 */
    int8_t  b_fine;         /* 24: -64..+63 */
    int8_t  b_pan;          /* 25: -64..+63 */
    uint8_t b_level;        /* 26: 0..127 */
    /* SUB (27..29) */
    uint8_t sub_shape;      /* 27: 0..5 */
    int8_t  sub_oct;        /* 28: -2..+2 */
    uint8_t sub_level;      /* 29: 0..127 */
    /* NOISE (30..32) */
    uint8_t noise_color;    /* 30: 0..6 */
    uint8_t noise_pitch;    /* 31: 0..127 */
    uint8_t noise_level;    /* 32: 0..127 */
    /* FILTER (33..39) */
    uint8_t flt_type;       /* 33: 0..8 */
    uint8_t flt_res;        /* 34: 0..127 */
    uint8_t flt_drive;      /* 35: 0..127 */
    uint8_t flt_fat;        /* 36: 0..127 */
    uint8_t flt_mix;        /* 37: 0..127 */
    int8_t  flt_env2;       /* 38: -64..+63 */
    uint8_t flt_route;      /* 39: bit0=A, bit1=B, bit2=N, bit3=S */
    /* ENV 2 (40..43) */
    uint8_t env2_atk;       /* 40: 0..127 */
    uint8_t env2_dec;       /* 41: 0..127 */
    uint8_t env2_sus;       /* 42: 0..127 */
    uint8_t env2_rel;       /* 43: 0..127 */
    /* LFO 1 & 2 (44..55) */
    uint8_t lfo_rate[2];    /* 44..45 */
    uint8_t lfo_shape[2];   /* 46..47: 0..6 */
    uint8_t lfo_mode[2];    /* 48..49: 0=FREE, 1=RETRIG, 2=ENV */
    uint8_t lfo_depth[2];   /* 50..51: 0..127 */
    uint8_t lfo_smooth[2];  /* 52..53: 0..127 */
    uint8_t lfo_dest[2];    /* 54..55: 0..7 */
    /* Mod matrix: 4 slots (56..63) */
    uint8_t mod_sd[4];      /* 56..59: low nibble = src (0..7), high nibble = dst (0..7) */
    int8_t  mod_amt[4];     /* 60..63: -64..+63 */
} wt_patch_t;

_Static_assert(sizeof(wt_patch_t) == WT_PATCH_SIZE, "wt_patch_t must be exactly 64 bytes");

/* Per-voice side state (small fixed pool indexed by v->sslot % WT_POLY). */
typedef struct {
    uint32_t ph_a[8];       /* OSC A unison phase accumulators */
    uint32_t ph_b[4];       /* OSC B unison phase accumulators */
    uint32_t ph_sub;        /* SUB oscillator phase */
    uint32_t lfo_ph[2];     /* LFO 1 & 2 phase */
    int32_t  lfo_step[2];   /* S&H step index */
    int32_t  lfo_hold[2];   /* S&H held value (-4096..4096) */
    int32_t  lfo_sm[2];     /* smoothed LFO output (-4096..4096) */
    int32_t  lfo_val[2];    /* last LFO output (-4096..4096) */
    uint8_t  lfo_done[2];   /* ENV mode finished flag */
    int32_t  env2;          /* Q20 ENV 2 level (0..1048576) */
    uint8_t  env2_stage;    /* 0 idle, 1 atk, 2 dec/sus, 3 rel */
    int32_t  f1a, f1b;      /* filter stage 1 state (LP12/BP/HP/NOTCH/PEAK or LP24a) */
    int32_t  f2a, f2b;      /* filter stage 2 state (LP24b/ACID) */
    int32_t  nstate[2];     /* noise LCG + filter/LFSR state */
    int32_t  n_hold;        /* pitched noise hold */
    uint32_t n_acc;         /* pitched noise phase */
    int32_t  last_a, last_b; /* previous OSC samples for cross-modulation */
    uint8_t  comb_pos;      /* circular index into wt_comb[part] */
} wt_vstate_t;

static wt_patch_t wt_patch[NPART];
static uint32_t wt_pgen[NPART];
static int16_t wt_last_e[NPART][12];
static uint8_t wt_e_valid[NPART];
static wt_vstate_t wt_vs[NPART][WT_POLY];
static int16_t wt_comb[NPART][WT_COMB_LEN];
static uint32_t wt_free_lfo[NPART][2];   /* FREE-mode global phase per part */
static int32_t wt_chaos_x[NPART];        /* bounded fixed-point chaotic attractor (-4096..4096) */
static int32_t wt_chaos_y[NPART];

/* ---- FSWT loaded table (Gate W: XIP user sample slot 0) ----
 * version 1: 8-bit 2048-sample frames, <=16; version 2: 16-bit LE 2048-sample frames, <=8;
 * version 3: the clean-room 6-level table layout (docs/WAVETABLE_REFERENCE.md): 256-sample frames in 6
 *   band-limited levels (256, 128, 64, 32, 32, 32 samples, up to 127, 63, 31, 15, 8, 4 harmonics),
 *   level-major, 544 B a frame, <=64 frames = 34,816 B (the 36 KiB slot holds it). */
#define WT_MAGIC 0x54575346u                         /* "FSWT" */
#define WT_DATA 512u                                 /* frames start at upload write window */
#define WT_MAXF 16u                                  /* version 1: 8-bit frames */
#define WT_MAXF16 8u                                 /* version 2: 16-bit LE frames */
#define WT_MAXF3 64u                                 /* version 3: 6-level frames */
#define WT_V3_FRAME 544u                             /* 256+128+64+32+32+32 */
#define WT_V3_LEVELS 6u
static const uint16_t WT_V3_SIZE[WT_V3_LEVELS] = {256u, 128u, 64u, 32u, 32u, 32u};
static const uint16_t WT_V3_CAP[WT_V3_LEVELS] = {127u, 63u, 31u, 15u, 8u, 4u};
/* floor(2^31 / cap): the most inc*wcap a level's harmonic cap tolerates (avoids a 64x64 multiply) */
static const uint32_t WT_V3_LIM[WT_V3_LEVELS] = {16909320u, 34087042u, 69273666u, 143165576u, 268435456u, 536870912u};
static const uint8_t WT_V3_SHIFT[WT_V3_LEVELS] = {24u, 25u, 26u, 27u, 27u, 27u};  /* 32 - log2(size) */
static const uint8_t *wt_frames;                     /* 0: no loaded FSWT table */
static uint32_t wt_nf, wt_gen, wt_w;                 /* wt_w: 1/2 = bytes per 2048-sample frame; 3 = 6-level */

static void wt_scan(void)
{
    const uint8_t *h = SMP_USER_XIP(0);
    uint32_t nf, maxf, span;
    if (wt_gen == smp_user_gen)
        return;
    wt_gen = smp_user_gen;
    wt_frames = 0;
    wt_nf = 0;
    if (h[0] != 'F' || h[1] != 'S' || h[2] != 'W' || h[3] != 'T' || h[4] < 1u || h[4] > 3u || h[5] != 0u)
        return;
    wt_w = h[4];
    maxf = wt_w == 3u ? WT_MAXF3 : wt_w == 2u ? WT_MAXF16 : WT_MAXF;
    nf = h[6];
    span = wt_w == 3u ? WT_V3_FRAME : 2048u * wt_w;
    if (!nf || nf > maxf || (uint32_t)nf * span > SMP_USER_SIZE - WT_DATA)
        return;
    wt_frames = h + WT_DATA;
    wt_nf = nf;
}

static inline uint32_t wt_part(const track_t *t)
{
    uint32_t p = (uint32_t)(t - trk);
    return p < NPART ? p : 0u;
}

static inline int32_t wt_clamp_i(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void wt_patch_init_default(wt_patch_t *wp)
{
    memset(wp, 0, sizeof *wp);
    wp->ver = 1u;
    wp->flags = 0x00u;
    wp->a_table = 0u;
    wp->a_pos = 0u;
    wp->a_warp = 0u;
    wp->a_warp_amt = 96u;
    wp->a_uni = 1u;
    wp->a_detune = 40u;
    wp->a_blend = 75u;
    wp->a_width = 96u;
    wp->a_level = 127u;
    wp->a_rand = 0u;
    wp->b_table = 0u;
    wp->b_pos = 0u;
    wp->b_warp = 0u;
    wp->b_warp_amt = 0u;
    wp->b_uni = 1u;
    wp->b_detune = 24u;
    wp->b_level = 0u;
    wp->sub_shape = 0u;
    wp->sub_oct = -1;
    wp->sub_level = 0u;
    wp->noise_color = 0u;
    wp->noise_pitch = 96u;
    wp->noise_level = 0u;
    wp->flt_type = 0u;
    wp->flt_res = 40u;
    wp->flt_drive = 0u;
    wp->flt_fat = 0u;
    wp->flt_mix = 127u;
    wp->flt_env2 = 0;
    wp->flt_route = 0x0Fu;   /* A | B | N | S */
    wp->env2_atk = 4u;
    wp->env2_dec = 50u;
    wp->env2_sus = 0u;
    wp->env2_rel = 35u;
    wp->lfo_rate[0] = 20u;
    wp->lfo_shape[0] = 5u;   /* S&H (legacy default) */
    wp->lfo_mode[0] = 0u;
    wp->lfo_depth[0] = 0u;
    wp->lfo_smooth[0] = 0u;
    wp->lfo_dest[0] = 1u;    /* CUTOFF */
    wp->lfo_rate[1] = 36u;
    wp->lfo_shape[1] = 0u;   /* SIN */
    wp->lfo_mode[1] = 1u;    /* RETRIG */
    wp->lfo_depth[1] = 0u;
    wp->lfo_smooth[1] = 0u;
    wp->lfo_dest[1] = 2u;    /* WT A POS */
}

static void wt_patch_clamp(wt_patch_t *wp)
{
    uint32_t i;
    wp->ver = 1u;
    wp->flags &= 0xFFu;
    wp->a_table = (uint8_t)(wp->a_table < WT_NTABLE ? wp->a_table : 0u);
    wp->a_pos &= 127u;
    wp->a_warp = (uint8_t)(wp->a_warp < WT_NWARP ? wp->a_warp : 0u);
    wp->a_warp_amt &= 127u;
    wp->a_uni = (uint8_t)wt_clamp_i(wp->a_uni, 1, 8);
    wp->a_detune &= 127u;
    wp->a_blend &= 127u;
    wp->a_width &= 127u;
    wp->a_oct = (int8_t)wt_clamp_i(wp->a_oct, -4, 4);
    wp->a_semi = (int8_t)wt_clamp_i(wp->a_semi, -12, 12);
    wp->a_fine = (int8_t)wt_clamp_i(wp->a_fine, -64, 63);
    wp->a_pan = (int8_t)wt_clamp_i(wp->a_pan, -64, 63);
    wp->a_level &= 127u;
    wp->a_rand &= 127u;

    wp->b_table = (uint8_t)(wp->b_table < WT_NTABLE ? wp->b_table : 0u);
    wp->b_pos &= 127u;
    wp->b_warp = (uint8_t)(wp->b_warp < WT_NWARP ? wp->b_warp : 0u);
    wp->b_warp_amt &= 127u;
    wp->b_uni = (uint8_t)wt_clamp_i(wp->b_uni, 1, 4);
    wp->b_detune &= 127u;
    wp->b_oct = (int8_t)wt_clamp_i(wp->b_oct, -4, 4);
    wp->b_semi = (int8_t)wt_clamp_i(wp->b_semi, -12, 12);
    wp->b_fine = (int8_t)wt_clamp_i(wp->b_fine, -64, 63);
    wp->b_pan = (int8_t)wt_clamp_i(wp->b_pan, -64, 63);
    wp->b_level &= 127u;

    wp->sub_shape = (uint8_t)(wp->sub_shape < WT_NSUB ? wp->sub_shape : 0u);
    wp->sub_oct = (int8_t)wt_clamp_i(wp->sub_oct, -2, 2);
    wp->sub_level &= 127u;

    wp->noise_color = (uint8_t)(wp->noise_color < WT_NNOISE ? wp->noise_color : 0u);
    wp->noise_pitch &= 127u;
    wp->noise_level &= 127u;

    wp->flt_type = (uint8_t)(wp->flt_type < WT_NFILT ? wp->flt_type : 0u);
    wp->flt_res &= 127u;
    wp->flt_drive &= 127u;
    wp->flt_fat &= 127u;
    wp->flt_mix &= 127u;
    wp->flt_env2 = (int8_t)wt_clamp_i(wp->flt_env2, -64, 63);
    wp->flt_route &= 0x0Fu;

    wp->env2_atk &= 127u;
    wp->env2_dec &= 127u;
    wp->env2_sus &= 127u;
    wp->env2_rel &= 127u;

    for (i = 0; i < 2u; i++) {
        wp->lfo_rate[i] &= 127u;
        wp->lfo_shape[i] = (uint8_t)(wp->lfo_shape[i] < WT_NLFO_SH ? wp->lfo_shape[i] : 0u);
        wp->lfo_mode[i] = (uint8_t)(wp->lfo_mode[i] < WT_NLFO_MODE ? wp->lfo_mode[i] : 0u);
        wp->lfo_depth[i] &= 127u;
        wp->lfo_smooth[i] &= 127u;
        wp->lfo_dest[i] = (uint8_t)(wp->lfo_dest[i] < WT_NMOD_DST ? wp->lfo_dest[i] : 0u);
    }
    for (i = 0; i < 4u; i++) {
        uint8_t s = wp->mod_sd[i] & 0x0Fu;
        uint8_t d = (wp->mod_sd[i] >> 4) & 0x0Fu;
        if (s >= WT_NMOD_SRC) s = 0u;
        if (d >= WT_NMOD_DST) d = 0u;
        wp->mod_sd[i] = (uint8_t)(s | (d << 4));
        wp->mod_amt[i] = (int8_t)wt_clamp_i(wp->mod_amt[i], -64, 63);
    }
}

/* Map legacy E11 mode (0..4) to extended flt_type (0..8). */
static uint8_t wt_e11_to_flt(int16_t e11)
{
    static const uint8_t kMap[5] = {0u, 2u, 3u, 4u, 5u};   /* LP12, BP12, HP12, NOTCH, PEAK */
    return kMap[(uint32_t)(e11 < 0 ? 0 : e11) % 5u];
}

static uint8_t wt_flt_to_e11_mode(uint8_t ft)
{
    switch (ft) {
    case 2u: return 1u;   /* BP */
    case 3u: return 2u;   /* HP */
    case 4u: return 3u;   /* NOTCH */
    case 5u: return 4u;   /* PEAK */
    default: return 0u;   /* LP */
    }
}

static uint8_t wt_e11_to_lfo_sh(int16_t e11)
{
    uint32_t sh = (uint32_t)(e11 < 0 ? 0 : e11) / 5u;
    switch (sh & 3u) {
    case 1u: return 0u;   /* SIN */
    case 2u: return 1u;   /* TRI */
    case 3u: return 2u;   /* SAW DN */
    default: return 5u;   /* S&H */
    }
}

static void wt_sync_from_e(track_t *t)
{
    uint32_t tr = wt_part(t), i;
    wt_patch_t *wp = &wt_patch[tr];
    const int16_t *p = t->p;
    int first = !wt_e_valid[tr];
    if (wp->ver != 1u) {
        wt_patch_init_default(wp);
        first = 1;
    }
    for (i = 0; i < 12u; i++) {
        if (!first && p[P_E0 + i] == wt_last_e[tr][i])
            continue;
        int16_t v = p[P_E0 + i];
        wt_last_e[tr][i] = v;
        switch (i) {
        case 0u:
            if (!wt_frames && wp->a_table == 0u)
                wp->a_pos = (uint8_t)wt_clamp_i(v, 0, 127);
            break;
        case 1u:
            wp->a_uni = (uint8_t)wt_clamp_i((v & 7) + 1, 1, 8);
            break;
        case 2u:
            wp->a_level = (uint8_t)wt_clamp_i(v, 0, 127);
            break;
        case 3u:
            if (wt_frames)
                wp->a_pos = (uint8_t)wt_clamp_i(v, 0, 127);
            else
                wp->b_pos = (uint8_t)wt_clamp_i(v, 0, 127);
            break;
        case 4u:
            if (p[P_E5] >= 6) {
                wp->noise_level = (uint8_t)wt_clamp_i(v, 0, 127);
                if (!first) wp->sub_level = 0u;
            } else {
                wp->sub_level = (uint8_t)wt_clamp_i(v, 0, 127);
                if (!first) wp->noise_level = 0u;
            }
            break;
        case 5u:
            if (v >= 6) {
                wp->noise_color = (uint8_t)wt_clamp_i(v - 6, 0, (int32_t)WT_NNOISE - 1);
                if (p[P_E4] > 0) {
                    wp->noise_level = (uint8_t)wt_clamp_i(p[P_E4], 0, 127);
                    wp->sub_level = 0u;
                }
            } else {
                wp->sub_shape = (uint8_t)wt_clamp_i(v, 0, (int32_t)WT_NSUB - 1);
                if (p[P_E4] > 0) {
                    wp->sub_level = (uint8_t)wt_clamp_i(p[P_E4], 0, 127);
                    wp->noise_level = 0u;
                }
            }
            break;
        case 6u:
            wp->flt_res = (uint8_t)wt_clamp_i(v, 0, 127);
            break;
        case 7u:
            wp->flt_env2 = (int8_t)wt_clamp_i(v / 2, -64, 63);
            break;
        case 8u:
            wp->b_level = (uint8_t)wt_clamp_i(v, 0, 127);
            break;
        case 9u:
            wp->lfo_rate[0] = (uint8_t)wt_clamp_i(v, 0, 127);
            if (v > 96) {
                wp->lfo_dest[0] = 1u;   /* CUTOFF */
                wp->lfo_depth[0] = 90u;
            } else if (v <= 96 && wp->lfo_depth[0] == 90u && wp->lfo_dest[0] == 1u) {
                wp->lfo_depth[0] = 0u;
            }
            break;
        case 10u:
            wp->a_warp = (uint8_t)((v < 0 ? 0 : (uint32_t)v) % WT_NWARP);
            if (wp->a_warp > 0u && wp->a_warp_amt == 0u)
                wp->a_warp_amt = 96u;
            break;
        case 11u:
            wp->flt_type = wt_e11_to_flt(v);
            wp->lfo_shape[0] = wt_e11_to_lfo_sh(v);
            break;
        }
    }
    if (first) {
        for (i = 0; i < 12u; i++)
            wt_last_e[tr][i] = p[P_E0 + i];
        wt_e_valid[tr] = 1u;
    }
}

static void wt_mirror_to_e(track_t *t)
{
    uint32_t tr = wt_part(t), i;
    const wt_patch_t *wp = &wt_patch[tr];
    t->p[P_E0] = (int16_t)wp->a_pos;
    t->p[P_E1] = (int16_t)(wp->a_uni - 1u);
    t->p[P_E2] = (int16_t)wp->a_level;
    t->p[P_E3] = (int16_t)(wt_frames ? wp->a_pos : wp->b_pos);
    if (wp->noise_level > wp->sub_level && wp->noise_level > 0u) {
        t->p[P_E4] = (int16_t)wp->noise_level;
        t->p[P_E5] = (int16_t)(6u + wp->noise_color);
    } else {
        t->p[P_E4] = (int16_t)wp->sub_level;
        t->p[P_E5] = (int16_t)wp->sub_shape;
    }
    t->p[P_E6] = (int16_t)wp->flt_res;
    t->p[P_E7] = (int16_t)wt_clamp_i((int32_t)wp->flt_env2 * 2, 0, 127);
    t->p[P_E8] = (int16_t)wp->b_level;
    t->p[P_E9] = (int16_t)wp->lfo_rate[0];
    t->p[P_E10] = (int16_t)wp->a_warp;
    t->p[P_E11] = (int16_t)wt_flt_to_e11_mode(wp->flt_type);
    for (i = 0; i < 12u; i++)
        wt_last_e[tr][i] = t->p[P_E0 + i];
    wt_e_valid[tr] = 1u;
}

static int wt_patch_load(track_t *t, const uint8_t *buf, uint32_t len)
{
    uint32_t tr;
    if (!t || !buf || len < WT_PATCH_SIZE)
        return -1;
    tr = wt_part(t);
    memcpy(&wt_patch[tr], buf, WT_PATCH_SIZE);
    wt_patch_clamp(&wt_patch[tr]);
    wt_mirror_to_e(t);
    wt_pgen[tr]++;
    return 0;
}

static int wt_patch_get(const track_t *t, uint8_t *out, uint32_t cap)
{
    uint32_t tr;
    if (!t || !out || cap < WT_PATCH_SIZE)
        return -1;
    tr = wt_part(t);
    if (wt_patch[tr].ver != 1u)
        wt_patch_init_default(&wt_patch[tr]);
    memcpy(out, &wt_patch[tr], WT_PATCH_SIZE);
    return (int)WT_PATCH_SIZE;
}

/* Canonical 7-bit split codec (64 bytes -> 128 bytes of 0..127 for SysEx and FUN8 project slots). */
static void wt_patch_pack7(const uint8_t p[WT_PATCH_SIZE], uint8_t out[WT_PATCH_SIZE * 2u])
{
    uint32_t i;
    for (i = 0; i < WT_PATCH_SIZE; i++) {
        out[2u * i] = (uint8_t)(p[i] & 0x7Fu);
        out[2u * i + 1u] = (uint8_t)(p[i] >> 7);
    }
}

static void wt_patch_unpack7(const uint8_t in[WT_PATCH_SIZE * 2u], uint8_t p[WT_PATCH_SIZE])
{
    uint32_t i;
    for (i = 0; i < WT_PATCH_SIZE; i++)
        p[i] = (uint8_t)((in[2u * i] & 0x7Fu) | ((in[2u * i + 1u] & 1u) << 7));
}

/* ----------------------------------------------------- 26 warps -------- */
/* Phase-domain warps (0..10, 15..19). amt 0..127 (0 = identity). */
static inline uint32_t wt_warp(uint32_t warp, uint32_t ph, uint32_t amt)
{
    const int64_t a = amt;
    if (!amt)
        return ph;
    switch (warp % WT_NWARP) {
    case 1:                                      /* SYNC */
        return (uint32_t)(((uint64_t)ph * (127u + amt * 3u) / 127u) & 0xFFFFFFFFu);
    case 2:                                      /* BEND+ */
        return (uint32_t)((uint64_t)ph + (uint64_t)(ph >> 1) * amt / 127u);
    case 3:                                      /* BEND- */
        return (uint32_t)((uint64_t)ph - (uint64_t)(ph >> 1) * amt / 127u);
    case 4: {                                    /* MIRR */
        const int64_t tgt = ph < 0x80000000u ? (int64_t)ph : (int64_t)0x100000000ll - (int64_t)ph;
        return (uint32_t)((int64_t)ph + (tgt - (int64_t)ph) * a / 127);
    }
    case 5: {                                    /* FOLD */
        const uint32_t h = ph & 0x7FFFFFFFu;
        const uint32_t f = h < 0x40000000u ? h * 2u : (0x7FFFFFFFu - h) * 2u;
        return (uint32_t)((int64_t)ph + ((int64_t)f - (int64_t)ph) * a / 127);
    }
    case 6:                                      /* REV */
        return (uint32_t)((int64_t)ph + ((int64_t)0xFFFFFFFFll - 2ll * (int64_t)ph) * a / 127);
    case 7: {                                    /* PWM */
        const uint32_t w = (uint32_t)(0x80000000ll * 127 / (127 + a * 2));
        if (ph < w)
            return (uint32_t)((uint64_t)ph * 0x80000000u / (w ? w : 1u));
        return 0x80000000u + (uint32_t)(((uint64_t)ph - w) * 0x80000000u / (uint64_t)(0x100000000ll - w));
    }
    case 8: {                                    /* ASYM+ */
        const uint32_t sq = (uint32_t)((uint64_t)ph * ph >> 32);
        return (uint32_t)((int64_t)ph + ((int64_t)sq - (int64_t)ph) * a / 127);
    }
    case 9: {                                    /* ASYM- */
        const uint32_t q = 0xFFFFFFFFu - ph;
        const uint32_t sq = (uint32_t)((uint64_t)q * q >> 32);
        return 0xFFFFFFFFu - (uint32_t)((int64_t)q + ((int64_t)sq - (int64_t)q) * a / 127);
    }
    case 10: {                                   /* QNTZ */
        const uint32_t steps = 4u + (127u - amt) / 4u;
        const uint32_t st = 0xFFFFFFFFu / steps;
        const uint32_t q = (ph / st) * st;
        return (uint32_t)((int64_t)ph + ((int64_t)q - (int64_t)ph) * a / 127);
    }
    case 15:                                     /* SYNC WIN (window applied by caller) */
    case 16:                                     /* SYNC 1/2 (half-window applied by caller) */
        return (uint32_t)(((uint64_t)ph * (127u + amt * 4u) / 127u) & 0xFFFFFFFFu);
    case 17: {                                   /* BEND+/- (S-curve: stretch middle, squeeze edges) */
        int32_t s = (int32_t)(ph >> 16) - 32768;         /* -32768..32767 */
        int32_t abs_s = s < 0 ? -s : s;
        int32_t curve = (int32_t)((int64_t)s * (32768 + abs_s) >> 16);
        int32_t bend = s + (int32_t)(((int64_t)(curve - s) * a) / 127);
        return (uint32_t)(wt_clamp_i(bend + 32768, 0, 65535) << 16);
    }
    case 18: {                                   /* ASYM+/- (bipolar skew around 0.5) */
        const uint32_t half = 0x80000000u;
        if (ph < half) {
            uint32_t u = ph << 1;
            uint32_t sq = (uint32_t)((uint64_t)u * u >> 32);
            return ((uint32_t)((int64_t)u + ((int64_t)sq - (int64_t)u) * a / 127)) >> 1;
        } else {
            uint32_t u = (ph - half) << 1;
            uint32_t q = 0xFFFFFFFFu - u;
            uint32_t sq = (uint32_t)((uint64_t)q * q >> 32);
            return half + ((0xFFFFFFFFu - (uint32_t)((int64_t)q + ((int64_t)sq - (int64_t)q) * a / 127)) >> 1);
        }
    }
    case 26: {                                   /* RMAP 4SAW: 4-ramp transfer curve */
        uint32_t tgt = ph * 4u;
        return (uint32_t)((int64_t)ph + ((int64_t)tgt - (int64_t)ph) * a / 127);
    }
    case 27: {                                   /* RMAP 4TRI: 4-cycle triangle transfer curve */
        uint32_t seg = (ph >> 29) & 7u;
        uint32_t rem = (ph << 3);
        uint32_t tgt = (seg & 1u) ? (0xFFFFFFFFu - rem) : rem;
        return (uint32_t)((int64_t)ph + ((int64_t)tgt - (int64_t)ph) * a / 127);
    }
    case 28: {                                   /* RMAP KNEE: sharp elbow at 25% */
        uint32_t tgt = ph < 0x40000000u ? (ph * 3u) : (0xC0000000u + ((ph - 0x40000000u) / 3u));
        return (uint32_t)((int64_t)ph + ((int64_t)tgt - (int64_t)ph) * a / 127);
    }
    case 29: {                                   /* RMAP PEAK: arched peak back to 0 */
        uint32_t tgt = ph < 0x80000000u ? (ph << 1) : ((0xFFFFFFFFu - ph) << 1);
        return (uint32_t)((int64_t)ph + ((int64_t)tgt - (int64_t)ph) * a / 127);
    }
    case 30: {                                   /* RMAP HOLD: held plateau across middle 50% */
        uint32_t tgt = ph < 0x40000000u ? (ph << 1) : (ph > 0xC0000000u ? (0x80000000u + ((ph - 0xC0000000u) << 1)) : 0x80000000u);
        return (uint32_t)((int64_t)ph + ((int64_t)tgt - (int64_t)ph) * a / 127);
    }
    case 31: {                                   /* RMAP SQR: 8-step square staircase */
        uint32_t st = ph & 0xE0000000u;
        uint32_t tgt = (ph & 0x10000000u) ? (st | 0x1FFFFFFFu) : st;
        return (uint32_t)((int64_t)ph + ((int64_t)tgt - (int64_t)ph) * a / 127);
    }
    default:
        return ph;
    }
}

/* Amplitude post-warp for SYNC WIN (15), SYNC 1/2 (16), and FLIP (19). */
static inline int32_t wt_warp_amp(uint32_t warp, uint32_t orig_ph, uint32_t amt, int32_t s)
{
    if (!amt)
        return s;
    switch (warp % WT_NWARP) {
    case 15: {                                   /* SYNC WIN: Hann-like triangle window */
        uint32_t w = orig_ph < 0x80000000u ? (orig_ph >> 16) : ((0xFFFFFFFFu - orig_ph) >> 16);
        int32_t win = (int32_t)(w >> 1);         /* 0..16383 */
        int32_t mix = (int32_t)amt;
        int32_t g = 32767 - (((32767 - (win * 2)) * mix) / 127);
        return (int32_t)(((int64_t)s * g) >> 15);
    }
    case 16: {                                   /* SYNC 1/2: fade out in second half only */
        int32_t g = 32767;
        if (orig_ph >= 0x80000000u) {
            uint32_t w = (0xFFFFFFFFu - orig_ph) >> 16;   /* 32767..0 */
            g = 32767 - (((32767 - (int32_t)w) * (int32_t)amt) / 127);
        }
        return (int32_t)(((int64_t)s * g) >> 15);
    }
    case 19:                                     /* FLIP: invert second half crossfaded by amt */
        if (orig_ph & 0x80000000u)
            return s - (int32_t)(((int64_t)s * 2 * (int64_t)amt) / 127);
        return s;
    default:
        return s;
    }
}

/* Warp slope factor for harmonic/box-filter anti-aliasing (computed once per block). */
static uint32_t wt_warp_cap(uint32_t w, uint32_t amt)
{
    uint32_t x, mx = 0;
    if (!w || !amt || (w >= 11u && w <= 14u) || (w >= 19u && w <= 25u))
        return 1u;
    for (x = 0; x < 64u; x++) {
        const uint32_t a = x << 26, b = a + (1u << 26);
        const int32_t d = (int32_t)(wt_warp(w, b, amt) - wt_warp(w, a, amt));
        const uint32_t s = d < 0 ? (uint32_t)0 - (uint32_t)d : (uint32_t)d;
        if (s > mx) mx = s;
    }
    mx = (mx + (1u << 25)) >> 26;
    return mx < 1u ? 1u : (mx > 4u ? 4u : mx);
}

/* ----------------------------------------------------- sub & noise ----- */
static inline int32_t wt_sub_osc(uint32_t shape, uint32_t ph)
{
    switch (shape % WT_NSUB) {
    case 1: {                                    /* TRI */
        const int32_t a = ((int32_t)(ph >> 16) + 16384) & 0xFFFF;
        return ((a < 32768 ? a : 65535 - a) - 16384) * 2;
    }
    case 2: return (ph & 0x80000000u) ? -28000 : 28000;   /* SQR */
    case 3: return (int32_t)(ph >> 16) - 32768;           /* SAW */
    case 4: {                                    /* RRECT */
        const int32_t edge = 0x08000000;
        const int32_t q = (ph & 0x80000000u) ? -28000 : 28000;
        const int32_t d = (int32_t)(ph & 0x7FFFFFFFu);
        const int32_t to = d < edge ? d : 0x7FFFFFFF - d;
        return to < edge ? (int32_t)((int64_t)q * to / edge) : q;
    }
    case 5: return ph < 0x40000000u ? 28000 : -28000;     /* PULSE 25% */
    default: return osc_sine(ph);                         /* SIN */
    }
}

static inline int32_t wt_noise_gen(uint32_t color, int32_t *st, uint32_t pitch,
                                   uint32_t *acc, int32_t *hold)
{
    uint32_t step = 0x08000000u + (uint32_t)pitch * 0x01E00000u;
    uint32_t prev = *acc;
    *acc += step;
    if (*acc > prev && pitch < 120u)
        return *hold;
    switch (color % WT_NNOISE) {
    case 1: {                                    /* PINK */
        st[0] = (int32_t)((uint32_t)st[0] * 1664525u + 1013904223u);
        int32_t w = (int32_t)((uint32_t)st[0] >> 16) - 32768;
        st[1] += (w - st[1]) >> 2;
        *hold = st[1] * 2;
        break;
    }
    case 2: {                                    /* BROWN */
        st[0] = (int32_t)((uint32_t)st[0] * 1664525u + 1013904223u);
        int32_t w = (int32_t)((uint32_t)st[0] >> 16) - 32768;
        st[1] = (st[1] + (w >> 3)) * 255 / 256;
        *hold = wt_clamp_i(st[1] * 2, -32767, 32767);
        break;
    }
    case 3: {                                    /* BLUE */
        int32_t w = (int32_t)((uint32_t)st[0] >> 16) - 32768;
        st[0] = (int32_t)((uint32_t)st[0] * 1664525u + 1013904223u);
        int32_t d = (w - st[1]) >> 1;
        st[1] = w;
        *hold = wt_clamp_i(d, -32767, 32767);
        break;
    }
    case 4: {                                    /* CRUSH */
        if (((uint32_t)st[1]++ & 7u) == 0u)
            st[0] = (int32_t)((uint32_t)st[0] * 1664525u + 1013904223u);
        *hold = (int32_t)((uint32_t)st[0] >> 16 & ~0x1FFFu) - 32768;
        break;
    }
    case 5: {                                    /* RADIO */
        st[0] = (int32_t)((uint32_t)st[0] * 1664525u + 1013904223u);
        int32_t w = (int32_t)((uint32_t)st[0] >> 16) - 32768;
        *hold = (((uint32_t)st[1]++ >> 9) & 1u) ? w : (w >> 4);
        break;
    }
    case 6: {                                    /* SID LFSR */
        uint32_t r = (uint32_t)st[1];
        if ((r & 3u) == 0u) {
            uint32_t l = (r >> 2) ? (r >> 2) : 1u;
            l = (l >> 1) ^ ((l & 1u) ? 0xB400u : 0u);
            r = (l << 2) | 1u;
        } else {
            r++;
        }
        st[1] = (int32_t)r;
        *hold = ((r >> 2) & 1u) ? 24576 : -24576;
        break;
    }
    default:                                     /* WHITE */
        st[0] = (int32_t)((uint32_t)st[0] * 1664525u + 1013904223u);
        *hold = (int32_t)((uint32_t)st[0] >> 16) - 32768;
        break;
    }
    return *hold;
}

/* Legacy Stage 6c unit-test wrappers (+-4096 scale sub/noise, 4-shape LFO, 8-harmonic sum). */
static inline int32_t wt_sub(uint32_t shape, uint32_t ph, int32_t *st)
{
    uint32_t s = shape % 13u;
    switch (s) {
    case 1u: {
        const int32_t a = ((int32_t)(ph >> 16) + 16384) & 0xFFFF;
        return ((a < 32768 ? a : 65535 - a) - 16384) / 4;
    }
    case 2u: return (ph & 0x80000000u) ? -4096 : 4096;
    case 3u: return ((int32_t)(ph >> 16) - 0x8000) / 8;
    case 5u: return (ph < 0x40000000u) ? 4096 : -4096;
    default:
        if (s < WT_NSUB)
            return wt_clamp_i(wt_sub_osc(s, ph) >> 3, -4096, 4096);
        {
            uint32_t acc = 0u;
            int32_t hold = 0;
            return wt_clamp_i(wt_noise_gen(s - WT_NSUB, st, 127u, &acc, &hold) >> 3, -4096, 4096);
        }
    }
}

static inline int32_t wt_sample(uint32_t ph, const int16_t *lv, uint32_t nh)
{
    int32_t s = 0;
    uint32_t k;
    for (k = 0; k < nh; k++)
        s += lv[k] * osc_sine(ph * (k + 1u));
    return s / 127;
}

/* ----------------------------------------------------- 8 built-in tables */
static inline int32_t wt_lerp_i(int32_t a, int32_t b, int32_t frac_q7)
{
    return a + (((b - a) * frac_q7) >> 7);
}

static inline int32_t wt_sum_harm(uint32_t ph, const uint8_t *amp, uint32_t nh)
{
    int32_t s = 0, norm = 0;
    uint32_t k;
    for (k = 0; k < nh; k++) {
        uint32_t a = amp[k];
        if (!a) continue;
        s += ((int32_t)a * osc_sine(ph * (k + 1u))) >> 7;
        norm += (int32_t)a;
    }
    return norm > 128 ? (int32_t)((int64_t)s * 128 / norm) : s;
}

static int32_t wt_builtin_sample(uint32_t tbl, uint32_t ph, uint32_t frame_q7, uint32_t nh)
{
    const uint32_t f = frame_q7 > 127u ? 127u : frame_q7;
    if (nh > WT_HARM) nh = WT_HARM;
    if (nh < 1u) nh = 1u;

    switch (tbl % WT_NBUILTIN) {
    case 0: {   /* BASIC: Sine -> Tri -> Saw -> Square -> 15% Pulse */
        int32_t seg = (int32_t)(f * 4u);
        int32_t idx = seg >> 7;
        int32_t frac = seg & 127;
        int32_t w0 = 0, w1 = 0;
        int32_t s_sin = osc_sine(ph);
        int32_t s_tri = wt_sub_osc(1u, ph);
        int32_t s_saw = ((int32_t)(ph >> 16) - 32768);
        int32_t s_sqr = (ph & 0x80000000u) ? -28000 : 28000;
        int32_t s_pls = (ph < 0x26666666u) ? 28000 : -28000;
        if (idx <= 0) { w0 = s_sin; w1 = s_tri; }
        else if (idx == 1) { w0 = s_tri; w1 = s_saw; }
        else if (idx == 2) { w0 = s_saw; w1 = s_sqr; }
        else { w0 = s_sqr; w1 = s_pls; if (idx > 3) frac = 127; }
        return wt_lerp_i(w0, w1, frac);
    }
    case 1: {   /* ANALOG: warm saw -> dual-peak saw -> hollow odd -> bright acid */
        static const uint8_t K[4][8] = {
            {127, 64, 42, 30, 22, 16, 12, 8},
            {110, 96, 84, 70, 56, 44, 30, 20},
            {120, 12, 100, 10, 76, 8, 52, 6},
            {100, 80, 96, 88, 110, 96, 80, 72},
        };
        int32_t seg = (int32_t)(f * 3u), idx = seg >> 7, frac = seg & 127;
        uint32_t i1 = (uint32_t)(idx < 3 ? idx + 1 : 3);
        int32_t a = wt_sum_harm(ph, K[idx < 3 ? idx : 3], nh);
        int32_t b = wt_sum_harm(ph, K[i1], nh);
        return wt_lerp_i(a, b, frac);
    }
    case 2: {   /* FORMANT: Oo -> Oh -> Ah -> Eh -> Ee */
        static const uint8_t V[5][8] = {
            {127, 50, 12, 6, 4, 2, 2, 2},
            {100, 120, 60, 18, 8, 4, 2, 2},
            {70, 90, 127, 100, 48, 22, 10, 6},
            {60, 110, 40, 32, 96, 127, 70, 30},
            {80, 36, 14, 18, 40, 80, 127, 110},
        };
        int32_t seg = (int32_t)(f * 4u), idx = seg >> 7, frac = seg & 127;
        uint32_t i0 = (uint32_t)(idx < 4 ? idx : 4);
        uint32_t i1 = (uint32_t)(idx < 4 ? idx + 1 : 4);
        return wt_lerp_i(wt_sum_harm(ph, V[i0], nh), wt_sum_harm(ph, V[i1], nh), frac);
    }
    case 3: {   /* FM BELL: pure -> 2:1 -> 3:1/5:1 -> glassy metallic */
        int32_t mod1 = osc_sine(ph * 2u);
        int32_t mod2 = osc_sine(ph * 3u + (uint32_t)(osc_sine(ph * 5u) << 12));
        int32_t amt1 = (int32_t)f * 26000 / 127;
        int32_t amt2 = f > 48u ? (int32_t)(f - 48u) * 32000 / 79 : 0;
        int32_t car = osc_sine(ph + (uint32_t)(mod1 * (amt1 >> 4)) + (uint32_t)(mod2 * (amt2 >> 5)));
        return car;
    }
    case 4: {   /* ACID: soft fundamental -> resonant mid -> saturated saw-sqr */
        int32_t base = ((int32_t)(ph >> 16) - 32768);
        int32_t res_p = osc_sine(ph * (2u + (f >> 5)));
        int32_t sat = softclip((base * (128 + (int32_t)f * 2)) >> 7);
        int32_t mix = ((sat * 3) + ((res_p * (int32_t)f) >> 7)) >> 2;
        return wt_clamp_i(mix, -32767, 32767);
    }
    case 5: {   /* PWM DIGI: continuous PW + stepped digital overtone */
        uint32_t pw = 0x18000000u + (f * 0x01A00000u);
        int32_t pls = ph < pw ? 24000 : -24000;
        uint32_t st = ph & 0xE0000000u;
        int32_t dig = osc_sine(st * 2u) >> 1;
        return wt_lerp_i(pls, dig + (pls >> 1), (int32_t)f);
    }
    case 6: {   /* ORGAN: drawbar morph */
        static const uint8_t O[4][8] = {
            {127, 0, 0, 0, 0, 0, 0, 0},
            {127, 100, 80, 0, 0, 0, 0, 0},
            {127, 90, 110, 80, 0, 60, 0, 0},
            {127, 110, 120, 100, 90, 100, 80, 110},
        };
        int32_t seg = (int32_t)(f * 3u), idx = seg >> 7, frac = seg & 127;
        uint32_t i0 = (uint32_t)(idx < 3 ? idx : 3);
        uint32_t i1 = (uint32_t)(idx < 3 ? idx + 1 : 3);
        return wt_lerp_i(wt_sum_harm(ph, O[i0], nh), wt_sum_harm(ph, O[i1], nh), frac);
    }
    case 7: {   /* FOLD: wavefolded sine 1x -> 3.5x */
        int32_t s = osc_sine(ph);
        int32_t drive = 32768 + (int32_t)f * 640;
        int32_t x = (int32_t)(((int64_t)s * drive) >> 15);
        while (x > 32767 || x < -32768) {
            if (x > 32767) x = 65534 - x;
            else if (x < -32768) x = -65536 - x;
        }
        return softclip(x);
    }
    case 8: {   /* HARMONIC: additive harmonic series sweep 1..8 */
        uint8_t h[8];
        uint32_t k, center = (f * 7u) >> 7;
        for (k = 0; k < 8u; k++) {
            int32_t dist = (int32_t)k - (int32_t)center;
            if (dist < 0) dist = -dist;
            h[k] = (uint8_t)(dist == 0 ? 127 : (dist == 1 ? 84 : (dist == 2 ? 36 : (k == 0 ? 64 : 10))));
        }
        return wt_sum_harm(ph, h, nh);
    }
    case 9: {   /* VOCAL AI: two-formant A-E-I-O-U vowel sweep */
        static const uint8_t VW[5][8] = {
            {60, 127, 110, 48, 22, 10, 6, 4},
            {50, 100, 42, 30, 110, 127, 64, 24},
            {70, 28, 12, 16, 48, 96, 127, 120},
            {110, 127, 80, 28, 12, 6, 4, 2},
            {127, 64, 16, 6, 4, 2, 2, 2},
        };
        int32_t seg = (int32_t)(f * 4u), idx = seg >> 7, frac = seg & 127;
        uint32_t i0 = (uint32_t)(idx < 4 ? idx : 4);
        uint32_t i1 = (uint32_t)(idx < 4 ? idx + 1 : 4);
        return wt_lerp_i(wt_sum_harm(ph, VW[i0], nh), wt_sum_harm(ph, VW[i1], nh), frac);
    }
    case 10: {  /* METALLIC: inharmonic clangorous bell/gong ratios */
        int32_t a = osc_sine(ph);
        int32_t b = osc_sine(ph * 3u + (ph >> 1));
        int32_t c = osc_sine(ph * 5u + (ph >> 2));
        int32_t d = osc_sine(ph * 7u);
        int32_t low = (a * 3 + b) >> 2;
        int32_t hi = (a + b * 2 + c * 2 + d) / 6;
        return wt_lerp_i(low, hi, (int32_t)f);
    }
    case 11: {  /* SUPERSAW: phase-stacked multi-saw cluster */
        int32_t s0 = (int32_t)(ph >> 16) - 32768;
        int32_t s1 = (int32_t)((ph + 0x24924924u) >> 16) - 32768;
        int32_t s2 = (int32_t)((ph + 0x6DB6DB6Du) >> 16) - 32768;
        int32_t s3 = (int32_t)((ph + 0xB6DB6DB6u) >> 16) - 32768;
        int32_t s4 = (int32_t)((ph + 0x49249249u) >> 16) - 32768;
        int32_t stack = (s0 * 2 + s1 + s2 + s3 + s4) / 6;
        return wt_lerp_i(s0, stack, (int32_t)f);
    }
    case 12: {  /* SUB HARM: fundamental + saw + octave + 3rd harmonic brassy stack */
        int32_t s_sub = osc_sine(ph);
        int32_t s_f1 = ((int32_t)(ph >> 16) - 32768) >> 1;
        int32_t s_oct = osc_sine(ph * 2u);
        int32_t s_3rd = osc_sine(ph * 3u);
        int32_t dark = (s_sub * 3 + s_f1) >> 2;
        int32_t bright = (s_sub + s_f1 * 2 + s_oct + s_3rd) / 5;
        return wt_lerp_i(dark, bright, (int32_t)f);
    }
    case 13: {  /* BIT STEP: quantized chiptune stairstep morph */
        uint32_t bits = 2u + ((127u - f) >> 5);       /* 5..2 bits */
        uint32_t mask = ~((1u << (16u - bits)) - 1u);
        int32_t saw = ((int32_t)(ph >> 16) - 32768);
        int32_t sqr = (ph & 0x80000000u) ? -26000 : 26000;
        int32_t raw = wt_lerp_i(saw, sqr, (int32_t)f);
        return wt_clamp_i((raw + 32768) & (int32_t)mask, 0, 65535) - 32768;
    }
    case 14: {  /* WAVEFOLD: nested sine-fold progression */
        int32_t s = osc_sine(ph);
        int32_t idx = (int32_t)f * 28000 / 127;
        int32_t w1 = osc_sine((uint32_t)(s * (2048 + (idx >> 3))));
        int32_t w2 = osc_sine((uint32_t)(w1 * (1536 + (idx >> 4))));
        return wt_lerp_i(s, w2, (int32_t)f);
    }
    default: {  /* RESO SWP: windowed resonant sync sweep */
        uint32_t mult = 1u + (f >> 4);                /* 1..8 cycles per frame */
        uint32_t win = ph < 0x80000000u ? (ph >> 16) : ((0xFFFFFFFFu - ph) >> 16);
        int32_t carrier = osc_sine(ph * mult);
        return (int32_t)(((int64_t)carrier * (int32_t)win) >> 15);
    }
    }
}

/* ----------------------------------------------------- FSWT reader ----- */
/* Sample index o on the 8-bit signed scale (-128..127; v2 int16 is >> 8). */
static inline int32_t wt_rd(uint32_t o)
{
    if (wt_w == 2u) {
        const uint8_t *b = wt_frames + o * 2u;
        return (int32_t)(int16_t)(uint16_t)(b[0] | ((uint16_t)b[1] << 8)) >> 8;
    }
    return (int32_t)(int8_t)wt_frames[o];
}

/* One sample of an FSWT version 3 table: the deepest band-limited level whose harmonic cap
 * still sits under half the rate (cap * inc * wcap <= 2^31); inc 0 (display) reads level 0. */
static inline int32_t wt_v3_q15(uint32_t ph, uint32_t frame_q7, uint32_t inc, uint32_t wcap)
{
    uint32_t l = WT_V3_LEVELS - 1u, k, loff = 0, m, sh, i0, i1, max_f, f_q8, f0, fx, f1;
    if (inc) {
        const uint64_t e = (uint64_t)inc * (wcap ? wcap : 1u);
        for (k = 0; k < WT_V3_LEVELS; k++)
            if (e <= (uint64_t)WT_V3_LIM[k]) { l = k; break; }
    } else {
        l = 0u;
    }
    for (k = 0; k < l; k++)
        loff += wt_nf * WT_V3_SIZE[k];
    m = WT_V3_SIZE[l];
    sh = WT_V3_SHIFT[l];
    i0 = ph >> sh;                                  /* 0..m-1 */
    i1 = (i0 + 1u) & (m - 1u);
    max_f = wt_nf > 1u ? wt_nf - 1u : 0u;
    f_q8 = (frame_q7 > 127u ? 127u : frame_q7) * max_f * 2u;
    f0 = f_q8 >> 8;
    fx = f_q8 & 255u;
    f1 = f0 < max_f ? f0 + 1u : max_f;
    {
        const uint32_t o0 = loff + f0 * m, o1 = loff + f1 * m;
        const uint32_t fr8 = (ph >> (sh - 8u)) & 255u;
        int32_t s0 = (int32_t)(int8_t)wt_frames[o0 + i0] * 256;
        int32_t s1 = (int32_t)(int8_t)wt_frames[o1 + i0] * 256;
        s0 += (((int32_t)(int8_t)wt_frames[o0 + i1] * 256 - s0) * (int32_t)fr8) >> 8;
        s1 += (((int32_t)(int8_t)wt_frames[o1 + i1] * 256 - s1) * (int32_t)fr8) >> 8;
        return s0 + (((s1 - s0) * (int32_t)fx) >> 8);
    }
}

/* Fixed-point FSWT read: Q32 phase, frame_q7 0..127, box-average span 1..8. Returns Q15 (-32768..32767). */
static inline int32_t wt_loaded_q15(uint32_t ph, uint32_t frame_q7, uint32_t span, uint32_t inc, uint32_t wcap)
{
    uint32_t n = span < 1u ? 1u : span > 8u ? 8u : span;
    if (wt_w == 3u)
        return wt_v3_q15(ph, frame_q7, inc, wcap);
    uint32_t max_f = wt_nf > 1u ? wt_nf - 1u : 0u;
    uint32_t f_q8 = (frame_q7 > 127u ? 127u : frame_q7) * max_f * 2u;   /* 0..max_f*254 */
    uint32_t f0 = f_q8 >> 8;
    uint32_t fx = f_q8 & 255u;
    uint32_t f1 = f0 < max_f ? f0 + 1u : max_f;
    uint32_t o0 = f0 * 2048u, o1 = f1 * 2048u;
    uint32_t i = ph >> 21;                        /* 0..2047 */
    uint32_t a = (ph >> 13) & 255u;               /* 0..255 */
    int32_t acc0 = 0, acc1 = 0;
    uint32_t k;
    for (k = 0; k < n; k++) {
        uint32_t ii = (i + k) & 2047u, jj = (i + k + 1u) & 2047u;
        int32_t s0 = wt_rd(o0 + ii) * 256, s1 = wt_rd(o1 + ii) * 256;
        acc0 += s0 + (((wt_rd(o0 + jj) * 256 - s0) * (int32_t)a) >> 8);
        acc1 += s1 + (((wt_rd(o1 + jj) * 256 - s1) * (int32_t)a) >> 8);
    }
    acc0 /= (int32_t)n;
    acc1 /= (int32_t)n;
    return acc0 + (((acc1 - acc0) * (int32_t)fx) >> 8);
}

/* Read one sample from table_id (0 = FSWT if loaded else built-in 0, 1..8 = built-in 0..7).
 * inc/wcap only steer the FSWT v3 mip level; the other readers ignore them. */
static inline int32_t wt_read_osc(uint32_t table_id, uint32_t ph, uint32_t frame_q7,
                                  uint32_t nh, uint32_t span, uint32_t inc, uint32_t wcap)
{
    if (table_id == 0u && wt_frames)
        return wt_loaded_q15(ph, frame_q7, span, inc, wcap);
    uint32_t bi = table_id == 0u ? 0u : (table_id - 1u) % WT_NBUILTIN;
    return wt_builtin_sample(bi, ph, frame_q7, nh);
}

/* Display helper shared by on-device LCD graph_wt() and VST Wt3DScope. */
static void wt_eval_display_frame(uint32_t table_id, uint32_t frame_q7, uint32_t warp,
                                  uint32_t warp_amt, int16_t *out, uint32_t n)
{
    uint32_t i;
    if (!out || !n)
        return;
    wt_scan();
    for (i = 0; i < n; i++) {
        uint32_t ph = (uint32_t)(((uint64_t)i << 32) / n);
        uint32_t pw = (warp >= 11u && warp <= 14u) || (warp >= 20u && warp <= 25u) ? ph : wt_warp(warp, ph, warp_amt);
        int32_t s = wt_read_osc(table_id, pw, frame_q7 & 127u, WT_HARM, 1u, 0u, 1u);
        s = wt_warp_amp(warp, ph, warp_amt, s);
        out[i] = (int16_t)wt_clamp_i(s, -32767, 32767);
    }
}

/* ----------------------------------------------------- LFO & ENV2 ------ */
static inline int32_t wt_lfo_shape(uint32_t shape, uint32_t ph, int32_t *step, int32_t *hold)
{
    switch (shape % WT_NLFO_SH) {
    case 1: {                                    /* TRI */
        int32_t q = (int32_t)(ph >> 16);
        int32_t w = q < 16384 ? q : q < 49152 ? 32768 - q : q - 65536;
        return w / 4;
    }
    case 2: return 4096 - (int32_t)(ph >> 19);   /* SAW DN */
    case 3: return (int32_t)(ph >> 19) - 4096;   /* SAW UP */
    case 4: return (ph & 0x80000000u) ? -4096 : 4096;  /* SQR */
    case 5: {                                    /* S&H */
        uint32_t st = ph >> 26;
        if ((int32_t)st != *step) {
            *step = (int32_t)st;
            uint32_t h = st * 2654435761u + 1u;
            h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 13;
            *hold = (int32_t)(h & 0x1FFFu) - 4096;
        }
        return *hold;
    }
    case 6: {                                    /* EXP decay ramp */
        uint32_t x = ph >> 20;                   /* 0..4095 */
        uint32_t y = ((4095u - x) * (4095u - x)) >> 12;
        return (int32_t)y * 2 - 4096;
    }
    default: return osc_sine(ph) >> 3;           /* SIN */
    }
}

static inline int32_t wt_lfo(voice_t *v, uint32_t rate_q16, uint32_t shape)
{
    static const uint8_t kMap[4] = {5u, 0u, 1u, 2u};   /* 0=S&H, 1=SIN, 2=TRI, 3=SAW DN */
    v->s[2] = (int32_t)((uint32_t)v->s[2] + rate_q16);
    return wt_lfo_shape(kMap[shape & 3u], (uint32_t)v->s[2], &v->s[3], &v->s[4]);
}

static inline int32_t wt_lfo_tick_block(wt_vstate_t *vs, const wt_patch_t *wp, uint32_t k,
                                        uint32_t part, uint32_t n)
{
    /* lfo_rate is 0..127 in the LFO_HZ curve (0.05..40 Hz), the same curve the track LFO uses
     * (voice.c). It replaces the old (rate+1)<<18 step, which was a fraction of the sample rate,
     * not hertz, and could not match a preset's rate. */
    uint32_t rate_step = (LFO_INC[wp->lfo_rate[k] & 127u] / CTL) * n;
    uint32_t ph;
    int32_t raw;
    if (wp->lfo_mode[k] == 0u) {                 /* FREE */
        ph = wt_free_lfo[part][k];
        vs->lfo_ph[k] = ph;
    } else if (wp->lfo_mode[k] == 2u) {          /* ENV (one-shot) */
        if (!vs->lfo_done[k]) {
            uint32_t prev = vs->lfo_ph[k];
            vs->lfo_ph[k] += rate_step;
            if (vs->lfo_ph[k] < prev) {
                vs->lfo_ph[k] = 0xFFFFFFFFu;
                vs->lfo_done[k] = 1u;
            }
        }
        ph = vs->lfo_ph[k];
    } else {                                     /* RETRIG */
        vs->lfo_ph[k] += rate_step;
        ph = vs->lfo_ph[k];
    }
    raw = wt_lfo_shape(wp->lfo_shape[k], ph, &vs->lfo_step[k], &vs->lfo_hold[k]);
    if (wp->lfo_smooth[k]) {
        int32_t shift = 1 + (wp->lfo_smooth[k] >> 5);
        vs->lfo_sm[k] += (raw - vs->lfo_sm[k]) >> shift;
        vs->lfo_val[k] = vs->lfo_sm[k];
    } else {
        vs->lfo_sm[k] = raw;
        vs->lfo_val[k] = raw;
    }
    return vs->lfo_val[k];
}

/* Rate helper for ENV 2 (Q20 units per block of n samples). */
static inline int32_t wt_env_rate(uint8_t val, uint32_t n)
{
    uint32_t v = val & 127u;
    int32_t steps = (int32_t)((1048576u * n) / (64u + v * v * 12u));
    return steps < 1 ? 1 : steps;
}

static inline int32_t wt_env2_tick_block(wt_vstate_t *vs, const wt_patch_t *wp, int gate, uint32_t n)
{
    int32_t sus = (int32_t)wp->env2_sus << 13;   /* 0..1040384 */
    if (!gate && vs->env2_stage != 0u)
        vs->env2_stage = 3u;
    switch (vs->env2_stage) {
    case 1:
        vs->env2 += wt_env_rate(wp->env2_atk, n);
        if (vs->env2 >= 1048576) {
            vs->env2 = 1048576;
            vs->env2_stage = 2u;
        }
        break;
    case 2:
        if (vs->env2 > sus) {
            vs->env2 -= wt_env_rate(wp->env2_dec, n);
            if (vs->env2 < sus) vs->env2 = sus;
        } else {
            vs->env2 = sus;
        }
        break;
    case 3:
        vs->env2 -= wt_env_rate(wp->env2_rel, n);
        if (vs->env2 <= 0) {
            vs->env2 = 0;
            vs->env2_stage = 0u;
        }
        break;
    default:
        vs->env2 = 0;
        break;
    }
    return vs->env2 >> 8;                        /* 0..4096 */
}

/* ----------------------------------------------------- 9-mode filter --- */
static inline int32_t wt_filter_tick(const wt_patch_t *wp, const tsvf_t *fc,
                                     wt_vstate_t *vs, uint32_t part, int32_t x,
                                     uint32_t comb_dly, int32_t res)
{
    int32_t d = x;
    if (wp->flt_drive) {
        int32_t gain = 256 + (int32_t)wp->flt_drive * 6;
        d = softclip((x * gain) >> 8);
    }
    switch (wp->flt_type % WT_NFILT) {
    case 1: {   /* MG LP 24: cascaded 2-stage SVF LP with gentle feedback sat */
        int32_t fb = (vs->f2b * (int32_t)res) >> 9;
        int32_t y1 = tsvf_lp(fc, softclip(d - fb), &vs->f1a, &vs->f1b);
        return tsvf_lp(fc, y1, &vs->f2a, &vs->f2b);
    }
    case 2: {   /* BP 12 */
        int32_t lp = tsvf_lp(fc, d, &vs->f1a, &vs->f1b);
        int32_t hp = d - lp;
        return hp - ((hp * res) >> 7);
    }
    case 3: {   /* HP 12 */
        int32_t lp = tsvf_lp(fc, d, &vs->f1a, &vs->f1b);
        return d - lp;
    }
    case 4: {   /* NOTCH */
        int32_t lp = tsvf_lp(fc, d, &vs->f1a, &vs->f1b);
        return d - (((d - lp) * res) >> 6);
    }
    case 5: {   /* PEAK */
        int32_t lp = tsvf_lp(fc, d, &vs->f1a, &vs->f1b);
        return (lp * 2) - d;
    }
    case 6: {   /* ACID: asymmetric pre-clip into resonant 24 dB LP */
        int32_t fb = (vs->f2b * (res + 24)) >> 8;
        int32_t pre = softclip(((d - fb) * 5) >> 2);
        if (pre > 0) pre = (pre * 3) >> 2;
        int32_t y1 = tsvf_lp(fc, pre, &vs->f1a, &vs->f1b);
        return tsvf_lp(fc, y1, &vs->f2a, &vs->f2b);
    }
    case 7:     /* COMB+ */
    case 8: {   /* COMB- */
        uint32_t dl = comb_dly < 2u ? 2u : (comb_dly >= WT_COMB_LEN ? WT_COMB_LEN - 1u : comb_dly);
        uint32_t w = vs->comb_pos & (WT_COMB_LEN - 1u);
        uint32_t r = (w + WT_COMB_LEN - dl) & (WT_COMB_LEN - 1u);
        int32_t tap = (int32_t)wt_comb[part][r];
        int32_t fb_q8 = 64 + ((res * 164) >> 7);   /* strictly < 0.90 (228/256) */
        if (wp->flt_type == 8u) fb_q8 = -fb_q8;
        int32_t y = softclip(d + ((tap * fb_q8) >> 8));
        wt_comb[part][w] = (int16_t)wt_clamp_i(y, -32767, 32767);
        vs->comb_pos = (uint8_t)(w + 1u);
        return y;
    }
    case 9: {   /* LP 6: 1-pole 6 dB/oct lowpass */
        int32_t g = wt_clamp_i(fc->a2, 16, 8191);
        vs->f1a = wt_clamp_i(vs->f1a + (int32_t)(((int64_t)(d - vs->f1a) * g) >> 13), -150000, 150000);
        return vs->f1a;
    }
    case 10: {  /* ALLPASS: 1-pole dispersive TPT allpass */
        int32_t g = wt_clamp_i(fc->a2, 16, 8191);
        int32_t lp = vs->f1a + (int32_t)(((int64_t)(d - vs->f1a) * g) >> 13);
        vs->f1a = wt_clamp_i(2 * lp - vs->f1a, -150000, 150000);
        return wt_clamp_i(2 * lp - d, -32767, 32767);
    }
    case 11: {  /* FLANGE: LFO-modulated short feedback delay reusing wt_comb[part] */
        uint32_t mod = (uint32_t)(osc_sine(wt_free_lfo[part][0] << 1) + 32768);
        uint32_t dl = 6u + ((mod * 32u) >> 16);
        uint32_t w = vs->comb_pos & (WT_COMB_LEN - 1u);
        uint32_t r = (w + WT_COMB_LEN - dl) & (WT_COMB_LEN - 1u);
        int32_t tap = (int32_t)wt_comb[part][r];
        int32_t fb_q8 = 48 + ((res * 128) >> 7);   /* strictly < 0.70 */
        int32_t y = softclip(d + ((tap * fb_q8) >> 8));
        wt_comb[part][w] = (int16_t)wt_clamp_i(y, -32767, 32767);
        vs->comb_pos = (uint8_t)(w + 1u);
        return (d + y) >> 1;
    }
    default:    /* MG LP 12 */
        return tsvf_lp(fc, d, &vs->f1a, &vs->f1b);
    }
}

/* ----------------------------------------------------- engine hooks ---- */
static void wt_block(track_t *t)
{
    uint32_t tr = wt_part(t), k;
    int32_t cx = wt_chaos_x[tr], cy = wt_chaos_y[tr], nx, ny;
    wt_scan();
    wt_sync_from_e(t);
    for (k = 0; k < 2u; k++)
        wt_free_lfo[tr][k] += ((uint32_t)(wt_patch[tr].lfo_rate[k] + 1u) << 18) * CTL;
    if (!cx && !cy) { cx = 1327; cy = -811; }
    nx = cx + ((cy * 9) >> 6) - ((cx * 3) >> 7);
    ny = cy + ((cx * (2048 - (cx >> 1))) >> 13) - ((cy * 5) >> 6);
    if (nx > 4096) nx = 8192 - nx; else if (nx < -4096) nx = -8192 - nx;
    if (ny > 4096) ny = 8192 - ny; else if (ny < -4096) ny = -8192 - ny;
    wt_chaos_x[tr] = wt_clamp_i(nx, -4096, 4096);
    wt_chaos_y[tr] = wt_clamp_i(ny, -4096, 4096);
}

static void wt_note_on(track_t *t, voice_t *v)
{
    uint32_t tr = wt_part(t), i;
    wt_vstate_t *vs = &wt_vs[tr][v->sslot % WT_POLY];
    const wt_patch_t *wp = &wt_patch[tr];
    if (wt_patch[tr].ver != 1u)
        wt_patch_init_default(&wt_patch[tr]);
    wt_sync_from_e(t);
    uint32_t rseed = (uint32_t)v->mrnd * 2654435761u ^ ((uint32_t)v->note << 16) ^ 0x9E3779B9u;
    memset(vs, 0, sizeof *vs);
    for (i = 0; i < 8u; i++) {
        uint32_t off = (wp->a_rand ? (((rseed = rseed * 1664525u + 1013904223u) >> 16) * wp->a_rand) : 0u);
        vs->ph_a[i] = (i * 0x1F123456u) + (off << 9);
    }
    for (i = 0; i < 4u; i++)
        vs->ph_b[i] = 0x20000000u + (i * 0x33112233u);
    vs->env2_stage = 1u;
    vs->lfo_step[0] = vs->lfo_step[1] = -1;
    vs->nstate[0] = (int32_t)(rseed | 1u);
    v->ph[0] = vs->ph_a[0];
    v->ph[1] = vs->ph_b[0];
    v->s[0] = v->s[1] = 0;
}

static void wt_voice_render(track_t *t, voice_t *v, int32_t *out, int32_t *side,
                            uint32_t n, const vmod_t *m)
{
    uint32_t tr = wt_part(t), i, u;
    const wt_patch_t *wp = &wt_patch[tr];
    wt_vstate_t *vs = &wt_vs[tr][v->sslot % WT_POLY];
    tsvf_t fc;
    if (wt_patch[tr].ver != 1u)
        wt_patch_init_default(&wt_patch[tr]);
    wt_sync_from_e(t);

    /* Run block-rate ENV 2 and LFO 1/2. */
    int32_t env2 = wt_env2_tick_block(vs, wp, v->gate, n);         /* 0..4096 */
    int32_t lfo1 = wt_lfo_tick_block(vs, wp, 0u, tr, n);           /* -4096..4096 */
    int32_t lfo2 = wt_lfo_tick_block(vs, wp, 1u, tr, n);           /* -4096..4096 */

    /* Accumulate modulation offsets for destinations 1..9. */
    int32_t mod_cut = 0, mod_pos_a = 0, mod_pos_b = 0, mod_warp = 0, mod_warp_b = 0;
    int32_t mod_pitch = 0, mod_res = 0, mod_lvl = 0, mod_pan = 0;
    int32_t srcs[WT_NMOD_SRC];
    srcs[0] = 0;
    srcs[1] = env2;                                                /* ENV2 0..4096 */
    srcs[2] = lfo1;                                                /* LFO1 -4096..4096 */
    srcs[3] = lfo2;                                                /* LFO2 */
    srcs[4] = (int32_t)v->mvel * 32;                               /* VEL 0..4064 */
    srcs[5] = ((int32_t)v->note - 60) * 64;                        /* NOTE centered at C4 */
    srcs[6] = (int32_t)v->mrnd >> 3;                               /* RAND */
    srcs[7] = (int32_t)t->mw * 32;                                 /* MODW */
    srcs[8] = wt_chaos_x[tr];                                      /* CHAOS -4096..4096 */
    srcs[9] = wt_clamp_i((m->pitch16 - ((int32_t)v->note << 4)) << 4, -4096, 4096); /* BEND */

    /* Direct LFO 1 & 2 destinations. */
    for (i = 0; i < 2u; i++) {
        int32_t dv = (vs->lfo_val[i] * (int32_t)wp->lfo_depth[i]) >> 7;
        switch (wp->lfo_dest[i]) {
        case 1: mod_cut += dv * 2; break;
        case 2: mod_pos_a += dv >> 5; break;
        case 3: mod_pos_b += dv >> 5; break;
        case 4: mod_warp += dv >> 5; break;
        case 5: mod_pitch += dv >> 6; break;
        case 6: mod_res += dv >> 6; break;
        case 7: mod_lvl += dv >> 6; break;
        case 8: mod_warp_b += dv >> 5; break;
        case 9: mod_pan += dv >> 6; break;
        }
    }
    /* 4 mod matrix slots. */
    for (i = 0; i < 4u; i++) {
        uint8_t s = wp->mod_sd[i] & 0x0Fu;
        uint8_t d = (wp->mod_sd[i] >> 4) & 0x0Fu;
        int32_t amt = wp->mod_amt[i];
        if (!s || !d || !amt) continue;
        int32_t dv = (srcs[s] * amt) >> 6;
        switch (d) {
        case 1: mod_cut += dv * 2; break;
        case 2: mod_pos_a += dv >> 5; break;
        case 3: mod_pos_b += dv >> 5; break;
        case 4: mod_warp += dv >> 5; break;
        case 5: mod_pitch += dv >> 6; break;
        case 6: mod_res += dv >> 6; break;
        case 7: mod_lvl += dv >> 6; break;
        case 8: mod_warp_b += dv >> 5; break;
        case 9: mod_pan += dv >> 6; break;
        }
    }

    /* Effective oscillator parameters. */
    uint32_t nu_a = wp->a_uni < 1u ? 1u : (wp->a_uni > 8u ? 8u : wp->a_uni);
    uint32_t nu_b = wp->b_uni < 1u ? 1u : (wp->b_uni > 4u ? 4u : wp->b_uni);
    uint32_t pos_a = (uint32_t)wt_clamp_i((int32_t)wp->a_pos + mod_pos_a, 0, 127);
    uint32_t pos_b = (uint32_t)wt_clamp_i((int32_t)wp->b_pos + mod_pos_b, 0, 127);
    uint32_t warp_a = wp->a_warp;
    uint32_t warp_b = wp->b_warp;
    uint32_t wamt_a = (uint32_t)wt_clamp_i((int32_t)wp->a_warp_amt + ((m->shape - (64 << 8)) >> 8) + mod_warp, 0, 127);
    uint32_t wamt_b = (uint32_t)wt_clamp_i((int32_t)wp->b_warp_amt + mod_warp + mod_warp_b, 0, 127);

    /* Pitch increments for OSC A, OSC B, SUB. */
    int32_t p16_a = m->pitch16 + (int32_t)wp->a_oct * 192 + (int32_t)wp->a_semi * 16 + ((int32_t)wp->a_fine >> 2) + mod_pitch;
    int32_t p16_b = m->pitch16 + (int32_t)wp->b_oct * 192 + (int32_t)wp->b_semi * 16 + ((int32_t)wp->b_fine >> 2) + mod_pitch + ((m->shape - (64 << 8)) >> 4);
    int32_t p16_s = m->pitch16 + (int32_t)wp->sub_oct * 192 + mod_pitch;
    uint32_t inc_a = tuned_inc((uint32_t)wt_clamp_i(p16_a, 0, 2047));
    uint32_t inc_b = tuned_inc((uint32_t)wt_clamp_i(p16_b, 0, 2047));
    uint32_t inc_s = tuned_inc((uint32_t)wt_clamp_i(p16_s, 0, 2047));

    /* Anti-alias harmonic cap + FSWT box span. */
    uint32_t wcap_a = wt_warp_cap(warp_a, wamt_a);
    uint32_t wcap_b = wt_warp_cap(warp_b, wamt_b);
    uint32_t nh_a = (inc_a >> 16) ? (32768u / (inc_a >> 16)) / wcap_a : WT_HARM;
    uint32_t nh_b = (inc_b >> 16) ? (32768u / (inc_b >> 16)) / wcap_b : WT_HARM;
    nh_a = nh_a < 1u ? 1u : (nh_a > WT_HARM ? WT_HARM : nh_a);
    nh_b = nh_b < 1u ? 1u : (nh_b > WT_HARM ? WT_HARM : nh_b);
    uint32_t span_a = ((inc_a >> 16) / 32u) * wcap_a;
    uint32_t span_b = ((inc_b >> 16) / 32u) * wcap_b;

    /* Filter cutoff, res, fat, key tracking, comb delay. */
    int32_t ktrk = (wp->flags & 1u) ? (((int32_t)v->note - 60) << 7) : 0;
    int32_t env_f = ((m->envq15 * (int32_t)wp->flt_env2) >> 7) + ((env2 * (int32_t)wp->flt_env2) >> 5);
    int32_t base_cut = (int32_t)((wp->flags >> 2) & 0x3Fu) << 9;   /* 0..126 in the 0..127<<8 scale */
    int32_t cut = wt_clamp_i(m->cutoff + ktrk + env_f + mod_cut + base_cut, 0, 127 << 8);
    int32_t res = wt_clamp_i((int32_t)wp->flt_res + (int32_t)(wp->flt_fat >> 2) + mod_res, 0, 124);
    uint32_t comb_dly = (inc_a >> 16) ? (65536u / (inc_a >> 16)) : 24u;
    comb_dly = comb_dly < 4u ? 4u : (comb_dly >= WT_COMB_LEN ? WT_COMB_LEN - 1u : comb_dly);
    tsvf_coef(&fc, cut, res);

    int32_t lvl_a = wt_clamp_i((int32_t)wp->a_level + mod_lvl, 0, 127);
    int32_t lvl_b = (int32_t)wp->b_level;
    int32_t lvl_s = (int32_t)wp->sub_level;
    int32_t lvl_n = (int32_t)wp->noise_level;
    int32_t mix_w = (int32_t)wp->flt_mix;
    int32_t route = (int32_t)wp->flt_route;
    int32_t sub_dir = (wp->flags & 2u) != 0u;
    int32_t det_a = (int32_t)wp->a_detune * 4;
    int32_t det_b = (int32_t)wp->b_detune * 4;
    int32_t pan_a = wt_clamp_i((int32_t)wp->a_pan + mod_pan, -64, 63);      /* -64..+63 */
    int32_t pan_b = wt_clamp_i((int32_t)wp->b_pan + mod_pan, -64, 63);
    int32_t width_a = (int32_t)wp->a_width;  /* 0..127 */
    int32_t blend_a = (int32_t)wp->a_blend;  /* 0..127: higher favours center voice */
    uint32_t cross_a = (warp_a >= 11u && warp_a <= 14u) || (warp_a >= 20u && warp_a <= 25u);
    uint32_t cross_b = (warp_b >= 11u && warp_b <= 14u) || (warp_b >= 20u && warp_b <= 25u);

    for (i = 0; i < n; i++) {
        int32_t sub = lvl_s ? wt_sub_osc(wp->sub_shape, vs->ph_sub) : 0;
        int32_t ns = lvl_n ? wt_noise_gen(wp->noise_color, vs->nstate, wp->noise_pitch,
                                          &vs->n_acc, &vs->n_hold) : 0;
        /* Cross-modulation source for OSC A. */
        int32_t mod_a_sig = 0;
        if (warp_a >= 11u && warp_a <= 14u) mod_a_sig = vs->last_b;
        else if (warp_a >= 20u && warp_a <= 22u) mod_a_sig = sub;
        else if (warp_a >= 23u && warp_a <= 25u) mod_a_sig = ns;

        /* Cross-modulation source for OSC B. */
        int32_t mod_b_sig = 0;
        if (warp_b >= 11u && warp_b <= 14u) mod_b_sig = vs->last_a;
        else if (warp_b >= 20u && warp_b <= 22u) mod_b_sig = sub;
        else if (warp_b >= 23u && warp_b <= 25u) mod_b_sig = ns;

        /* ---- OSC A (with unison, blend, stereo width, pan) ---- */
        int32_t a_m = 0, a_s = 0, a_wsum = 0;
        if (lvl_a) {
            for (u = 0; u < nu_a; u++) {
                int32_t spread = (nu_a > 1u) ? ((int32_t)(2u * u) - (int32_t)(nu_a - 1u)) : 0;
                uint32_t ph = vs->ph_a[u];
                uint32_t ph_m = ph;
                if (warp_a == 11u || warp_a == 12u || warp_a == 20u || warp_a == 23u) {
                    int32_t shift = (warp_a == 11u) ? 14 : 13;
                    ph_m += (uint32_t)(((int64_t)mod_a_sig * (int64_t)wamt_a << shift) / 127);
                }
                uint32_t pw = cross_a ? ph_m : wt_warp(warp_a, ph_m, wamt_a);
                int32_t su = wt_read_osc(wp->a_table, pw, pos_a, nh_a, span_a, inc_a, wcap_a);
                if (!cross_a) su = wt_warp_amp(warp_a, ph, wamt_a, su);
                /* BLEND: attenuate outer voices when blend is high. */
                int32_t center_dist = spread < 0 ? -spread : spread;
                int32_t wg = (nu_a > 1u && center_dist > 0) ? (127 - ((blend_a * 3) >> 2)) : 127;
                if (wg < 16) wg = 16;
                su = (su * wg) >> 7;
                a_m += su;
                if (side) {
                    int32_t sp = nu_a > 1u ? (spread * width_a / (int32_t)(nu_a - 1u)) : 0;
                    a_s += (su * sp) >> 7;
                }
                a_wsum += wg;
                vs->ph_a[u] += inc_a + (uint32_t)((int32_t)(inc_a >> 15) * spread * det_a / 4);
            }
            if (a_wsum > 0) {
                a_m = (int32_t)(((int64_t)a_m * 127) / a_wsum);
                a_s = (int32_t)(((int64_t)a_s * 127) / a_wsum);
            }
            if (warp_a == 13u || warp_a == 21u || warp_a == 24u) {   /* AM */
                int32_t uni = ((mod_a_sig + 32768) * (int32_t)wamt_a + 65536 * (127 - (int32_t)wamt_a)) / 127;
                a_m = (int32_t)(((int64_t)a_m * uni) >> 16);
                a_s = (int32_t)(((int64_t)a_s * uni) >> 16);
            } else if (warp_a == 14u || warp_a == 22u || warp_a == 25u) {   /* RM */
                int32_t rm = (int32_t)(((int64_t)a_m * mod_a_sig) >> 15);
                a_m = wt_lerp_i(a_m, rm, (int32_t)wamt_a);
                a_s = wt_lerp_i(a_s, (int32_t)(((int64_t)a_s * mod_a_sig) >> 15), (int32_t)wamt_a);
            }
            a_m = (a_m * lvl_a) >> 7;
            if (side)
                a_s = ((a_s * lvl_a) >> 7) + ((a_m * pan_a) >> 6);
        }

        /* ---- OSC B ---- */
        int32_t b_m = 0, b_s = 0;
        if (lvl_b) {
            for (u = 0; u < nu_b; u++) {
                int32_t spread = (nu_b > 1u) ? ((int32_t)(2u * u) - (int32_t)(nu_b - 1u)) : 0;
                uint32_t ph = vs->ph_b[u];
                uint32_t ph_m = ph;
                if (warp_b == 11u || warp_b == 12u || warp_b == 20u || warp_b == 23u) {
                    int32_t shift = (warp_b == 11u) ? 14 : 13;
                    ph_m += (uint32_t)(((int64_t)mod_b_sig * (int64_t)wamt_b << shift) / 127);
                }
                uint32_t pw = cross_b ? ph_m : wt_warp(warp_b, ph_m, wamt_b);
                int32_t su = wt_read_osc(wp->b_table, pw, pos_b, nh_b, span_b, inc_b, wcap_b);
                if (!cross_b) su = wt_warp_amp(warp_b, ph, wamt_b, su);
                b_m += su;
                vs->ph_b[u] += inc_b + (uint32_t)((int32_t)(inc_b >> 15) * spread * det_b / 4);
            }
            b_m /= (int32_t)nu_b;
            if (warp_b == 13u || warp_b == 21u || warp_b == 24u) {
                int32_t uni = ((mod_b_sig + 32768) * (int32_t)wamt_b + 65536 * (127 - (int32_t)wamt_b)) / 127;
                b_m = (int32_t)(((int64_t)b_m * uni) >> 16);
            } else if (warp_b == 14u || warp_b == 22u || warp_b == 25u) {
                b_m = wt_lerp_i(b_m, (int32_t)(((int64_t)b_m * mod_b_sig) >> 15), (int32_t)wamt_b);
            }
            b_m = (b_m * lvl_b) >> 7;
            if (side)
                b_s = (b_m * pan_b) >> 6;
        }

        vs->last_a = a_m;
        vs->last_b = b_m;
        int32_t sub_sc = (sub * lvl_s) >> 8;
        int32_t ns_sc = (ns * lvl_n) >> 8;

        /* Route A / B / N / S through filter or direct bypass. */
        int32_t flt_in = 0, dry_bus = 0;
        if (route & 1) flt_in += a_m; else dry_bus += a_m;
        if (route & 2) flt_in += b_m; else dry_bus += b_m;
        if (route & 4) flt_in += ns_sc; else dry_bus += ns_sc;
        if ((route & 8) && !sub_dir) flt_in += sub_sc; else dry_bus += sub_sc;

        int32_t wet = wt_filter_tick(wp, &fc, vs, tr, flt_in, comb_dly, res);
        int32_t mixed = wt_lerp_i(flt_in, wet, mix_w) + dry_bus;
        int32_t amp = amp_at(m, i);
        int32_t mo = mulq15(mixed, amp);
        out[i] += mulq15(mo, VOICE_FS);
        if (side) {
            int32_t sa = mulq15(a_s + b_s, amp);
            side[i] += mulq15(sa, VOICE_FS);
        }
        vs->ph_sub += inc_s;
    }
    v->ph[0] = vs->ph_a[0];
    v->ph[1] = vs->ph_b[0];
}

static void wt_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    wt_voice_render(t, v, out, 0, n, m);
}

static void wt_render_stereo(track_t *t, voice_t *v, int32_t *out, int32_t *side,
                             uint32_t n, const vmod_t *m)
{
    wt_voice_render(t, v, out, side, n, m);
}

/* ----------------------------------------------------- factory presets - */
#define WT_P2(n, h, mix, sub, off, res, spd, dep, mode) {n, {h, 0, mix, off, sub, 0, res, 0, 0, spd, dep, mode}, \
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
#define WT_P(n, h, mix, sub, off, res) WT_P2(n, h, mix, sub, off, res, 20, 0, 0)
#define WT_PF(n, pos, uni, mix, bpos, sub, subsh, res, envf, blvl, lfo, warp, fmod, atk, dec, sus, rel, mono) \
    {n, {pos, uni, mix, bpos, sub, subsh, res, envf, blvl, lfo, warp, fmod}, \
     {atk, dec, sus, rel}, (int8_t)((envf) / 2), mono, {0, 0, 0, 0}, 0, 0, 0}
#define WT_MS(s, d) ((uint8_t)((s) | ((d) << 4)))

static const preset_t WT_PRESETS[] = {
    /* 0..12: original Stage 6c presets preserved in place */
    WT_P("WT SAW", 64, 127, 0, 64, 40),
    WT_P("WT SQR", 96, 127, 0, 60, 40),
    WT_P("WT BELL", 110, 127, 0, 40, 60),
    WT_P2("WT WOBBLE", 64, 127, 0, 64, 50, 100, 0, 0),
    WT_P2("WT BAND", 64, 127, 0, 40, 70, 20, 0, 1),
    WT_P2("WT NOTCH", 64, 127, 0, 52, 60, 20, 0, 3),
    {"WT SUB", {64, 0, 127, 64, 70, 2, 40, 0, 0, 20, 0, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {"WT PEAK", {64, 0, 127, 64, 0, 0, 110, 0, 100, 20, 0, 4}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {"WT SYNC", {64, 0, 127, 64, 0, 0, 40, 0, 0, 20, 1, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {"WT BEND-", {64, 0, 127, 64, 0, 0, 40, 0, 0, 20, 3, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {"WT FOLD", {64, 0, 127, 64, 0, 0, 40, 0, 0, 20, 5, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {"WT PWM", {64, 0, 127, 64, 0, 0, 40, 0, 0, 20, 7, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {"WT PD FM", {64, 0, 127, 64, 0, 0, 40, 0, 100, 20, 11, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    /* 13..31: 19 original GPL-3.0-only presets backed by full 64-byte WT_FACTORY_PATCH[] */
    WT_PF("WT DEEP SUB", 10, 0, 110, 32, 115, 0, 34, 30, 0, 12, 0, 0, 2, 48, 104, 36, 1),
    WT_PF("WT ACID 303", 64, 0, 120, 32, 40, 3, 96, 84, 0, 24, 2, 0, 1, 52, 24, 22, 1),
    WT_PF("WT REESE", 88, 5, 112, 44, 72, 2, 48, 24, 96, 18, 17, 0, 6, 70, 108, 48, 1),
    WT_PF("WT GROWL", 56, 3, 120, 72, 64, 3, 72, 48, 100, 38, 12, 1, 4, 60, 88, 34, 1),
    WT_PF("WT FM BASS", 40, 1, 116, 80, 60, 0, 42, 76, 88, 16, 20, 0, 1, 44, 32, 26, 1),
    WT_PF("WT SUPERSAW", 112, 7, 124, 96, 48, 3, 28, 32, 84, 22, 0, 0, 4, 64, 112, 52, 0),
    WT_PF("WT SYNC LD", 72, 2, 120, 48, 0, 0, 56, 60, 70, 32, 15, 0, 2, 54, 96, 36, 1),
    WT_PF("WT CHIP LD", 96, 0, 118, 24, 48, 2, 20, 16, 64, 48, 26, 0, 1, 38, 86, 18, 1),
    WT_PF("WT VOCAL LD", 58, 2, 116, 84, 32, 0, 62, 28, 72, 26, 18, 4, 6, 68, 104, 44, 0),
    WT_PF("WT GLASS PD", 44, 4, 104, 92, 28, 0, 38, 24, 90, 10, 4, 0, 72, 84, 96, 92, 0),
    WT_PF("WT WARM PD", 36, 5, 110, 40, 44, 1, 32, 20, 82, 8, 28, 0, 64, 78, 112, 88, 0),
    WT_PF("WT CHOIR PD", 72, 6, 106, 64, 20, 0, 44, 18, 96, 14, 27, 0, 80, 92, 108, 96, 0),
    WT_PF("WT COMB PD", 80, 3, 102, 56, 24, 1, 84, 36, 68, 16, 29, 0, 58, 82, 92, 90, 0),
    WT_PF("WT PLUCK", 76, 2, 122, 32, 32, 0, 48, 88, 56, 20, 5, 0, 1, 36, 0, 28, 0),
    WT_PF("WT MARIMBA", 28, 0, 120, 44, 40, 0, 26, 52, 84, 12, 11, 0, 1, 32, 0, 24, 0),
    WT_PF("WT DIGI EP", 52, 1, 116, 70, 36, 0, 30, 44, 78, 18, 14, 0, 2, 58, 62, 48, 0),
    WT_PF("WT DRAWBAR", 88, 1, 118, 48, 52, 0, 22, 10, 64, 36, 30, 0, 2, 42, 118, 20, 0),
    WT_PF("WT FLANGE", 68, 3, 114, 80, 24, 2, 80, 32, 86, 18, 31, 0, 24, 72, 98, 66, 0),
    WT_PF("WT CHAOS", 64, 2, 112, 64, 32, 1, 66, 42, 92, 30, 23, 2, 8, 66, 84, 60, 0),
    /* 32..131: the 100 ported factory presets, clean-room mapped onto the 64-byte patch
     * (assets/wt_ref: presets.json -> the generated patch table below) */
#include "wt_port_presets.inc"
};

static const wt_patch_t WT_FACTORY_PATCH[] = {
    /* 13: WT DEEP SUB (SUB HARM + pure sub direct, LP 6) */
    {1, 3, 13, 10, 0, 0, 1, 20, 80, 40, 0, 0, 0, 0, 110, 0,
     1, 32, 0, 0, 1, 12, -1, 0, 0, 0, 0, 0, -1, 115, 0, 64, 0,
     9, 34, 24, 40, 127, 15, 11, 2, 44, 96, 36,
     {12, 28}, {0, 1}, {0, 1}, {12, 0}, {40, 0}, {1, 2},
     {WT_MS(1, 1), WT_MS(4, 7), 0, 0}, {24, 20, 0, 0}},
    /* 14: WT ACID 303 (ACID table + BEND+ + ACID ladder) */
    {1, 1, 5, 64, 2, 72, 1, 24, 75, 64, 0, 0, 0, 0, 120, 0,
     2, 32, 0, 0, 1, 16, -1, 0, 0, 0, 0, 3, -1, 40, 0, 80, 0,
     6, 96, 78, 64, 127, 42, 15, 1, 38, 12, 20,
     {24, 40}, {2, 0}, {1, 0}, {18, 0}, {0, 0}, {1, 2},
     {WT_MS(1, 1), WT_MS(4, 1), WT_MS(1, 4), 0}, {52, 28, 30, 0}},
    /* 15: WT REESE (SUPERSAW + ANALOG -12st, wide unison, MG LP 24) */
    {1, 1, 12, 88, 17, 64, 6, 68, 56, 120, -1, 0, -6, 0, 112, 64,
     2, 44, 2, 48, 3, 52, -1, 0, 7, 0, 96, 2, -2, 72, 1, 64, 12,
     1, 48, 52, 72, 127, 12, 15, 6, 70, 108, 48,
     {18, 28}, {0, 1}, {0, 0}, {32, 24}, {20, 30}, {1, 2},
     {WT_MS(2, 2), WT_MS(3, 9), WT_MS(7, 1), 0}, {34, 28, 40, 0}},
    /* 16: WT GROWL (FORMANT + FM(B) + ACID filter) */
    {1, 1, 3, 56, 12, 92, 4, 44, 70, 104, -1, 0, 0, 0, 120, 32,
     15, 72, 0, 0, 2, 32, 0, 0, 4, 0, 100, 3, -1, 64, 4, 72, 18,
     1, 72, 64, 58, 127, 24, 15, 4, 60, 88, 34,
     {38, 16}, {1, 2}, {1, 0}, {64, 42}, {16, 0}, {2, 1},
     {WT_MS(2, 4), WT_MS(1, 3), WT_MS(3, 6), 0}, {48, 32, 24, 0}},
    /* 17: WT FM BASS (FM BELL + FM(SUB) + MG LP 24) */
    {1, 1, 4, 40, 20, 88, 2, 24, 80, 72, -1, 0, 0, 0, 116, 16,
     13, 80, 14, 60, 1, 16, 0, 7, 0, 0, 88, 0, -1, 60, 0, 96, 0,
     1, 42, 48, 44, 127, 38, 15, 1, 34, 20, 22,
     {16, 32}, {6, 0}, {2, 1}, {28, 0}, {0, 0}, {4, 1},
     {WT_MS(1, 4), WT_MS(1, 1), WT_MS(4, 4), 0}, {44, 40, 30, 0}},
    /* 18: WT SUPERSAW (SUPERSAW 8-uni + ANALOG, wide stereo, LP 12) */
    {1, 1, 12, 112, 0, 0, 8, 76, 62, 127, 0, 0, -4, -12, 124, 96,
     2, 96, 0, 0, 4, 56, 0, 0, 5, 12, 84, 3, -1, 48, 0, 110, 14,
     0, 28, 24, 48, 127, 16, 15, 4, 64, 112, 52,
     {22, 14}, {0, 1}, {0, 0}, {14, 18}, {24, 24}, {5, 9},
     {WT_MS(1, 1), WT_MS(3, 2), WT_MS(7, 1), 0}, {24, 22, 36, 0}},
    /* 19: WT SYNC LD (RESO SWP + SYNC WIN + MG LP 24) */
    {1, 1, 16, 72, 15, 84, 3, 42, 72, 96, 0, 0, 0, 0, 120, 32,
     2, 48, 1, 64, 2, 24, 1, 0, 3, 0, 70, 0, -1, 0, 0, 96, 0,
     1, 56, 40, 36, 127, 30, 15, 2, 54, 96, 36,
     {32, 48}, {0, 0}, {1, 2}, {22, 34}, {10, 0}, {5, 4},
     {WT_MS(1, 4), WT_MS(9, 5), WT_MS(7, 2), 0}, {36, 48, 30, 0}},
    /* 20: WT CHIP LD (BIT STEP + RMAP 4SAW + SQR sub) */
    {1, 1, 14, 96, 26, 68, 1, 16, 80, 64, 0, 0, 0, 0, 118, 0,
     6, 24, 10, 72, 1, 20, 1, 0, 0, 0, 64, 2, -1, 48, 6, 84, 16,
     0, 20, 18, 0, 127, 8, 15, 1, 28, 64, 18,
     {48, 92}, {4, 5}, {1, 0}, {18, 22}, {0, 0}, {5, 3},
     {WT_MS(2, 2), WT_MS(3, 5), 0, 0}, {28, 12, 0, 0}},
    /* 21: WT VOCAL LD (VOCAL AI + FORMANT + NOTCH) */
    {1, 1, 10, 58, 18, 56, 3, 38, 70, 100, 0, 0, 0, -8, 116, 40,
     3, 84, 18, 44, 2, 28, 0, 0, 4, 8, 72, 0, -1, 32, 1, 88, 10,
     4, 62, 22, 32, 127, 14, 15, 6, 68, 104, 44,
     {26, 18}, {0, 1}, {0, 1}, {52, 40}, {24, 20}, {2, 3},
     {WT_MS(1, 2), WT_MS(7, 3), WT_MS(9, 1), 0}, {26, 32, 28, 0}},
    /* 22: WT GLASS PD (HARMONIC + METALLIC, MIRR, ALLPASS) */
    {1, 1, 9, 44, 4, 60, 5, 48, 64, 120, 0, 0, -3, -20, 104, 96,
     11, 92, 5, 36, 3, 44, 1, 0, 5, 20, 90, 0, -1, 28, 0, 104, 16,
     10, 38, 10, 24, 100, 12, 15, 72, 84, 96, 92,
     {10, 15}, {0, 1}, {0, 0}, {46, 38}, {48, 40}, {2, 3},
     {WT_MS(2, 9), WT_MS(3, 1), WT_MS(1, 2), 0}, {32, 28, 30, 0}},
    /* 23: WT WARM PD (ANALOG + RMAP KNEE, wide unison, LP 6) */
    {1, 1, 2, 36, 28, 44, 6, 54, 66, 124, 0, 0, -5, -14, 110, 112,
     1, 40, 2, 32, 3, 38, 0, 0, 6, 14, 82, 1, -1, 44, 2, 64, 12,
     9, 32, 16, 56, 127, 10, 15, 64, 78, 112, 88,
     {8, 12}, {0, 1}, {0, 0}, {28, 22}, {44, 44}, {1, 2},
     {WT_MS(2, 9), WT_MS(3, 4), WT_MS(1, 1), 0}, {24, 20, 22, 0}},
    /* 24: WT CHOIR PD (VOCAL AI + HARMONIC + RMAP 4TRI, MG LP 12) */
    {1, 1, 10, 72, 27, 42, 7, 58, 60, 127, 0, 0, -4, -18, 106, 120,
     9, 64, 18, 36, 4, 46, 0, 0, 4, 18, 96, 0, -1, 20, 1, 80, 22,
     0, 44, 12, 48, 127, 9, 15, 80, 92, 108, 96,
     {14, 9}, {1, 0}, {0, 0}, {40, 32}, {48, 36}, {2, 3},
     {WT_MS(2, 9), WT_MS(3, 8), WT_MS(7, 1), 0}, {22, 26, 24, 0}},
    /* 25: WT COMB PD (FOLD + RMAP PEAK, COMB- rejects DC build-up) */
    {1, 1, 8, 80, 29, 54, 4, 46, 70, 116, 0, 0, 0, -16, 102, 80,
     15, 56, 4, 40, 2, 36, 1, 0, 3, 16, 68, 1, -1, 24, 0, 96, 24,
     8, 72, 16, 30, 108, 18, 15, 58, 82, 92, 90,
     {16, 22}, {0, 5}, {0, 0}, {36, 28}, {32, 48}, {2, 9},
     {WT_MS(1, 2), WT_MS(3, 6), WT_MS(2, 3), 0}, {28, 22, 26, 0}},
    /* 26: WT PLUCK (BASIC + FOLD, snappy ENV2, MG LP 24) */
    {1, 1, 1, 76, 5, 56, 3, 30, 76, 92, 0, 0, 0, 0, 122, 16,
     13, 32, 0, 0, 2, 22, 1, 0, 2, 0, 56, 0, -1, 32, 0, 108, 20,
     1, 48, 22, 20, 127, 44, 15, 1, 26, 0, 20,
     {20, 34}, {0, 6}, {1, 2}, {0, 20}, {0, 16}, {1, 2},
     {WT_MS(1, 1), WT_MS(4, 1), WT_MS(1, 4), 0}, {50, 34, 24, 0}},
    /* 27: WT MARIMBA (METALLIC + FM(B), snappy wooden decay) */
    {1, 1, 11, 28, 11, 52, 1, 18, 80, 64, 0, 0, 0, 0, 120, 0,
     1, 44, 0, 0, 1, 12, 1, 12, 0, 0, 84, 0, -1, 40, 2, 72, 14,
     0, 26, 12, 24, 127, 26, 15, 1, 22, 0, 18,
     {12, 28}, {6, 0}, {2, 1}, {18, 0}, {0, 0}, {4, 1},
     {WT_MS(1, 4), WT_MS(4, 7), WT_MS(5, 1), 0}, {32, 28, 18, 0}},
    /* 28: WT DIGI EP (FM BELL + RM(B), warm MG LP 12) */
    {1, 1, 4, 52, 14, 48, 2, 26, 78, 88, 0, 0, 0, -6, 116, 8,
     1, 70, 0, 0, 2, 20, 1, 0, 2, 6, 78, 0, -1, 36, 0, 96, 8,
     0, 30, 14, 28, 127, 22, 15, 2, 52, 48, 42,
     {18, 24}, {0, 1}, {0, 1}, {18, 16}, {16, 0}, {9, 2},
     {WT_MS(4, 1), WT_MS(4, 4), WT_MS(1, 2), 0}, {36, 26, 24, 0}},
    /* 29: WT DRAWBAR (ORGAN + RMAP HOLD, slow vibrato) */
    {1, 1, 7, 88, 30, 44, 2, 18, 82, 80, 0, 0, 0, 0, 118, 0,
     7, 48, 0, 0, 2, 14, 1, 7, 0, 0, 64, 0, -1, 52, 1, 64, 10,
     0, 22, 20, 32, 127, 5, 15, 2, 42, 118, 20,
     {36, 20}, {0, 1}, {0, 0}, {24, 18}, {0, 16}, {9, 5},
     {WT_MS(7, 2), WT_MS(2, 9), 0, 0}, {32, 20, 0, 0}},
    /* 30: WT FLANGE (WAVEFOLD + RMAP SQR + FLANGE filter) */
    {1, 1, 15, 68, 31, 48, 4, 44, 68, 118, 0, 0, -4, -14, 114, 64,
     12, 80, 15, 42, 2, 34, 0, 0, 4, 14, 86, 2, -1, 24, 0, 100, 18,
     11, 80, 28, 36, 116, 16, 15, 24, 72, 98, 66,
     {18, 14}, {0, 1}, {0, 0}, {34, 26}, {32, 28}, {2, 9},
     {WT_MS(2, 4), WT_MS(3, 8), WT_MS(7, 6), 0}, {30, 28, 26, 0}},
    /* 31: WT CHAOS (FM(NOIS) + CHAOS mod source across CUTOFF/WT A/WARP B/PAN) */
    {1, 1, 10, 64, 23, 52, 3, 40, 72, 112, 0, 0, 0, 0, 112, 48,
     16, 64, 26, 56, 2, 36, 0, 7, 3, 0, 92, 1, -1, 32, 3, 92, 42,
     2, 66, 36, 40, 112, 21, 15, 8, 66, 84, 60,
     {30, 22}, {5, 6}, {0, 1}, {28, 24}, {24, 20}, {1, 2},
     {WT_MS(8, 1), WT_MS(8, 2), WT_MS(8, 8), WT_MS(8, 9)}, {44, 38, 32, 36}},
#include "wt_port_patch.inc"
};

_Static_assert(NELEM(WT_PRESETS) <= 255u, "WTABLE presets beyond npresets (uint8_t)");
_Static_assert(NELEM(WT_FACTORY_PATCH) == NELEM(WT_PRESETS) - 13u, "every WTABLE preset from 13 has a patch");

static void wt_track_loaded(track_t *t)
{
    uint32_t tr;
    if (!t || (t->eng_req % NENGINES) != ENGI_WTABLE)
        return;
    tr = wt_part(t);
    if (t->preset >= 13u && t->preset < NELEM(WT_PRESETS)) {
        memcpy(&wt_patch[tr], &WT_FACTORY_PATCH[t->preset - 13u], WT_PATCH_SIZE);
        wt_patch_clamp(&wt_patch[tr]);
        wt_mirror_to_e(t);
        wt_pgen[tr]++;
    } else {
        wt_patch_init_default(&wt_patch[tr]);
        wt_e_valid[tr] = 0u;
        wt_sync_from_e(t);
        wt_pgen[tr]++;
    }
}

/* Keep edit[0..7] labels identical to plugin/StudioKEYS/DeskParams.h kParams_WTABLE[] */
static const engine_t ENG_WT = {
    .name = "WTABLE",
    .cost = 150,
    .page_title = {"WT", "TONE"},
    .edit = {
        {"A H1", F_PCT, 0, 127, 127, 0, 0},          /* E0 */
        {"A UNI", F_INT, 1, 8, 1, 0, 0},             /* E1 */
        {"MIX", F_PCT, 0, 127, 127, 0, 0},           /* E2 */
        {"B OFF", F_PCT, 0, 127, 60, 0, 0},          /* E3 */
        {"SUB", F_PCT, 0, 127, 0, 0, 0},             /* E4 */
        {"SUB SH", F_ENUM, 0, 12, 0, N_WT_SUB, 0},   /* E5 */
        {"RES", F_PCT, 0, 127, 40, 0, 0},            /* E6 */
        {"ENV>F", F_PCT, 0, 127, 0, 0, 0},           /* E7 */
        {"B LVL", F_PCT, 0, 127, 127, 0, 0},         /* E8 */
        {"LFO SPD", F_PCT, 0, 127, 20, 0, 0},        /* E9 */
        {"WARP", F_ENUM, 0, 31, 0, N_WT_WARP, 0},    /* E10 (32 modes) */
        {"FMODE", F_ENUM, 0, 19, 0, N_WT_FMODE, 0},  /* E11 */
    },
    .presets = WT_PRESETS,
    .npresets = NELEM(WT_PRESETS),
    .poly = WT_POLY,
    .note_on = wt_note_on,
    .render = wt_render,
    .render_stereo = wt_render_stereo,
    .block = wt_block,
    .knob = {P_E0, P_E2, P_E4, P_E6},
};
_Static_assert(WT_POLY <= NVOICE, "WTABLE poly beyond shared budget");
