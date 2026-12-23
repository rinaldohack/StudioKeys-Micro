/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
// Verification suite for:
//   1. MontageFmxImportWindow geometry/layout (zero overlaps, inside bounds)
//   2. PatchBayWindow geometry/layout (top FM filter pill, 3 columns, FM/FM-X row pills, 4-button bar)
//   3. PatchBayWindow FM vs FM-X badge classification, filtering & DX7/FM-X exportability rules
//      across ALL THREE columns (PRESETS, USER, IMPORTS)
//   4. Montage importer multi-part disambiguation ([P1]/[P2]) and status formatting
//
// Build/run on Windows (VS 2022):
//   cl /std:c++17 /EHsc plugin\StudioKEYS\tools\check_browser_fmx_test.cpp && check_browser_fmx_test.exe

#include "../../../firmware/src/fmx_types.h"
#include "../MontageFmxReader.h"
#include "../FmxToDx7Converter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

/* Exact mirror of iPlug2 IRECT helpers used by SkWindow, PatchBayWindow, and MontageFmxImportWindow. */
struct R
{
  float L = 0.f, T = 0.f, Rr = 0.f, B = 0.f;
  float W() const { return Rr - L; }
  float H() const { return B - T; }
  float MW() const { return 0.5f * (L + Rr); }
  float MH() const { return 0.5f * (T + B); }
  R GetPadded(float p) const { return {L - p, T - p, Rr + p, B + p}; }
  R GetFromTop(float a) const { return {L, T, Rr, T + a}; }
  R GetFromBottom(float a) const { return {L, B - a, Rr, B}; }
  R GetFromLeft(float a) const { return {L, T, L + a, B}; }
  R GetFromRight(float a) const { return {Rr - a, T, Rr, B}; }
  R GetFromTRHC(float w, float h) const { return {Rr - w, T, Rr, T + h}; }
  R GetReducedFromTop(float a) const { return {L, T + a, Rr, B}; }
  R GetReducedFromBottom(float a) const { return {L, T, Rr, B - a}; }
  R GetReducedFromLeft(float a) const { return {L + a, T, Rr, B}; }
  R GetReducedFromRight(float a) const { return {L, T, Rr - a, B}; }
  R GetCentredInside(float w, float h) const
  {
    const float cx = MW(), cy = MH();
    return {cx - 0.5f * w, cy - 0.5f * h, cx + 0.5f * w, cy + 0.5f * h};
  }
};

struct NamedRect
{
  std::string name;
  R rect;
};

static int gFails = 0;

static void Expect(bool cond, const char* what, const std::string& detail = {})
{
  if (cond)
    return;
  std::printf("  FAIL: %s%s%s\n", what, detail.empty() ? "" : " — ", detail.c_str());
  ++gFails;
}

static bool Overlaps(const R& a, const R& b)
{
  const float iw = std::min(a.Rr, b.Rr) - std::max(a.L, b.L);
  const float ih = std::min(a.B, b.B) - std::max(a.T, b.T);
  return iw > 0.5f && ih > 0.5f;
}

static bool Inside(const R& child, const R& parent)
{
  return child.L >= parent.L - 0.5f && child.T >= parent.T - 0.5f &&
         child.Rr <= parent.Rr + 0.5f && child.B <= parent.B + 0.5f;
}

static void CheckDisjointInside(const char* ctx, const R& bounds, const std::vector<NamedRect>& items)
{
  for (size_t i = 0; i < items.size(); ++i)
  {
    const auto& a = items[i];
    if (a.rect.W() <= 1.f || a.rect.H() <= 1.f)
    {
      char msg[160];
      std::snprintf(msg, sizeof msg, "%s: %s degenerate (%.1fx%.1f)", ctx, a.name.c_str(), a.rect.W(), a.rect.H());
      Expect(false, msg);
    }
    if (!Inside(a.rect, bounds))
    {
      char msg[200];
      std::snprintf(msg, sizeof msg, "%s: %s [%.1f,%.1f %.1f,%.1f] escapes [%.1f,%.1f %.1f,%.1f]",
                    ctx, a.name.c_str(), a.rect.L, a.rect.T, a.rect.Rr, a.rect.B,
                    bounds.L, bounds.T, bounds.Rr, bounds.B);
      Expect(false, msg);
    }
    for (size_t j = i + 1; j < items.size(); ++j)
    {
      const auto& b = items[j];
      if (Overlaps(a.rect, b.rect))
      {
        char msg[200];
        std::snprintf(msg, sizeof msg, "%s: %s overlaps %s", ctx, a.name.c_str(), b.name.c_str());
        Expect(false, msg);
      }
    }
  }
}

/* --------------------------------------------------------------------------
 * 1. MontageFmxImportWindow geometry verification
 * -------------------------------------------------------------------------- */
static void VerifyMontageWindowLayout(float plugW, float plugH)
{
  char ctx[64];
  std::snprintf(ctx, sizeof ctx, "MontageWin@%.0fx%.0f", plugW, plugH);

  const R mRECT {0.f, 0.f, plugW, plugH};
  const float winW = std::min(920.f, mRECT.W() - 60.f);
  const float winH = std::min(600.f, mRECT.H() - 60.f);
  const R mWin = mRECT.GetCentredInside(winW, winH);
  const R inOuter = mWin.GetPadded(-16.f);
  const R mTitleRect = inOuter.GetFromTop(30.f).GetReducedFromRight(90.f);
  const R mClose = inOuter.GetFromTRHC(80.f, 26.f);
  const R mIn = inOuter.GetReducedFromTop(38.f);

  CheckDisjointInside(ctx, mWin, {{"title", mTitleRect}, {"close", mClose}, {"body", mIn}});

  /* Exact mirror of MontageFmxImportWindow::OnLayout(mIn) */
  constexpr float kToolbarH = 30.f;
  constexpr float kFeedbackH = 18.f;
  constexpr float kBtnRowH = 34.f;
  constexpr float kPaneHdrH = 20.f;
  constexpr float kPaneGap = 8.f;
  constexpr float kPerfRowH = 26.f;
  constexpr float kPartRowH = 44.f;

  const R mToolbar = mIn.GetFromTop(kToolbarH);
  const float openW = std::min(176.f, mToolbar.W() * 0.26f);
  const R mOpenBtn = mToolbar.GetFromLeft(openW);
  const R mStatusRect {mOpenBtn.Rr + 8.f, mToolbar.T, mToolbar.Rr, mToolbar.B};

  const R mBtnRow = mIn.GetFromBottom(kBtnRowH);
  const R mFeedbackRect {mIn.L, mBtnRow.T - 4.f - kFeedbackH, mIn.Rr, mBtnRow.T - 4.f};

  const R panes {mIn.L, mToolbar.B + 8.f, mIn.Rr, mFeedbackRect.T - 6.f};
  const float leftW = std::floor((panes.W() - kPaneGap) * 0.40f);
  const R mLeftPane {panes.L, panes.T, panes.L + leftW, panes.B};
  const R mRightPane {mLeftPane.Rr + kPaneGap, panes.T, panes.Rr, panes.B};

  const R mLeftHdr = mLeftPane.GetFromTop(kPaneHdrH);
  const R mLeftList = mLeftPane.GetReducedFromTop(kPaneHdrH + 2.f);
  const R mRightHdr = mRightPane.GetFromTop(kPaneHdrH);
  const R mRightList = mRightPane.GetReducedFromTop(kPaneHdrH + 2.f);

  std::vector<NamedRect> topLevel = {
    {"openBtn", mOpenBtn},
    {"statusRect", mStatusRect},
    {"leftHdr", mLeftHdr},
    {"leftList", mLeftList},
    {"rightHdr", mRightHdr},
    {"rightList", mRightList},
    {"feedbackLeft", mFeedbackRect.GetFromLeft(mFeedbackRect.W() * 0.45f)},
    {"feedbackRight", mFeedbackRect.GetFromRight(mFeedbackRect.W() * 0.55f)},
  };

  const float gap = 6.f;
  const float bw = (mBtnRow.W() - gap * 4.f) / 5.f;
  static const char* kActNames[5] = {"btnAudition", "btnImportPart", "btnImportPerf", "btnImportAll", "btnClose"};
  for (int i = 0; i < 5; ++i)
  {
    const float l = mBtnRow.L + (bw + gap) * (float) i;
    const R br {l, mBtnRow.T, l + bw, mBtnRow.B};
    Expect(br.W() >= 100.f, "Montage action button wide enough for label", kActNames[i]);
    topLevel.push_back({kActNames[i], br});
  }

  CheckDisjointInside(ctx, mIn, topLevel);
  Expect(mLeftList.H() >= kPerfRowH * 6.f, "Left perf list shows >= 6 rows", ctx);
  Expect(mRightList.H() >= kPartRowH * 4.f, "Right part list shows >= 4 rows", ctx);

  /* Check per-row internal geometry of a Perf row (both FM-X clickable and non-FM-X greyed) */
  {
    const R row {mLeftList.L, mLeftList.T, mLeftList.Rr, mLeftList.T + kPerfRowH};
    const R inner = row.GetPadded(-4.f);
    const R idxR = inner.GetFromLeft(30.f);
    const float pillH = 16.f;
    const float py = inner.MH() - pillH * 0.5f;
    /* Clickable FM-X perf row (54px badge) */
    {
      const R badgeR {inner.Rr - 54.f, py, inner.Rr, py + pillH};
      const R nameR {idxR.Rr + 2.f, inner.T, badgeR.L - 6.f, inner.B};
      CheckDisjointInside("PerfRowFmx", row, {{"idx", idxR}, {"name", nameR}, {"badge", badgeR}});
      Expect(nameR.W() >= 100.f, "FM-X perf name column readable", ctx);
    }
    /* Greyed-out non-FM-X perf row (72px badge for 'AWM2 + AN-X') */
    {
      const R badgeR {inner.Rr - 72.f, py, inner.Rr, py + pillH};
      const R nameR {idxR.Rr + 2.f, inner.T, badgeR.L - 6.f, inner.B};
      CheckDisjointInside("PerfRowNonFmx", row, {{"idx", idxR}, {"name", nameR}, {"badge", badgeR}});
      Expect(nameR.W() >= 90.f, "Non-FM-X perf name column readable", ctx);
    }
  }

  /* Check per-row internal geometry of a Part row */
  {
    const R row {mRightList.L, mRightList.T, mRightList.Rr, mRightList.T + kPartRowH};
    const R inner = row.GetPadded(-4.f);
    const R topRow = inner.GetFromTop(18.f);
    const R botRow = inner.GetFromBottom(16.f);
    const R partPill = topRow.GetFromLeft(56.f);
    const R statePill {partPill.Rr + 5.f, topRow.T + 1.f, partPill.Rr + 49.f, topRow.B - 1.f};
    const R fmxPill {topRow.Rr - 42.f, topRow.T + 1.f, topRow.Rr, topRow.B - 1.f};
    const R nameR {statePill.Rr + 8.f, topRow.T, fmxPill.L - 6.f, topRow.B};
    CheckDisjointInside("PartRow", row, {
      {"partPill", partPill},
      {"statePill", statePill},
      {"partName", nameR},
      {"fmxPill", fmxPill},
      {"metaBotRow", botRow},
    });
    Expect(nameR.W() >= 120.f, "Part name column readable", ctx);
    Expect(botRow.W() >= 340.f, "Part telemetry line readable", ctx);
  }
}

/* --------------------------------------------------------------------------
 * 2. PatchBayWindow geometry verification
 * -------------------------------------------------------------------------- */
static void VerifyPatchBayLayout(float plugW, float plugH)
{
  char ctx[64];
  std::snprintf(ctx, sizeof ctx, "PatchBay@%.0fx%.0f", plugW, plugH);

  const R mRECT {0.f, 0.f, plugW, plugH};
  const float winW = std::min(900.f, mRECT.W() - 60.f);
  const float winH = std::min(600.f, mRECT.H() - 60.f);
  const R mWin = mRECT.GetCentredInside(winW, winH);
  const R inOuter = mWin.GetPadded(-16.f);
  const R mIn = inOuter.GetReducedFromTop(38.f);

  constexpr float kHeaderH = 18.f;
  constexpr float kColGap = 6.f;
  constexpr float kRowH = 22.f;

  const R mTop = mIn.GetFromTop(20.f);
  const R mFavBtn = mTop.GetFromLeft(138.f).GetPadded(-1.f);
  const R fmPill {mFavBtn.Rr + 8.f, mTop.T + 1.f, mFavBtn.Rr + 152.f, mTop.B - 1.f};
  const R hintR {fmPill.Rr + 10.f, mTop.T, mTop.Rr, mTop.B};

  const R mBtnRow = mIn.GetFromBottom(34.f);
  const R cols = mIn.GetReducedFromTop(24.f).GetReducedFromBottom(40.f);
  const float cw = (cols.W() - 2.f * kColGap) / 3.f;

  std::vector<NamedRect> items = {
    {"favBtn", mFavBtn},
    {"hint", hintR},
  };
  for (int s = 0; s < 3; ++s)
  {
    const float sw = fmPill.W() / 3.f;
    R seg {fmPill.L + sw * (float) s, fmPill.T, fmPill.L + sw * (float) (s + 1), fmPill.B};
    items.push_back({"fmSeg" + std::to_string(s), seg.GetPadded(-0.6f)});
  }

  for (int c = 0; c < 3; ++c)
  {
    const float l = cols.L + (cw + kColGap) * (float) c;
    const R col {l, cols.T, l + cw, cols.B};
    const R hdr = col.GetFromTop(kHeaderH);
    const R list = col.GetReducedFromTop(kHeaderH + 2.f);
    items.push_back({"colHdr" + std::to_string(c), hdr});
    items.push_back({"colList" + std::to_string(c), list});

    /* Check FM and FM-X badge pill row geometry inside every column */
    for (int fmxMode = 0; fmxMode < 2; ++fmxMode)
    {
      const R row {list.L, list.T, list.Rr, list.T + kRowH};
      const R inner = row.GetPadded(-3.f);
      const R tagR = inner.GetFromLeft(50.f);
      const float pillW = fmxMode ? 42.f : 30.f;
      const float pillH = 15.f;
      const float py = inner.MH() - pillH * 0.5f;
      const R pillR {inner.Rr - pillW, py, inner.Rr, py + pillH};
      const R favR {pillR.L - 12.f, inner.T, pillR.L - 2.f, inner.B};
      const float rightReserved = pillW + 4.f + 12.f;
      const R nameR {tagR.Rr + 2.f, inner.T, inner.Rr - rightReserved, inner.B};
      CheckDisjointInside(fmxMode ? "BayRowFmx" : "BayRowFm", row, {
        {"tag", tagR}, {"name", nameR}, {"fav", favR}, {"pill", pillR}
      });
      Expect(nameR.W() >= 90.f, "Browser row patch name readable", ctx);
    }
  }

  /* 4-button toolbar */
  const float bw = mBtnRow.W() / 4.f;
  for (int i = 0; i < 4; ++i)
  {
    const R p = R{mBtnRow.L + bw * (float) i, mBtnRow.T, mBtnRow.L + bw * (float) (i + 1), mBtnRow.B}.GetPadded(-2.f);
    Expect(p.W() >= 140.f, "PatchBay toolbar button wide enough", ctx);
    items.push_back({"btn" + std::to_string(i), p});
  }

  CheckDisjointInside(ctx, mIn, items);
}

/* --------------------------------------------------------------------------
 * 2b. FmxToDx7ConvertWindow geometry verification
 * -------------------------------------------------------------------------- */
static void VerifyFmxConvertWindowLayout(float plugW, float plugH)
{
  char ctx[64];
  std::snprintf(ctx, sizeof ctx, "FmxConvert@%.0fx%.0f", plugW, plugH);

  const R mRECT {0.f, 0.f, plugW, plugH};
  const float winW = std::min(920.f, mRECT.W() - 60.f);
  const float winH = std::min(620.f, mRECT.H() - 60.f);
  const R mWin = mRECT.GetCentredInside(winW, winH);
  const R inOuter = mWin.GetPadded(-16.f);
  const R mTitleRect = inOuter.GetFromTop(30.f).GetReducedFromRight(90.f);
  const R mClose = inOuter.GetFromTRHC(80.f, 26.f);
  const R mIn = inOuter.GetReducedFromTop(38.f);

  CheckDisjointInside(ctx, mWin, {{"title", mTitleRect}, {"close", mClose}, {"body", mIn}});

  constexpr float kInfoH = 26.f;
  constexpr float kFeedbackH = 16.f;
  constexpr float kBtnRowH = 32.f;
  constexpr float kHdrH = 18.f;
  constexpr float kGap = 8.f;
  constexpr float kSugRowH = 22.f;

  const R mInfoBar = mIn.GetFromTop(kInfoH);
  const R mFidelityPill = mInfoBar.GetFromRight(124.f);
  const R mSrcNameRect {mInfoBar.L, mInfoBar.T, mFidelityPill.L - 8.f, mInfoBar.B};

  const R mBtnRow = mIn.GetFromBottom(kBtnRowH);
  const R mFeedbackRect {mIn.L, mBtnRow.T - 4.f - kFeedbackH, mIn.Rr, mBtnRow.T - 4.f};

  const R midTotal {mIn.L, mInfoBar.B + 6.f, mIn.Rr, mFeedbackRect.T - 6.f};
  const float topH = std::clamp(std::floor(midTotal.H() * 0.58f), 196.f, 256.f);
  const R topArea = midTotal.GetFromTop(topH);

  const float opsW = std::floor((topArea.W() - kGap) * 0.55f);
  const R mOpsBox {topArea.L, topArea.T, topArea.L + opsW, topArea.B};
  const R mAlgBox {mOpsBox.Rr + kGap, topArea.T, topArea.Rr, topArea.B};

  const R mOpsHdr = mOpsBox.GetFromTop(kHdrH);
  const R opsGrid = mOpsBox.GetReducedFromTop(kHdrH + 4.f);
  const float tileGap = 4.f;
  const float tw = (opsGrid.W() - tileGap * 3.f) / 4.f;
  const float th = (opsGrid.H() - tileGap) / 2.f;

  const R mAlgHdr = mAlgBox.GetFromTop(kHdrH);
  const R algBody = mAlgBox.GetReducedFromTop(kHdrH + 4.f);
  const float algHalfH = std::floor((algBody.H() - 6.f) * 0.52f);
  const R algCardsArea = algBody.GetFromTop(algHalfH);
  const R optArea = algBody.GetReducedFromTop(algHalfH + 6.f);

  const R mSugBox {midTotal.L, topArea.B + kGap, midTotal.Rr, midTotal.B};
  const R mSugHdr = mSugBox.GetFromTop(kHdrH);
  const R mSugList = mSugBox.GetReducedFromTop(kHdrH + 2.f);

  std::vector<NamedRect> items = {
    {"srcName", mSrcNameRect},
    {"fidelityPill", mFidelityPill},
    {"opsHdr", mOpsHdr},
    {"algHdr", mAlgHdr},
    {"sugHdr", mSugHdr},
    {"sugList", mSugList},
    {"feedback", mFeedbackRect},
  };

  for (int i = 0; i < 8; ++i)
  {
    const int row = i / 4, col = i % 4;
    const float l = opsGrid.L + (tw + tileGap) * (float) col;
    const float t = opsGrid.T + (th + tileGap) * (float) row;
    const R tile {l, t, l + tw, t + th};
    Expect(tile.W() >= 90.f && tile.H() >= 70.f, "OP tile readable", ctx);
    items.push_back({"opTile" + std::to_string(i), tile});

    /* Check 4 stacked sub-rows inside the OP tile */
    const R in = tile.GetPadded(-4.f);
    const float rh = in.H() * 0.25f;
    const R r0 {in.L, in.T, in.Rr, in.T + rh};
    const R r1 {in.L, in.T + rh, in.Rr, in.T + rh * 2.f};
    const R r2 {in.L, in.T + rh * 2.f, in.Rr, in.T + rh * 3.f};
    const R r3 {in.L, in.T + rh * 3.f, in.Rr, in.B};
    CheckDisjointInside("OpTileInner", tile, {
      {"opLbl", r0.GetFromLeft(34.f)},
      {"dropTag", r0.GetFromRight(38.f).GetPadded(-0.5f)},
      {"role", r1},
      {"reason", r2},
      {"dx7Map", r3},
    });
  }

  const float cGap = 4.f;
  const float cw = (algCardsArea.W() - cGap) / 2.f;
  const float ch = (algCardsArea.H() - cGap) / 2.f;
  for (int i = 0; i < 4; ++i)
  {
    const int row = i / 2, col = i % 2;
    const float l = algCardsArea.L + (cw + cGap) * (float) col;
    const float t = algCardsArea.T + (ch + cGap) * (float) row;
    const R card {l, t, l + cw, t + ch};
    Expect(card.W() >= 120.f && card.H() >= 32.f, "DX7 alg card readable", ctx);
    items.push_back({"algCard" + std::to_string(i), card});
  }

  const float ow = (optArea.W() - cGap) / 2.f;
  const float oh = (optArea.H() - cGap) / 2.f;
  for (int i = 0; i < 4; ++i)
  {
    const int row = i / 2, col = i % 2;
    const float l = optArea.L + (ow + cGap) * (float) col;
    const float t = optArea.T + (oh + cGap) * (float) row;
    const R chk {l, t, l + ow, t + oh};
    Expect(chk.W() >= 120.f && chk.H() >= 28.f, "Option checkbox readable", ctx);
    items.push_back({"optChk" + std::to_string(i), chk});
  }

  const float bGap = 5.f;
  const float bw = (mBtnRow.W() - bGap * 5.f) / 6.f;
  for (int i = 0; i < 6; ++i)
  {
    const float l = mBtnRow.L + (bw + bGap) * (float) i;
    const R br {l, mBtnRow.T, l + bw, mBtnRow.B};
    Expect(br.W() >= 110.f, "Convert action button wide enough", ctx);
    items.push_back({"actBtn" + std::to_string(i), br});
  }

  CheckDisjointInside(ctx, mIn, items);
  Expect(mSugList.H() >= kSugRowH * 4.f, "Suggestions list shows >= 4 rows", ctx);

  /* Suggestion row internal geometry */
  {
    const R row {mSugList.L, mSugList.T, mSugList.Rr, mSugList.T + kSugRowH};
    const R in = row.GetPadded(-3.f);
    const float pillH = 15.f, py = in.MH() - pillH * 0.5f;
    const R sevR {in.L, py, in.L + 46.f, py + pillH};
    const R catR {sevR.Rr + 6.f, in.T, sevR.Rr + 82.f, in.B};
    const R msgR {catR.Rr + 6.f, in.T, in.Rr, in.B};
    CheckDisjointInside("SugRow", row, {{"sev", sevR}, {"cat", catR}, {"msg", msgR}});
    Expect(msgR.W() >= 400.f, "Suggestion message wide enough", ctx);
  }
}

/* --------------------------------------------------------------------------
 * 3. Badge classification, filter & DX7/FM-X exportability rules across
 *    PRESETS, USER, and IMPORTS
 * -------------------------------------------------------------------------- */
enum class FmFilter { All = 0, Fm = 1, Fmx = 2 };
enum class Kind { Other = 0, Fm = 1, Fmx = 2 };

static Kind Classify(const char* label)
{
  if (!label || !label[0]) return Kind::Other;
  if (std::strcmp(label, "FM-X") == 0) return Kind::Fmx;
  if (std::strcmp(label, "FM") == 0 || std::strcmp(label, "FM6") == 0) return Kind::Fm;
  return Kind::Other;
}

static bool MatchesFilter(FmFilter f, Kind k)
{
  if (f == FmFilter::All) return true;
  if (f == FmFilter::Fm) return k == Kind::Fm;
  return k == Kind::Fmx;
}

struct MockCtxDecision
{
  bool dx7Enabled = false;
  std::string dx7Label;
  bool fmxEnabled = false;
};

static MockCtxDecision DecideExportMenu(bool rowValid, Kind k)
{
  MockCtxDecision d;
  const bool isFm = rowValid && (k == Kind::Fm);
  const bool isFmx = rowValid && (k == Kind::Fmx);
  d.dx7Enabled = isFm;
  d.dx7Label = isFmx ? "DX7 Export N/A (FM-X)" : "Export DX7 (.syx)";
  d.fmxEnabled = isFmx;
  return d;
}

static void VerifyBadgeAndExportMatrix()
{
  /* Classification checks */
  Expect(Classify("FM") == Kind::Fm, "Classify('FM') == Fm");
  Expect(Classify("FM6") == Kind::Fm, "Classify('FM6') == Fm");
  Expect(Classify("FM-X") == Kind::Fmx, "Classify('FM-X') == Fmx");
  Expect(Classify("ANALOG") == Kind::Other, "Classify('ANALOG') == Other");
  Expect(Classify("WTABLE") == Kind::Other, "Classify('WTABLE') == Other");
  Expect(Classify("") == Kind::Other, "Classify('') == Other");
  Expect(Classify(nullptr) == Kind::Other, "Classify(nullptr) == Other");

  /* Simulated 3-column browser population */
  struct Row { const char* col; const char* name; const char* badge; bool used; };
  const Row rows[] = {
    {"PRESETS", "FM6 INIT",        "FM",     true},
    {"PRESETS", "E.PIANO 1",       "FM",     true},
    {"PRESETS", "FM-X Bright Pad", "FM-X",   true},
    {"PRESETS", "ANALOG Saw",      "ANALOG", true},
    {"USER",    "U01 DX7 Rhodes",  "FM",     true},
    {"USER",    "U02 Montage EP",  "FM-X",   true},
    {"USER",    "U03 Acid Bass",   "ANALOG", true},
    {"USER",    "U04 empty",       "",       false},
    {"IMPORTS", "I-FM01 Brass 1",  "FM",     true},
    {"IMPORTS", "I-FX01 Warm [P1]","FM-X",   true},
    {"IMPORTS", "I-V01 Virus Pad", "ANALOG", true},
  };

  int fmCount = 0, fmxCount = 0, otherCount = 0;
  for (const auto& r : rows)
  {
    const Kind k = r.used ? Classify(r.badge) : Kind::Other;
    const MockCtxDecision ctx = DecideExportMenu(r.used, k);

    if (k == Kind::Fm)
    {
      ++fmCount;
      Expect(ctx.dx7Enabled, "Every FM row enables DX7 .syx export", std::string(r.col) + ":" + r.name);
      Expect(ctx.dx7Label == "Export DX7 (.syx)", "FM DX7 menu label");
      Expect(!ctx.fmxEnabled, "FM row does not enable FM-X export");
      Expect(MatchesFilter(FmFilter::All, k), "FM matches ALL");
      Expect(MatchesFilter(FmFilter::Fm, k), "FM matches FM");
      Expect(!MatchesFilter(FmFilter::Fmx, k), "FM excluded from FM-X filter");
    }
    else if (k == Kind::Fmx)
    {
      ++fmxCount;
      Expect(!ctx.dx7Enabled, "Every FM-X row blocks DX7 .syx export", std::string(r.col) + ":" + r.name);
      Expect(ctx.dx7Label == "DX7 Export N/A (FM-X)", "FM-X shows disabled DX7 label");
      Expect(ctx.fmxEnabled, "Every FM-X row enables FM-X .fmx export", std::string(r.col) + ":" + r.name);
      Expect(MatchesFilter(FmFilter::All, k), "FM-X matches ALL");
      Expect(!MatchesFilter(FmFilter::Fm, k), "FM-X excluded from FM filter");
      Expect(MatchesFilter(FmFilter::Fmx, k), "FM-X matches FM-X");
    }
    else
    {
      ++otherCount;
      Expect(!ctx.dx7Enabled, "Non-FM row disables DX7 export", std::string(r.col) + ":" + r.name);
      Expect(!ctx.fmxEnabled, "Non-FM row disables FM-X export", std::string(r.col) + ":" + r.name);
      Expect(MatchesFilter(FmFilter::All, k), "Non-FM matches ALL");
      Expect(!MatchesFilter(FmFilter::Fm, k), "Non-FM excluded from FM filter");
      Expect(!MatchesFilter(FmFilter::Fmx, k), "Non-FM excluded from FM-X filter");
    }
  }
  Expect(fmCount == 4, "Tested FM rows across PRESETS, USER, IMPORTS");
  Expect(fmxCount == 3, "Tested FM-X rows across PRESETS, USER, IMPORTS");
  Expect(otherCount == 4, "Tested non-FM & empty rows across all columns");
}

/* --------------------------------------------------------------------------
 * 4. Montage multi-part disambiguation & metadata formatting
 * -------------------------------------------------------------------------- */
static std::string FormatPartImportName(const skmontage::FmxPerfEntry& perf,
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

static void VerifyMontageHelpers()
{
  skmontage::FmxPerfEntry singlePerf;
  singlePerf.perfName = "Solo Rhodes";
  skmontage::FmxPartEntry p1;
  p1.partIndex = 1;
  p1.partName = "FM-X Rhodes";
  p1.alg = 13; /* displays as Alg #14 */
  p1.activeOps = 6;
  p1.nonSineMask = 0x05;
  p1.patch.op[0].spectral_form = FMX_SPEC_ALL1;
  p1.patch.op[2].spectral_form = FMX_SPEC_RES1;
  singlePerf.fmxParts.push_back(p1);

  Expect(FormatPartImportName(singlePerf, p1, singlePerf.fmxParts.size() > 1) == "FM-X Rhodes",
         "Single FM-X part keeps clean name without [Pn]");

  skmontage::FmxPerfEntry multiPerf;
  multiPerf.perfName = "Layered Brass";
  skmontage::FmxPartEntry mp1 = p1;
  mp1.partIndex = 1;
  mp1.partName = "FM Brass";
  skmontage::FmxPartEntry mp2 = p1;
  mp2.partIndex = 2;
  mp2.partName = "FM Brass";
  multiPerf.fmxParts = {mp1, mp2};

  const bool multi = multiPerf.fmxParts.size() > 1;
  Expect(FormatPartImportName(multiPerf, mp1, multi) == "FM Brass [P1]",
         "Multi-part disambiguates part 1 with [P1]");
  Expect(FormatPartImportName(multiPerf, mp2, multi) == "FM Brass [P2]",
         "Multi-part disambiguates part 2 with [P2]");

  /* Verify real MontageFmxReader::ScanBuffer rejects empty/junk cleanly */
  const uint8_t junk[16] = {1, 2, 3, 4};
  const skmontage::ScanResult res = skmontage::ScanBuffer(junk, sizeof junk, "junk.pfm");
  Expect(!res.ok, "ScanBuffer rejects invalid buffer cleanly");
  Expect(res.performances.empty(), "Invalid scan yields 0 performances");

  /* Verify unified librarian Montage file detection */
  Expect(skmontage::IsMontageFilePath("bank.pfm"), "IsMontageFilePath(.pfm)");
  Expect(skmontage::IsMontageFilePath("Library.Y2L"), "IsMontageFilePath(.Y2L)");
  Expect(skmontage::IsMontageFilePath("Backup.X7U"), "IsMontageFilePath(.X7U)");
  Expect(skmontage::IsMontageFilePath("Single.X8P"), "IsMontageFilePath(.X8P)");
  Expect(!skmontage::IsMontageFilePath("dx7.syx"), "IsMontageFilePath ignores .syx");
  Expect(!skmontage::IsMontageFilePath("prog.skp"), "IsMontageFilePath ignores .skp");

  /* Verify MontageFmxImportWindow greyed-out non-FM-X performance click gating */
  skmontage::ScanResult mixed;
  mixed.ok = true;
  skmontage::FmxPerfEntry awmPerf;
  awmPerf.perfName = "CFX Concert Grand";
  awmPerf.hasFmx = false;
  awmPerf.engineMask = 0x01;
  awmPerf.nonFmxSummary = "AWM2";

  skmontage::FmxPerfEntry anxPerf;
  anxPerf.perfName = "AN-X Poly Synth";
  anxPerf.hasFmx = false;
  anxPerf.engineMask = 0x08;
  anxPerf.nonFmxSummary = "AN-X";

  skmontage::FmxPerfEntry fmxPerf = multiPerf;
  fmxPerf.hasFmx = true;
  fmxPerf.engineMask = 0x04;

  mixed.performances = {awmPerf, fmxPerf, anxPerf};
  mixed.totalPerformances = 3;
  mixed.skippedNonFmxPerformances = 2;
  mixed.totalFmxParts = 2;

  /* Initial selection must skip greyed-out index 0 and land on clickable index 1 */
  int selPerf = -1;
  for (int i = 0; i < (int) mixed.performances.size(); ++i)
    if (mixed.performances[(size_t) i].hasFmx) { selPerf = i; break; }
  Expect(selPerf == 1, "Initial selection jumps to first clickable FM-X performance");

  /* Simulate clicking greyed-out perf 0 and perf 2: must be ignored */
  auto tryClickPerf = [&](int idx) {
    if (idx >= 0 && idx < (int) mixed.performances.size() &&
        mixed.performances[(size_t) idx].hasFmx)
      selPerf = idx;
  };
  tryClickPerf(0);
  Expect(selPerf == 1, "Click on greyed-out AWM2 performance is ignored");
  tryClickPerf(2);
  Expect(selPerf == 1, "Click on greyed-out AN-X performance is ignored");

  /* Verify FM-X -> DX7 conversion advisor live integration */
  fmx_patch_t patch {};
  patch.magic = FMX_MAGIC;
  patch.ver = FMX_VER;
  std::snprintf(patch.name, sizeof patch.name, "FMX Test Pad");
  patch.alg = 16;
  patch.feedback = 5;
  patch.flt_type = 1; /* active LPF */
  patch.flt_cutoff = 512;
  for (int i = 0; i < 8; ++i)
  {
    patch.op[i].enabled = (i < 7) ? 1 : 0;
    patch.op[i].level = (i < 6) ? (uint8_t) (70 + i * 4) : (i == 6 ? 15 : 0);
    patch.op[i].spectral_form = (uint8_t) ((i == 0) ? FMX_SPEC_ALL1 : FMX_SPEC_SINE);
    patch.op[i].aeg_ht = (i == 0) ? 12 : 0;
  }
  uint8_t out155[155] {}, out128[128] {};
  skfmx2dx7::Analysis an {};
  const bool convOk = skfmx2dx7::Convert(patch, {}, out155, out128, &an);
  Expect(convOk, "skfmx2dx7::Convert succeeds on 8-op FM-X patch");
  Expect(!an.topAlgs.empty(), "Analyzer returns top DX7 algorithm candidates");
  Expect(!an.suggestions.empty(), "Analyzer emits actionable suggestions for FM-X features");
  Expect(an.fidelityScorePct >= 0 && an.fidelityScorePct <= 100, "Fidelity score in 0..100");
}

} // namespace

int main()
{
  const struct { float w, h; } kSizes[] = {
    {1440.f, 860.f},
    {1280.f, 760.f},
    {1024.f, 640.f},
    {860.f, 560.f},
  };

  for (const auto& s : kSizes)
  {
    VerifyMontageWindowLayout(s.w, s.h);
    VerifyPatchBayLayout(s.w, s.h);
    VerifyFmxConvertWindowLayout(s.w, s.h);
  }
  VerifyBadgeAndExportMatrix();
  VerifyMontageHelpers();

  if (gFails == 0)
  {
    std::printf("PASS: MontageFmxImportWindow (incl. greyed non-FM-X), PatchBayWindow, and FmxToDx7ConvertWindow verified (0 failures)\n");
    return 0;
  }
  std::printf("FAILED: %d check(s) failed\n", gFails);
  return 1;
}
