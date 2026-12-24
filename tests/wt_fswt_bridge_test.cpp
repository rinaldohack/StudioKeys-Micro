/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* Integration test for the WTABLE reference-inspired engine & VST bridge:
 * - synthetic Serum-style WAV -> skwt::Load() -> FSWT v1 (8-bit, 16F) & v2 (16-bit, 8F) -> eng_wt
 * - all 26 warps bounded & key warps distinct from OFF
 * - all 8 built-in multi-frame wavetables sweep audibly
 * - simultaneous SUB + NOISE, flt_route (A/B/N/S), and sub_direct
 * - all 9 filter types bounded and spectrally distinct
 * - stereo render produces L != R with pan or unison width
 * - sk_host_wt_patch_get/set roundtrip & sk_host_wt_eval_frame */

#include "sk_host.h"
#include "WavetableReader.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_fails = 0;
static void check(const char* what, bool ok)
{
  std::printf("%-68s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok) ++g_fails;
}

static bool pack_fswt(const skwt::Table& tbl, std::vector<uint8_t>& out, bool bit16)
{
  if (tbl.frames.empty()) return false;
  const uint32_t maxf = bit16 ? 8u : 16u;
  const uint32_t srcN = (uint32_t)tbl.frames.size();
  const uint32_t nf = srcN < maxf ? srcN : maxf;
  const uint32_t bps = bit16 ? 2u : 1u;
  out.assign(512u + nf * skwt::kFrame * bps, 0u);
  out[0] = 'F'; out[1] = 'S'; out[2] = 'W'; out[3] = 'T';
  out[4] = bit16 ? 2u : 1u;
  out[5] = 0u;
  out[6] = (uint8_t)nf;
  for (uint32_t f = 0; f < nf; ++f) {
    const uint32_t si = nf == 1u ? 0u : (f * (srcN - 1u)) / (nf - 1u);
    const auto& fr = tbl.frames[si];
    const uint32_t off = 512u + f * skwt::kFrame * bps;
    for (uint32_t i = 0; i < skwt::kFrame; ++i) {
      float x = i < fr.size() ? fr[i] : 0.f;
      if (x > 1.f) x = 1.f;
      if (x < -1.f) x = -1.f;
      if (bit16) {
        int32_t q = (int32_t)std::lround(x * 32767.f);
        if (q > 32767) q = 32767;
        if (q < -32768) q = -32768;
        uint16_t u = (uint16_t)(int16_t)q;
        out[off + i * 2u] = (uint8_t)(u & 0xFFu);
        out[off + i * 2u + 1u] = (uint8_t)(u >> 8);
      } else {
        int32_t q = (int32_t)std::lround(x * 127.f);
        if (q > 127) q = 127;
        if (q < -128) q = -128;
        out[off + i] = (uint8_t)(int8_t)q;
      }
    }
  }
  return true;
}

static bool write_test_wav(const char* path, uint32_t nframes)
{
  const uint32_t ns = nframes * skwt::kFrame;
  const uint32_t dataBytes = ns * 2u;
  const uint32_t sr = 44100u;
  FILE* f = std::fopen(path, "wb");
  if (!f) return false;
  auto w32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
  auto w16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
  std::fwrite("RIFF", 1, 4, f); w32(36u + dataBytes);
  std::fwrite("WAVE", 1, 4, f);
  std::fwrite("fmt ", 1, 4, f); w32(16u); w16(1u); w16(1u); w32(sr); w32(sr * 2u); w16(2u); w16(16u);
  std::fwrite("data", 1, 4, f); w32(dataBytes);
  for (uint32_t fr = 0; fr < nframes; ++fr) {
    float blend = nframes > 1u ? (float)fr / (float)(nframes - 1u) : 0.f;
    for (uint32_t i = 0; i < skwt::kFrame; ++i) {
      double sn = std::sin(2.0 * 3.14159265358979 * i / skwt::kFrame);
      double sw = (double)i / skwt::kFrame * 2.0 - 1.0;
      int16_t s = (int16_t)std::lround(((1.0 - blend) * sn + blend * sw) * 28000.0);
      std::fwrite(&s, 2, 1, f);
    }
  }
  std::fclose(f);
  return true;
}

static void render_block(std::vector<float>& L, std::vector<float>& R, int blocks = 4, uint8_t note = 60)
{
  L.assign(512u * (size_t)blocks, 0.f);
  R.assign(512u * (size_t)blocks, 0.f);
  sk_host_midi(0x90u, note, 110u);
  for (int b = 0; b < blocks; ++b)
    sk_host_render_f32(&L[(size_t)b * 512u], &R[(size_t)b * 512u], 512);
  sk_host_midi(0x80u, note, 0u);
  float fl[512], fr[512];
  for (int b = 0; b < 4; ++b)
    sk_host_render_f32(fl, fr, 512);
}

static double rms_of(const std::vector<float>& v)
{
  double acc = 0.0;
  for (float x : v) acc += (double)x * (double)x;
  return std::sqrt(acc / (double)(v.empty() ? 1 : v.size()));
}

static double diff_of(const std::vector<float>& a, const std::vector<float>& b)
{
  double acc = 0.0;
  size_t n = a.size() < b.size() ? a.size() : b.size();
  for (size_t i = 0; i < n; ++i) {
    double d = (double)a[i] - (double)b[i];
    acc += d * d;
  }
  return std::sqrt(acc / (double)(n ? n : 1));
}

static bool finite_and_bounded(const std::vector<float>& v)
{
  for (float x : v)
    if (!std::isfinite(x) || std::fabs(x) > 4.0f) return false;
  return true;
}

static void make_base_patch(uint8_t p[SK_WT_PATCH_BYTES])
{
  std::memset(p, 0, SK_WT_PATCH_BYTES);
  p[0] = 1u;      /* ver */
  p[1] = 0u;      /* flags */
  p[2] = 1u;      /* a_table = BASIC */
  p[3] = 64u;     /* a_pos = SAW */
  p[4] = 0u;      /* a_warp = OFF */
  p[5] = 110u;    /* a_warp_amt */
  p[6] = 1u;      /* a_uni */
  p[7] = 40u;     /* a_detune */
  p[8] = 75u;     /* a_blend */
  p[9] = 96u;     /* a_width */
  p[14] = 127u;   /* a_level */
  p[16] = 1u;     /* b_table = BASIC */
  p[17] = 96u;    /* b_pos = SQR */
  p[20] = 1u;     /* b_uni */
  p[26] = 80u;    /* b_level */
  p[27] = 0u;     /* sub_shape = SIN */
  p[28] = (uint8_t)(int8_t)-1; /* sub_oct */
  p[29] = 64u;    /* sub_level */
  p[30] = 0u;     /* noise_color = WHITE */
  p[31] = 96u;    /* noise_pitch */
  p[32] = 48u;    /* noise_level */
  p[33] = 0u;     /* flt_type = MG LP 12 */
  p[34] = 45u;    /* flt_res */
  p[37] = 127u;   /* flt_mix */
  p[39] = 0x0Fu;  /* flt_route = A|B|N|S */
  p[40] = 4u; p[41] = 50u; p[43] = 35u;
}

static double render_rms_e3(int32_t e3)
{
  const uint32_t pe0 = sk_host_pe0_id();
  sk_host_set_param(pe0 + 3u, e3);
  std::vector<float> L, R;
  render_block(L, R, 4, 60);
  return rms_of(L);
}

int main()
{
  sk_host_init();
  sk_host_boot();

  /* 1. FSWT v2 (16-bit, 2F) + bridge test */
  const char* wavPath = "/tmp/sk_wt_bridge_test.wav";
  check("write synthetic 2-frame Serum WAV", write_test_wav(wavPath, 2));
  skwt::Table tbl;
  std::string err;
  int loaded = skwt::Load(wavPath, tbl, err);
  std::remove(wavPath);
  check("skwt::Load parses 2-frame 2048-sample WAV", loaded != 0 && tbl.frames.size() == 2u);

  std::vector<uint8_t> fswt;
  check("pack FSWT v2 (16-bit LE, byte 6 = 2 frames)",
        pack_fswt(tbl, fswt, true) && fswt[0] == 'F' && fswt[4] == 2u && fswt[5] == 0u && fswt[6] == 2u);
  check("sk_host_load_wt_fswt rejects short/bad header",
        sk_host_load_wt_fswt(fswt.data(), 16u) < 0);
  check("sk_host_load_wt_fswt loads FSWT v2 into slot 0",
        sk_host_load_wt_fswt(fswt.data(), (uint32_t)fswt.size()) == 0);

  sk_host_select_track(0);
  sk_host_set_desk(11); /* WTABLE */
  const uint32_t pe0 = sk_host_pe0_id();
  sk_host_set_param(pe0 + 8u, 100);
  double r0 = render_rms_e3(0);
  double r1 = render_rms_e3(127);
  check("eng_wt renders audible audio from FSWT v2 (E3=0 and E3=127)", r0 > 1e-4 && r1 > 1e-4);
  check("E3 sweep changes RMS between sine and saw frames", std::fabs(r0 - r1) > 1e-5);

  /* 2. FSWT v1 (8-bit, 16 frames) */
  const char* wav16 = "/tmp/sk_wt_v1_test.wav";
  write_test_wav(wav16, 16);
  skwt::Table tbl16;
  skwt::Load(wav16, tbl16, err);
  std::remove(wav16);
  std::vector<uint8_t> fswt1;
  check("pack FSWT v1 (8-bit, 16 frames)",
        pack_fswt(tbl16, fswt1, false) && fswt1[4] == 1u && fswt1[6] == 16u);
  check("sk_host_load_wt_fswt loads FSWT v1 (16F)",
        sk_host_load_wt_fswt(fswt1.data(), (uint32_t)fswt1.size()) == 0);
  double v1r0 = render_rms_e3(0), v1r1 = render_rms_e3(127);
  check("FSWT v1 renders & sweeps audibly", v1r0 > 1e-4 && v1r1 > 1e-4 && std::fabs(v1r0 - v1r1) > 1e-5);

  /* 2b. FSWT v3: the reference 6-level layout (256-sample frames, 544 B a frame, <=64 frames) */
  std::vector<std::vector<int8_t>> sf(2, std::vector<int8_t>(256));
  for (int i = 0; i < 256; i++) {
    sf[0][i] = (int8_t) std::lround(std::sin(2.0 * 3.14159265358979 * i / 256.0) * 120.0);
    sf[1][i] = (int8_t) std::lround(((double) i / 128.0 - 1.0) * 120.0);
  }
  std::vector<uint8_t> fswt3;
  check("PackRefTableFrames packs FSWT v3 (544 B frames, 2 frames)",
        skwt::PackRefTableFrames(sf, fswt3) && fswt3.size() == 512u + 2u * 544u && fswt3[4] == 3u && fswt3[5] == 0u && fswt3[6] == 2u);
  check("sk_host_load_wt_fswt loads FSWT v3 into slot 0",
        sk_host_load_wt_fswt(fswt3.data(), (uint32_t) fswt3.size()) == 0);
  double v3r0 = render_rms_e3(0), v3r1 = render_rms_e3(127);
  check("FSWT v3 renders & sweeps audibly", v3r0 > 1e-4 && v3r1 > 1e-4 && std::fabs(v3r0 - v3r1) > 1e-5);
  {
    float fr[64] = {};
    int n = sk_host_wt_eval_frame(0u, 0u, 0u, 0u, fr, 64u);
    bool level0 = n == 64;
    for (int i = 0; i < 64 && level0; i++)
      level0 = std::fabs(fr[i] - (float) ((int) sf[0][i * 4] / 128.0)) < 0.004f;
    check("FSWT v3 level 0 is the frame as given", level0);
  }
  {
    /* level 0 only: a high note reads the zeroed lower mips (level 4/5) and is silent; a low note
     * reads level 0 and sounds. The high note goes first, on a drained engine, so no older tail mixes in. */
    std::vector<uint8_t> z(512u + 544u, 0u);
    z[0] = 'F'; z[1] = 'S'; z[2] = 'W'; z[3] = 'T'; z[4] = 3u; z[6] = 1u;
    for (int i = 0; i < 256; i++) z[512u + (size_t) i] = (uint8_t) (int8_t) sf[0][i];
    bool ok = sk_host_load_wt_fswt(z.data(), (uint32_t) z.size()) == 0;
    uint8_t base[SK_WT_PATCH_BYTES];
    make_base_patch(base);
    base[2] = 0u; base[3] = 0u; base[14] = 127u; base[26] = 0u; base[29] = 0u; base[32] = 0u;
    sk_host_wt_patch_set(base, SK_WT_PATCH_BYTES);
    float drainL[512], drainR[512];
    for (int b = 0; b < 200; b++) sk_host_render_f32(drainL, drainR, 512);
    std::vector<float> loL, loR, hiL, hiR;
    render_block(hiL, hiR, 4, 96);
    render_block(loL, loR, 4, 12);
    char v3msg[96];
    std::snprintf(v3msg, sizeof v3msg, "FSWT v3 mip: low note level 0 (rms %.5f), high note deeper (rms %.5f)",
                  rms_of(loL), rms_of(hiL));
    check(v3msg, ok && rms_of(loL) > 1e-3 && rms_of(hiL) < rms_of(loL) * 0.01);
  }
  {
    /* 2c. the ported table banks (assets/wt_ref/tables.bin, bank_tables.bin): 66 + 132 tables all
     * pack into FSWT v3 images; two load into slot 0 and sound */
    std::vector<skwt::RefTable> shtb, shsb;
    const bool o1 = skwt::LoadRefBin("assets/wt_ref/tables.bin", shtb);
    const bool o2 = skwt::LoadRefBin("assets/wt_ref/bank_tables.bin", shsb);
    bool packOk = o1 && o2 && shtb.size() == 66u && shsb.size() == 132u;
    std::vector<uint8_t> img;
    for (const auto& t : shtb) packOk &= skwt::PackRefTable(t, img) && img.size() == 512u + (size_t) t.frames * 544u;
    for (const auto& t : shsb) packOk &= skwt::PackRefTable(t, img) && img.size() == 512u + (size_t) t.frames * 544u;
    check("table banks parse (66 + 132) and every table packs to an FSWT v3 image", packOk);
    bool sndOk = packOk;
    if (packOk) {
      uint8_t base[SK_WT_PATCH_BYTES];
      make_base_patch(base);
      base[2] = 0u; base[3] = 0u; base[26] = 0u; base[29] = 0u; base[32] = 0u;
      sk_host_wt_patch_set(base, SK_WT_PATCH_BYTES);
      for (int w = 0; w < 2; w++) {
        const skwt::RefTable& t = w == 0 ? shtb[8] : shsb[3];   /* ACID (level 0, 40F), FJPW (6-level, 64F) */
        skwt::PackRefTable(t, img);
        const bool loaded = sk_host_load_wt_fswt(img.data(), (uint32_t) img.size()) == 0;
        std::vector<float> L, R;
        render_block(L, R, 3, 55);
        sndOk &= loaded && finite_and_bounded(L) && rms_of(L) > 1e-4;
      }
    }
    check("ported tables load as FSWT v3 and render (ACID level 0, FJPW six-level)", sndOk);
  }
  {
    /* 2d. the ported bank presets (assets/wt_ref/bank_patches.bin, "SHPB"): every mapped 64-byte
     * patch applies and renders bounded and audible at C4 */
    std::vector<skwt::RefPreset> ps;
    const bool ok = skwt::LoadRefPresetBin("assets/wt_ref/bank_patches.bin", ps);
    const uint32_t n = (uint32_t) ps.size();
    uint32_t silent = 0, bad = 0;
    for (uint32_t i = 0; ok && i < n; i++) {
      if (sk_host_wt_patch_set(ps[i].patch.data(), SK_WT_PATCH_BYTES) != 0) bad++;
      sk_host_midi(0x90u, 57u, 110u);
      std::vector<float> bL(1024u, 0.f), bR(1024u, 0.f);
      for (int b = 0; b < 2; b++) sk_host_render_f32(&bL[(size_t) b * 512u], &bR[(size_t) b * 512u], 512);
      sk_host_midi(0x80u, 57u, 0u);
      if (!finite_and_bounded(bL) || rms_of(bL) < 1e-5) { silent++; std::printf("  silent bank preset %u: %s [%s] rms %.2e\n", (unsigned) i, ps[i].name.c_str(), ps[i].bank.c_str(), rms_of(bL)); }
    }
    char msg[112];
    std::snprintf(msg, sizeof msg, "bank presets: %u mapped patches apply and sound (%u silent, %u bad)",
                  (unsigned) n, (unsigned) silent, (unsigned) bad);
    check(msg, ok && n == 1347u && silent == 0u && bad == 0u);
  }

  /* 2e. the patch's base cutoff (flags bits 2..7) moves the filter: a low setting is dark, a
   * high one opens up. This is the field the VST desk's CUTOFF dial writes. */
  {
    uint8_t bp[SK_WT_PATCH_BYTES];
    make_base_patch(bp);
    bp[2] = 1u; bp[3] = 64u; bp[4] = 0u; bp[14] = 127u; bp[26] = 0u; bp[29] = 0u; bp[32] = 0u;
    bp[33] = 0u; bp[37] = 127u; bp[39] = 0x0Fu; bp[40] = 0u; bp[41] = 0u; bp[43] = 0u;
    const uint8_t cuts[3] = {6u, 20u, 60u};
    double rmsAt[3];
    for (int k = 0; k < 3; ++k) {
      bp[1] = (uint8_t) (cuts[k] << 2);        /* base cutoff; keytrack bit 0 stays off */
      sk_host_wt_patch_set(bp, SK_WT_PATCH_BYTES);
      std::vector<float> L, R;
      render_block(L, R, 4, 48);
      rmsAt[k] = rms_of(L);
    }
    char msg[96];
    std::snprintf(msg, sizeof msg, "base cutoff byte opens the filter (rms %.5f < %.5f < %.5f)",
                  rmsAt[0], rmsAt[1], rmsAt[2]);
    check(msg, rmsAt[0] > 1e-5 && rmsAt[0] < rmsAt[1] && rmsAt[1] < rmsAt[2]);
  }


  /* 3. sk_host_wt_patch_get / set roundtrip & P_E sync */
  uint8_t p[SK_WT_PATCH_BYTES], back[SK_WT_PATCH_BYTES];
  make_base_patch(p);
  check("sk_host_wt_patch_set accepts 64-byte patch", sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES) == 0);
  check("sk_host_wt_patch_get returns 64 bytes matching set",
        sk_host_wt_patch_get(back, SK_WT_PATCH_BYTES) == (int)SK_WT_PATCH_BYTES &&
        back[2] == 1u && back[3] == 64u && back[32] == 48u && back[39] == 0x0Fu);

  /* 4. All 32 warps bounded & key warps distinct from OFF (incl. REMAP 26..31) */
  std::vector<float> refL, refR, wL, wR;
  p[29] = 64u; p[32] = 48u; /* SUB & NOISE active for cross-mod */
  sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES);
  render_block(refL, refR, 3, 55);
  bool allWarpsOk = finite_and_bounded(refL) && rms_of(refL) > 1e-4;
  int remapDistinct = 0;
  for (uint8_t w = 1; w < 32u; ++w) {
    p[4] = w;
    sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES);
    render_block(wL, wR, 3, 55);
    allWarpsOk &= finite_and_bounded(wL) && finite_and_bounded(wR) && rms_of(wL) > 1e-5;
    if (w >= 26u && diff_of(refL, wL) > 1e-4) remapDistinct++;
    if (w == 1 || w == 3 || w == 5 || w == 7 || w == 15 || w == 19 || w == 20 || w == 24 || w == 26 || w == 30) {
      double d = diff_of(refL, wL);
      char msg[80];
      std::snprintf(msg, sizeof msg, "warp %u differs from OFF (diff=%.5f)", (unsigned)w, d);
      check(msg, d > 1e-4);
    }
  }
  check("all 32 warps render finite, bounded, audible audio", allWarpsOk);
  check("all 6 REMAP warps (26..31) differ from OFF", remapDistinct == 6);

  /* 5. All 16 built-in wavetables sweep audibly */
  make_base_patch(p);
  p[26] = 0u; p[29] = 0u; p[32] = 0u; /* isolate OSC A */
  bool allTablesOk = true;
  for (uint8_t ti = 1; ti <= 16u; ++ti) {
    std::vector<float> aL, aR, bL, bR;
    p[2] = ti; p[3] = 0u;
    sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES);
    render_block(aL, aR, 3, 57);
    p[3] = 127u;
    sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES);
    render_block(bL, bR, 3, 57);
    allTablesOk &= finite_and_bounded(aL) && finite_and_bounded(bL) && diff_of(aL, bL) > 1e-4;
  }
  check("all 16 built-in wavetables sweep audibly (pos 0 vs 127)", allTablesOk);

  /* 6. Simultaneous SUB + NOISE, flt_route & sub_direct */
  make_base_patch(p);
  p[14] = 0u; p[26] = 0u; p[29] = 100u; p[32] = 90u;
  sk_host_set_param(5u, 20); /* closed cutoff so bypass shows clearly */
  sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES);
  std::vector<float> routedL, routedR, dirL, dirR;
  render_block(routedL, routedR, 3, 48);
  p[1] = 2u; /* sub_direct */
  p[39] = 0x00u; /* route all dry */
  sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES);
  render_block(dirL, dirR, 3, 48);
  check("SUB + NOISE run simultaneously; sub_direct/flt_route change output",
        rms_of(routedL) > 1e-4 && rms_of(dirL) > 1e-4 && diff_of(routedL, dirL) > 1e-4);

  /* 7. All 12 filter types bounded & distinct from LP12 (incl. LP 6, ALLPASS, FLANGE) */
  make_base_patch(p);
  sk_host_set_param(5u, 64);
  p[34] = 85u; /* resonant */
  p[33] = 0u;
  sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES);
  std::vector<float> fRefL, fRefR, fL, fR;
  render_block(fRefL, fRefR, 3, 55);
  bool allFiltOk = finite_and_bounded(fRefL);
  int distinctFilt = 0;
  for (uint8_t ft = 1; ft < 12u; ++ft) {
    p[33] = ft;
    sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES);
    render_block(fL, fR, 3, 55);
    allFiltOk &= finite_and_bounded(fL) && rms_of(fL) > 1e-5;
    if (diff_of(fRefL, fL) > 1e-4) distinctFilt++;
  }
  check("all 12 filter types finite, bounded, distinct from MG LP 12", allFiltOk && distinctFilt == 11);

  /* 7b. CHAOS mod source (8) -> WARP B (8) & PAN (9) destinations */
  make_base_patch(p);
  p[18] = 5u; /* OSC B FOLD */
  p[19] = 40u;
  p[56] = (uint8_t)(8u | (8u << 4)); /* CHAOS -> WARP B */
  p[57] = (uint8_t)(8u | (9u << 4)); /* CHAOS -> PAN */
  p[60] = 60;
  p[61] = 60;
  sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES);
  std::vector<float> cL, cR;
  render_block(cL, cR, 4, 60);
  check("CHAOS mod source -> WARP B & PAN renders bounded stereo",
        finite_and_bounded(cL) && finite_and_bounded(cR) && rms_of(cL) > 1e-4 && diff_of(cL, cR) > 1e-4);

  /* 7c. Verify all factory presets from 13 (the 19 Stage 6c patches + the 100 ported, 32..131) load
   * 64-byte patches and render cleanly */
  bool factoryOk = true;
  uint32_t npres = sk_host_engine_factory_count(11u);
  factoryOk &= (npres >= 132u);
  for (uint32_t pr = 13u; pr < npres; ++pr) {
    int arc = sk_host_engine_factory_apply(11u, pr);
    uint8_t fp[SK_WT_PATCH_BYTES] = {};
    int gotp = sk_host_wt_patch_get(fp, SK_WT_PATCH_BYTES);
    std::vector<float> pL, pR;
    render_block(pL, pR, 4, 57);
    factoryOk &= (arc != 0) && (gotp == (int)SK_WT_PATCH_BYTES) && fp[0] == 1u &&
                 finite_and_bounded(pL) && rms_of(pL) > 1e-5;
  }
  {
    char msg[96];
    std::snprintf(msg, sizeof msg, "factory presets 13..%u load 64-byte patches and render cleanly", (unsigned) npres - 1u);
    check(msg, factoryOk);
  }

  /* 8. Stereo spread (L != R with unison width / pan) */
  make_base_patch(p);
  p[6] = 4u; p[7] = 70u; p[9] = 127u; p[13] = (uint8_t)(int8_t)40;
  sk_host_wt_patch_set(p, SK_WT_PATCH_BYTES);
  std::vector<float> sL, sR;
  render_block(sL, sR, 3, 60);
  check("stereo render produces L != R with unison width and pan",
        finite_and_bounded(sL) && finite_and_bounded(sR) && diff_of(sL, sR) > 1e-4);

  /* 9. sk_host_wt_eval_frame returns bounded non-zero waveform points */
  float frame[64] = {};
  int got = sk_host_wt_eval_frame(1u, 64u, 1u, 96u, frame, 64u);
  float fpk = 0.f;
  bool fOk = (got == 64);
  for (float x : frame) {
    fOk &= std::isfinite(x) && std::fabs(x) <= 1.0f;
    fpk = std::max(fpk, std::fabs(x));
  }
  check("sk_host_wt_eval_frame returns 64 bounded non-zero points", fOk && fpk > 0.1f);

  std::printf("%s\n", g_fails ? "WT FSWT BRIDGE TEST FAILED" : "wt fswt bridge test passed");
  return g_fails != 0;
}
