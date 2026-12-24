/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

/* reference-inspired clean-room VST desk for WTABLE (Stage 6d+, docs/WAVETABLE_REFERENCE.md).
 * Mirrors the reference editor's layout & slate/lime/cyan/gold/orange visual language using
 * vector IGraphics rendering and the embedded Plus Jakarta Sans font (no third-party assets).
 * Drives the 64-byte wt_patch_t live via sk_host_wt_patch_{get,set}(), evaluates waveforms via
 * sk_host_wt_eval_frame(), and packs Serum .wav / RULE / ADDITIVE tables to FSWT v1/v2. */

#include "DeskParams.h"
#include "EngineDeskUI.h"
#include "WavetableReader.h"
#include "sk_host.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace skwtable {

using namespace iplug;
using namespace igraphics;

inline constexpr uint32_t kFswtHdr = 512u;
inline constexpr uint32_t kFswtMaxF8 = 16u;
inline constexpr uint32_t kFswtMaxF16 = 8u;
inline constexpr uint32_t kPatchBytes = 64u;

/* ---- reference-inspired dark slate palette (clean-room vector colours) ---- */
namespace pal {
inline const IColor kBackdrop (255, 17, 19, 22);     /* #111316 */
inline const IColor kBandTop  (255, 70, 82, 94);     /* #46525e */
inline const IColor kBandBot  (255, 55, 65, 75);     /* #37414b */
inline const IColor kScreen   (255, 19, 24, 29);     /* #13181d */
inline const IColor kDeckTop  (255, 52, 61, 71);     /* #343d47 */
inline const IColor kDeckBot  (255, 42, 50, 58);     /* #2a323a */
inline const IColor kEdge     (255, 7, 9, 11);       /* #07090b */
inline const IColor kSeam     (255, 10, 13, 16);     /* #0a0d10 */
inline const IColor kTabBg    (255, 27, 31, 35);     /* #1b1f23 */
inline const IColor kTabAct   (255, 37, 43, 49);     /* #252b31 */
inline const IColor kNumBg    (255, 13, 15, 17);     /* #0d0f11 */
inline const IColor kCtrlRim  (255, 38, 46, 54);     /* #262e36 */
inline const IColor kKnobBody (255, 32, 37, 43);     /* #20252b */
inline const IColor kKnobRim  (255, 80, 92, 104);    /* #505c68 */
inline const IColor kLabel    (255, 169, 180, 191);  /* #a9b4bf */
inline const IColor kValue    (255, 228, 234, 239);  /* #e4eaef */
inline const IColor kDim      (255, 100, 110, 120);
inline const IColor kGrid     (42, 140, 165, 190);
inline const IColor kLime     (255, 155, 238, 94);   /* #9bee5e */
inline const IColor kWaveHot  (255, 218, 246, 92);   /* bright lime-yellow active slice */
inline const IColor kWaveDim  (115, 88, 170, 96);    /* muted green history slices */
inline const IColor kCyan     (255, 51, 196, 255);   /* #33c4ff */
inline const IColor kCyanAlt  (255, 79, 183, 255);   /* #4fb7ff */
inline const IColor kGold     (255, 252, 222, 103);  /* #fcde67 */
inline const IColor kOrange   (255, 232, 125, 44);   /* #e87d2c */
inline const IColor kInkDark  (255, 17, 19, 22);
} // namespace pal

/* ---- wt_patch_t byte offsets (kept 1:1 with firmware/src/eng_wt.c) ---- */
namespace off {
inline constexpr size_t kVer = 0, kFlags = 1;
inline constexpr size_t kATable = 2, kAPos = 3, kAWarp = 4, kAWarpAmt = 5, kAUni = 6, kADet = 7,
                        kABlend = 8, kAWidth = 9, kAOct = 10, kASemi = 11, kAFine = 12, kAPan = 13,
                        kALvl = 14, kARand = 15;
inline constexpr size_t kBTable = 16, kBPos = 17, kBWarp = 18, kBWarpAmt = 19, kBUni = 20, kBDet = 21,
                        kBOct = 22, kBSemi = 23, kBFine = 24, kBPan = 25, kBLvl = 26;
inline constexpr size_t kSubShape = 27, kSubOct = 28, kSubLvl = 29;
inline constexpr size_t kNoiseColor = 30, kNoisePitch = 31, kNoiseLvl = 32;
inline constexpr size_t kFltType = 33, kFltRes = 34, kFltDrive = 35, kFltFat = 36, kFltMix = 37,
                        kFltEnv2 = 38, kFltRoute = 39;
inline constexpr size_t kEnv2Atk = 40, kEnv2Dec = 41, kEnv2Sus = 42, kEnv2Rel = 43;
inline constexpr size_t kLfoRate0 = 44, kLfoShape0 = 46, kLfoMode0 = 48, kLfoDepth0 = 50,
                        kLfoSmooth0 = 52, kLfoDest0 = 54;
inline constexpr size_t kModSd0 = 56, kModAmt0 = 60;
} // namespace off

inline const char* const kTableNames[17] = {
  "FSWT/BSC", "BASIC", "ANALOG", "FORMANT", "FM BELL", "ACID", "PWM DIGI", "ORGAN", "FOLD",
  "HARMONIC", "VOCAL AI", "METALLIC", "SUPERSAW", "SUB HARM", "BIT STEP", "WAVEFOLD", "RESO SWP"
};
inline const char* const kWarpNames[32] = {
  "OFF", "SYNC", "BEND+", "BEND-", "MIRR", "FOLD", "REV",
  "PWM", "ASYM+", "ASYM-", "QNTZ", "PD (B)", "FM (B)", "AM (B)", "RM (B)",
  "SYNC WIN", "SYNC 1/2", "BEND+/-", "ASYM+/-", "FLIP",
  "FM (SUB)", "AM (SUB)", "RM (SUB)", "FM (NOIS)", "AM (NOIS)", "RM (NOIS)",
  "RMAP 4SW", "RMAP 4TR", "RMAP KNE", "RMAP PK", "RMAP HLD", "RMAP SQR"
};
inline const char* const kFiltNames[12] = {
  "MG LP 12", "MG LP 24", "BP 12", "HP 12", "NOTCH", "PEAK", "ACID", "COMB+", "COMB-",
  "LP 6", "ALLPASS", "FLANGE"
};
inline const char* const kSubNames[6] = {"SIN", "TRI", "SQR", "SAW", "RRC", "PLS"};
inline const char* const kNoiseNames[7] = {"WHITE", "PINK", "BROWN", "BLUE", "CRUSH", "RADIO", "SID"};
inline const char* const kLfoShapes[7] = {"SIN", "TRI", "SAW DN", "SAW UP", "SQR", "S&H", "EXP"};
inline const char* const kLfoModes[3] = {"FREE", "RETRIG", "ENV"};
inline const char* const kModSrc[10] = {"NONE", "ENV2", "LFO1", "LFO2", "VEL", "NOTE", "RAND", "MODW", "CHAOS", "BEND"};
inline const char* const kModDst[10] = {"NONE", "CUTOFF", "WT A", "WT B", "WARP", "PITCH", "RES", "LEVEL", "WARP B", "PAN"};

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
  out[4] = bit16 ? 2u : 1u;
  out[5] = 0u;
  out[6] = (uint8_t) nf;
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
  int tab = 0;          /* 0 OSC · 1 ENV/LFO/MATRIX · 2 TABLES/IMPORT */
  int envSubTab = 0;    /* 0 ENV 1 (AMP) · 1 ENV 2 (MOD) */
  int lfoSubTab = 0;    /* 0 LFO 1 · 1 LFO 2 */
  bool fswtBit16 = true;
  bool patchLoaded = false;
  std::array<uint8_t, kPatchBytes> patch {};
  std::array<float, 16> additiveHarmonics {
    1.0f, 0.5f, 0.333f, 0.25f, 0.2f, 0.167f, 0.143f, 0.125f,
    0.111f, 0.1f, 0.091f, 0.083f, 0.077f, 0.071f, 0.067f, 0.063f
  };
  skwt::Table table;
  std::string tableName = "FSWT / BASIC";
  std::string status = "Ready — load a Serum .wav or generate ADDITIVE / RULE tables.";
  std::function<void(int)> onTab;
  std::function<void()> onPatchEdit;      /* sets mWtPatchPending — never rebuilds inline */
  std::function<void()> onRebuild;        /* sets mRebuildPending for sub-tab / toggle changes */
  std::function<void()> onImportWav;
  std::function<void(int)> onSynthTable;  /* 0 additive, 1 rule30, 2 rule90, 3 clear */
  std::function<void()> onAdditiveChange; /* sets mWtAdditivePending — flushed in OnIdle */
  std::function<void()> onSavePatch;      /* clean-room .skwt ("SKWT" + 64B wt_patch_t) */
  std::function<void()> onLoadPatch;
  /* the ported table banks (assets/wt_ref/tables.bin "SHTB", bank_tables.bin "SHSB"): packed to
   * FSWT v3 (the 6-level layout the 36 KiB slot plays) and sent to slot 0 */
  std::vector<skwt::RefTable> portTables;
  int portIdx = -1;
  std::string portName = "-";
  std::function<void()> onLoadPortTables;
  std::function<void(int)> onPortTable;
  /* the ported bank presets (bank_patches.bin "SHPB"): PRE < / > applies one as a 64-byte patch */
  std::vector<skwt::RefPreset> portPresets;
  int portPresetIdx = -1;
  std::string portPresetName = "-";
  std::function<void()> onLoadPortPresets;
  std::function<void(int)> onPortPreset;
};

inline void EnsurePatchLoaded(DeskState& st)
{
  if (!st.patchLoaded)
  {
    if (sk_host_wt_patch_get(st.patch.data(), (uint32_t) st.patch.size()) == (int) kPatchBytes)
      st.patchLoaded = true;
    else
    {
      st.patch.fill(0u);
      st.patch[off::kVer] = 1u;
      st.patch[off::kAWarpAmt] = 96u;
      st.patch[off::kAUni] = 1u;
      st.patch[off::kADet] = 40u;
      st.patch[off::kABlend] = 75u;
      st.patch[off::kAWidth] = 96u;
      st.patch[off::kALvl] = 127u;
      st.patch[off::kBUni] = 1u;
      st.patch[off::kSubOct] = (uint8_t) (int8_t) -1;
      st.patch[off::kNoisePitch] = 96u;
      st.patch[off::kFltRes] = 40u;
      st.patch[off::kFltMix] = 127u;
      st.patch[off::kFltRoute] = 0x0Fu;
      st.patch[off::kEnv2Atk] = 4u;
      st.patch[off::kEnv2Dec] = 50u;
      st.patch[off::kEnv2Rel] = 35u;
      st.patchLoaded = true;
    }
  }
}

/* ---- 3-tier reference slate module panel ---- */
class WtModulePanel final : public IControl
{
public:
  WtModulePanel(const IRECT& bounds, const char* title, const IColor& accent, float hdrH = 20.f)
  : IControl(bounds), mTitle(title ? title : ""), mAccent(accent), mHdrH(hdrH) {}

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(pal::kDeckBot, mRECT, 3.f);
    const IRECT hdr = mRECT.GetFromTop(mHdrH);
    const IRECT hdrTop = hdr.GetFromTop(mHdrH * 0.52f);
    const IRECT hdrBot = hdr.GetReducedFromTop(mHdrH * 0.52f);
    g.FillRect(pal::kBandTop, hdrTop);
    g.FillRect(pal::kBandBot, hdrBot);
    /* Deck upper subtle band */
    const IRECT deck = mRECT.GetReducedFromTop(mHdrH);
    g.FillRect(pal::kDeckTop, deck.GetFromTop(deck.H() * 0.35f));
    g.DrawLine(pal::kSeam, mRECT.L, hdr.B, mRECT.R, hdr.B, 0, 1.f);
    g.DrawRoundRect(pal::kEdge, mRECT, 3.f, 0, 1.25f);
    if (!mTitle.empty())
      g.DrawText(IText(11.f, mAccent, skmint::kFont, EAlign::Near, EVAlign::Middle),
                 mTitle.c_str(), hdr.GetHPadded(-6.f));
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}

private:
  std::string mTitle;
  IColor mAccent;
  float mHdrH;
};

/* ---- reference navigation tab with gold active label + lime LED dot ---- */
class WtTabButton final : public IControl
{
public:
  WtTabButton(const IRECT& bounds, const char* label, bool active, std::function<void()> onClick)
  : IControl(bounds), mLabel(label), mActive(active), mOnClick(std::move(onClick)) {}

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(mActive ? pal::kTabAct : pal::kTabBg, mRECT, 3.f);
    g.DrawRoundRect(mActive ? pal::kBandTop : pal::kEdge, mRECT, 3.f, 0, 1.f);
    const IColor ink = mActive ? pal::kGold : pal::kLabel;
    g.DrawText(IText(11.5f, ink, skmint::kFont, EAlign::Center, EVAlign::Middle),
               mLabel.c_str(), mRECT.GetReducedFromBottom(mActive ? 4.f : 0.f));
    if (mActive)
    {
      g.FillEllipse(pal::kLime, mRECT.MW(), mRECT.B - 3.5f, 2.2f, 2.2f);
    }
  }

  void OnMouseDown(float, float, const IMouseMod&) override
  {
    if (mOnClick) mOnClick();
  }

private:
  std::string mLabel;
  bool mActive;
  std::function<void()> mOnClick;
};

/* ---- 3D stacked wireframe wavetable scope ---- */
class Wt3DScope final : public IControl
{
public:
  Wt3DScope(const IRECT& bounds, const DeskState& st, bool isOscB)
  : IControl(bounds), mState(st), mIsOscB(isOscB) {}

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(pal::kScreen, mRECT, 2.f);
    g.DrawRoundRect(pal::kCtrlRim, mRECT, 2.f, 0, 1.f);

    const uint8_t tbl = mState.patch[mIsOscB ? off::kBTable : off::kATable];
    const uint8_t pos = mState.patch[mIsOscB ? off::kBPos : off::kAPos];
    const uint8_t warp = mState.patch[mIsOscB ? off::kBWarp : off::kAWarp];
    const uint8_t wamt = mState.patch[mIsOscB ? off::kBWarpAmt : off::kAWarpAmt];
    const bool useUser = (tbl == 0u && !mState.table.frames.empty());

    constexpr int kLayers = 6;
    constexpr int kPts = 64;
    float wave[kPts];
    const float padX = 8.f, padY = 8.f;
    const float dx = 5.f, dy = -3.8f;
    const float w = std::max(16.f, mRECT.W() - padX * 2.f - dx * (kLayers - 1));
    const float amp = std::max(8.f, (mRECT.H() - padY * 2.f - std::abs(dy) * (kLayers - 1)) * 0.44f);
    const float baseCy = mRECT.B - padY - amp - 3.f;

    for (int s = kLayers - 1; s >= 0; --s)
    {
      const uint32_t fp = ((uint32_t) pos + (uint32_t) s * 14u) & 127u;
      if (useUser)
      {
        const size_t nf = mState.table.frames.size();
        const float ff = (float) fp / 127.f * (float) (nf > 1 ? nf - 1 : 0);
        const size_t f0 = std::min((size_t) ff, nf - 1);
        const size_t f1 = std::min(f0 + 1, nf - 1);
        const float fr = ff - (float) f0;
        const auto& fr0 = mState.table.frames[f0];
        const auto& fr1 = mState.table.frames[f1];
        for (int i = 0; i < kPts; ++i)
        {
          const size_t idx = std::min((size_t) (i * (skwt::kFrame - 1) / (kPts - 1)), fr0.size() - 1);
          const float a = idx < fr0.size() ? fr0[idx] : 0.f;
          const float b = idx < fr1.size() ? fr1[idx] : a;
          wave[i] = a + (b - a) * fr;
        }
      }
      else
      {
        sk_host_wt_eval_frame(tbl, fp, warp, wamt, wave, kPts);
      }

      const float ox = mRECT.L + padX + (float) s * dx;
      const float cy = baseCy + (float) s * dy;
      const IColor col = (s == 0) ? pal::kWaveHot : IColor(55 + (kLayers - s) * 14, 92, 185, 98);
      const float lw = (s == 0) ? 2.0f : 1.0f;
      float px = ox, py = cy;
      for (int i = 0; i < kPts; ++i)
      {
        const float x = ox + w * ((float) i / (float) (kPts - 1));
        const float y = std::clamp(cy - std::clamp(wave[i], -1.f, 1.f) * amp, mRECT.T + 2.f, mRECT.B - 2.f);
        if (i > 0) g.DrawLine(col, px, py, x, y, 0, lw);
        px = x;
        py = y;
      }
    }

    /* Frame index readout (bottom-right, reference style) */
    char info[24];
    const int nF = useUser ? (int) mState.table.frames.size() : 64;
    const int curF = useUser ? (1 + (int) pos * (nF - 1) / 127) : (1 + (int) pos * 63 / 127);
    snprintf(info, sizeof info, "%d / %d", curF, std::max(1, nF));
    g.DrawText(IText(9.5f, pal::kLabel, skmint::kFont, EAlign::Far, EVAlign::Bottom),
               info, mRECT.GetPadded(-4.f));
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}

private:
  const DeskState& mState;
  bool mIsOscB;
};

/* ---- 2D Cyan Filter Frequency-Response Curve ---- */
class WtFilterGraph final : public IControl
{
public:
  WtFilterGraph(const IRECT& bounds, const DeskState& st) : IControl(bounds), mState(st) {}

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(pal::kScreen, mRECT, 2.f);
    g.DrawRoundRect(pal::kCtrlRim, mRECT, 2.f, 0, 1.f);
    /* Grid */
    for (int k = 1; k < 4; ++k)
    {
      const float x = mRECT.L + mRECT.W() * (float) k / 4.f;
      const float y = mRECT.T + mRECT.H() * (float) k / 4.f;
      g.DrawLine(pal::kGrid, x, mRECT.T + 2.f, x, mRECT.B - 2.f, 0, 0.8f);
      g.DrawLine(pal::kGrid, mRECT.L + 2.f, y, mRECT.R - 2.f, y, 0, 0.8f);
    }

    const int ft = mState.patch[off::kFltType] % 12;
    const float cut = std::clamp((float) ((mState.patch[off::kFlags] >> 2) & 0x3F) * 2.f / 127.f, 0.04f, 0.96f);
    const float res = std::clamp((float) mState.patch[off::kFltRes] / 127.f, 0.f, 1.f);
    const float qBoost = 0.0f + res * 0.44f;
    const float pad = 4.f;
    const float w = mRECT.W() - pad * 2.f;
    const float h = mRECT.H() - 22.f;
    const float base = mRECT.B - 18.f;
    constexpr int kPts = 72;

    g.PathClear();
    g.PathMoveTo(mRECT.L + pad, base);
    float px = 0.f, py = 0.f;
    for (int i = 0; i < kPts; ++i)
    {
      const float u = (float) i / (float) (kPts - 1);
      const float d = u - cut;
      float mag = 0.55f;
      switch (ft)
      {
        case 0: /* MG LP 12 */
          mag = 1.f / std::sqrt(1.f + std::pow(std::max(0.f, u / cut), 4.f));
          mag += qBoost * std::exp(-d * d * 180.f);
          break;
        case 1: /* MG LP 24 */
        case 6: /* ACID */
          mag = 1.f / std::sqrt(1.f + std::pow(std::max(0.f, u / cut), 8.f));
          mag += (qBoost * (ft == 6 ? 1.25f : 1.05f)) * std::exp(-d * d * 240.f);
          break;
        case 2: /* BP 12 */
          mag = 0.12f + (0.65f + qBoost * 0.7f) * std::exp(-d * d * (36.f + res * 120.f));
          break;
        case 3: /* HP 12 */
          mag = 1.f / std::sqrt(1.f + std::pow(std::max(0.f, cut / std::max(0.02f, u)), 4.f));
          mag += qBoost * std::exp(-d * d * 180.f);
          break;
        case 4: /* NOTCH */
          mag = 0.72f - (0.64f * std::exp(-d * d * (80.f + res * 120.f)));
          break;
        case 5: /* PEAK */
          mag = 0.48f + (0.25f + qBoost * 0.85f) * std::exp(-d * d * 110.f);
          break;
        case 7: /* COMB+ */
        case 8: /* COMB- */
        {
          const float freq = (ft == 7 ? 0.0f : 3.14159f) + u * (10.f + cut * 28.f);
          mag = 0.42f + (0.22f + res * 0.34f) * (0.5f + 0.5f * std::cos(freq));
          break;
        }
        case 9: /* LP 6 */
          mag = 1.f / std::sqrt(1.f + std::pow(std::max(0.f, u / cut), 2.f));
          break;
        case 10: /* ALLPASS (flat mag, dispersive phase notch hint) */
          mag = 0.58f - 0.14f * std::sin((u - cut) * 18.f) * std::exp(-d * d * 40.f);
          break;
        case 11: /* FLANGE */
        {
          const float freq = u * (16.f + cut * 34.f);
          mag = 0.50f + (0.26f + res * 0.24f) * std::cos(freq);
          break;
        }
      }
      mag = std::clamp(mag, 0.f, 1.15f);
      const float x = mRECT.L + pad + u * w;
      const float y = std::clamp(base - mag * h * 0.82f, mRECT.T + 3.f, base);
      g.PathLineTo(x, y);
      if (i > 0) g.DrawLine(pal::kCyanAlt, px, py, x, y, 0, 2.0f);
      px = x;
      py = y;
    }
    g.PathLineTo(mRECT.R - pad, base);
    g.PathClose();
    g.PathFill(IColor(32, 79, 183, 255));
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}

private:
  const DeskState& mState;

};

/* ---- Compact Cyan ENV / LFO preview screens ---- */
class WtEnvGraph final : public IControl
{
public:
  WtEnvGraph(const IRECT& bounds, const DeskState& st, int pAtk, int pDec, int pSus, int pRel)
  : IControl(bounds), mState(st), mPAtk(pAtk), mPDec(pDec), mPSus(pSus), mPRel(pRel) {}

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(pal::kScreen, mRECT, 2.f);
    g.DrawRoundRect(pal::kCtrlRim, mRECT, 2.f, 0, 1.f);
    const bool e2 = (mState.envSubTab == 1);
    const float a = (e2 ? mState.patch[off::kEnv2Atk] : sk_host_get_param(mPAtk)) / 127.f;
    const float d = (e2 ? mState.patch[off::kEnv2Dec] : sk_host_get_param(mPDec)) / 127.f;
    const float s = (e2 ? mState.patch[off::kEnv2Sus] : sk_host_get_param(mPSus)) / 127.f;
    const float r = (e2 ? mState.patch[off::kEnv2Rel] : sk_host_get_param(mPRel)) / 127.f;

    const float pad = 6.f;
    const float w = mRECT.W() - pad * 2.f;
    const float top = mRECT.T + pad;
    const float bot = mRECT.B - pad;
    const float h = bot - top;

    const float x0 = mRECT.L + pad;
    const float x1 = x0 + w * (0.04f + a * 0.24f);
    const float x2 = x1 + w * (0.06f + d * 0.24f);
    const float x3 = x2 + w * 0.18f;
    const float x4 = std::min(mRECT.R - pad, x3 + w * (0.06f + r * 0.24f));
    const float ys = bot - s * h;

    g.PathClear();
    g.PathMoveTo(x0, bot);
    g.PathLineTo(x1, top);
    g.PathLineTo(x2, ys);
    g.PathLineTo(x3, ys);
    g.PathLineTo(x4, bot);
    g.PathClose();
    g.PathFill(IColor(32, 51, 196, 255));
    g.DrawLine(pal::kCyan, x0, bot, x1, top, 0, 2.f);
    g.DrawLine(pal::kCyan, x1, top, x2, ys, 0, 2.f);
    g.DrawLine(pal::kCyan, x2, ys, x3, ys, 0, 2.f);
    g.DrawLine(pal::kCyan, x3, ys, x4, bot, 0, 2.f);
    for (auto pt : std::initializer_list<std::pair<float, float>>{{x1, top}, {x2, ys}, {x3, ys}})
      g.FillEllipse(pal::kValue, pt.first, pt.second, 2.8f, 2.8f);
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}

private:
  const DeskState& mState;
  int mPAtk, mPDec, mPSus, mPRel;
};

class WtLfoGraph final : public IControl
{
public:
  WtLfoGraph(const IRECT& bounds, const DeskState& st)
  : IControl(bounds), mState(st) {}

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(pal::kScreen, mRECT, 2.f);
    g.DrawRoundRect(pal::kCtrlRim, mRECT, 2.f, 0, 1.f);
    const int k = std::clamp(mState.lfoSubTab, 0, 1);
    const int sh = mState.patch[off::kLfoShape0 + k] % 7;
    const float pad = 6.f, w = mRECT.W() - pad * 2.f, h = (mRECT.H() - pad * 2.f) * 0.46f;
    const float cy = mRECT.MH();
    g.DrawLine(pal::kGrid, mRECT.L + pad, cy, mRECT.R - pad, cy, 0, 1.f);
    constexpr int kPts = 48;
    float px = 0.f, py = 0.f;
    for (int i = 0; i < kPts; ++i)
    {
      const float ph = (float) i / (float) (kPts - 1);
      float v = 0.f;
      switch (sh)
      {
        case 0: v = std::sin(ph * 6.283185f); break;
        case 1: v = ph < 0.25f ? ph * 4.f : ph < 0.75f ? 2.f - ph * 4.f : ph * 4.f - 4.f; break;
        case 2: v = 1.f - ph * 2.f; break;
        case 3: v = ph * 2.f - 1.f; break;
        case 4: v = ph < 0.5f ? 1.f : -1.f; break;
        case 5: { static const float kSh[8] = {0.5f, -0.7f, 0.9f, -0.1f, 0.3f, -0.9f, 0.6f, -0.4f}; v = kSh[std::min(7, (int)(ph * 8.f))]; break; }
        default: v = (1.f - ph) * (1.f - ph) * 2.f - 1.f; break;
      }
      const float x = mRECT.L + pad + ph * w;
      const float y = cy - v * h;
      if (i > 0) g.DrawLine(pal::kCyan, px, py, x, y, 0, 2.f);
      px = x; py = y;
    }
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}

private:
  const DeskState& mState;
};

/* ---- reference dark metallic rotary dial (byte-backed or fw-param-backed) ---- */
class WtDial final : public IControl
{
public:
  WtDial(const IRECT& bounds, const char* label, const IColor& accent,
         std::function<int()> getVal, std::function<void(int)> setVal,
         int vmin = 0, int vmax = 127, bool bipolar = false, const char* suffix = "")
  : IControl(bounds), mLabel(label ? label : ""), mAccent(accent),
    mGet(std::move(getVal)), mSet(std::move(setVal)),
    mMin(vmin), mMax(vmax), mBipolar(bipolar), mSuffix(suffix ? suffix : "") {}

  void Draw(IGraphics& g) override
  {
    const int val = std::clamp(mGet ? mGet() : mMin, mMin, mMax);
    const float norm = mMax > mMin ? (float) (val - mMin) / (float) (mMax - mMin) : 0.f;
    const float labH = 11.f, valH = 10.f;
    const float availH = std::max(14.f, mRECT.H() - labH - valH);
    const float r = std::clamp(std::min(mRECT.W() * 0.42f, availH * 0.44f), 6.f, 18.f);
    const float cx = mRECT.MW();
    const float cy = mRECT.T + availH * 0.5f;

    /* Outer track & accent arc */
    g.DrawArc(pal::kCtrlRim, cx, cy, r + 2.5f, -135.f, 135.f, 0, 2.f);
    const float startDeg = mBipolar ? 0.f : -135.f;
    const float endDeg = -135.f + norm * 270.f;
    if (std::abs(endDeg - startDeg) > 1.f)
      g.DrawArc(mAccent, cx, cy, r + 2.5f, std::min(startDeg, endDeg), std::max(startDeg, endDeg), 0, 2.2f);
    g.FillEllipse(pal::kKnobBody, cx, cy, r, r);
    g.DrawEllipse(mDragging ? pal::kGold : pal::kKnobRim, cx, cy, r, r, 0.f, 0, 1.1f);
    g.DrawRadialLine(pal::kValue, cx, cy, endDeg, r * 0.25f, r * 0.88f, 0, 1.8f);

    g.DrawText(IText(8.5f, pal::kLabel, skmint::kFont, EAlign::Center, EVAlign::Middle),
               mLabel.c_str(), IRECT(mRECT.L, mRECT.B - labH - valH, mRECT.R, mRECT.B - valH));
    char vb[20];
    snprintf(vb, sizeof vb, "%d%s", val, mSuffix.c_str());
    g.DrawText(IText(8.5f, mDragging ? pal::kGold : pal::kDim, skmint::kFont, EAlign::Center, EVAlign::Middle),
               vb, IRECT(mRECT.L, mRECT.B - valH, mRECT.R, mRECT.B));
  }

  void OnMouseDown(float, float y, const IMouseMod& mod) override
  {
    mDragging = true;
    mDragY = y;
    mDragStart = mGet ? mGet() : mMin;
    if (mod.S) mDragStart = mBipolar ? (mMin + mMax) / 2 : mMin;
    SetDirty(false);
  }

  void OnMouseDrag(float, float y, float, float, const IMouseMod&) override
  {
    if (!mSet) return;
    const int span = std::max(1, mMax - mMin);
    const int nv = std::clamp(mDragStart + (int) std::lround((mDragY - y) * (float) span / 110.f), mMin, mMax);
    if (nv != mGet())
    {
      mSet(nv);
      SetDirty(false);
    }
  }

  void OnMouseUp(float, float, const IMouseMod&) override
  {
    mDragging = false;
    SetDirty(false);
  }

  void OnMouseDblClick(float, float, const IMouseMod&) override
  {
    if (mSet) { mSet(mBipolar ? 0 : (mMin + mMax) / 2); SetDirty(false); }
  }

private:
  std::string mLabel, mSuffix;
  IColor mAccent;
  std::function<int()> mGet;
  std::function<void(int)> mSet;
  int mMin, mMax;
  bool mBipolar, mDragging = false;
  float mDragY = 0.f;
  int mDragStart = 0;
};

/* ---- reference recessed numeric drag-stepper box (UNISON gold / OCT / SEMI) ---- */
class WtNumBox final : public IControl
{
public:
  WtNumBox(const IRECT& bounds, const char* label, const IColor& valColor,
           std::function<int()> getVal, std::function<void(int)> setVal, int vmin, int vmax)
  : IControl(bounds), mLabel(label ? label : ""), mValCol(valColor),
    mGet(std::move(getVal)), mSet(std::move(setVal)), mMin(vmin), mMax(vmax) {}

  void Draw(IGraphics& g) override
  {
    const float labH = 9.5f;
    const IRECT box = mRECT.GetReducedFromTop(labH);
    g.DrawText(IText(8.f, pal::kLabel, skmint::kFont, EAlign::Center, EVAlign::Middle),
               mLabel.c_str(), mRECT.GetFromTop(labH));
    g.FillRoundRect(pal::kNumBg, box, 2.f);
    g.DrawRoundRect(mDragging ? mValCol : pal::kCtrlRim, box, 2.f, 0, 1.f);
    char b[16];
    snprintf(b, sizeof b, "%d", std::clamp(mGet ? mGet() : mMin, mMin, mMax));
    g.DrawText(IText(box.H() > 16.f ? 11.f : 9.5f, mValCol, skmint::kFont, EAlign::Center, EVAlign::Middle),
               b, box);
  }

  void OnMouseDown(float, float y, const IMouseMod&) override
  {
    mDragging = true;
    mDragY = y;
    mStart = mGet ? mGet() : mMin;
    SetDirty(false);
  }

  void OnMouseDrag(float, float y, float, float, const IMouseMod&) override
  {
    if (!mSet) return;
    const int nv = std::clamp(mStart + (int) std::lround((mDragY - y) / 10.f), mMin, mMax);
    if (nv != mGet()) { mSet(nv); SetDirty(false); }
  }

  void OnMouseUp(float, float, const IMouseMod&) override { mDragging = false; SetDirty(false); }

private:
  std::string mLabel;
  IColor mValCol;
  std::function<int()> mGet;
  std::function<void(int)> mSet;
  int mMin, mMax, mStart = 0;
  float mDragY = 0.f;
  bool mDragging = false;
};

/* ---- reference toggle pill ---- */
class WtTogglePill final : public IControl
{
public:
  WtTogglePill(const IRECT& bounds, const char* label, const IColor& onColor,
               std::function<bool()> getOn, std::function<void(bool)> setOn)
  : IControl(bounds), mLabel(label ? label : ""), mOnCol(onColor),
    mGet(std::move(getOn)), mSet(std::move(setOn)) {}

  void Draw(IGraphics& g) override
  {
    const bool on = mGet && mGet();
    g.FillRoundRect(on ? mOnCol : pal::kDeckTop, mRECT, 2.f);
    g.DrawRoundRect(on ? mOnCol : pal::kEdge, mRECT, 2.f, 0, 1.f);
    g.DrawText(IText(8.5f, on ? pal::kInkDark : pal::kValue, skmint::kFont, EAlign::Center, EVAlign::Middle),
               mLabel.c_str(), mRECT);
  }

  void OnMouseDown(float, float, const IMouseMod&) override
  {
    if (mSet) { mSet(!(mGet && mGet())); SetDirty(false); }
  }

private:
  std::string mLabel;
  IColor mOnCol;
  std::function<bool()> mGet;
  std::function<void(bool)> mSet;
};

/* ---- reference compact selector button (left-click next, right-click prev) ---- */
class WtCycleBtn final : public IControl
{
public:
  WtCycleBtn(const IRECT& bounds, const char* const* items, int count, const IColor& textCol,
             std::function<int()> getIdx, std::function<void(int)> setIdx)
  : IControl(bounds), mItems(items), mCount(count), mTextCol(textCol),
    mGet(std::move(getIdx)), mSet(std::move(setIdx)) {}

  void Draw(IGraphics& g) override
  {
    const int idx = std::clamp(mGet ? mGet() : 0, 0, std::max(0, mCount - 1));
    g.FillRoundRect(pal::kNumBg, mRECT, 2.f);
    g.DrawRoundRect(pal::kCtrlRim, mRECT, 2.f, 0, 1.f);
    const char* txt = (mItems && idx < mCount) ? mItems[idx] : "?";
    g.DrawText(IText(8.8f, mTextCol, skmint::kFont, EAlign::Center, EVAlign::Middle),
               txt, mRECT.GetHPadded(-3.f));
  }

  void OnMouseDown(float x, float, const IMouseMod& mod) override
  {
    if (!mSet || mCount <= 0) return;
    const int cur = std::clamp(mGet ? mGet() : 0, 0, mCount - 1);
    const int dir = (mod.R || x < mRECT.L + mRECT.W() * 0.2f) ? -1 : 1;
    mSet((cur + dir + mCount) % mCount);
    SetDirty(false);
  }

private:
  const char* const* mItems;
  int mCount;
  IColor mTextCol;
  std::function<int()> mGet;
  std::function<void(int)> mSet;
};

/* ---- Orange bipolar modulation amount slider ---- */
class WtModBar final : public IControl
{
public:
  WtModBar(const IRECT& bounds, std::function<int()> getVal, std::function<void(int)> setVal)
  : IControl(bounds), mGet(std::move(getVal)), mSet(std::move(setVal)) {}

  void Draw(IGraphics& g) override
  {
    const int v = std::clamp(mGet ? mGet() : 0, -64, 63);
    g.FillRoundRect(pal::kNumBg, mRECT, 2.f);
    g.DrawRoundRect(pal::kCtrlRim, mRECT, 2.f, 0, 1.f);
    const float mid = mRECT.MW();
    const float frac = (float) v / 64.f;
    const float xEnd = mid + frac * (mRECT.W() * 0.46f);
    if (std::abs(xEnd - mid) > 1.f)
    {
      const IRECT bar(std::min(mid, xEnd), mRECT.T + 3.f, std::max(mid, xEnd), mRECT.B - 3.f);
      g.FillRect(pal::kOrange, bar);
    }
    g.DrawLine(pal::kLabel, mid, mRECT.T + 1.f, mid, mRECT.B - 1.f, 0, 1.f);
    char b[12];
    snprintf(b, sizeof b, "%+d", v);
    g.DrawText(IText(8.5f, pal::kValue, skmint::kFont, EAlign::Center, EVAlign::Middle), b, mRECT);
  }

  void OnMouseDown(float x, float, const IMouseMod&) override { SetFromX(x); }
  void OnMouseDrag(float x, float, float, float, const IMouseMod&) override { SetFromX(x); }

private:
  void SetFromX(float x)
  {
    if (!mSet) return;
    const float norm = std::clamp((x - mRECT.L) / std::max(1.f, mRECT.W()), 0.f, 1.f);
    mSet(std::clamp((int) std::lround((norm - 0.5f) * 128.f), -64, 63));
    SetDirty(false);
  }

  std::function<int()> mGet;
  std::function<void(int)> mSet;
};

/* ---- Main desk builder ---- */
inline void AttachWavetableDesk(const skengui::AttachFn& attach, const IRECT& body,
                                const IVStyle& style, DeskState& st,
                                int pAtk, int pDec, int pSus, int pRel)
{
  (void) style;
  EnsurePatchLoaded(st);
  if (st.tab < 0 || st.tab > 2) st.tab = 0;

  auto getU = [&st](size_t o) -> int { return (int) st.patch[o]; };
  auto setU = [&st](size_t o, int v) {
    st.patch[o] = (uint8_t) std::clamp(v, 0, 255);
    if (st.onPatchEdit) st.onPatchEdit();
  };
  auto getS = [&st](size_t o) -> int { return (int) (int8_t) st.patch[o]; };
  auto setS = [&st](size_t o, int v) {
    st.patch[o] = (uint8_t) (int8_t) std::clamp(v, -128, 127);
    if (st.onPatchEdit) st.onPatchEdit();
  };
  auto getFlag = [&st](uint8_t bit) -> bool { return (st.patch[off::kFlags] & bit) != 0u; };
  auto setFlag = [&st](uint8_t bit, bool on) {
    if (on) st.patch[off::kFlags] |= bit;
    else st.patch[off::kFlags] &= (uint8_t) ~bit;
    if (st.onPatchEdit) st.onPatchEdit();
  };
  auto getRt = [&st](uint8_t bit) -> bool { return (st.patch[off::kFltRoute] & bit) != 0u; };
  auto setRt = [&st](uint8_t bit, bool on) {
    if (on) st.patch[off::kFltRoute] |= bit;
    else st.patch[off::kFltRoute] &= (uint8_t) ~bit;
    if (st.onPatchEdit) st.onPatchEdit();
  };

  /* Outer dark backdrop */
  attach(new WtModulePanel(body, "", pal::kBackdrop, 0.f));

  /* Top reference tab bar */
  const IRECT tabBar = body.GetFromTop(23.f).GetPadded(-2.f);
  const IRECT main = body.GetReducedFromTop(25.f).GetPadded(-2.f);
  static const char* const kTabs[3] = {"OSC", "ENV / LFO / MATRIX", "TABLES / IMPORT"};
  for (int t = 0; t < 3; ++t)
  {
    attach(new WtTabButton(tabBar.GetGridCell(t, 1, 3).GetPadded(-2.f), kTabs[t], st.tab == t,
      [&st, t]() { if (st.onTab) st.onTab(t); }));
  }

  if (st.tab == 0)
  {
    /* ---- TAB 0: reference main OSC / SUB / NOISE / FILTER view ---- */
    const float W = main.W();
    const float subW = W * 0.145f;
    const float oscW = W * 0.295f;
    const float fltW = W - subW - oscW * 2.f;

    const IRECT colSub(main.L, main.T, main.L + subW, main.B);
    const IRECT colA(colSub.R, main.T, colSub.R + oscW, main.B);
    const IRECT colB(colA.R, main.T, colA.R + oscW, main.B);
    const IRECT colF(colB.R, main.T, main.R, main.B);

    /* SUB (top half) + NOISE (bottom half) */
    const IRECT pSub = colSub.GetFromTop(colSub.H() * 0.52f).GetPadded(-2.f);
    attach(new WtModulePanel(pSub, "SUB", pal::kLime, 18.f));
    attach(new WtTogglePill(IRECT(pSub.R - 46.f, pSub.T + 2.f, pSub.R - 4.f, pSub.T + 16.f),
      "DIRECT", pal::kLime, [getFlag]() { return getFlag(2u); },
      [setFlag](bool on) { setFlag(2u, on); }));
    const IRECT sGrid = pSub.GetReducedFromTop(20.f).GetFromTop(42.f).GetHPadded(-4.f);
    for (int i = 0; i < 6; ++i)
    {
      attach(new WtTogglePill(sGrid.GetGridCell(i, 2, 3).GetPadded(-1.5f), kSubNames[i], pal::kLime,
        [getU, i]() { return getU(off::kSubShape) == i; },
        [setU, i](bool) { setU(off::kSubShape, i); }));
    }
    const IRECT sBot = pSub.GetReducedFromTop(64.f).GetPadded(-4.f);
    attach(new WtNumBox(sBot.GetFromLeft(sBot.W() * 0.44f).GetPadded(-2.f), "OCT", pal::kValue,
      [getS]() { return getS(off::kSubOct); }, [setS](int v) { setS(off::kSubOct, v); }, -2, 2));
    attach(new WtDial(sBot.GetReducedFromLeft(sBot.W() * 0.44f).GetPadded(-1.f), "LVL", pal::kLime,
      [getU]() { return getU(off::kSubLvl); }, [setU](int v) { setU(off::kSubLvl, v); }, 0, 127));

    const IRECT pNoi = colSub.GetReducedFromTop(colSub.H() * 0.52f).GetPadded(-2.f);
    attach(new WtModulePanel(pNoi, "NOISE", pal::kLime, 18.f));
    const IRECT nBody = pNoi.GetReducedFromTop(20.f).GetPadded(-4.f);
    attach(new WtCycleBtn(nBody.GetFromTop(20.f).GetPadded(-1.f), kNoiseNames, 7, pal::kLime,
      [getU]() { return getU(off::kNoiseColor); }, [setU](int v) { setU(off::kNoiseColor, v); }));
    const IRECT nDials = nBody.GetReducedFromTop(24.f);
    attach(new WtDial(nDials.GetGridCell(0, 1, 2).GetPadded(-1.f), "LVL", pal::kLime,
      [getU]() { return getU(off::kNoiseLvl); }, [setU](int v) { setU(off::kNoiseLvl, v); }, 0, 127));
    attach(new WtDial(nDials.GetGridCell(1, 1, 2).GetPadded(-1.f), "PITCH", pal::kLime,
      [getU]() { return getU(off::kNoisePitch); }, [setU](int v) { setU(off::kNoisePitch, v); }, 0, 127));

    /* Helper for OSC A and OSC B modules */
    auto buildOsc = [&](const IRECT& rect, bool isB, const char* title) {
      const IRECT p = rect.GetPadded(-2.f);
      attach(new WtModulePanel(p, title, pal::kCyan, 20.f));
      const size_t tOff = isB ? off::kBTable : off::kATable;
      const size_t pOff = isB ? off::kBPos : off::kAPos;
      const size_t wOff = isB ? off::kBWarp : off::kAWarp;
      const size_t waOff = isB ? off::kBWarpAmt : off::kAWarpAmt;
      const size_t uOff = isB ? off::kBUni : off::kAUni;
      const size_t dOff = isB ? off::kBDet : off::kADet;
      const size_t octOff = isB ? off::kBOct : off::kAOct;
      const size_t semiOff = isB ? off::kBSemi : off::kASemi;
      const size_t panOff = isB ? off::kBPan : off::kAPan;
      const size_t lvlOff = isB ? off::kBLvl : off::kALvl;

      /* Header table selector */
      attach(new WtCycleBtn(IRECT(p.L + 48.f, p.T + 2.f, p.R - 6.f, p.T + 18.f), kTableNames, 17,
        pal::kCyan, [getU, tOff]() { return getU(tOff); }, [setU, tOff](int v) { setU(tOff, v); }));

      /* Compact pitch strip (OCT / SEMI / FINE) */
      const IRECT pitchRow = p.GetReducedFromTop(22.f).GetFromTop(26.f).GetHPadded(-5.f);
      attach(new WtNumBox(pitchRow.GetGridCell(0, 1, 3).GetPadded(-1.5f), "OCT", pal::kValue,
        [getS, octOff]() { return getS(octOff); }, [setS, octOff](int v) { setS(octOff, v); }, -4, 4));
      attach(new WtNumBox(pitchRow.GetGridCell(1, 1, 3).GetPadded(-1.5f), "SEMI", pal::kValue,
        [getS, semiOff]() { return getS(semiOff); }, [setS, semiOff](int v) { setS(semiOff, v); }, -12, 12));
      attach(new WtNumBox(pitchRow.GetGridCell(2, 1, 3).GetPadded(-1.5f), "FINE", pal::kValue,
        [getS, isB]() { return getS(isB ? off::kBFine : off::kAFine); },
        [setS, isB](int v) { setS(isB ? off::kBFine : off::kAFine, v); }, -64, 63));

      /* 3D stacked wireframe wavetable screen */
      const float screenH = std::max(72.f, p.H() * 0.36f);
      const IRECT scr = p.GetReducedFromTop(50.f).GetFromTop(screenH).GetHPadded(-5.f);
      attach(new Wt3DScope(scr, st, isB));

      /* Middle control deck: WT POS, WARP+AMT, PAN, LVL */
      const IRECT deck = p.GetReducedFromTop(52.f + screenH).GetFromTop(58.f).GetHPadded(-4.f);
      attach(new WtDial(deck.GetGridCell(0, 1, 5).GetPadded(-1.f), "WT POS", pal::kCyan,
        [getU, pOff]() { return getU(pOff); }, [setU, pOff](int v) { setU(pOff, v); }, 0, 127));
      const IRECT wCell = deck.GetGridCell(1, 1, 5).GetPadded(-1.f);
      attach(new WtCycleBtn(wCell.GetCentredInside(wCell.W(), 22.f), kWarpNames, 32, pal::kGold,
        [getU, wOff]() { return getU(wOff); }, [setU, wOff](int v) { setU(wOff, v); }));
      attach(new WtDial(deck.GetGridCell(2, 1, 5).GetPadded(-1.f), "AMT", pal::kCyan,
        [getU, waOff]() { return getU(waOff); }, [setU, waOff](int v) { setU(waOff, v); }, 0, 127));
      attach(new WtDial(deck.GetGridCell(3, 1, 5).GetPadded(-1.f), "PAN", pal::kCyan,
        [getS, panOff]() { return getS(panOff); }, [setS, panOff](int v) { setS(panOff, v); }, -64, 63, true));
      attach(new WtDial(deck.GetGridCell(4, 1, 5).GetPadded(-1.f), "LVL", pal::kCyan,
        [getU, lvlOff]() { return getU(lvlOff); }, [setU, lvlOff](int v) { setU(lvlOff, v); }, 0, 127));

      /* Bottom unison bar */
      const IRECT uBar = p.GetFromBottom(std::max(28.f, p.B - deck.B - 4.f)).GetPadded(-4.f);
      const int uCols = isB ? 2 : 4;
      attach(new WtNumBox(uBar.GetGridCell(0, 1, uCols).GetPadded(-1.5f), "UNISON", pal::kGold,
        [getU, uOff]() { return getU(uOff); }, [setU, uOff](int v) { setU(uOff, v); }, 1, isB ? 4 : 8));
      attach(new WtNumBox(uBar.GetGridCell(1, 1, uCols).GetPadded(-1.5f), "DETUNE", pal::kValue,
        [getU, dOff]() { return getU(dOff); }, [setU, dOff](int v) { setU(dOff, v); }, 0, 127));
      if (!isB)
      {
        attach(new WtNumBox(uBar.GetGridCell(2, 1, uCols).GetPadded(-1.5f), "BLEND", pal::kValue,
          [getU]() { return getU(off::kABlend); }, [setU](int v) { setU(off::kABlend, v); }, 0, 127));
        attach(new WtNumBox(uBar.GetGridCell(3, 1, uCols).GetPadded(-1.5f), "WIDTH", pal::kValue,
          [getU]() { return getU(off::kAWidth); }, [setU](int v) { setU(off::kAWidth, v); }, 0, 127));
      }
    };

    buildOsc(colA, false, "OSC A");
    buildOsc(colB, true, "OSC B");

    /* FILTER column */
    const IRECT pF = colF.GetPadded(-2.f);
    attach(new WtModulePanel(pF, "FILTER", pal::kCyanAlt, 20.f));
    attach(new WtCycleBtn(IRECT(pF.L + 50.f, pF.T + 2.f, pF.R - 44.f, pF.T + 18.f), kFiltNames, 12,
      pal::kCyanAlt, [getU]() { return getU(off::kFltType); },
      [setU](int v) { setU(off::kFltType, v); }));
    attach(new WtTogglePill(IRECT(pF.R - 41.f, pF.T + 2.f, pF.R - 4.f, pF.T + 18.f), "KTRK",
      pal::kCyanAlt, [getFlag]() { return getFlag(1u); },
      [setFlag](bool on) { setFlag(1u, on); }));

    const float fScrH = std::max(76.f, pF.H() * 0.42f);
    const IRECT fScr = pF.GetReducedFromTop(24.f).GetFromTop(fScrH).GetHPadded(-5.f);
    /* Base cutoff lives in the patch flags bits 2..7 (0..63, read as 0..126 of the 0..127 curve):
     * the engine adds it to the track's env/LFO cutoff (eng_wt.c wt_voice_render). */
    attach(new WtFilterGraph(fScr, st));
    /* A / B / N / S routing toggle pills along the bottom edge of the filter screen */
    static const char* const kRt[4] = {"A", "B", "N", "S"};
    for (int i = 0; i < 4; ++i)
    {
      const IRECT r(fScr.L + 5.f + (float) i * 24.f, fScr.B - 16.f, fScr.L + 26.f + (float) i * 24.f, fScr.B - 3.f);
      attach(new WtTogglePill(r, kRt[i], pal::kCyanAlt,
        [getRt, i]() { return getRt((uint8_t) (1u << i)); },
        [setRt, i](bool on) { setRt((uint8_t) (1u << i), on); }));
    }

    const IRECT fDeck = pF.GetReducedFromTop(28.f + fScrH).GetPadded(-4.f);
    attach(new WtDial(fDeck.GetGridCell(0, 2, 3).GetPadded(-1.f), "CUTOFF", pal::kCyanAlt,
      [&st]() { return (int) ((st.patch[off::kFlags] >> 2) & 0x3F); },
      [&st](int v) {
        st.patch[off::kFlags] = (uint8_t) ((st.patch[off::kFlags] & 0x03u) | ((std::clamp(v, 0, 63) & 0x3F) << 2));
        if (st.onPatchEdit) st.onPatchEdit();
      }, 0, 63));
    attach(new WtDial(fDeck.GetGridCell(1, 2, 3).GetPadded(-1.f), "RES", pal::kCyanAlt,
      [getU]() { return getU(off::kFltRes); }, [setU](int v) { setU(off::kFltRes, v); }, 0, 127));
    attach(new WtDial(fDeck.GetGridCell(2, 2, 3).GetPadded(-1.f), "DRIVE", pal::kCyanAlt,
      [getU]() { return getU(off::kFltDrive); }, [setU](int v) { setU(off::kFltDrive, v); }, 0, 127));
    attach(new WtDial(fDeck.GetGridCell(3, 2, 3).GetPadded(-1.f), "ENV 2", pal::kCyanAlt,
      [getS]() { return getS(off::kFltEnv2); }, [setS](int v) { setS(off::kFltEnv2, v); }, -64, 63, true));
    attach(new WtDial(fDeck.GetGridCell(4, 2, 3).GetPadded(-1.f), "FAT", pal::kCyanAlt,
      [getU]() { return getU(off::kFltFat); }, [setU](int v) { setU(off::kFltFat, v); }, 0, 127));
    attach(new WtDial(fDeck.GetGridCell(5, 2, 3).GetPadded(-1.f), "MIX", pal::kCyanAlt,
      [getU]() { return getU(off::kFltMix); }, [setU](int v) { setU(off::kFltMix, v); }, 0, 127));
  }
  else if (st.tab == 1)
  {
    /* ---- TAB 1: ENV 1/2, LFO 1/2, 4-Slot MOD MATRIX ---- */
    const IRECT colEnv = main.GetGridCell(0, 1, 3).GetPadded(-2.f);
    const IRECT colLfo = main.GetGridCell(1, 1, 3).GetPadded(-2.f);
    const IRECT colMod = main.GetGridCell(2, 1, 3).GetPadded(-2.f);

    /* ENV 1 / ENV 2 */
    attach(new WtModulePanel(colEnv, "ENVELOPES", pal::kCyan, 20.f));
    const IRECT eTabs = colEnv.GetReducedFromTop(22.f).GetFromTop(18.f).GetHPadded(-5.f);
    attach(new WtTabButton(eTabs.GetGridCell(0, 1, 2).GetPadded(-1.f), "ENV 1 (AMP)", st.envSubTab == 0,
      [&st]() { st.envSubTab = 0; if (st.onRebuild) st.onRebuild(); }));
    attach(new WtTabButton(eTabs.GetGridCell(1, 1, 2).GetPadded(-1.f), "ENV 2 (MOD)", st.envSubTab == 1,
      [&st]() { st.envSubTab = 1; if (st.onRebuild) st.onRebuild(); }));
    const IRECT eScr = colEnv.GetReducedFromTop(42.f).GetFromTop(std::max(70.f, colEnv.H() * 0.42f)).GetHPadded(-5.f);
    attach(new WtEnvGraph(eScr, st, pAtk, pDec, pSus, pRel));
    const IRECT eDeck = colEnv.GetReducedFromTop(46.f + eScr.H()).GetPadded(-4.f);
    const bool e2 = (st.envSubTab == 1);
    attach(new WtDial(eDeck.GetGridCell(0, 1, 5).GetPadded(-1.f), "ATK", pal::kCyan,
      [getU, e2, pAtk]() { return e2 ? getU(off::kEnv2Atk) : (int) sk_host_get_param(pAtk); },
      [setU, e2, pAtk](int v) { if (e2) setU(off::kEnv2Atk, v); else sk_host_set_param(pAtk, v); }));
    attach(new WtDial(eDeck.GetGridCell(1, 1, 5).GetPadded(-1.f), "DEC", pal::kCyan,
      [getU, e2, pDec]() { return e2 ? getU(off::kEnv2Dec) : (int) sk_host_get_param(pDec); },
      [setU, e2, pDec](int v) { if (e2) setU(off::kEnv2Dec, v); else sk_host_set_param(pDec, v); }));
    attach(new WtDial(eDeck.GetGridCell(2, 1, 5).GetPadded(-1.f), "SUS", pal::kCyan,
      [getU, e2, pSus]() { return e2 ? getU(off::kEnv2Sus) : (int) sk_host_get_param(pSus); },
      [setU, e2, pSus](int v) { if (e2) setU(off::kEnv2Sus, v); else sk_host_set_param(pSus, v); }));
    attach(new WtDial(eDeck.GetGridCell(3, 1, 5).GetPadded(-1.f), "REL", pal::kCyan,
      [getU, e2, pRel]() { return e2 ? getU(off::kEnv2Rel) : (int) sk_host_get_param(pRel); },
      [setU, e2, pRel](int v) { if (e2) setU(off::kEnv2Rel, v); else sk_host_set_param(pRel, v); }));
    attach(new WtDial(eDeck.GetGridCell(4, 1, 5).GetPadded(-1.f), "ENV>F", pal::kGold,
      [getS]() { return getS(off::kFltEnv2); }, [setS](int v) { setS(off::kFltEnv2, v); }, -64, 63, true));

    /* LFO 1 / LFO 2 */
    const int k = std::clamp(st.lfoSubTab, 0, 1);
    attach(new WtModulePanel(colLfo, "LFO 1 / 2", pal::kCyan, 20.f));
    const IRECT lTabs = colLfo.GetReducedFromTop(22.f).GetFromTop(18.f).GetHPadded(-5.f);
    attach(new WtTabButton(lTabs.GetGridCell(0, 1, 2).GetPadded(-1.f), "LFO 1", k == 0,
      [&st]() { st.lfoSubTab = 0; if (st.onRebuild) st.onRebuild(); }));
    attach(new WtTabButton(lTabs.GetGridCell(1, 1, 2).GetPadded(-1.f), "LFO 2", k == 1,
      [&st]() { st.lfoSubTab = 1; if (st.onRebuild) st.onRebuild(); }));
    const IRECT lScr = colLfo.GetReducedFromTop(42.f).GetFromTop(std::max(70.f, colLfo.H() * 0.36f)).GetHPadded(-5.f);
    attach(new WtLfoGraph(lScr, st));
    const IRECT lModes = colLfo.GetReducedFromTop(46.f + lScr.H()).GetFromTop(18.f).GetHPadded(-5.f);
    for (int m = 0; m < 3; ++m)
    {
      attach(new WtTogglePill(lModes.GetGridCell(m, 1, 3).GetPadded(-1.5f), kLfoModes[m], pal::kCyan,
        [getU, k, m]() { return getU(off::kLfoMode0 + k) == m; },
        [setU, k, m](bool) { setU(off::kLfoMode0 + k, m); }));
    }
    const IRECT lDeck = colLfo.GetReducedFromTop(68.f + lScr.H()).GetPadded(-4.f);
    attach(new WtDial(lDeck.GetGridCell(0, 1, 5).GetPadded(-1.f), "RATE", pal::kCyan,
      [getU, k]() { return getU(off::kLfoRate0 + k); }, [setU, k](int v) { setU(off::kLfoRate0 + k, v); }));
    attach(new WtCycleBtn(lDeck.GetGridCell(1, 1, 5).GetCentredInside(lDeck.W() / 5.f - 4.f, 22.f),
      kLfoShapes, 7, pal::kCyan, [getU, k]() { return getU(off::kLfoShape0 + k); },
      [setU, k](int v) { setU(off::kLfoShape0 + k, v); }));
    attach(new WtDial(lDeck.GetGridCell(2, 1, 5).GetPadded(-1.f), "DEPTH", pal::kCyan,
      [getU, k]() { return getU(off::kLfoDepth0 + k); }, [setU, k](int v) { setU(off::kLfoDepth0 + k, v); }));
    attach(new WtDial(lDeck.GetGridCell(3, 1, 5).GetPadded(-1.f), "SMTH", pal::kCyan,
      [getU, k]() { return getU(off::kLfoSmooth0 + k); }, [setU, k](int v) { setU(off::kLfoSmooth0 + k, v); }));
    attach(new WtCycleBtn(lDeck.GetGridCell(4, 1, 5).GetCentredInside(lDeck.W() / 5.f - 4.f, 22.f),
      kModDst, 10, pal::kGold, [getU, k]() { return getU(off::kLfoDest0 + k); },
      [setU, k](int v) { setU(off::kLfoDest0 + k, v); }));

    /* MOD MATRIX (4 slots) */
    attach(new WtModulePanel(colMod, "MOD MATRIX (4 SLOTS)", pal::kOrange, 20.f));
    const IRECT mArea = colMod.GetReducedFromTop(24.f).GetPadded(-5.f);
    for (int i = 0; i < 4; ++i)
    {
      const IRECT row = mArea.GetGridCell(i, 4, 1).GetPadded(-3.f);
      const size_t sdOff = off::kModSd0 + (size_t) i;
      const size_t aOff = off::kModAmt0 + (size_t) i;
      attach(new WtCycleBtn(row.GetFromLeft(row.W() * 0.28f).GetPadded(-2.f), kModSrc, 10, pal::kCyan,
        [&st, sdOff]() { return (int) (st.patch[sdOff] & 0x0Fu); },
        [&st, sdOff](int v) {
          st.patch[sdOff] = (uint8_t) ((st.patch[sdOff] & 0xF0u) | (uint8_t) (v & 0x0F));
          if (st.onPatchEdit) st.onPatchEdit();
        }));
      const IRECT mid = row.GetReducedFromLeft(row.W() * 0.28f).GetFromLeft(row.W() * 0.28f).GetPadded(-2.f);
      attach(new WtCycleBtn(mid, kModDst, 10, pal::kGold,
        [&st, sdOff]() { return (int) ((st.patch[sdOff] >> 4) & 0x0Fu); },
        [&st, sdOff](int v) {
          st.patch[sdOff] = (uint8_t) ((st.patch[sdOff] & 0x0Fu) | (uint8_t) ((v & 0x0F) << 4));
          if (st.onPatchEdit) st.onPatchEdit();
        }));
      attach(new WtModBar(row.GetReducedFromLeft(row.W() * 0.56f).GetPadded(-2.f),
        [getS, aOff]() { return getS(aOff); }, [setS, aOff](int v) { setS(aOff, v); }));
    }
  }
  else
  {
    /* ---- TAB 2: TABLES / SERUM .WAV IMPORT → FSWT v1/v2 ---- */
    const IRECT left = main.GetFromLeft(main.W() * 0.46f).GetPadded(-2.f);
    const IRECT right = main.GetReducedFromLeft(main.W() * 0.46f).GetPadded(-2.f);
    attach(new WtModulePanel(left, st.tableName.c_str(), pal::kLime, 20.f));
    attach(new Wt3DScope(left.GetReducedFromTop(24.f).GetReducedFromBottom(36.f).GetHPadded(-6.f), st, false));
    attach(new WtDial(left.GetFromBottom(34.f).GetCentredInside(120.f, 32.f), "WT POS", pal::kLime,
      [getU]() { return getU(off::kAPos); }, [setU](int v) { setU(off::kAPos, v); }));

    attach(new WtModulePanel(right, "SERUM .WAV / BUILT-IN TABLES → FSWT", pal::kLime, 20.f));
    const IRECT g = right.GetReducedFromTop(26.f).GetPadded(-6.f);
    const IRECT btns = g.GetFromTop(36.f);
    attach(new WtTogglePill(btns.GetGridCell(0, 1, 5).GetPadded(-2.f), "LOAD .WAV", pal::kLime,
      []() { return false; }, [&st](bool) { if (st.onImportWav) st.onImportWav(); }));
    attach(new WtTogglePill(btns.GetGridCell(1, 1, 5).GetPadded(-2.f), "ADDITIVE", pal::kCyan,
      []() { return false; }, [&st](bool) { if (st.onSynthTable) st.onSynthTable(0); }));
    attach(new WtTogglePill(btns.GetGridCell(2, 1, 5).GetPadded(-2.f), "RULE 30", pal::kCyan,
      []() { return false; }, [&st](bool) { if (st.onSynthTable) st.onSynthTable(1); }));
    attach(new WtTogglePill(btns.GetGridCell(3, 1, 5).GetPadded(-2.f), "RULE 90", pal::kCyan,
      []() { return false; }, [&st](bool) { if (st.onSynthTable) st.onSynthTable(2); }));
    attach(new WtTogglePill(btns.GetGridCell(4, 1, 5).GetPadded(-2.f), "CLEAR", pal::kOrange,
      []() { return false; }, [&st](bool) { if (st.onSynthTable) st.onSynthTable(3); }));

    const IRECT fmtRow = g.GetReducedFromTop(42.f).GetFromTop(24.f);
    attach(new WtTogglePill(fmtRow.GetGridCell(0, 1, 4).GetPadded(-1.5f), "FSWT v2 16B",
      pal::kGold, [&st]() { return st.fswtBit16; },
      [&st](bool) { st.fswtBit16 = true; if (st.onRebuild) st.onRebuild(); }));
    attach(new WtTogglePill(fmtRow.GetGridCell(1, 1, 4).GetPadded(-1.5f), "FSWT v1 8B",
      pal::kGold, [&st]() { return !st.fswtBit16; },
      [&st](bool) { st.fswtBit16 = false; if (st.onRebuild) st.onRebuild(); }));
    attach(new WtTogglePill(fmtRow.GetGridCell(2, 1, 4).GetPadded(-1.5f), "SAVE .SKWT",
      pal::kLime, []() { return false; },
      [&st](bool) { if (st.onSavePatch) st.onSavePatch(); }));
    attach(new WtTogglePill(fmtRow.GetGridCell(3, 1, 4).GetPadded(-1.5f), "LOAD .SKWT",
      pal::kCyan, []() { return false; },
      [&st](bool) { if (st.onLoadPatch) st.onLoadPatch(); }));

    /* the ported table banks: LOAD .BIN (66-table or bank table set) and TBL < / > to pack + send */
    const IRECT portRow = g.GetReducedFromTop(70.f).GetFromTop(24.f);
    attach(new WtTogglePill(portRow.GetGridCell(0, 1, 4).GetPadded(-1.5f), "LOAD .BIN", pal::kLime,
      []() { return false; }, [&st](bool) { if (st.onLoadPortTables) st.onLoadPortTables(); }));
    attach(new WtTogglePill(portRow.GetGridCell(1, 1, 4).GetPadded(-1.5f), "TBL <", pal::kCyan,
      []() { return false; }, [&st](bool) { if (st.onPortTable) st.onPortTable(-1); }));
    attach(new WtTogglePill(portRow.GetGridCell(2, 1, 4).GetPadded(-1.5f), "TBL >", pal::kCyan,
      []() { return false; }, [&st](bool) { if (st.onPortTable) st.onPortTable(1); }));
    attach(new ITextControl(portRow.GetGridCell(3, 1, 4).GetPadded(-2.f), st.portName.c_str(),
      IText(10.f, pal::kLabel, skmint::kFont, EAlign::Near, EVAlign::Middle)));

    /* the ported bank presets: LOAD PRE .BIN (bank_patches.bin) and PRE < / > to apply one */
    const IRECT preRow = g.GetReducedFromTop(98.f).GetFromTop(24.f);
    attach(new WtTogglePill(preRow.GetGridCell(0, 1, 4).GetPadded(-1.5f), "LOAD PRE .BIN", pal::kLime,
      []() { return false; }, [&st](bool) { if (st.onLoadPortPresets) st.onLoadPortPresets(); }));
    attach(new WtTogglePill(preRow.GetGridCell(1, 1, 4).GetPadded(-1.5f), "PRE <", pal::kCyan,
      []() { return false; }, [&st](bool) { if (st.onPortPreset) st.onPortPreset(-1); }));
    attach(new WtTogglePill(preRow.GetGridCell(2, 1, 4).GetPadded(-1.5f), "PRE >", pal::kCyan,
      []() { return false; }, [&st](bool) { if (st.onPortPreset) st.onPortPreset(1); }));
    attach(new ITextControl(preRow.GetGridCell(3, 1, 4).GetPadded(-2.f), st.portPresetName.c_str(),
      IText(10.f, pal::kLabel, skmint::kFont, EAlign::Near, EVAlign::Middle)));

    class WtAdditiveBars final : public IControl
    {
    public:
      WtAdditiveBars(const IRECT& bounds, DeskState& ds) : IControl(bounds), mDs(ds) {}

      void Draw(IGraphics& gr) override
      {
        gr.FillRoundRect(pal::kScreen, mRECT, 2.f);
        gr.DrawRoundRect(pal::kCtrlRim, mRECT, 2.f, 0, 1.f);
        gr.DrawText(IText(9.f, pal::kLabel, skmint::kFont, EAlign::Near, EVAlign::Top),
                    "ADDITIVE HARMONICS (1..16) — DRAG TO MORPH FSWT SLOT 0",
                    IRECT(mRECT.L + 6.f, mRECT.T + 2.f, mRECT.R - 6.f, mRECT.T + 14.f));
        const IRECT area = mRECT.GetReducedFromTop(16.f).GetPadded(-4.f);
        const float bw = area.W() / 16.f;
        for (int i = 0; i < 16; ++i)
        {
          const float v = std::clamp(mDs.additiveHarmonics[(size_t) i], 0.f, 1.f);
          const float x0 = area.L + (float) i * bw + 1.5f;
          const float x1 = x0 + std::max(2.f, bw - 3.f);
          const float barTop = area.B - 11.f - v * std::max(8.f, area.H() - 14.f);
          gr.FillRect(pal::kGrid, IRECT(x0, area.T, x1, area.B - 11.f));
          gr.FillRect(v > 0.01f ? pal::kLime : pal::kCtrlRim, IRECT(x0, barTop, x1, area.B - 11.f));
          char num[4];
          std::snprintf(num, sizeof num, "%d", i + 1);
          gr.DrawText(IText(8.f, pal::kLabel, skmint::kFont, EAlign::Center, EVAlign::Middle),
                      num, IRECT(x0 - 1.f, area.B - 10.f, x1 + 1.f, area.B));
        }
      }

      void OnMouseDown(float x, float y, const IMouseMod&) override { applyAt(x, y); }
      void OnMouseDrag(float x, float y, float, float, const IMouseMod&) override { applyAt(x, y); }

    private:
      void applyAt(float x, float y)
      {
        const IRECT area = mRECT.GetReducedFromTop(16.f).GetPadded(-4.f);
        const int idx = std::clamp((int) (((x - area.L) / std::max(1.f, area.W())) * 16.f), 0, 15);
        const float v = std::clamp((area.B - 11.f - y) / std::max(8.f, area.H() - 14.f), 0.f, 1.f);
        mDs.additiveHarmonics[(size_t) idx] = v;
        if (mDs.onAdditiveChange) mDs.onAdditiveChange();
        SetDirty(false);
      }
      DeskState& mDs;
    };

    const IRECT addArea = g.GetReducedFromTop(126.f).GetFromTop(std::max(28.f, g.H() - 148.f));
    attach(new WtAdditiveBars(addArea, st));

    attach(new ITextControl(g.GetFromBottom(18.f), st.status.c_str(),
      IText(10.5f, pal::kLabel, skmint::kFont, EAlign::Near, EVAlign::Middle)));
  }
}

} // namespace skwtable
