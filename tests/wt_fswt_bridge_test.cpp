/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* Integration test for the Stage 6d VST -> firmware bridge:
 * synthetic 2-frame Serum-style WAV -> skwt::Load() -> skwtable::PackFswt() ->
 * sk_host_load_wt_fswt() -> eng_wt.c renders non-zero audio that moves when E3 sweeps. */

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

/* Minimal standalone FSWT v2 packer test matching WavetableDesk.h::PackFswt (without iPlug2). */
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

static bool write_test_wav(const char* path)
{
  const uint32_t ns = 2u * skwt::kFrame;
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
  for (uint32_t i = 0; i < skwt::kFrame; ++i) {
    /* frame 0: sine */
    int16_t s = (int16_t)std::lround(std::sin(2.0 * 3.14159265358979 * i / skwt::kFrame) * 28000.0);
    std::fwrite(&s, 2, 1, f);
  }
  for (uint32_t i = 0; i < skwt::kFrame; ++i) {
    /* frame 1: bright ramp (opposite energy profile from sine) */
    int16_t s = (int16_t)std::lround(((double)i / skwt::kFrame * 2.0 - 1.0) * 28000.0);
    std::fwrite(&s, 2, 1, f);
  }
  std::fclose(f);
  return true;
}

static double render_rms(int32_t e3)
{
  const uint32_t pe0 = sk_host_pe0_id();
  sk_host_set_param(pe0 + 3u, e3);
  sk_host_midi(0x90u, 60u, 110u);
  float bufL[512], bufR[512];
  double acc = 0.0;
  for (int b = 0; b < 4; ++b) {
    sk_host_render_f32(bufL, bufR, 512);
    for (int i = 0; i < 512; ++i)
      acc += (double)bufL[i] * (double)bufL[i];
  }
  sk_host_midi(0x80u, 60u, 0u);
  sk_host_render_f32(bufL, bufR, 512);
  return std::sqrt(acc / (4.0 * 512.0));
}

int main()
{
  sk_host_init();
  sk_host_boot();
  const char* wavPath = "/tmp/sk_wt_bridge_test.wav";
  check("write synthetic 2-frame Serum WAV", write_test_wav(wavPath));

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
  sk_host_set_desk(11); /* WTABLE = ENGINE_ORDER's 12th desk */
  const uint32_t pe0 = sk_host_pe0_id();
  sk_host_set_param(pe0 + 8u, 100); /* OSC B level */
  double r0 = render_rms(0);
  double r1 = render_rms(127);
  check("eng_wt renders audible audio from FSWT v2 (E3=0 and E3=127)",
        r0 > 1e-4 && r1 > 1e-4);
  std::printf("  RMS E3=0: %.6f, E3=127: %.6f\n", r0, r1);
  check("E3 sweep changes RMS between sine and saw frames",
        std::fabs(r0 - r1) > 1e-5);

  std::printf("%s\n", g_fails ? "WT FSWT BRIDGE TEST FAILED" : "wt fswt bridge test passed");
  return g_fails != 0;
}
