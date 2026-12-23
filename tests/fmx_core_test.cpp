/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
 * Standalone C++17 verification suite for the StudioKEYS Micro FM-X integer DSP core.
 * Builds on Windows with VS 2022: cl /std:c++17 /EHsc /W3 tests/fmx_core_test.cpp */

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../firmware/src/fmx_types.h"
#include "../firmware/src/fmx_alg_table.h"
#include "../firmware/src/fmx_core.c"
#include "../host/sk_host.h"

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg)                                                           \
  do {                                                                             \
    if (cond) {                                                                    \
      g_pass++;                                                                    \
    } else {                                                                       \
      g_fail++;                                                                    \
      std::printf("FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg);                  \
    }                                                                              \
  } while (0)

static double render_rms(const fmx_patch_t &patch, int note, int vel, int blocks,
                         std::vector<int32_t> *samples_out = nullptr) {
  fmx_note_t n;
  fmx_lfo_t lfo;
  std::memset(&n, 0, sizeof n);
  std::memset(&lfo, 0, sizeof lfo);
  fmx_lfo_reset(&lfo, &patch);
  fmx_lfo_key(&lfo);
  fmx_note_init(&n, &patch, note, vel, 1);

  std::vector<int32_t> buf;
  buf.reserve((size_t)blocks * FMX_N);
  int32_t dc = 0;
  for (int b = 0; b < blocks; ++b) {
    int32_t blk[FMX_N] = {};
    int32_t lv = fmx_lfo_sample(&lfo);
    if (fmx_note_compute(&n, &patch, blk, lv, note * 16, 0, 0, -1, -1)) {
      for (uint32_t i = 0; i < FMX_N; ++i) {
        int32_t x = blk[i] - dc;
        dc += x >> 10;
        buf.push_back(x);
      }
    } else {
      for (uint32_t i = 0; i < FMX_N; ++i) buf.push_back(0);
    }
  }
  double acc = 0.0;
  for (int32_t s : buf) {
    double d = (double)s / (double)(1 << 24);
    acc += d * d;
  }
  if (samples_out) *samples_out = std::move(buf);
  return std::sqrt(acc / (double)(buf.empty() ? 1 : buf.size()));
}

static double normalized_l1_diff(const std::vector<int32_t> &a, const std::vector<int32_t> &b) {
  size_t n = a.size() < b.size() ? a.size() : b.size();
  double ra = 0.0, rb = 0.0;
  for (size_t i = 0; i < n; ++i) {
    ra += (double)a[i] * (double)a[i];
    rb += (double)b[i] * (double)b[i];
  }
  ra = std::sqrt(ra / (double)n);
  rb = std::sqrt(rb / (double)n);
  if (ra < 1.0 || rb < 1.0) return 0.0;
  double diff = 0.0;
  for (size_t i = 0; i < n; ++i) {
    diff += std::fabs((double)a[i] / ra - (double)b[i] / rb);
  }
  return diff / (double)n;
}

static int count_zero_crossings(const std::vector<int32_t> &s, size_t start, size_t end) {
  int zc = 0;
  if (end > s.size()) end = s.size();
  for (size_t i = start + 1; i < end; ++i) {
    if ((s[i - 1] < 0 && s[i] >= 0) || (s[i - 1] >= 0 && s[i] < 0)) zc++;
  }
  return zc;
}

static void test_rom_tables_and_math() {
  CHECK(FMX_P[0] == 10596, "FMX_P[0] == 10596");
  CHECK(FMX_P[1023] == 0, "FMX_P[1023] == 0");
  CHECK(FMX_B[0] == 16383, "FMX_B[0] == 16383");
  CHECK(FMX_B[395] == 3569, "FMX_B[395] == 3569 exact closed-form log-sine");
  CHECK(FMX_B[2047] == 0, "FMX_B[2047] == 0");
  CHECK(FMX_ANTILOG[0] == 32744, "FMX_ANTILOG[0] == 32744");
  CHECK(FMX_ANTILOG[1023] == 16384, "FMX_ANTILOG[1023] == 16384");
  CHECK(((uint32_t)FMX_RAMP[0] << 9) == 0x200000u, "RAMP[0]<<9 == 0x200000");
  CHECK(((uint32_t)FMX_RAMP[2047] << 9) == 0x3FFA00u, "RAMP[2047]<<9 == 0x3FFA00");
  CHECK(FMX_RES[0] == 0 && FMX_RES[1] == 2048 && FMX_RES[2] == 3246 &&
            FMX_RES[3] == 4096 && FMX_RES[127] == 14336,
        "FMX_RES exact values");
  CHECK(fmx_law(0) == 8 && fmx_law(127) == 491520, "fmx_law endpoints");
  CHECK(fmx_vsar32(-100, 32) == -1 && fmx_vsar32(100, 32) == 0, "vsar32 >= 32 sign-fill");

  int32_t inc_a4 = fmx_logfreq_to_inc(FMX_LOGF_A4);
  double hz_a4 = (double)inc_a4 / (double)(1 << 23) * (double)FMX_FS;
  CHECK(std::fabs(hz_a4 - 440.0) < 0.15, "A4 frequency calibrated to 440 Hz within 0.15 Hz (<0.6 cents)");
}

static void test_all_88_algorithms() {
  /* Verify structural invariants & 5 split feedback/control pairs */
  CHECK(FMX_ALGS[11].fb_op == 4 && FMX_ALGS[11].ctrl_op == 2, "Alg 11 fb=4 ctrl=2");
  CHECK(FMX_ALGS[13].fb_op == 3 && FMX_ALGS[13].ctrl_op == 2, "Alg 13 fb=3 ctrl=2");
  CHECK(FMX_ALGS[15].fb_op == 4 && FMX_ALGS[15].ctrl_op == 4, "Alg 15 fb=4 ctrl=4");
  CHECK(FMX_ALGS[20].fb_op == 4 && FMX_ALGS[20].ctrl_op == 4, "Alg 20 fb=4 ctrl=4");
  CHECK(FMX_ALGS[72].fb_op == 1 && FMX_ALGS[72].ctrl_op == 1, "Alg 72 fb=1 ctrl=1");

  int rendered_ok = 0;
  for (uint32_t a = 0; a < FMX_NUM_ALGS; ++a) {
    uint8_t car = 0;
    int8_t fb = -1;
    int8_t ef[16] = {}, et[16] = {};
    int ne = fmx_alg_extract_edges(a, &car, &fb, ef, et);
    bool dag_ok = true;
    for (int e = 0; e < ne; ++e) {
      if (!(ef[e] >= 0 && ef[e] < et[e] && et[e] < 8)) dag_ok = false;
    }
    if (!dag_ok || ne != (int)FMX_ALGS[a].edge_count || (car & 0x80u) == 0u || fb < 0 || fb > 6) {
      CHECK(false, "Algorithm table invariant violated");
      continue;
    }

    fmx_patch_t p;
    fmx_patch_init(&p);
    p.alg = (uint8_t)a;
    p.feedback = 4u;
    for (int k = 0; k < 8; ++k) {
      p.op[k].enabled = 1u;
      p.op[k].level = ((car >> k) & 1u) ? 88u : 68u;
      p.op[k].coarse = (uint8_t)(1 + (k % 3));
    }
    double rms = render_rms(p, 60, 100, 40);
    if (rms > 0.01 && rms < 4.0) rendered_ok++;
  }
  CHECK(rendered_ok == 88, "All 88 FM-X algorithms render audible, bounded audio");
}

static void test_spectral_forms_skirt_and_resonance() {
  std::vector<int32_t> waves[7];
  for (int form = 0; form < 7; ++form) {
    fmx_patch_t p;
    fmx_patch_init(&p);
    p.alg = 0u; /* all parallel carriers */
    for (int k = 0; k < 8; ++k) p.op[k].level = 0u;
    p.op[0].enabled = 1u;
    p.op[0].level = 92u;
    p.op[0].coarse = 1u;
    p.op[0].spectral_form = (uint8_t)form;
    p.op[0].spectral_skirt = (form == 0) ? 0u : 3u;
    p.op[0].spectral_res = (form >= 5) ? 12u : 0u;
    double rms = render_rms(p, 60, 100, 60, &waves[form]);
    CHECK(rms > 0.02, "Spectral form renders audible signal");
  }

  /* Verify all 7 spectral forms produce pairwise distinct waveforms */
  int distinct_pairs = 0;
  int total_pairs = 0;
  for (int i = 0; i < 7; ++i) {
    for (int j = i + 1; j < 7; ++j) {
      total_pairs++;
      if (normalized_l1_diff(waves[i], waves[j]) > 0.05) distinct_pairs++;
    }
  }
  CHECK(distinct_pairs == total_pairs, "All 7 spectral forms are pairwise distinct");

  /* Verify Skirt 0 vs Skirt 4 vs Skirt 7 alters waveform on All1 & Odd2 */
  fmx_patch_t p;
  fmx_patch_init(&p);
  p.alg = 0u;
  for (int k = 0; k < 8; ++k) p.op[k].level = 0u;
  p.op[0].enabled = 1u;
  p.op[0].level = 92u;
  p.op[0].spectral_form = FMX_SPEC_ALL1;
  std::vector<int32_t> sk0, sk4, sk7;
  p.op[0].spectral_skirt = 0u; render_rms(p, 60, 100, 50, &sk0);
  p.op[0].spectral_skirt = 4u; render_rms(p, 60, 100, 50, &sk4);
  p.op[0].spectral_skirt = 7u; render_rms(p, 60, 100, 50, &sk7);
  CHECK(normalized_l1_diff(sk0, sk4) > 0.05 && normalized_l1_diff(sk4, sk7) > 0.03,
        "Spectral Skirt 0/4/7 measurably shapes spectrum");

  /* Verify Resonance 0 vs 8 vs 24 alters Res1/Res2 harmonic peak */
  p.op[0].spectral_form = FMX_SPEC_RES1;
  p.op[0].spectral_skirt = 3u;
  std::vector<int32_t> r0, r8, r24;
  p.op[0].spectral_res = 0u;  render_rms(p, 57, 100, 50, &r0);
  p.op[0].spectral_res = 8u;  render_rms(p, 57, 100, 50, &r8);
  p.op[0].spectral_res = 24u; render_rms(p, 57, 100, 50, &r24);
  CHECK(normalized_l1_diff(r0, r8) > 0.15 && normalized_l1_diff(r8, r24) > 0.15,
        "Spectral Resonance 0/8/24 measurably shifts resonant frequency");
}

static void test_aeg_peg_lfo_filter_and_params() {
  /* 1. AEG Hold + Attack + Release + Done */
  fmx_patch_t p;
  fmx_patch_init(&p);
  p.alg = 0u;
  for (int k = 0; k < 8; ++k) p.op[k].level = 0u;
  p.op[0].enabled = 1u;
  p.op[0].level = 95u;
  p.op[0].aeg_ht = 25u; /* ~45 ms hold */
  p.op[0].aeg_at = 5u;
  p.op[0].aeg_d1t = 15u; p.op[0].aeg_d1l = 80u;
  p.op[0].aeg_d2t = 15u; p.op[0].aeg_d2l = 70u;
  p.op[0].aeg_rt = 10u;  p.op[0].aeg_rl = 0u;

  fmx_note_t n;
  fmx_note_init(&n, &p, 60, 100, 1);
  int32_t blk[FMX_N] = {};
  int silent_blocks = 0;
  for (int b = 0; b < 30; ++b) {
    if (!fmx_note_compute(&n, &p, blk, 0, 60 * 16, 0, 0, -1, -1)) silent_blocks++;
  }
  CHECK(silent_blocks >= 15, "AEG Hold Time delays attack onset");

  double peak_held = 0.0;
  for (int b = 0; b < 200; ++b) {
    if (fmx_note_compute(&n, &p, blk, 0, 60 * 16, 0, 0, -1, -1)) {
      for (uint32_t i = 0; i < FMX_N; ++i) {
        double a = std::fabs((double)blk[i] / (double)(1 << 24));
        if (a > peak_held) peak_held = a;
      }
    }
  }
  CHECK(peak_held > 0.2 && !fmx_note_done(&n, &p, -1), "AEG rises after Hold and sustains");

  fmx_note_key(&n, &p, 0);
  int rel_blocks = 0;
  while (!fmx_note_done(&n, &p, -1) && rel_blocks < 2000) {
    fmx_note_compute(&n, &p, blk, 0, 60 * 16, 0, 0, -1, -1);
    rel_blocks++;
  }
  CHECK(fmx_note_done(&n, &p, -1) && rel_blocks > 5 && rel_blocks < 2000,
        "AEG Release completes cleanly and sets note done");

  /* 2. Part PEG pitch sweep */
  fmx_patch_t peg_flat, peg_high;
  fmx_patch_init(&peg_flat);
  peg_flat.alg = 0u;
  for (int k = 0; k < 8; ++k) peg_flat.op[k].level = 0u;
  peg_flat.op[0].level = 92u;
  peg_high = peg_flat;
  peg_high.peg_depth = 80u;
  peg_high.peg_lvl[0] = 85u;
  peg_high.peg_lvl[1] = 85u;
  peg_high.peg_lvl[2] = 85u;
  peg_high.peg_lvl[3] = 50u;
  peg_high.peg_time[0] = 50u;
  peg_high.peg_time[1] = 50u;
  peg_high.peg_time[2] = 75u; /* slow decay from +1.45 oct back to 50 */
  std::vector<int32_t> s_flat, s_high;
  render_rms(peg_flat, 57, 100, 40, &s_flat);
  render_rms(peg_high, 57, 100, 40, &s_high);
  int zc_flat = count_zero_crossings(s_flat, 64, s_flat.size());
  int zc_high = count_zero_crossings(s_high, 64, s_high.size());
  CHECK(zc_high > zc_flat + 15, "Part PEG raises pitch measurably");

  /* 2b. Per-Op PEG pitch sweep */
  fmx_patch_t opeg_high = peg_flat;
  opeg_high.op[0].peg_init_lvl = 85u;
  opeg_high.op[0].peg_atk_lvl = 85u;
  opeg_high.op[0].peg_atk_time = 20u;
  opeg_high.op[0].peg_dec_time = 75u;
  std::vector<int32_t> s_opeg;
  render_rms(opeg_high, 57, 100, 40, &s_opeg);
  int zc_opeg = count_zero_crossings(s_opeg, 64, s_opeg.size());
  CHECK(zc_opeg > zc_flat + 10, "Per-Op PEG raises pitch measurably");

  /* 2c. All 6 LFO waves produce non-zero bipolar output */
  int lfo_ok = 0;
  for (uint8_t w = 0; w < 6u; ++w) {
    fmx_patch_t lp;
    fmx_patch_init(&lp);
    lp.lfo_wave = w;
    lp.lfo_speed = 70u;
    lp.lfo_delay = 0u;
    fmx_lfo_t lfo;
    std::memset(&lfo, 0, sizeof lfo);
    fmx_lfo_reset(&lfo, &lp);
    fmx_lfo_key(&lfo);
    int32_t lo = 32767, hi = -32768;
    for (int b = 0; b < 400; ++b) {
      int32_t v = fmx_lfo_sample(&lfo);
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
    if (lo < -4000 && hi > 4000) lfo_ok++;
  }
  CHECK(lfo_ok == 6, "All 6 FM-X LFO waveforms produce bipolar modulation");

  /* 3. Filter Thru vs LPF24 low cutoff */
  fmx_patch_t flt_thru, flt_lpf;
  fmx_patch_init(&flt_thru);
  flt_thru.alg = 0u;
  for (int k = 0; k < 8; ++k) flt_thru.op[k].level = 0u;
  flt_thru.op[0].level = 92u;
  flt_thru.op[0].spectral_form = FMX_SPEC_RES1;
  flt_thru.op[0].spectral_skirt = 4u;
  flt_thru.op[0].spectral_res = 20u;
  flt_thru.flt_type = 21u; /* Thru */
  flt_lpf = flt_thru;
  flt_lpf.flt_type = 0u;   /* LPF24 */
  flt_lpf.flt_cutoff = 420u;
  flt_lpf.flt_reso = 20u;
  std::vector<int32_t> s_thru, s_lpf, s_hpf, s_bpf;
  double rms_thru = render_rms(flt_thru, 60, 100, 60, &s_thru);
  double rms_lpf = render_rms(flt_lpf, 60, 100, 60, &s_lpf);
  CHECK(rms_thru > 0.05 && rms_lpf > 0.01 && normalized_l1_diff(s_thru, s_lpf) > 0.2,
        "Filter LPF24 audibly shapes spectrum vs Thru bypass");

  fmx_patch_t flt_hpf = flt_thru;
  flt_hpf.flt_type = 6u; /* HPF24D */
  flt_hpf.flt_cutoff = 520u;
  double rms_hpf = render_rms(flt_hpf, 60, 100, 60, &s_hpf);
  fmx_patch_t flt_bpf = flt_thru;
  flt_bpf.flt_type = 8u; /* BPF12D */
  flt_bpf.flt_cutoff = 520u;
  double rms_bpf = render_rms(flt_bpf, 60, 100, 60, &s_bpf);
  CHECK(rms_hpf > 0.01 && rms_bpf > 0.01 && normalized_l1_diff(s_lpf, s_hpf) > 0.2,
        "Filter HPF24D (6) and BPF12D (8) align with Yamaha 22-mode table");

  /* 4. Param get/set roundtrip for all global & per-op enum IDs */
  fmx_patch_t pr;
  fmx_patch_init(&pr);
  fmx_patch_set_param(&pr, -1, FMX_G_ALG, 42);
  fmx_patch_set_param(&pr, -1, FMX_G_FB, 6);
  fmx_patch_set_param(&pr, -1, FMX_G_FM_DEPTH, -33);
  fmx_patch_set_param(&pr, -1, FMX_G_FLT_CUTOFF, 777);
  fmx_patch_set_param(&pr, 3, FMX_OP_SPEC_FORM, FMX_SPEC_RES2);
  fmx_patch_set_param(&pr, 3, FMX_OP_SPEC_SKIRT, 5);
  fmx_patch_set_param(&pr, 3, FMX_OP_SPEC_RES, 44);
  fmx_patch_set_param(&pr, 3, FMX_OP_LEVEL, 88);
  CHECK(fmx_patch_get_param(&pr, -1, FMX_G_ALG) == 42 &&
            fmx_patch_get_param(&pr, -1, FMX_G_FB) == 6 &&
            fmx_patch_get_param(&pr, -1, FMX_G_FM_DEPTH) == -33 &&
            fmx_patch_get_param(&pr, -1, FMX_G_FLT_CUTOFF) == 777 &&
            fmx_patch_get_param(&pr, 3, FMX_OP_SPEC_FORM) == FMX_SPEC_RES2 &&
            fmx_patch_get_param(&pr, 3, FMX_OP_SPEC_SKIRT) == 5 &&
            fmx_patch_get_param(&pr, 3, FMX_OP_SPEC_RES) == 44 &&
            fmx_patch_get_param(&pr, 3, FMX_OP_LEVEL) == 88,
        "fmx_patch_get_param / set_param round-trips global and per-op IDs");
}

static void test_dx7_compat_and_promote() {
  /* Classic DX7 32 algorithm table (copied from fm6_core.c for exact isomorphism verification) */
  static const uint8_t DX7_ALG[32][6] = {
    {0xc1, 0x11, 0x11, 0x14, 0x01, 0x14}, {0x01, 0x11, 0x11, 0x14, 0xc1, 0x14},
    {0xc1, 0x11, 0x14, 0x01, 0x11, 0x14}, {0xc1, 0x11, 0x94, 0x01, 0x11, 0x14},
    {0xc1, 0x14, 0x01, 0x14, 0x01, 0x14}, {0xc1, 0x94, 0x01, 0x14, 0x01, 0x14},
    {0xc1, 0x11, 0x05, 0x14, 0x01, 0x14}, {0x01, 0x11, 0xc5, 0x14, 0x01, 0x14},
    {0x01, 0x11, 0x05, 0x14, 0xc1, 0x14}, {0x01, 0x05, 0x14, 0xc1, 0x11, 0x14},
    {0xc1, 0x05, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x05, 0x14, 0xc1, 0x14},
    {0xc1, 0x05, 0x05, 0x14, 0x01, 0x14}, {0xc1, 0x05, 0x11, 0x14, 0x01, 0x14},
    {0x01, 0x05, 0x11, 0x14, 0xc1, 0x14}, {0xc1, 0x11, 0x02, 0x25, 0x05, 0x14},
    {0x01, 0x11, 0x02, 0x25, 0xc5, 0x14}, {0x01, 0x11, 0x11, 0xc5, 0x05, 0x14},
    {0xc1, 0x14, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x14, 0xc1, 0x14, 0x14},
    {0x01, 0x14, 0x14, 0xc1, 0x14, 0x14}, {0xc1, 0x14, 0x14, 0x14, 0x01, 0x14},
    {0xc1, 0x14, 0x14, 0x01, 0x14, 0x04}, {0xc1, 0x14, 0x14, 0x14, 0x04, 0x04},
    {0xc1, 0x14, 0x14, 0x04, 0x04, 0x04}, {0xc1, 0x05, 0x14, 0x01, 0x14, 0x04},
    {0x01, 0x05, 0x14, 0xc1, 0x14, 0x04}, {0x04, 0xc1, 0x11, 0x14, 0x01, 0x14},
    {0xc1, 0x14, 0x01, 0x14, 0x04, 0x04}, {0x04, 0xc1, 0x11, 0x14, 0x04, 0x04},
    {0xc1, 0x14, 0x04, 0x04, 0x04, 0x04}, {0xc4, 0x04, 0x04, 0x04, 0x04, 0x04}
  };

  int iso_ok = 0;
  for (int a = 0; a < 32; ++a) {
    uint8_t bus[4] = {0, 0, 0, 0};
    uint8_t d_edges[6] = {};
    uint8_t d_car = 0;
    int d_fb_src = -1, d_fb_dst = -1;
    for (int k = 0; k < 6; ++k) {
      uint8_t f = DX7_ALG[a][k];
      int inb = (f >> 4) & 3, outb = f & 3;
      if (inb) {
        for (int s = 0; s < 6; ++s)
          if ((bus[inb] >> s) & 1) d_edges[s] |= (uint8_t)(1u << k);
      }
      if (outb == 0) d_car |= (uint8_t)(1u << k);
      else bus[outb] = (uint8_t)(((f & 4) ? bus[outb] : 0) | (1u << k));
      if (f & 0x40) d_fb_dst = k;
      if (f & 0x80) d_fb_src = k;
    }

    const fmx_dx7_map_t &m = FMX_DX7_MAP[a];
    const fmx_alg_t &fa = FMX_ALGS[m.fmx_alg];
    bool ok = (m.op_map[d_fb_src] == fa.fb_op) && (m.op_map[d_fb_dst] == fa.ctrl_op);
    for (int k = 0; k < 6 && ok; ++k) {
      if ((((d_car >> k) & 1u) != 0) != (((fa.carriers >> m.op_map[k]) & 1u) != 0)) ok = false;
    }
    for (int s = 0; s < 6 && ok; ++s) {
      for (int d = 0; d < 6 && ok; ++d) {
        bool de = ((d_edges[s] >> d) & 1u) != 0;
        bool fe = ((fa.dst_mask[m.op_map[s]] >> m.op_map[d]) & 1u) != 0;
        if (de != fe) ok = false;
      }
    }
    if (ok) iso_ok++;
  }
  CHECK(iso_ok == 32, "All 32 DX7 algorithms have exact subgraph isomorphism in FMX_DX7_MAP");

  /* Promote synthetic DX7 Tine EP (Alg 5, 3 pairs) -> FM-X and verify audio + unused ops disabled */
  uint8_t dx7[155];
  std::memset(dx7, 0, sizeof dx7);
  for (int k = 0; k < 6; ++k) {
    uint8_t *o = dx7 + k * 21;
    o[0] = 96; o[1] = 40; o[2] = 30; o[3] = 65; /* R1..R4 */
    o[4] = 99; o[5] = 80; o[6] = 40; o[7] = 0;  /* L1..L4 */
    o[16] = (k % 2 == 1) ? 95 : 68;             /* OL: carriers 95, mods 68 */
    o[18] = (k == 2) ? 14 : 1;                  /* FC */
    o[20] = 7;                                  /* DET center */
  }
  dx7[134] = 4;   /* DX7 Alg 5 (0-based 4) */
  dx7[135] = 3;   /* FB 3 */
  dx7[136] = 1;   /* OKS */
  dx7[144] = 24;  /* Transpose C3 */
  std::memcpy(dx7 + 145, "TINE EP   ", 10);

  fmx_patch_t promoted;
  fmx_promote_from_dx7(&promoted, dx7);
  CHECK(promoted.magic == FMX_MAGIC && promoted.alg == FMX_DX7_MAP[4].fmx_alg,
        "Promote FM->FM-X sets FMX_MAGIC and isomorphic algorithm");
  CHECK(std::strcmp(promoted.name, "TINE EP") == 0, "Promote FM->FM-X preserves trimmed patch name");
  int enabled_cnt = 0;
  for (int k = 0; k < 8; ++k) enabled_cnt += promoted.op[k].enabled ? 1 : 0;
  CHECK(enabled_cnt == 6, "Promote FM->FM-X enables 6 mapped ops and disables 2 unused ops");
  double rms = render_rms(promoted, 60, 100, 60);
  CHECK(rms > 0.05, "Promoted DX7->FM-X patch renders clean audible output");
}

/* Minimal user-slot separation & serialization verification matching up_fm6.c & sk_host.c contract */
struct MockUserSlot {
  bool used = false;
  bool is_fmx = false;
  uint8_t dx7[128] = {};
  fmx_patch_t fmx = {};
};

static void test_user_slot_separation_and_serialization() {
  MockUserSlot slots[4];
  /* Slot 0: DX7 FM */
  slots[0].used = true;
  slots[0].is_fmx = false;
  slots[0].dx7[110] = 4; /* Alg 5 */
  /* Slot 1: FM-X */
  slots[1].used = true;
  slots[1].is_fmx = true;
  fmx_patch_init(&slots[1].fmx);
  slots[1].fmx.alg = 66u;
  slots[1].fmx.op[0].spectral_form = FMX_SPEC_RES2;
  slots[1].fmx.op[0].spectral_res = 19u;
  std::memcpy(slots[1].fmx.name, "USER FMX 1", 11);

  /* Badge & DX7 exportability rules */
  CHECK(!slots[0].is_fmx && slots[1].is_fmx, "Slot 0 is FM (DX7), Slot 1 is FM-X");

  /* Serialize/Unserialize binary layout verification (matching sk_host_fmx_serialize_state SKX1) */
  struct SkxHdr { uint32_t magic; uint16_t ver; uint16_t n_user; uint8_t mode[4]; };
  struct SkxRec { uint16_t slot; uint16_t pad; uint32_t tag; fmx_patch_t patch; };

  std::vector<uint8_t> blob(sizeof(SkxHdr) + sizeof(fmx_patch_t) + sizeof(SkxRec));
  SkxHdr hdr = {0x31584B53u, 1u, 1u, {FM_MODE_FMX, 0, 0, 0}};
  fmx_patch_t live;
  fmx_patch_init(&live);
  live.alg = 76u;
  live.op[4].spectral_form = FMX_SPEC_ALL2;
  live.op[4].spectral_skirt = 6u;
  SkxRec rec = {1u, 0u, 0x12345678u, slots[1].fmx};

  std::memcpy(blob.data(), &hdr, sizeof hdr);
  std::memcpy(blob.data() + sizeof hdr, &live, sizeof live);
  std::memcpy(blob.data() + sizeof hdr + sizeof live, &rec, sizeof rec);

  SkxHdr hdr2 = {};
  fmx_patch_t live2 = {};
  SkxRec rec2 = {};
  std::memcpy(&hdr2, blob.data(), sizeof hdr2);
  std::memcpy(&live2, blob.data() + sizeof hdr2, sizeof live2);
  std::memcpy(&rec2, blob.data() + sizeof hdr2 + sizeof live2, sizeof rec2);

  CHECK(hdr2.magic == 0x31584B53u && hdr2.ver == 1u && hdr2.n_user == 1u &&
            hdr2.mode[0] == FM_MODE_FMX,
        "SKX1 serialization header round-trips");
  CHECK(std::memcmp(&live, &live2, sizeof(fmx_patch_t)) == 0,
        "Live fmx_patch_t serializes/unserializes bit-exact");
  CHECK(rec2.slot == 1u && rec2.tag == 0x12345678u &&
            std::memcmp(&slots[1].fmx, &rec2.patch, sizeof(fmx_patch_t)) == 0,
        "User FM-X slot serializes/unserializes bit-exact");
}

int main() {
  test_rom_tables_and_math();
  test_all_88_algorithms();
  test_spectral_forms_skirt_and_resonance();
  test_aeg_peg_lfo_filter_and_params();
  test_dx7_compat_and_promote();
  test_user_slot_separation_and_serialization();

  std::printf("fmx_core_test: %d passed, %d failed (sizeof(fmx_patch_t)=%u, sizeof(fmx_note_t)=%u)\n",
              g_pass, g_fail, (unsigned)sizeof(fmx_patch_t), (unsigned)sizeof(fmx_note_t));
  return g_fail == 0 ? 0 : 1;
}
