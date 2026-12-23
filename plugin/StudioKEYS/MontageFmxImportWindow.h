/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

/* Dedicated Yamaha Montage / Montage M FM-X Importer modal window.
 *
 * Scans standalone .pfm and YSFC / PChd container files (.Y2L/.Y2U/.Y2A,
 * .X7L/.X7U/.X7A/.X7P, .X8L/.X8U/.X8A/.X8P) via skmontage::ScanFile.
 * Non-FM-X performances and non-FM-X parts are ignored cleanly; multi-FM-X-part
 * performances display every FM-X part with per-part telemetry, live auditioning,
 * and single / per-performance / full-file import into ImportBay as FM-X rows. */

#include "PatchOverlays.h"
#include "MontageFmxReader.h"
#include "ImportBay.h"
#include "sk_host.h"
#include "../../firmware/src/fmx_types.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace skoverlay {

namespace montageui {

inline std::string FormatMidiNote(uint8_t note)
{
  static const char* kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  const int n = std::clamp((int) note, 0, 127);
  const int oct = (n / 12) - 2; /* Yamaha convention: MIDI 60 = C3, MIDI 0 = C-2 */
  char buf[12];
  std::snprintf(buf, sizeof buf, "%s%d", kNames[n % 12], oct);
  return std::string(buf);
}

inline const char* SpectralFormShort(uint8_t sf)
{
  switch (sf)
  {
    case FMX_SPEC_SINE: return "Sin";
    case FMX_SPEC_ALL1: return "All1";
    case FMX_SPEC_ALL2: return "All2";
    case FMX_SPEC_ODD1: return "Odd1";
    case FMX_SPEC_ODD2: return "Odd2";
    case FMX_SPEC_RES1: return "Res1";
    case FMX_SPEC_RES2: return "Res2";
    default: return "Sin";
  }
}

inline std::string FormatSpectralSummary(const skmontage::FmxPartEntry& part)
{
  if (part.nonSineMask == 0)
    return "Spec: Sine";
  uint8_t seen = 0;
  std::string forms;
  int nonSineOps = 0;
  for (int i = 0; i < (int) FMX_NUM_OPS; ++i)
  {
    if ((part.nonSineMask & (1u << i)) == 0)
      continue;
    ++nonSineOps;
    const uint8_t sf = part.patch.op[i].spectral_form;
    if (sf > 0 && sf <= FMX_SPEC_RES2 && (seen & (1u << sf)) == 0)
    {
      seen |= (uint8_t) (1u << sf);
      if (!forms.empty())
        forms += '/';
      forms += SpectralFormShort(sf);
    }
  }
  if (forms.empty())
    return "Spec: " + std::to_string(nonSineOps) + " non-sine";
  return "Spec: " + forms;
}

inline std::string FormatStatusSummary(const skmontage::ScanResult& scan)
{
  if (!scan.ok)
  {
    if (!scan.error.empty())
      return "Error: " + scan.error;
    return "Supported: .pfm  .Y2L/.Y2U/.Y2A  .X7L/.X7U/.X7A/.X7P  .X8L/.X8U/.X8A/.X8P";
  }
  int fmxPerfs = 0;
  for (const auto& p : scan.performances)
    if (p.hasFmx)
      ++fmxPerfs;
  char buf[256];
  if (!scan.formatLabel.empty())
  {
    std::snprintf(buf, sizeof buf, "%s · %d FM-X %s (%d %s) — %d non-FM-X greyed",
                  scan.formatLabel.c_str(),
                  fmxPerfs, fmxPerfs == 1 ? "Perf" : "Perfs",
                  scan.totalFmxParts, scan.totalFmxParts == 1 ? "part" : "parts",
                  scan.skippedNonFmxPerformances);
  }
  else
  {
    std::snprintf(buf, sizeof buf, "%d FM-X %s (%d %s) — %d non-FM-X greyed",
                  fmxPerfs, fmxPerfs == 1 ? "Perf" : "Perfs",
                  scan.totalFmxParts, scan.totalFmxParts == 1 ? "part" : "parts",
                  scan.skippedNonFmxPerformances);
  }
  return std::string(buf);
}

inline std::string FormatPartImportName(const skmontage::FmxPerfEntry& perf,
                                        const skmontage::FmxPartEntry& part,
                                        bool disambiguate)
{
  std::string base = !part.partName.empty() ? part.partName : perf.perfName;
  if (base.empty())
    base = "FM-X Part";
  if (disambiguate)
    base += " [P" + std::to_string(part.partIndex) + "]";
  return base;
}

inline std::string Basename(const std::string& path)
{
  const size_t pos = path.find_last_of("/\\");
  return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

} // namespace montageui

class MontageFmxImportWindow final : public SkWindow
{
public:
  using AuditionFn = std::function<void()>;
  using ImportedFn = std::function<void()>;

  struct ViewState
  {
    skmontage::ScanResult scan {};
    std::string filePath;
    std::string actionNote;
    int selPerf = 0;
    int selPart = 0;
    float leftScroll = 0.f;
    float rightScroll = 0.f;
  };

  MontageFmxImportWindow(const IRECT& bounds, ImportBay* bay,
                         AuditionFn onAuditioned, ImportedFn onImported, CloseFn onClose)
  : SkWindow(bounds, "MONTAGE M · FM-X IMPORTER", std::move(onClose))
  , mBay(bay)
  , mOnAuditioned(std::move(onAuditioned))
  , mOnImported(std::move(onImported))
  {
  }

  ViewState CaptureState() const
  {
    ViewState st;
    st.scan = mScan;
    st.filePath = mFilePath;
    st.actionNote = mActionNote;
    st.selPerf = mSelPerf;
    st.selPart = mSelPart;
    st.leftScroll = mLeftScroll;
    st.rightScroll = mRightScroll;
    return st;
  }

  void RestoreState(const ViewState& st)
  {
    mScan = st.scan;
    mFilePath = st.filePath;
    mActionNote = st.actionNote;
    mSelPerf = st.selPerf;
    mSelPart = st.selPart;
    mLeftScroll = st.leftScroll;
    mRightScroll = st.rightScroll;
    ClampSelection();
    SetDirty(false);
  }

  bool LoadScanFile(const std::string& path)
  {
    if (path.empty())
      return false;
    mFilePath = path;
    mScan = skmontage::ScanFile(path);
    mSelPerf = FirstFmxPerfIndex();
    mSelPart = 0;
    mLeftScroll = 0.f;
    mRightScroll = 0.f;
    if (mScan.ok)
    {
      if (mSelPerf < 0)
        mActionNote = "No FM-X parts found in " + montageui::Basename(path);
      else
        mActionNote = "Loaded " + montageui::Basename(path);
    }
    else
    {
      mActionNote = mScan.error.empty() ? "Failed to read Montage file" : mScan.error;
    }
    ClampSelection();
    SetDirty(false);
    return mScan.ok;
  }

  /** Pre-load a Montage file and show the importer modal immediately. */
  bool OpenWithFile(const std::string& path)
  {
    const bool ok = LoadScanFile(path);
    Open();
    return ok;
  }

protected:
  static constexpr float kToolbarH = 30.f;
  static constexpr float kFeedbackH = 18.f;
  static constexpr float kBtnRowH = 34.f;
  static constexpr float kPaneHdrH = 20.f;
  static constexpr float kPaneGap = 8.f;
  static constexpr float kPerfRowH = 26.f;
  static constexpr float kPartRowH = 44.f;

  float WinW() const override { return 920.f; }
  float WinH() const override { return 600.f; }
  int RowCount() const override
  {
    const auto* perf = SelectedPerf();
    const int parts = perf ? (int) perf->fmxParts.size() : 0;
    return std::max((int) mScan.performances.size(), parts);
  }

  void OnLayout(const IRECT& in) override
  {
    /* Top toolbar: [ Open Montage File… ] [ Status summary ] */
    mToolbar = in.GetFromTop(kToolbarH);
    const float openW = std::min(176.f, mToolbar.W() * 0.26f);
    mOpenBtn = mToolbar.GetFromLeft(openW);
    mStatusRect = IRECT(mOpenBtn.R + 8.f, mToolbar.T, mToolbar.R, mToolbar.B);

    /* Bottom: [ Feedback line ] then [ 5 Action buttons ] */
    mBtnRow = in.GetFromBottom(kBtnRowH);
    mFeedbackRect = IRECT(in.L, mBtnRow.T - 4.f - kFeedbackH, in.R, mBtnRow.T - 4.f);

    /* Middle two-pane area */
    const IRECT panes(in.L, mToolbar.B + 8.f, in.R, mFeedbackRect.T - 6.f);
    const float leftW = std::floor((panes.W() - kPaneGap) * 0.40f);
    mLeftPane = IRECT(panes.L, panes.T, panes.L + leftW, panes.B);
    mRightPane = IRECT(mLeftPane.R + kPaneGap, panes.T, panes.R, panes.B);

    mLeftHdr = mLeftPane.GetFromTop(kPaneHdrH);
    mLeftList = mLeftPane.GetReducedFromTop(kPaneHdrH + 2.f);

    mRightHdr = mRightPane.GetFromTop(kPaneHdrH);
    mRightList = mRightPane.GetReducedFromTop(kPaneHdrH + 2.f);
    mListClip = mLeftList;

    /* Clamp scroll positions to actual list extents */
    const float maxL = std::max(0.f, (float) mScan.performances.size() * kPerfRowH - mLeftList.H());
    mLeftScroll = std::max(0.f, std::min(mLeftScroll, maxL));
    const auto* perf = SelectedPerf();
    const int nParts = perf ? (int) perf->fmxParts.size() : 0;
    const float maxR = std::max(0.f, (float) nParts * kPartRowH - mRightList.H());
    mRightScroll = std::max(0.f, std::min(mRightScroll, maxR));

    /* 5 evenly spaced action buttons */
    const float gap = 6.f;
    const float bw = (mBtnRow.W() - gap * 4.f) / 5.f;
    for (int i = 0; i < 5; ++i)
    {
      const float l = mBtnRow.L + (bw + gap) * (float) i;
      mActBtn[i] = IRECT(l, mBtnRow.T, l + bw, mBtnRow.B);
    }
  }

  void DrawBody(IGraphics& g) override
  {
    /* Open Montage File button */
    g.FillRoundRect(badge::kFmxFill, mOpenBtn, 4.f);
    g.DrawRoundRect(badge::kFmxBorder, mOpenBtn, 4.f, 0, 1.25f);
    g.DrawText(IText(12.f, badge::kFmxText, skmint::kFont, EAlign::Center, EVAlign::Middle),
               "Open Montage File…", mOpenBtn);

    /* Status summary box */
    g.FillRoundRect(skmint::kWell, mStatusRect, 4.f);
    g.DrawRoundRect(mScan.ok ? badge::kFmxBorder : IColor(80, skmint::kTheme.R, skmint::kTheme.G, skmint::kTheme.B),
                    mStatusRect, 4.f, 0, 1.f);
    const std::string statusTxt = montageui::FormatStatusSummary(mScan);
    const IColor statusCol = (!mScan.ok && !mScan.error.empty())
      ? IColor(255, 255, 148, 120)
      : (mScan.ok ? badge::kFmxText : skmint::kText);
    g.DrawText(IText(11.5f, statusCol, skmint::kFont, EAlign::Near, EVAlign::Middle),
               statusTxt.c_str(), mStatusRect.GetPadded(-8.f));

    /* Left pane header: ALL Performances (FM-X clickable, non-FM-X greyed out) */
    g.FillRoundRect(skmint::kTheme, mLeftHdr, 4.f);
    g.DrawText(IText(12.f, skmint::kInk, skmint::kFont, EAlign::Near, EVAlign::Middle),
               "PERFORMANCES", mLeftHdr.GetPadded(-6.f));
    {
      int fmxPerfs = 0;
      for (const auto& pp : mScan.performances)
        if (pp.hasFmx)
          ++fmxPerfs;
      char cnt[40];
      std::snprintf(cnt, sizeof cnt, "%d FM-X / %zu total", fmxPerfs, mScan.performances.size());
      g.DrawText(IText(10.5f, skmint::kInk, skmint::kFont, EAlign::Far, EVAlign::Middle),
                 cnt, mLeftHdr.GetPadded(-6.f));
    }

    /* Right pane header: FM-X Parts in Selected Performance */
    g.FillRoundRect(skmint::kTheme, mRightHdr, 4.f);
    const auto* perf = SelectedPerf();
    std::string rightTitle = "FM-X PARTS";
    if (perf && !perf->perfName.empty())
      rightTitle += " · " + perf->perfName;
    g.DrawText(IText(12.f, skmint::kInk, skmint::kFont, EAlign::Near, EVAlign::Middle),
               rightTitle.c_str(), mRightHdr.GetPadded(-6.f).GetReducedFromRight(120.f));
    g.DrawText(IText(10.f, skmint::kInk, skmint::kFont, EAlign::Far, EVAlign::Middle),
               "dbl-click part to audition", mRightHdr.GetPadded(-6.f));

    DrawPerfList(g);
    DrawPartList(g, perf);

    /* Feedback / file info line */
    const std::string leftInfo = mFilePath.empty() ? "No file loaded" : ("File: " + montageui::Basename(mFilePath));
    g.DrawText(IText(11.f, skmint::kMid, skmint::kFont, EAlign::Near, EVAlign::Middle),
               leftInfo.c_str(), mFeedbackRect.GetFromLeft(mFeedbackRect.W() * 0.45f));
    if (!mActionNote.empty())
    {
      g.DrawText(IText(11.f, skmint::kAccent, skmint::kFont, EAlign::Far, EVAlign::Middle),
                 mActionNote.c_str(), mFeedbackRect.GetFromRight(mFeedbackRect.W() * 0.55f));
    }

    /* Action bar */
    const bool hasPart = SelectedPart() != nullptr;
    const bool hasPerf = perf != nullptr && !perf->fmxParts.empty();
    const bool hasAny = mScan.ok && mScan.totalFmxParts > 0;
    const bool canBay = mBay != nullptr;

    DrawActionBtn(g, mActBtn[0], "Audition", hasPart, false);
    DrawActionBtn(g, mActBtn[1], "Import Part", hasPart && canBay, true);
    DrawActionBtn(g, mActBtn[2], "Import Perf Parts", hasPerf && canBay, false);
    DrawActionBtn(g, mActBtn[3], "Import All FM-X", hasAny && canBay, false);
    DrawActionBtn(g, mActBtn[4], "Close", true, false);
  }

  void DrawPerfList(IGraphics& g)
  {
    const int n = (int) mScan.performances.size();
    detail::DrawList(g, mLeftList, mLeftScroll, n, kPerfRowH, [&](int i, const IRECT& r) {
      const auto& p = mScan.performances[(size_t) i];
      const bool clickable = p.hasFmx;
      const bool sel = clickable && (i == mSelPerf);
      if (!clickable)
      {
        /* Non-FM-X performance: clearly dimmed / greyed out and unclickable. */
        g.FillRect((i & 1) ? IColor(255, 28, 30, 32) : IColor(255, 22, 24, 26), r);
      }
      else if (sel)
      {
        g.FillRect(IColor(70, skmint::kTheme.R, skmint::kTheme.G, skmint::kTheme.B), r);
      }
      else
      {
        g.FillRect((i & 1) ? skmint::kWell : skmint::kBg, r);
      }

      const IRECT inner = r.GetPadded(-4.f);
      const IRECT idxR = inner.GetFromLeft(30.f);
      char idxTxt[12];
      std::snprintf(idxTxt, sizeof idxTxt, "#%02d", i + 1);
      const IColor dimTxt(105, skmint::kText.R, skmint::kText.G, skmint::kText.B);
      g.DrawText(IText(11.f, !clickable ? dimTxt : (sel ? skmint::InkOn(skmint::kTheme) : skmint::kMid),
                       skmint::kFont, EAlign::Near, EVAlign::Middle),
                 idxTxt, idxR);

      const float pillH = 16.f;
      const float py = inner.MH() - pillH * 0.5f;
      float badgeLeft = inner.R;

      if (clickable)
      {
        /* Multi-FM-X count badge on the right */
        const int nParts = (int) p.fmxParts.size();
        const bool multi = nParts > 1;
        const float pillW = 54.f;
        const IRECT badgeR(inner.R - pillW, py, inner.R, py + pillH);
        badgeLeft = badgeR.L;
        const IColor bFill = multi ? badge::kFmxFill : IColor(255, 76, 56, 20);
        const IColor bBrd = multi ? badge::kFmxBorder : IColor(255, 186, 146, 54);
        const IColor bTxt = multi ? badge::kFmxText : IColor(255, 232, 214, 174);
        g.FillRoundRect(bFill, badgeR, 3.f);
        g.DrawRoundRect(bBrd, badgeR, 3.f, 0, multi ? 1.25f : 0.8f);
        char bLbl[16];
        std::snprintf(bLbl, sizeof bLbl, "%d FM-X", nParts);
        g.DrawText(IText(10.f, bTxt, skmint::kFont, EAlign::Center, EVAlign::Middle), bLbl, badgeR);
      }
      else
      {
        /* Muted non-FM-X engine badge (AWM2, AN-X, DRUM, etc.) */
        const float pillW = 72.f;
        const IRECT badgeR(inner.R - pillW, py, inner.R, py + pillH);
        badgeLeft = badgeR.L;
        g.FillRoundRect(IColor(255, 40, 42, 46), badgeR, 3.f);
        g.DrawRoundRect(IColor(255, 72, 75, 80), badgeR, 3.f, 0, 0.8f);
        const std::string lbl = p.nonFmxSummary.empty() ? "NON-FM-X" : p.nonFmxSummary;
        g.DrawText(IText(9.5f, IColor(135, skmint::kText.R, skmint::kText.G, skmint::kText.B),
                         skmint::kFont, EAlign::Center, EVAlign::Middle),
                   lbl.c_str(), badgeR);
      }

      const IRECT nameR(idxR.R + 2.f, inner.T, badgeLeft - 6.f, inner.B);
      const std::string nm = p.perfName.empty() ? "(Untitled Perf)" : p.perfName;
      g.DrawText(IText(12.5f, !clickable ? dimTxt : (sel ? skmint::InkOn(skmint::kTheme) : skmint::kText),
                       skmint::kFont, EAlign::Near, EVAlign::Middle),
                 nm.c_str(), nameR);
    });

    if (n == 0)
    {
      const char* emptyMsg = mFilePath.empty()
        ? "Click 'Open Montage File…' to scan .pfm / .Y2* / .X7* / .X8*"
        : "No performances found in file";
      g.DrawText(IText(11.5f, skmint::kMid, skmint::kFont, EAlign::Center, EVAlign::Middle),
                 emptyMsg, mLeftList.GetPadded(-8.f));
    }
  }

  void DrawPartList(IGraphics& g, const skmontage::FmxPerfEntry* perf)
  {
    const int n = perf ? (int) perf->fmxParts.size() : 0;
    detail::DrawList(g, mRightList, mRightScroll, n, kPartRowH, [&](int i, const IRECT& r) {
      const auto& pt = perf->fmxParts[(size_t) i];
      const bool sel = (i == mSelPart);
      if (sel)
        g.FillRect(IColor(70, skmint::kTheme.R, skmint::kTheme.G, skmint::kTheme.B), r);
      else
        g.FillRect((i & 1) ? skmint::kWell : skmint::kBg, r);

      /* Subtle row divider */
      g.FillRect(IColor(60, skmint::kLine.R, skmint::kLine.G, skmint::kLine.B),
                 IRECT(r.L, r.B - 1.f, r.R, r.B));

      const IRECT inner = r.GetPadded(-4.f);
      const IRECT topRow = inner.GetFromTop(18.f);
      const IRECT botRow = inner.GetFromBottom(16.f);

      /* Line 1: [ Part #N ] [ ON / MUTE ]  Part Name   [ FM-X ] */
      const IRECT partPill = topRow.GetFromLeft(56.f);
      g.FillRoundRect(skmint::kBg, partPill, 3.f);
      g.DrawRoundRect(skmint::kTheme, partPill, 3.f, 0, 0.9f);
      char pNum[16];
      std::snprintf(pNum, sizeof pNum, "Part #%d", pt.partIndex);
      g.DrawText(IText(10.5f, skmint::kTheme, skmint::kFont, EAlign::Center, EVAlign::Middle),
                 pNum, partPill);

      const IRECT statePill(partPill.R + 5.f, topRow.T + 1.f, partPill.R + 49.f, topRow.B - 1.f);
      const IColor sFill = pt.enabled ? IColor(255, 22, 92, 68) : IColor(255, 86, 40, 40);
      const IColor sBrd = pt.enabled ? IColor(255, 72, 208, 152) : IColor(255, 196, 92, 92);
      const IColor sTxt = pt.enabled ? IColor(255, 220, 255, 240) : IColor(255, 248, 200, 200);
      g.FillRoundRect(sFill, statePill, 3.f);
      g.DrawRoundRect(sBrd, statePill, 3.f, 0, 0.8f);
      g.DrawText(IText(9.5f, sTxt, skmint::kFont, EAlign::Center, EVAlign::Middle),
                 pt.enabled ? "ACTIVE" : "MUTE", statePill);

      const IRECT fmxPill(topRow.R - 42.f, topRow.T + 1.f, topRow.R, topRow.B - 1.f);
      badge::DrawPill(g, fmxPill, badge::Kind::Fmx);

      const IRECT nameR(statePill.R + 8.f, topRow.T, fmxPill.L - 6.f, topRow.B);
      const std::string pName = pt.partName.empty() ? "(FM-X Part)" : pt.partName;
      g.DrawText(IText(12.5f, sel ? skmint::InkOn(skmint::kTheme) : skmint::kText, skmint::kFont,
                       EAlign::Near, EVAlign::Middle),
                 pName.c_str(), nameR);

      /* Line 2: Alg #1..88 · Ops: N/8 · Spec: ... · Key: C-2..G8 · Vel: 1..127 */
      const int algDisp = ((int) pt.alg < (int) FMX_NUM_ALGS) ? ((int) pt.alg + 1) : (int) pt.alg;
      const std::string specStr = montageui::FormatSpectralSummary(pt);
      const std::string keyLo = montageui::FormatMidiNote(pt.noteLow);
      const std::string keyHi = montageui::FormatMidiNote(pt.noteHigh);
      char meta[192];
      std::snprintf(meta, sizeof meta, "Alg #%d  ·  Ops: %u/8  ·  %s  ·  Key: %s..%s  ·  Vel: %u..%u",
                    algDisp, (unsigned) pt.activeOps, specStr.c_str(),
                    keyLo.c_str(), keyHi.c_str(),
                    (unsigned) pt.velLow, (unsigned) pt.velHigh);
      const IColor metaCol = sel ? skmint::InkOn(skmint::kTheme) : skmint::kMid;
      g.DrawText(IText(10.5f, metaCol, skmint::kFont, EAlign::Near, EVAlign::Middle),
                 meta, botRow);
    });

    if (n == 0)
    {
      g.DrawText(IText(11.5f, skmint::kMid, skmint::kFont, EAlign::Center, EVAlign::Middle),
                 perf ? "No FM-X parts in performance" : "Select a performance on the left",
                 mRightList.GetPadded(-8.f));
    }
  }

  void DrawActionBtn(IGraphics& g, const IRECT& r, const char* label, bool enabled, bool accent)
  {
    const IColor fill = !enabled ? skmint::kBg : (accent ? badge::kFmxFill : skmint::kWell);
    const IColor brd = !enabled ? skmint::kLine : (accent ? badge::kFmxBorder : skmint::kTheme);
    const IColor txt = !enabled
      ? IColor(110, skmint::kText.R, skmint::kText.G, skmint::kText.B)
      : (accent ? badge::kFmxText : skmint::kInk);
    g.FillRoundRect(fill, r, 4.f);
    g.DrawRoundRect(brd, r, 4.f, 0, 1.f);
    g.DrawText(IText(11.5f, txt, skmint::kFont, EAlign::Center, EVAlign::Middle), label, r);
  }

  void OnBodyDown(float x, float y) override
  {
    if (mOpenBtn.Contains(x, y))
    {
      PromptAndScanFile();
      return;
    }

    if (mLeftList.Contains(x, y))
    {
      const int idx = (int) ((y - mLeftList.T + mLeftScroll) / kPerfRowH);
      if (idx >= 0 && idx < (int) mScan.performances.size() &&
          mScan.performances[(size_t) idx].hasFmx)
      {
        mSelPerf = idx;
        mSelPart = 0;
        mRightScroll = 0.f;
        SetDirty(false);
      }
      return;
    }

    if (mRightList.Contains(x, y))
    {
      const auto* perf = SelectedPerf();
      if (perf)
      {
        const int idx = (int) ((y - mRightList.T + mRightScroll) / kPartRowH);
        if (idx >= 0 && idx < (int) perf->fmxParts.size())
        {
          mSelPart = idx;
          SetDirty(false);
        }
      }
      return;
    }

    for (int i = 0; i < 5; ++i)
    {
      if (mActBtn[i].Contains(x, y))
      {
        switch (i)
        {
          case 0: AuditionSelectedPart(); break;
          case 1: ImportSelectedPart(); break;
          case 2: ImportSelectedPerf(); break;
          case 3: ImportAllFmx(); break;
          case 4: CloseWin(); return;
          default: break;
        }
        SetDirty(false);
        return;
      }
    }
  }

  void OnBodyDblClick(float x, float y) override
  {
    if (mRightList.Contains(x, y))
    {
      const auto* perf = SelectedPerf();
      if (perf)
      {
        const int idx = (int) ((y - mRightList.T + mRightScroll) / kPartRowH);
        if (idx >= 0 && idx < (int) perf->fmxParts.size())
        {
          mSelPart = idx;
          AuditionSelectedPart();
          SetDirty(false);
        }
      }
    }
  }

  void OnBodyWheel(float x, float y, float d) override
  {
    if (mLeftList.Contains(x, y))
    {
      mLeftScroll = detail::ScrollFor(mLeftScroll, (float) mScan.performances.size() * kPerfRowH,
                                      mLeftList.H(), d);
      return;
    }
    if (mRightList.Contains(x, y))
    {
      const auto* perf = SelectedPerf();
      const int n = perf ? (int) perf->fmxParts.size() : 0;
      mRightScroll = detail::ScrollFor(mRightScroll, (float) n * kPartRowH, mRightList.H(), d);
    }
  }

  void PromptAndScanFile()
  {
    if (!GetUI())
      return;
    WDL_String fileName, path;
    GetUI()->PromptForFile(fileName, path, EFileAction::Open,
                           "pfm Y2L Y2U Y2A X7L X7U X7A X8L X8U X8A X7P X8P");
    if (path.GetLength() == 0)
      return;
    LoadScanFile(path.Get());
  }

  int FirstFmxPerfIndex() const
  {
    for (int i = 0; i < (int) mScan.performances.size(); ++i)
      if (mScan.performances[(size_t) i].hasFmx)
        return i;
    return -1;
  }

  const skmontage::FmxPerfEntry* SelectedPerf() const
  {
    if (mSelPerf < 0 || mSelPerf >= (int) mScan.performances.size())
      return nullptr;
    const auto& perf = mScan.performances[(size_t) mSelPerf];
    return perf.hasFmx ? &perf : nullptr;
  }

  const skmontage::FmxPartEntry* SelectedPart() const
  {
    const auto* perf = SelectedPerf();
    if (!perf || mSelPart < 0 || mSelPart >= (int) perf->fmxParts.size())
      return nullptr;
    return &perf->fmxParts[(size_t) mSelPart];
  }

  void ClampSelection()
  {
    if (mScan.performances.empty())
    {
      mSelPerf = -1;
      mSelPart = 0;
      return;
    }
    if (mSelPerf < 0 || mSelPerf >= (int) mScan.performances.size() ||
        !mScan.performances[(size_t) mSelPerf].hasFmx)
    {
      mSelPerf = FirstFmxPerfIndex();
    }
    if (mSelPerf < 0)
    {
      mSelPart = 0;
      return;
    }
    const auto& parts = mScan.performances[(size_t) mSelPerf].fmxParts;
    if (parts.empty())
      mSelPart = 0;
    else
      mSelPart = std::clamp(mSelPart, 0, (int) parts.size() - 1);
  }

  void AuditionSelectedPart()
  {
    const auto* perf = SelectedPerf();
    const auto* part = SelectedPart();
    if (!perf || !part)
      return;
    const int rc = sk_host_fmx_set_patch(&part->patch, sizeof(part->patch));
    if (rc != 0)
    {
      const int algDisp = ((int) part->alg < (int) FMX_NUM_ALGS) ? ((int) part->alg + 1) : (int) part->alg;
      char note[160];
      std::snprintf(note, sizeof note, "Auditioning: %s (Part #%d, Alg #%d, %u/8 ops)",
                    part->partName.empty() ? perf->perfName.c_str() : part->partName.c_str(),
                    part->partIndex, algDisp, (unsigned) part->activeOps);
      mActionNote = note;
      if (mOnAuditioned)
        mOnAuditioned();
    }
    else
    {
      mActionNote = "Failed to load FM-X part into synth";
    }
  }

  void ImportSelectedPart()
  {
    if (!mBay)
      return;
    const auto* perf = SelectedPerf();
    const auto* part = SelectedPart();
    if (!perf || !part)
      return;
    const bool multi = perf->fmxParts.size() > 1;
    const std::string disp = montageui::FormatPartImportName(*perf, *part, multi);
    if (mBay->AddFmxPart(disp, part->patch, perf->perfName) >= 0)
    {
      mActionNote = "Imported FM-X part: " + disp;
      if (mOnImported)
        mOnImported();
    }
  }

  void ImportSelectedPerf()
  {
    if (!mBay)
      return;
    const auto* perf = SelectedPerf();
    if (!perf || perf->fmxParts.empty())
      return;
    const bool multi = perf->fmxParts.size() > 1;
    int added = 0;
    for (const auto& pt : perf->fmxParts)
    {
      const std::string disp = montageui::FormatPartImportName(*perf, pt, multi);
      if (mBay->AddFmxPart(disp, pt.patch, perf->perfName) >= 0)
        ++added;
    }
    if (added > 0)
    {
      char note[160];
      std::snprintf(note, sizeof note, "Imported %d FM-X %s from '%s'",
                    added, added == 1 ? "part" : "parts",
                    perf->perfName.empty() ? "Performance" : perf->perfName.c_str());
      mActionNote = note;
      if (mOnImported)
        mOnImported();
    }
  }

  void ImportAllFmx()
  {
    if (!mBay || !mScan.ok)
      return;
    int added = 0;
    for (const auto& perf : mScan.performances)
    {
      if (!perf.hasFmx)
        continue;
      const bool multi = perf.fmxParts.size() > 1;
      for (const auto& pt : perf.fmxParts)
      {
        const std::string disp = montageui::FormatPartImportName(perf, pt, multi);
        if (mBay->AddFmxPart(disp, pt.patch, perf.perfName) >= 0)
          ++added;
      }
    }
    if (added > 0)
    {
      char note[160];
      std::snprintf(note, sizeof note, "Imported all %d FM-X %s into Import Bay",
                    added, added == 1 ? "part" : "parts");
      mActionNote = note;
      if (mOnImported)
        mOnImported();
    }
  }

private:
  ImportBay* mBay = nullptr;
  AuditionFn mOnAuditioned;
  ImportedFn mOnImported;

  skmontage::ScanResult mScan {};
  std::string mFilePath;
  std::string mActionNote;
  int mSelPerf = 0;
  int mSelPart = 0;
  float mLeftScroll = 0.f;
  float mRightScroll = 0.f;

  IRECT mToolbar, mOpenBtn, mStatusRect;
  IRECT mLeftPane, mLeftHdr, mLeftList;
  IRECT mRightPane, mRightHdr, mRightList;
  IRECT mFeedbackRect, mBtnRow;
  IRECT mActBtn[5];
};

} // namespace skoverlay
