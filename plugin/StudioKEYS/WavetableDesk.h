/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

/* SHRUB-inspired tabbed desk for WTABLE (Stage 6d, docs/SHRUB_SPEC.md).
 * Consumes WavetableReader.h (namespace skwt) read-only so Serum .wav imports,
 * RULE tables, and ADDITIVE tables can be inspected, packed to FSWT v1/v2
 * (smp_user_hdr_t layout: frame count at byte 6, data at offset 512), and loaded
 * live into eng_wt.c via sk_host_load_wt_fswt().
 * Vector-rendered with the P7 desk kit (EngineDeskUI.h). No Xfer/SHRUB assets. */

#include "EngineDeskUI.h"
#include "WavetableReader.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace skwtable {

using namespace iplug;
using namespace igraphics;

inline constexpr uint32_t kFswtHdr = 512u;
inline constexpr uint32_t kFswtMaxF8 = 16u;
inline constexpr uint32_t kFswtMaxF16 = 8u;

/** Pack a skwt::Table into the device FSWT image (v2 = 16-bit LE <=8 frames, v1 = 8-bit <=16 frames). */
inline bool PackFswt(const skwt::Table& tbl, std::vector<uint8_t>& out, bool bit16 = true)
{
  if (tbl.frames.empty())
    return false;
  const uint32_t maxf = bit16 ? kFswtMaxF16 : kFswtMaxF8;
  const uint32_t srcN = (uint32_t) tbl.frames.size();
  const uint32_t nf = std::min(srcN, maxf);
  const uint32_t bytesPerSample = bit16 ? 2u : 1u;
  out.assign(kFswtHdr + nf * skwt::kFrame * bytesPerSample, 0u);
  out[0] = 'F';
  out[1] = 'S';
  out[2] = 'W';
  out[3] = 'T';
  out[4] = bit16 ? 2u : 1u; /* uint16 LE version */
  out[5] = 0u;
  out[6] = (uint8_t) nf;    /* smp_user_hdr_t.nz */
  out[7] = 0u;

  for (uint32_t f = 0; f < nf; ++f)
  {
    const uint32_t srcIdx = nf == 1u ? 0u : (f * (srcN - 1u)) / (nf - 1u);
    const std::vector<float>& fr = tbl.frames[srcIdx];
    const uint32_t dstOff = kFswtHdr + f * skwt::kFrame * bytesPerSample;
    for (uint32_t i = 0; i < skwt::kFrame; ++i)
    {
      const float x = i < fr.size() ? std::clamp(fr[i], -1.f, 1.f) : 0.f;
      if (bit16)
      {
        int32_t q = (int32_t) std::lround(x * 32767.f);
        if (q > 32767) q = 32767;
        if (q < -32768) q = -32768;
        const uint16_t u = (uint16_t) (int16_t) q;
        out[dstOff + i * 2u] = (uint8_t) (u & 0xFFu);
        out[dstOff + i * 2u + 1u] = (uint8_t) (u >> 8);
      }
      else
      {
        int32_t q = (int32_t) std::lround(x * 127.f);
        if (q > 127) q = 127;
        if (q < -128) q = -128;
        out[dstOff + i] = (uint8_t) (int8_t) q;
      }
    }
  }
  return true;
}

struct DeskState
{
  int tab = 0; /* 0 OSC A/B · 1 SUB/FILTER · 2 LFO/MOD · 3 TABLE/IMPORT */
  skwt::Table table;
  std::string tableName = "HARMONIC (built-in)";
  std::string status = "FSWT ready — load a Serum .wav or generate a table";
  std::function<void(int)> onTab;
  std::function<void()> onImportWav;
  std::function<void(int)> onSynthTable; /* 0 additive, 1 rule30, 2 rule90, 3 clear */
};

/** Live wavetable waveform scope reading E0..E11 and the loaded skwt::Table. */
class WtScope final : public IControl
{
public:
  WtScope(const IRECT& bounds, uint32_t pe0, const DeskState& st)
  : IControl(bounds)
  , mPe0(pe0)
  , mState(st)
  {
  }

  void Draw(IGraphics& g) override
  {
    const IRECT plot = skengui::ScopeWell(g, mRECT);
    const int posParam = std::clamp((int) sk_host_get_param(mPe0 + 3), 0, 127);
    const int warpParam = std::clamp((int) sk_host_get_param(mPe0 + 10), 0, 14);
    const int fmode = std::clamp((int) sk_host_get_param(mPe0 + 11), 0, 19);
    const float pos = (float) posParam / 127.f;

    constexpr int kPts = 128;
    float lastX = plot.L, lastY = plot.MH();
    const bool hasTable = !mState.table.frames.empty();
    const size_t nf = mState.table.frames.size();

    for (int i = 0; i < kPts; ++i)
    {
      float ph = (float) i / (float) (kPts - 1);
      /* Lightweight warp preview matching the first common eng_wt.c warps. */
      if (warpParam == 1) ph = std::fmod(ph * 2.f, 1.f);             /* SYNC */
      else if (warpParam == 2) ph = std::pow(ph, 0.65f);             /* BEND+ */
      else if (warpParam == 3) ph = std::pow(ph, 1.55f);             /* BEND- */
      else if (warpParam == 4) ph = ph < 0.5f ? ph * 2.f : 2.f - ph * 2.f; /* MIRR */
      else if (warpParam == 6) ph = 1.f - ph;                        /* REV */

      float v = 0.f;
      if (hasTable)
      {
        const float ff = pos * (float) (nf > 1 ? nf - 1 : 0);
        const size_t f0 = std::min((size_t) ff, nf - 1);
        const size_t f1 = std::min(f0 + 1, nf - 1);
        const float frac = ff - (float) f0;
        const auto& fr0 = mState.table.frames[f0];
        const auto& fr1 = mState.table.frames[f1];
        const size_t idx = std::min((size_t) (ph * (float) (skwt::kFrame - 1)), fr0.size() - 1);
        const float s0 = idx < fr0.size() ? fr0[idx] : 0.f;
        const float s1 = idx < fr1.size() ? fr1[idx] : s0;
        v = s0 + (s1 - s0) * frac;
      }
      else
      {
        const float h1 = (float) std::clamp((int) sk_host_get_param(mPe0), 0, 127) / 127.f;
        const float h2 = (float) std::clamp((int) sk_host_get_param(mPe0 + 1), 0, 127) / 127.f * 0.25f;
        v = 0.72f * h1 * std::sin(ph * 6.283185f)
          + 0.30f * std::sin(ph * 12.56637f)
          + 0.16f * std::sin(ph * 18.84956f)
          + h2 * std::sin(ph * 25.13274f);
      }
      if (warpParam == 5)
        v = std::clamp(v * 2.f, -1.f, 1.f); /* FOLD visual hint */
      v = std::clamp(v, -1.f, 1.f) * 0.86f;

      const float x = plot.L + ph * 0.f + ((float) i / (float) (kPts - 1)) * plot.W();
      const float y = plot.MH() - v * plot.H() * 0.45f;
      if (i > 0)
        g.DrawLine(skmint::kAccent, lastX, lastY, x, y, 0, 2.f);
      lastX = x;
      lastY = y;
    }

    static const char* const kFm[5] = {"LP", "BP", "HP", "NOTCH", "PEAK"};
    char badge[32];
    if (hasTable)
      snprintf(badge, sizeof badge, "%uF", (unsigned) nf);
    else
      snprintf(badge, sizeof badge, "HARM");
    skengui::DrawChip(g, IRECT(mRECT.L + 6.f, mRECT.T + 5.f, mRECT.L + 62.f, mRECT.T + 22.f), "", badge, hasTable);
    skengui::DrawChip(g, IRECT(mRECT.R - 68.f, mRECT.T + 5.f, mRECT.R - 6.f, mRECT.T + 22.f), "", kFm[fmode % 5], false);
  }

private:
  uint32_t mPe0;
  const DeskState& mState;
};

/** Attach a single engine param cell for E0..E11 (bypassing the legacy 8-param cap). */
inline void AttachWtParamCell(const skengui::AttachFn& attach, const IRECT& r,
                              uint32_t ei, const char* fallbackLabel, const IVStyle& style)
{
  const uint32_t fwId = sk_host_pe0_id() + ei;
  const char* lab = fallbackLabel;
  struct sk_host_param_info info {};
  if (sk_host_get_param_info(fwId, &info) && (info.names || info.fmt == 8))
    attach(new SkParamMenu(r.GetCentredInside(std::min(r.W() - 4.f, 96.f), 42.f), fwId, lab, style));
  else
    attach(new SkParamKnob(r.GetCentredInside(std::min({r.W() - 4.f, r.H() - 4.f, 58.f})), fwId, lab, style));
}

inline void AttachWavetableDesk(const skengui::AttachFn& attach, const IRECT& body,
                                const IVStyle& style, DeskState& st,
                                int pAtk, int pDec, int pSus, int pRel)
{
  const uint32_t pe0 = sk_host_pe0_id();
  if (st.tab < 0 || st.tab > 3)
    st.tab = 0;

  /* Top tab strip (SHRUB-style screens over the SMK-37 WTABLE engine). */
  const IRECT tabBar = body.GetFromTop(24.f).GetPadded(-1.f);
  const IRECT main = body.GetReducedFromTop(28.f);
  static const char* const kTabs[4] = {"OSC A/B", "SUB / FILTER", "LFO / MOD", "TABLE / IMPORT"};
  for (int t = 0; t < 4; ++t)
  {
    const IRECT cell = tabBar.GetGridCell(t, 1, 4).GetPadded(-2.f);
    IVStyle ts = style;
    if (t == st.tab)
      ts = ts.WithColor(kFG, skmint::kSel).WithColor(kFR, skmint::kAccent);
    attach(new IVButtonControl(cell, [&st, t](IControl*) {
      if (st.onTab)
        st.onTab(t);
    }, kTabs[t], ts));
  }

  const float w = main.W();
  const float stripH = std::clamp(main.H() * 0.30f, 58.f, 86.f);
  const IRECT top = main.GetReducedFromBottom(stripH + 4.f);
  const IRECT strip = main.GetFromBottom(stripH);

  /* Left column: live wavetable scope. */
  const IRECT scopeCol = top.GetFromLeft(w * 0.34f).GetPadded(-3.f);
  attach(new skengui::ModulePanel(scopeCol, st.tableName.c_str()));
  attach(new WtScope(scopeCol.GetReducedFromTop(22.f).GetPadded(-5.f), pe0, st));

  /* Right column: tab contents. */
  const IRECT rhs = top.GetReducedFromLeft(w * 0.34f).GetPadded(-3.f);
  if (st.tab == 0)
  {
    attach(new skengui::ModulePanel(rhs, "OSC A / B · WARP"));
    const IRECT g = rhs.GetReducedFromTop(22.f).GetPadded(-4.f);
    static const struct { uint32_t ei; const char* lab; } kOsc[] = {
      {0, "A H1"}, {1, "A UNI"}, {2, "MIX"},
      {3, "B OFF"}, {8, "B LVL"}, {10, "WARP"},
    };
    for (int i = 0; i < 6; ++i)
      AttachWtParamCell(attach, g.GetGridCell(i, 2, 3).GetPadded(-3.f), kOsc[i].ei, kOsc[i].lab, style);
  }
  else if (st.tab == 1)
  {
    attach(new skengui::ModulePanel(rhs, "SUB / NOISE · FILTER"));
    const IRECT g = rhs.GetReducedFromTop(22.f).GetPadded(-4.f);
    static const struct { uint32_t ei; const char* lab; } kFilt[] = {
      {4, "SUB"}, {5, "SUB SH"}, {6, "RES"},
      {7, "ENV>F"}, {11, "FMODE"},
    };
    for (int i = 0; i < 5; ++i)
      AttachWtParamCell(attach, g.GetGridCell(i, 2, 3).GetPadded(-3.f), kFilt[i].ei, kFilt[i].lab, style);
  }
  else if (st.tab == 2)
  {
    attach(new skengui::ModulePanel(rhs, "LFO · MODULATION"));
    const IRECT g = rhs.GetReducedFromTop(22.f).GetPadded(-4.f);
    static const struct { uint32_t ei; const char* lab; } kMod[] = {
      {9, "LFO SPD"}, {11, "FMODE"}, {7, "ENV>F"}, {10, "WARP"},
    };
    for (int i = 0; i < 4; ++i)
      AttachWtParamCell(attach, g.GetGridCell(i, 1, 4).GetPadded(-3.f), kMod[i].ei, kMod[i].lab, style);
  }
  else
  {
    attach(new skengui::ModulePanel(rhs, "SERUM .WAV / BUILT-IN TABLES → FSWT v2"));
    const IRECT g = rhs.GetReducedFromTop(24.f).GetPadded(-6.f);
    const IRECT btns = g.GetFromTop(38.f);
    attach(new IVButtonControl(btns.GetGridCell(0, 1, 4).GetPadded(-2.f), [&st](IControl*) {
      if (st.onImportWav) st.onImportWav();
    }, "LOAD .WAV", style));
    attach(new IVButtonControl(btns.GetGridCell(1, 1, 4).GetPadded(-2.f), [&st](IControl*) {
      if (st.onSynthTable) st.onSynthTable(0);
    }, "ADDITIVE", style));
    attach(new IVButtonControl(btns.GetGridCell(2, 1, 4).GetPadded(-2.f), [&st](IControl*) {
      if (st.onSynthTable) st.onSynthTable(1);
    }, "RULE 30", style));
    attach(new IVButtonControl(btns.GetGridCell(3, 1, 4).GetPadded(-2.f), [&st](IControl*) {
      if (st.onSynthTable) st.onSynthTable(3);
    }, "CLEAR", style));
    attach(new ITextControl(g.GetReducedFromTop(44.f), st.status.c_str(),
      IText(12.f, skmint::kMid, skmint::kFont, EAlign::Near)));
  }

  /* Bottom shared ADSR strip (same P7 desk kit as the other synth desks). */
  skengui::AttachAdsrStrip(attach, strip, style, pAtk, pDec, pSus, pRel);
}

} // namespace skwtable
