/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

/* Dedicated FM-X (8-op) -> FM (6-op DX7-exportable) Conversion Advisor modal window.
 *
 * Driven by skfmx2dx7::Analyze / skfmx2dx7::Convert (FmxToDx7Converter.h).
 * Lets the user choose which 2 of 8 FM-X operators to disable, pick among the top 4
 * DX7 algorithm matches, toggle spectral/filter/op-PEG/AEG-hold compensations, review
 * every color-coded LOSSY/WARN/INFO suggestion, A/B audition FM-X vs converted DX7 FM
 * live, import into ImportBay as an FM patch, apply directly to the synth, or export
 * a valid 163-byte DX7 single-voice .syx file. */

#include "PatchOverlays.h"
#include "MontageFmxImportWindow.h"
#include "FmxToDx7Converter.h"
#include "ImportBay.h"
#include "sk_host.h"
#include "../../firmware/src/fmx_types.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace skoverlay {

namespace fmxconvui {

inline int PopCount8(uint8_t m)
{
  int c = 0;
  for (int i = 0; i < 8; ++i)
    if (m & (1u << i))
      ++c;
  return c;
}

inline std::string TrimPatchName(const char* raw, size_t maxLen)
{
  std::string s;
  if (!raw)
    return s;
  for (size_t i = 0; i < maxLen && raw[i] != '\0'; ++i)
  {
    const char c = raw[i];
    s.push_back((c >= 32 && c <= 126) ? c : ' ');
  }
  while (!s.empty() && s.back() == ' ')
    s.pop_back();
  return s;
}

/** Toggle operator `op` (0..7) in a 2-op drop mask while tracking drop order so
 *  clicking a 3rd operator cleanly swaps out the oldest dropped operator. */
inline void ToggleDropOp(uint8_t& dropMask, int dropOrder[2], int op)
{
  if (op < 0 || op >= 8)
    return;
  const uint8_t bit = (uint8_t) (1u << op);
  if (dropMask & bit)
  {
    dropMask &= (uint8_t) ~bit;
    if (dropOrder[0] == op)
    {
      dropOrder[0] = dropOrder[1];
      dropOrder[1] = -1;
    }
    else if (dropOrder[1] == op)
    {
      dropOrder[1] = -1;
    }
    return;
  }

  const int cnt = PopCount8(dropMask);
  if (cnt < 2)
  {
    dropMask |= bit;
    if (dropOrder[0] < 0)
      dropOrder[0] = op;
    else
      dropOrder[1] = op;
    return;
  }

  /* Already 2 ops dropped: un-drop the oldest and drop `op`. */
  int oldest = dropOrder[0];
  if (oldest < 0 || oldest >= 8 || (dropMask & (1u << oldest)) == 0)
  {
    for (int i = 0; i < 8; ++i)
      if (dropMask & (1u << i))
      {
        oldest = i;
        break;
      }
  }
  if (oldest >= 0 && oldest < 8)
    dropMask &= (uint8_t) ~(1u << oldest);
  dropMask |= bit;
  dropOrder[0] = dropOrder[1];
  dropOrder[1] = op;
}

inline void SeedDropOrder(uint8_t dropMask, int dropOrder[2])
{
  dropOrder[0] = -1;
  dropOrder[1] = -1;
  int k = 0;
  for (int i = 0; i < 8 && k < 2; ++i)
    if (dropMask & (1u << i))
      dropOrder[k++] = i;
}

} // namespace fmxconvui

class FmxToDx7ConvertWindow final : public SkWindow
{
public:
  using AppliedFn = std::function<void()>;
  using ImportedFn = std::function<void()>;

  struct ViewState
  {
    bool hasPatch = false;
    fmx_patch_t src {};
    skfmx2dx7::ConvertOptions opt {};
    int dropOrder[2] {-1, -1};
    float sugScroll = 0.f;
    std::string feedback;
  };

  FmxToDx7ConvertWindow(const IRECT& bounds, ImportBay* bay,
                        AppliedFn onApplied, ImportedFn onImported, CloseFn onClose)
  : SkWindow(bounds, "CONVERT FM-X -> FM (DX7)", std::move(onClose))
  , mBay(bay)
  , mOnApplied(std::move(onApplied))
  , mOnImported(std::move(onImported))
  {
  }

  void OpenWithPatch(const fmx_patch_t& patch)
  {
    mSrc = patch;
    mHasPatch = true;
    mOpt = skfmx2dx7::ConvertOptions {};
    mSugScroll = 0.f;
    mFeedback.clear();

    /* Initial analysis chooses suggested 2 drop ops + best DX7 algorithm. */
    const skfmx2dx7::Analysis initAn = skfmx2dx7::Analyze(mSrc, mOpt);
    mOpt.dropMask = initAn.suggestedDropMask;
    mOpt.dx7Alg = initAn.suggestedDx7Alg;
    fmxconvui::SeedDropOrder(mOpt.dropMask, mDropOrder);
    Recompute();
    Open();
  }

  ViewState CaptureState() const
  {
    ViewState st;
    st.hasPatch = mHasPatch;
    st.src = mSrc;
    st.opt = mOpt;
    st.dropOrder[0] = mDropOrder[0];
    st.dropOrder[1] = mDropOrder[1];
    st.sugScroll = mSugScroll;
    st.feedback = mFeedback;
    return st;
  }

  void RestoreState(const ViewState& st)
  {
    mHasPatch = st.hasPatch;
    mSrc = st.src;
    mOpt = st.opt;
    mDropOrder[0] = st.dropOrder[0];
    mDropOrder[1] = st.dropOrder[1];
    mSugScroll = st.sugScroll;
    mFeedback = st.feedback;
    if (mHasPatch)
      Recompute();
    SetDirty(false);
  }

protected:
  static constexpr float kInfoH = 26.f;
  static constexpr float kFeedbackH = 16.f;
  static constexpr float kBtnRowH = 32.f;
  static constexpr float kHdrH = 18.f;
  static constexpr float kGap = 8.f;
  static constexpr float kSugRowH = 22.f;

  float WinW() const override { return 920.f; }
  float WinH() const override { return 620.f; }
  int RowCount() const override { return (int) mAnalysis.suggestions.size(); }

  void OnLayout(const IRECT& in) override
  {
    /* Header info bar: source patch name + Fidelity % pill */
    mInfoBar = in.GetFromTop(kInfoH);
    const float fidW = 124.f;
    mFidelityPill = mInfoBar.GetFromRight(fidW);
    mSrcNameRect = IRECT(mInfoBar.L, mInfoBar.T, mFidelityPill.L - 8.f, mInfoBar.B);

    /* Bottom: 6-button action bar + feedback strip directly above it */
    mBtnRow = in.GetFromBottom(kBtnRowH);
    mFeedbackRect = IRECT(in.L, mBtnRow.T - 4.f - kFeedbackH, in.R, mBtnRow.T - 4.f);

    /* Middle + bottom panels */
    const IRECT midTotal(in.L, mInfoBar.B + 6.f, in.R, mFeedbackRect.T - 6.f);
    const float topH = std::clamp(std::floor(midTotal.H() * 0.58f), 196.f, 256.f);
    const IRECT topArea = midTotal.GetFromTop(topH);

    /* Top-Left: OPERATORS 8 -> 6 (55%) | Top-Right: DX7 ALGORITHM & OPTIONS (45%) */
    const float opsW = std::floor((topArea.W() - kGap) * 0.55f);
    mOpsBox = IRECT(topArea.L, topArea.T, topArea.L + opsW, topArea.B);
    mAlgBox = IRECT(mOpsBox.R + kGap, topArea.T, topArea.R, topArea.B);

    mOpsHdr = mOpsBox.GetFromTop(kHdrH);
    const IRECT opsGrid = mOpsBox.GetReducedFromTop(kHdrH + 4.f);
    const float tileGap = 4.f;
    const float tw = (opsGrid.W() - tileGap * 3.f) / 4.f;
    const float th = (opsGrid.H() - tileGap) / 2.f;
    for (int i = 0; i < 8; ++i)
    {
      const int row = i / 4;
      const int col = i % 4;
      const float l = opsGrid.L + (tw + tileGap) * (float) col;
      const float t = opsGrid.T + (th + tileGap) * (float) row;
      mOpTile[i] = IRECT(l, t, l + tw, t + th);
    }

    mAlgHdr = mAlgBox.GetFromTop(kHdrH);
    const IRECT algBody = mAlgBox.GetReducedFromTop(kHdrH + 4.f);
    const float algHalfH = std::floor((algBody.H() - 6.f) * 0.52f);
    const IRECT algCardsArea = algBody.GetFromTop(algHalfH);
    const IRECT optArea = algBody.GetReducedFromTop(algHalfH + 6.f);

    const float cGap = 4.f;
    const float cw = (algCardsArea.W() - cGap) / 2.f;
    const float ch = (algCardsArea.H() - cGap) / 2.f;
    for (int i = 0; i < 4; ++i)
    {
      const int row = i / 2;
      const int col = i % 2;
      const float l = algCardsArea.L + (cw + cGap) * (float) col;
      const float t = algCardsArea.T + (ch + cGap) * (float) row;
      mAlgCard[i] = IRECT(l, t, l + cw, t + ch);
    }

    const float ow = (optArea.W() - cGap) / 2.f;
    const float oh = (optArea.H() - cGap) / 2.f;
    for (int i = 0; i < 4; ++i)
    {
      const int row = i / 2;
      const int col = i % 2;
      const float l = optArea.L + (ow + cGap) * (float) col;
      const float t = optArea.T + (oh + cGap) * (float) row;
      mOptCheck[i] = IRECT(l, t, l + ow, t + oh);
    }

    /* Bottom: SUGGESTIONS — WHAT TO DISABLE & CHANGE */
    mSugBox = IRECT(midTotal.L, topArea.B + kGap, midTotal.R, midTotal.B);
    mSugHdr = mSugBox.GetFromTop(kHdrH);
    mSugList = mSugBox.GetReducedFromTop(kHdrH + 2.f);
    mListClip = mSugList;

    const float maxSug = std::max(0.f, (float) mAnalysis.suggestions.size() * kSugRowH - mSugList.H());
    mSugScroll = std::max(0.f, std::min(mSugScroll, maxSug));

    /* 6 evenly spaced Action Bar buttons */
    const float bGap = 5.f;
    const float bw = (mBtnRow.W() - bGap * 5.f) / 6.f;
    for (int i = 0; i < 6; ++i)
    {
      const float l = mBtnRow.L + (bw + bGap) * (float) i;
      mActBtn[i] = IRECT(l, mBtnRow.T, l + bw, mBtnRow.B);
    }
  }

  void DrawBody(IGraphics& g) override
  {
    /* Source patch banner */
    g.FillRoundRect(skmint::kWell, mSrcNameRect, 4.f);
    g.DrawRoundRect(badge::kFmxBorder, mSrcNameRect, 4.f, 0, 1.f);
    const std::string nm = fmxconvui::TrimPatchName(mSrc.name, sizeof(mSrc.name));
    char srcLine[128];
    std::snprintf(srcLine, sizeof srcLine, "Source: %s  ·  FM-X Alg #%u  ->  DX7 Alg #%d",
                  nm.empty() ? "FM-X Patch" : nm.c_str(),
                  (unsigned) mSrc.alg + 1u,
                  EffectiveDx7Alg() + 1);
    g.DrawText(IText(12.f, badge::kFmxText, skmint::kFont, EAlign::Near, EVAlign::Middle),
               srcLine, mSrcNameRect.GetPadded(-8.f));

    /* Live Fidelity % pill */
    const int fid = std::clamp(mAnalysis.fidelityScorePct, 0, 100);
    IColor fFill = badge::kFmFill, fBrd = badge::kFmBorder, fTxt = badge::kFmText;
    if (fid < 55)
    {
      fFill = IColor(255, 118, 36, 36);
      fBrd = IColor(255, 232, 98, 92);
      fTxt = IColor(255, 255, 224, 220);
    }
    else if (fid < 80)
    {
      fFill = badge::kFmxFill;
      fBrd = badge::kFmxBorder;
      fTxt = badge::kFmxText;
    }
    g.FillRoundRect(fFill, mFidelityPill, 4.f);
    g.DrawRoundRect(fBrd, mFidelityPill, 4.f, 0, 1.25f);
    char fidTxt[32];
    std::snprintf(fidTxt, sizeof fidTxt, "Fidelity: %d%%", fid);
    g.DrawText(IText(12.f, fTxt, skmint::kFont, EAlign::Center, EVAlign::Middle), fidTxt, mFidelityPill);

    DrawOperatorGrid(g);
    DrawAlgAndOptions(g);
    DrawSuggestions(g);

    /* Feedback line */
    const int droppedCnt = fmxconvui::PopCount8(mOpt.dropMask);
    std::string fb = mFeedback;
    if (fb.empty())
    {
      fb = (droppedCnt == 2)
        ? "Click any operator to swap which 2 ops are disabled · A/B audition FM-X vs FM (DX7)"
        : "Select 2 operators to disable (auto-previewing top suggestion)";
    }
    g.DrawText(IText(11.f, skmint::kAccent, skmint::kFont, EAlign::Near, EVAlign::Middle),
               fb.c_str(), mFeedbackRect);

    /* 6-button Action Bar */
    const bool ready = mHasPatch && mConvertedOk;
    DrawActionBtn(g, mActBtn[0], "Audition FM-X", mHasPatch, false, true);
    DrawActionBtn(g, mActBtn[1], "Audition FM (DX7)", ready, true, false);
    DrawActionBtn(g, mActBtn[2], "Import as FM Patch", ready && mBay != nullptr, false, false);
    DrawActionBtn(g, mActBtn[3], "Apply to Synth (FM)", ready, true, false);
    DrawActionBtn(g, mActBtn[4], "Export DX7 (.syx)", ready && mBay != nullptr, false, false);
    DrawActionBtn(g, mActBtn[5], "Close", true, false, false);
  }

  void DrawOperatorGrid(IGraphics& g)
  {
    g.FillRoundRect(skmint::kTheme, mOpsHdr, 4.f);
    g.DrawText(IText(11.5f, skmint::kInk, skmint::kFont, EAlign::Near, EVAlign::Middle),
               "OPERATORS 8 -> 6: SELECT 2 TO DISABLE", mOpsHdr.GetPadded(-6.f));
    {
      char cnt[24];
      std::snprintf(cnt, sizeof cnt, "%d/2 dropped", fmxconvui::PopCount8(mOpt.dropMask));
      g.DrawText(IText(10.5f, skmint::kInk, skmint::kFont, EAlign::Far, EVAlign::Middle),
                 cnt, mOpsHdr.GetPadded(-6.f));
    }

    uint8_t carriersMask = 0;
    int8_t fbOp = -1;
    int8_t eFrom[16] {}, eTo[16] {};
    sk_host_fm_alg_info(1, (int) mSrc.alg, &carriersMask, &fbOp, eFrom, eTo);

    /* Reverse map: FM-X op index (0..7) -> DX7 op display number (1..6, or 0 if dropped) */
    int dx7NumForFmx[8] {};
    for (int d = 0; d < 6; ++d)
    {
      const int f = mAnalysis.mappedOpForDx7[d];
      if (f >= 0 && f < 8)
        dx7NumForFmx[f] = d + 1;
    }

    const uint8_t effDrop = EffectiveDropMask();
    for (int i = 0; i < 8; ++i)
    {
      const IRECT& t = mOpTile[i];
      const bool dropped = (effDrop & (1u << i)) != 0;
      const bool userPicked = (mOpt.dropMask & (1u << i)) != 0;
      const bool isCar = (carriersMask & (1u << i)) != 0;
      const fmx_op_t& op = mSrc.op[i];

      const IColor fill = dropped ? IColor(255, 58, 28, 30) : skmint::kWell;
      const IColor brd = dropped ? IColor(255, 224, 96, 92) : badge::kFmBorder;
      g.FillRoundRect(fill, t, 4.f);
      g.DrawRoundRect(brd, t, 4.f, 0, userPicked ? 1.5f : 1.f);

      const IRECT in = t.GetPadded(-4.f);
      const float rowH = in.H() * 0.25f;
      const IRECT r0(in.L, in.T, in.R, in.T + rowH);
      const IRECT r1(in.L, in.T + rowH, in.R, in.T + rowH * 2.f);
      const IRECT r2(in.L, in.T + rowH * 2.f, in.R, in.T + rowH * 3.f);
      const IRECT r3(in.L, in.T + rowH * 3.f, in.R, in.B);

      /* Row 0: OPn  [DROP / KEEP] */
      char opLbl[12];
      std::snprintf(opLbl, sizeof opLbl, "OP%d", i + 1);
      g.DrawText(IText(12.f, dropped ? IColor(255, 248, 178, 174) : skmint::kInk, skmint::kFont,
                       EAlign::Near, EVAlign::Middle),
                 opLbl, r0.GetFromLeft(34.f));

      const IRECT tagR = r0.GetFromRight(38.f).GetPadded(-0.5f);
      g.FillRoundRect(dropped ? IColor(255, 138, 42, 42) : badge::kFmFill, tagR, 3.f);
      g.DrawText(IText(9.5f, dropped ? IColor(255, 255, 224, 220) : badge::kFmText, skmint::kFont,
                       EAlign::Center, EVAlign::Middle),
                 dropped ? "DROP" : "KEEP", tagR);

      /* Row 1: CAR/MOD · Lv:NN · Spec */
      char roleLine[40];
      std::snprintf(roleLine, sizeof roleLine, "%s · Lv:%u · %s",
                    isCar ? "CAR" : "MOD",
                    (unsigned) op.level,
                    montageui::SpectralFormShort(op.spectral_form));
      g.DrawText(IText(10.f, dropped ? IColor(190, 230, 190, 190) : skmint::kText, skmint::kFont,
                       EAlign::Near, EVAlign::Middle),
                 roleLine, r1);

      /* Row 2: Short drop reason from analyzer */
      const std::string& reason = mAnalysis.opDropReason[i];
      g.DrawText(IText(9.5f, skmint::kMid, skmint::kFont, EAlign::Near, EVAlign::Middle),
                 reason.empty() ? (op.enabled ? "Active" : "Muted") : reason.c_str(), r2);

      /* Row 3: DX7 target mapping */
      char mapLine[28];
      if (dropped)
        std::snprintf(mapLine, sizeof mapLine, "Disabled in DX7");
      else if (dx7NumForFmx[i] > 0)
        std::snprintf(mapLine, sizeof mapLine, "-> DX7 OP%d", dx7NumForFmx[i]);
      else
        std::snprintf(mapLine, sizeof mapLine, "Kept");
      g.DrawText(IText(9.5f, dropped ? IColor(255, 228, 136, 132) : badge::kFmBorder, skmint::kFont,
                       EAlign::Near, EVAlign::Middle),
                 mapLine, r3);
    }
  }

  void DrawAlgAndOptions(IGraphics& g)
  {
    g.FillRoundRect(skmint::kTheme, mAlgHdr, 4.f);
    g.DrawText(IText(11.5f, skmint::kInk, skmint::kFont, EAlign::Near, EVAlign::Middle),
               "DX7 ALGORITHM & OPTIONS", mAlgHdr.GetPadded(-6.f));

    const int curAlg = EffectiveDx7Alg();
    for (int i = 0; i < 4; ++i)
    {
      const IRECT& card = mAlgCard[i];
      if (i < (int) mAnalysis.topAlgs.size())
      {
        const auto& cand = mAnalysis.topAlgs[(size_t) i];
        const bool sel = (cand.dx7Alg == curAlg);
        g.FillRoundRect(sel ? badge::kFmFill : skmint::kWell, card, 4.f);
        g.DrawRoundRect(sel ? badge::kFmBorder : skmint::kLine, card, 4.f, 0, sel ? 1.5f : 1.f);
        const IRECT in = card.GetPadded(-4.f);
        char hdr[40];
        std::snprintf(hdr, sizeof hdr, "Alg #%d — %d%%", cand.dx7Alg + 1, cand.scorePct);
        g.DrawText(IText(11.5f, sel ? badge::kFmText : skmint::kInk, skmint::kFont,
                         EAlign::Near, EVAlign::Middle),
                   hdr, in.GetFromTop(in.H() * 0.54f));
        g.DrawText(IText(9.5f, sel ? badge::kFmText : skmint::kMid, skmint::kFont,
                         EAlign::Near, EVAlign::Middle),
                   cand.note.c_str(), in.GetFromBottom(in.H() * 0.46f));
      }
      else
      {
        g.FillRoundRect(skmint::kBg, card, 4.f);
        g.DrawRoundRect(skmint::kLine, card, 4.f, 0, 0.8f);
      }
    }

    static const char* kOptLabels[4] = {
      "Spectral -> Sine Comp",
      "Part Filter Comp",
      "Fold Op PEG -> Global",
      "Fold AEG Hold -> Decay"
    };
    const bool optVals[4] = {
      mOpt.compensateSpectral,
      mOpt.compensateFilter,
      mOpt.foldOpPegToGlobal,
      mOpt.foldHoldToDecay
    };
    for (int i = 0; i < 4; ++i)
    {
      const IRECT& r = mOptCheck[i];
      const bool on = optVals[i];
      g.FillRoundRect(on ? IColor(255, 30, 74, 68) : skmint::kWell, r, 4.f);
      g.DrawRoundRect(on ? badge::kFmBorder : skmint::kLine, r, 4.f, 0, 1.f);

      const IRECT in = r.GetPadded(-5.f);
      const float boxSz = 12.f;
      const IRECT cb(in.L, in.MH() - boxSz * 0.5f, in.L + boxSz, in.MH() + boxSz * 0.5f);
      g.FillRoundRect(on ? badge::kFmBorder : skmint::kBg, cb, 2.f);
      g.DrawRoundRect(on ? badge::kFmText : skmint::kMid, cb, 2.f, 0, 1.f);
      if (on)
      {
        g.DrawText(IText(9.5f, IColor(255, 14, 24, 22), skmint::kFont, EAlign::Center, EVAlign::Middle),
                   "X", cb);
      }
      const IRECT lblR(cb.R + 6.f, in.T, in.R, in.B);
      g.DrawText(IText(10.5f, on ? badge::kFmText : skmint::kText, skmint::kFont,
                       EAlign::Near, EVAlign::Middle),
                 kOptLabels[i], lblR);
    }
  }

  void DrawSuggestions(IGraphics& g)
  {
    g.FillRoundRect(skmint::kTheme, mSugHdr, 4.f);
    g.DrawText(IText(11.5f, skmint::kInk, skmint::kFont, EAlign::Near, EVAlign::Middle),
               "SUGGESTIONS — WHAT TO DISABLE & CHANGE", mSugHdr.GetPadded(-6.f));
    {
      char cnt[32];
      std::snprintf(cnt, sizeof cnt, "%zu items", mAnalysis.suggestions.size());
      g.DrawText(IText(10.5f, skmint::kInk, skmint::kFont, EAlign::Far, EVAlign::Middle),
                 cnt, mSugHdr.GetPadded(-6.f));
    }

    const int n = (int) mAnalysis.suggestions.size();
    detail::DrawList(g, mSugList, mSugScroll, n, kSugRowH, [&](int i, const IRECT& r) {
      const auto& s = mAnalysis.suggestions[(size_t) i];
      g.FillRect((i & 1) ? skmint::kWell : skmint::kBg, r);
      const IRECT in = r.GetPadded(-3.f);

      const float pillW = 46.f, pillH = 15.f;
      const float py = in.MH() - pillH * 0.5f;
      const IRECT sevR(in.L, py, in.L + pillW, py + pillH);
      IColor sFill = badge::kFmFill, sBrd = badge::kFmBorder, sTxt = badge::kFmText;
      const char* sevLbl = "INFO";
      if (s.severity == skfmx2dx7::Suggestion::Severity::Lossy)
      {
        sFill = IColor(255, 128, 36, 36);
        sBrd = IColor(255, 236, 98, 92);
        sTxt = IColor(255, 255, 224, 220);
        sevLbl = "LOSSY";
      }
      else if (s.severity == skfmx2dx7::Suggestion::Severity::Warning)
      {
        sFill = badge::kFmxFill;
        sBrd = badge::kFmxBorder;
        sTxt = badge::kFmxText;
        sevLbl = "WARN";
      }
      g.FillRoundRect(sFill, sevR, 3.f);
      g.DrawRoundRect(sBrd, sevR, 3.f, 0, 0.9f);
      g.DrawText(IText(9.5f, sTxt, skmint::kFont, EAlign::Center, EVAlign::Middle), sevLbl, sevR);

      const IRECT catR(sevR.R + 6.f, in.T, sevR.R + 82.f, in.B);
      g.DrawText(IText(10.5f, skmint::kTheme, skmint::kFont, EAlign::Near, EVAlign::Middle),
                 s.category.c_str(), catR);

      const IRECT msgR(catR.R + 6.f, in.T, in.R, in.B);
      g.DrawText(IText(11.f, skmint::kText, skmint::kFont, EAlign::Near, EVAlign::Middle),
                 s.message.c_str(), msgR);
    });

    if (n == 0)
    {
      g.DrawText(IText(11.5f, badge::kFmBorder, skmint::kFont, EAlign::Center, EVAlign::Middle),
                 "Clean conversion — no lossy FM-X features detected", mSugList);
    }
  }

  void DrawActionBtn(IGraphics& g, const IRECT& r, const char* label, bool enabled,
                     bool fmAccent, bool fmxAccent)
  {
    IColor fill = skmint::kWell, brd = skmint::kTheme, txt = skmint::kInk;
    if (!enabled)
    {
      fill = skmint::kBg;
      brd = skmint::kLine;
      txt = IColor(110, skmint::kText.R, skmint::kText.G, skmint::kText.B);
    }
    else if (fmAccent)
    {
      fill = badge::kFmFill;
      brd = badge::kFmBorder;
      txt = badge::kFmText;
    }
    else if (fmxAccent)
    {
      fill = badge::kFmxFill;
      brd = badge::kFmxBorder;
      txt = badge::kFmxText;
    }
    g.FillRoundRect(fill, r, 4.f);
    g.DrawRoundRect(brd, r, 4.f, 0, 1.f);
    g.DrawText(IText(11.f, txt, skmint::kFont, EAlign::Center, EVAlign::Middle), label, r);
  }

  void OnBodyDown(float x, float y) override
  {
    /* Operator 8 -> 6 tiles */
    for (int i = 0; i < 8; ++i)
    {
      if (mOpTile[i].Contains(x, y))
      {
        fmxconvui::ToggleDropOp(mOpt.dropMask, mDropOrder, i);
        mOpt.dx7Alg = -1; /* re-pick best algorithm for new 6-op topology */
        Recompute();
        mOpt.dx7Alg = mAnalysis.suggestedDx7Alg;
        SetDirty(false);
        return;
      }
    }

    /* Top 4 DX7 algorithm cards */
    for (int i = 0; i < 4 && i < (int) mAnalysis.topAlgs.size(); ++i)
    {
      if (mAlgCard[i].Contains(x, y))
      {
        mOpt.dx7Alg = mAnalysis.topAlgs[(size_t) i].dx7Alg;
        Recompute();
        SetDirty(false);
        return;
      }
    }

    /* 4 compensation option checkboxes */
    for (int i = 0; i < 4; ++i)
    {
      if (mOptCheck[i].Contains(x, y))
      {
        if (i == 0) mOpt.compensateSpectral = !mOpt.compensateSpectral;
        else if (i == 1) mOpt.compensateFilter = !mOpt.compensateFilter;
        else if (i == 2) mOpt.foldOpPegToGlobal = !mOpt.foldOpPegToGlobal;
        else if (i == 3) mOpt.foldHoldToDecay = !mOpt.foldHoldToDecay;
        Recompute();
        SetDirty(false);
        return;
      }
    }

    /* 6 Action Bar buttons */
    for (int i = 0; i < 6; ++i)
    {
      if (mActBtn[i].Contains(x, y))
      {
        switch (i)
        {
          case 0: AuditionFmx(); break;
          case 1: AuditionFmDx7(); break;
          case 2: ImportAsFmPatch(); break;
          case 3: ApplyToSynthFm(); return;
          case 4: ExportDx7Syx(); break;
          case 5: CloseWin(); return;
          default: break;
        }
        SetDirty(false);
        return;
      }
    }
  }

  void OnBodyWheel(float x, float y, float d) override
  {
    if (mSugList.Contains(x, y))
    {
      mSugScroll = detail::ScrollFor(mSugScroll, (float) mAnalysis.suggestions.size() * kSugRowH,
                                     mSugList.H(), d);
    }
  }

  uint8_t EffectiveDropMask() const
  {
    return (fmxconvui::PopCount8(mOpt.dropMask) == 2) ? mOpt.dropMask : mAnalysis.suggestedDropMask;
  }

  int EffectiveDx7Alg() const
  {
    if (mOpt.dx7Alg >= 0 && mOpt.dx7Alg < 32)
      return mOpt.dx7Alg;
    return std::clamp(mAnalysis.suggestedDx7Alg, 0, 31);
  }

  void Recompute()
  {
    if (!mHasPatch)
      return;
    skfmx2dx7::ConvertOptions eff = mOpt;
    if (fmxconvui::PopCount8(eff.dropMask) != 2)
      eff.dropMask = 0; /* let analyzer auto-suggest best 2 ops */
    mConvertedOk = skfmx2dx7::Convert(mSrc, eff, mOut155, mOutPacked128, &mAnalysis);
  }

  void AuditionFmx()
  {
    if (!mHasPatch)
      return;
    if (sk_host_fmx_set_patch(&mSrc, sizeof(mSrc)) != 0)
      mFeedback = "Auditioning original FM-X source (8-op)";
    else
      mFeedback = "Failed to load original FM-X patch";
  }

  void AuditionFmDx7()
  {
    if (!mHasPatch || !mConvertedOk)
      return;
    if (sk_host_load_fm6_packed(mOutPacked128, 128u) != 0)
    {
      char buf[128];
      std::snprintf(buf, sizeof buf, "Auditioning converted FM (DX7 Alg #%d, Fidelity %d%%)",
                    EffectiveDx7Alg() + 1, mAnalysis.fidelityScorePct);
      mFeedback = buf;
    }
    else
    {
      mFeedback = "Failed to audition converted DX7 FM patch";
    }
  }

  void ImportAsFmPatch()
  {
    if (!mBay || !mHasPatch || !mConvertedOk)
      return;
    const std::vector<uint8_t> syx = ImportBay::ExportDx7PackedVoice(mOutPacked128);
    if (syx.empty())
      return;
    if (mBay->LoadDx7Bulk(syx.data(), syx.size()) > 0)
    {
      const std::string nm = fmxconvui::TrimPatchName(mSrc.name, sizeof(mSrc.name));
      mFeedback = "Imported '" + (nm.empty() ? std::string("DX7 Voice") : nm) + "' into Import Bay as FM (DX7-exportable)";
      if (mOnImported)
        mOnImported();
    }
  }

  void ApplyToSynthFm()
  {
    if (!mHasPatch || !mConvertedOk)
      return;
    if (sk_host_load_fm6_packed(mOutPacked128, 128u) != 0)
    {
      if (mOnApplied)
        mOnApplied();
      CloseWin();
    }
  }

  void ExportDx7Syx()
  {
    if (!mBay || !mHasPatch || !mConvertedOk || !GetUI())
      return;
    const std::vector<uint8_t> syx = ImportBay::ExportDx7PackedVoice(mOutPacked128);
    if (syx.empty())
      return;
    const std::string nm = fmxconvui::TrimPatchName(mSrc.name, sizeof(mSrc.name));
    WDL_String fileName, path;
    const std::string suggested = (nm.empty() ? std::string("converted_dx7") : nm) + ".syx";
    fileName.Set(suggested.c_str());
    GetUI()->PromptForFile(fileName, path, EFileAction::Save, "syx");
    if (path.GetLength() == 0)
      return;
    std::ofstream f(path.Get(), std::ios::binary);
    if (f)
    {
      f.write((const char*) syx.data(), (std::streamsize) syx.size());
      mFeedback = "Exported valid 163-byte DX7 .syx: " + montageui::Basename(path.Get());
    }
  }

private:
  ImportBay* mBay = nullptr;
  AppliedFn mOnApplied;
  ImportedFn mOnImported;

  bool mHasPatch = false;
  bool mConvertedOk = false;
  fmx_patch_t mSrc {};
  skfmx2dx7::ConvertOptions mOpt {};
  skfmx2dx7::Analysis mAnalysis {};
  uint8_t mOut155[155] {};
  uint8_t mOutPacked128[128] {};
  int mDropOrder[2] {-1, -1};
  float mSugScroll = 0.f;
  std::string mFeedback;

  IRECT mInfoBar, mSrcNameRect, mFidelityPill;
  IRECT mOpsBox, mOpsHdr, mOpTile[8];
  IRECT mAlgBox, mAlgHdr, mAlgCard[4], mOptCheck[4];
  IRECT mSugBox, mSugHdr, mSugList;
  IRECT mFeedbackRect, mBtnRow, mActBtn[6];
};

} // namespace skoverlay
