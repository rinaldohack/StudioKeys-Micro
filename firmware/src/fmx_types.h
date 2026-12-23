/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
 * StudioKEYS Micro FM-X shared ABI types (C99 + C++ safe). */
#ifndef SK_FMX_TYPES_H
#define SK_FMX_TYPES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FM_MODE_DX7 0u
#define FM_MODE_FMX 1u

#define FMX_MAGIC 0x31584D46u /* "FMX1" */
#define FMX_VER 1u
#define FMX_NUM_OPS 8u
#define FMX_NUM_ALGS 88u
#define FMX_NAME_LEN 21u

enum {
  FMX_SPEC_SINE = 0,
  FMX_SPEC_ALL1 = 1,
  FMX_SPEC_ALL2 = 2,
  FMX_SPEC_ODD1 = 3,
  FMX_SPEC_ODD2 = 4,
  FMX_SPEC_RES1 = 5,
  FMX_SPEC_RES2 = 6
};

typedef struct {
  uint8_t enabled;
  uint8_t key_on_reset;
  uint8_t freq_mode;       /* 0 = ratio, 1 = fixed */
  uint8_t coarse;          /* 0..31 */
  uint8_t fine;            /* 0..127 */
  uint8_t detune;          /* 0..30 (center 15) */
  uint8_t pitch_kf_sens;   /* 0..99 */
  uint8_t pitch_vel_sens;  /* 0..14 (center 7) */
  uint8_t spectral_form;   /* FMX_SPEC_* 0..6 */
  uint8_t spectral_skirt;  /* 0..7 */
  uint8_t spectral_res;    /* 0..99 */
  uint8_t peg_init_lvl;    /* 0..100 (center 50) */
  uint8_t peg_atk_lvl;     /* 0..100 (center 50) */
  uint8_t peg_atk_time;    /* 0..99 */
  uint8_t peg_dec_time;    /* 0..99 */
  uint8_t aeg_al;          /* 0..99 */
  uint8_t aeg_d1l;         /* 0..99 */
  uint8_t aeg_d2l;         /* 0..99 */
  uint8_t aeg_rl;          /* 0..99 */
  uint8_t aeg_at;          /* 0..99 */
  uint8_t aeg_d1t;         /* 0..99 */
  uint8_t aeg_d2t;         /* 0..99 */
  uint8_t aeg_rt;          /* 0..99 */
  uint8_t aeg_ht;          /* 0..99 */
  uint8_t aeg_time_kf;     /* 0..7 */
  uint8_t level;           /* 0..99 */
  uint8_t ls_bp;           /* 0..99 */
  uint8_t ls_lo_depth;     /* 0..99 */
  uint8_t ls_hi_depth;     /* 0..99 */
  uint8_t ls_lo_curve;     /* 0..3 */
  uint8_t ls_hi_curve;     /* 0..3 */
  uint8_t level_vel_sens;  /* 0..14 (center 7) */
  uint8_t ams;             /* 0..7 */
  uint8_t lfo_dst1;        /* 0..127 */
  uint8_t lfo_dst2;        /* 0..127 */
  uint8_t lfo_dst3;        /* 0..127 */
} fmx_op_t;

typedef struct {
  uint32_t magic;
  uint16_t ver;
  uint16_t flags;
  char name[24];
  uint8_t alg;             /* 0..87 (displayed 1..88) */
  uint8_t feedback;        /* 0..7 */
  uint8_t transpose;       /* 0..48 (center 24) */
  uint8_t pitch_kf_sens;   /* 0..127 (default 96) */
  uint8_t pitch_kf_center; /* 0..127 (default 60) */
  int8_t fm_depth;         /* -99..+99 */
  int8_t fm_harmonics;     /* -99..+99 */
  int8_t fm_atk;           /* -99..+99 */
  int8_t fm_dec;           /* -99..+99 */
  int8_t fm_sus;           /* -99..+99 */
  int8_t fm_rel;           /* -99..+99 */
  int8_t fm_texture;       /* -99..+99 */
  uint8_t peg_lvl[5];      /* 0..100 (center 50) */
  uint8_t peg_time[4];     /* 0..99 */
  uint8_t peg_depth;       /* 0..99 */
  uint8_t lfo_wave;        /* 0..5 */
  uint8_t lfo_speed;       /* 0..99 */
  uint8_t lfo_delay;       /* 0..99 */
  uint8_t lfo_key_sync;    /* 0..1 */
  uint8_t lfo_pmd;         /* 0..99 */
  uint8_t lfo_amd;         /* 0..99 */
  uint8_t lfo_fmd;         /* 0..99 */
  uint16_t lfo_ext_speed;  /* 0..415 */
  uint8_t flt_type;        /* 0..21 (21 = Thru) */
  uint16_t flt_cutoff;     /* 0..1023 */
  uint8_t flt_reso;        /* 0..127 */
  uint16_t flt_hpf;        /* 0..1023 */
  int8_t flt_feg_depth;    /* -64..+63 */
  uint8_t flt_feg_lvl[5];  /* 0..127 (center 64) */
  uint8_t flt_feg_time[4]; /* 0..99 */
  uint8_t pad[3];
  fmx_op_t op[8];
} fmx_patch_t;

enum fmx_param_id {
  /* Global parameters (op = -1) */
  FMX_G_ALG = 0,
  FMX_G_FB,
  FMX_G_TRANSPOSE,
  FMX_G_FM_DEPTH,
  FMX_G_FM_HARMONICS,
  FMX_G_FM_TEXTURE,
  FMX_G_FM_ATK,
  FMX_G_FM_DEC,
  FMX_G_FM_SUS,
  FMX_G_FM_REL,
  FMX_G_PEG_L0,
  FMX_G_PEG_L1,
  FMX_G_PEG_L2,
  FMX_G_PEG_L3,
  FMX_G_PEG_L4,
  FMX_G_PEG_T0,
  FMX_G_PEG_T1,
  FMX_G_PEG_T2,
  FMX_G_PEG_T3,
  FMX_G_PEG_DEPTH,
  FMX_G_LFO_WAVE,
  FMX_G_LFO_SPEED,
  FMX_G_LFO_DELAY,
  FMX_G_LFO_KSYNC,
  FMX_G_LFO_PMD,
  FMX_G_LFO_AMD,
  FMX_G_LFO_FMD,
  FMX_G_FLT_TYPE,
  FMX_G_FLT_CUTOFF,
  FMX_G_FLT_RESO,
  FMX_G_FLT_HPF,
  FMX_G_FLT_FEG_DEPTH,

  /* Per-operator parameters (op = 0..7) */
  FMX_OP_ENABLED = 100,
  FMX_OP_KEY_RESET,
  FMX_OP_FREQ_MODE,
  FMX_OP_COARSE,
  FMX_OP_FINE,
  FMX_OP_DETUNE,
  FMX_OP_PKF_SENS,
  FMX_OP_PVEL_SENS,
  FMX_OP_SPEC_FORM,
  FMX_OP_SPEC_SKIRT,
  FMX_OP_SPEC_RES,
  FMX_OP_PEG_INIT,
  FMX_OP_PEG_ATK,
  FMX_OP_PEG_AT,
  FMX_OP_PEG_DT,
  FMX_OP_AEG_AL,
  FMX_OP_AEG_D1L,
  FMX_OP_AEG_D2L,
  FMX_OP_AEG_RL,
  FMX_OP_AEG_AT,
  FMX_OP_AEG_D1T,
  FMX_OP_AEG_D2T,
  FMX_OP_AEG_RT,
  FMX_OP_AEG_HT,
  FMX_OP_AEG_TKF,
  FMX_OP_LEVEL,
  FMX_OP_LS_BP,
  FMX_OP_LS_LO_D,
  FMX_OP_LS_HI_D,
  FMX_OP_LS_LO_C,
  FMX_OP_LS_HI_C,
  FMX_OP_LVEL_SENS,
  FMX_OP_AMS
};

#ifdef __cplusplus
}
#endif

#endif /* SK_FMX_TYPES_H */
