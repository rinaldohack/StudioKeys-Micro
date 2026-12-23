/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

#include "IControls.h"
#include "EngineDeskUI.h"
#include "SkMint.h"
#include "SkPanelControls.h"
#include "VirusDeskLogic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

/** Osirus-style Virus B/C editor desk for ANALOG using SkMint iPlug2 vector graphics:
 *  top 5-tab strip (EASY | OSC / FILTER | LFO / MATRIX | EFFECTS | ARP / VOICE),
 *  sub-section pills per tab, and a 1xN / 2x8 knob & toggle grid over the 256-byte patch.
 *  All parameters come from VirusParams.gen.h (gearmulator Osirus parameterDescriptions_C.json,
 *  GPL-3.0 data only). No Access ROM, skins, PNGs, or branding. */
namespace skvirus {

using namespace iplug;
using namespace igraphics;

/** Outer panel background and grid inset well (passive drawing, ignores mouse). */
class SkDeskFrame final : public IControl
{
public:
  SkDeskFrame(const IRECT& bounds, const IRECT& gridWell)
  : IControl(bounds)
  , mGridWell(gridWell)
  {
  }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(skmint::kSurf, mRECT, 6.f);
    g.DrawRoundRect(IColor(95, skmint::kTheme.R, skmint::kTheme.G, skmint::kTheme.B), mRECT, 6.f, 0, 1.25f);
    g.FillRoundRect(skmint::kBg, mGridWell, 4.f);
    g.DrawRoundRect(IColor(110, skmint::kLine.R, skmint::kLine.G, skmint::kLine.B), mGridWell, 4.f, 0, 1.f);
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}

private:
  IRECT mGridWell;
};

/** Compact Osirus section tab or sub-section pill button. Never rebuilds from inside the mouse
 *  handler: only sets intent via DeskState::onPage (owner flushes edits and rebuilds in OnIdle). */
class SkDeskTab final : public IControl
{
public:
  SkDeskTab(const IRECT& bounds, const char* label, bool active, bool isPill,
            std::function<void()> onClick)
  : IControl(bounds)
  , mLabel(label ? label : "")
  , mActive(active)
  , mIsPill(isPill)
  , mOnClick(std::move(onClick))
  {
  }

  void Draw(IGraphics& g) override
  {
    const float rad = mIsPill ? 3.5f : 4.f;
    if (mActive)
    {
      const IColor fill = mIsPill ? skmint::kAccent : skmint::kTheme;
      g.FillRoundRect(fill, mRECT, rad);
      if (!mIsPill)
      {
        const IRECT bar = mRECT.GetFromBottom(2.5f).GetHPadded(-6.f);
        g.FillRect(skmint::kAccent, bar);
      }
      const IColor ink = skmint::InkOn(fill);
      const float fs = mIsPill ? 9.5f : 11.f;
      g.DrawText(IText(fs, ink, skmint::kFont, EAlign::Center, EVAlign::Middle), mLabel.c_str(), mRECT);
    }
    else
    {
      const IColor fill = mHover ? skmint::kRaise : skmint::kWell;
      g.FillRoundRect(fill, mRECT, rad);
      g.DrawRoundRect(mHover ? skmint::kTheme : skmint::kLine, mRECT, rad, 0, 1.f);
      const IColor ink = mHover ? skmint::kText : (mIsPill ? skmint::kMid : skmint::kText);
      const float fs = mIsPill ? 9.5f : 10.5f;
      g.DrawText(IText(fs, ink, skmint::kFont, EAlign::Center, EVAlign::Middle), mLabel.c_str(), mRECT);
    }
  }

  void OnMouseOver(float, float, const IMouseMod&) override
  {
    if (!mHover) { mHover = true; SetDirty(false); }
  }

  void OnMouseOut() override
  {
    if (mHover) { mHover = false; SetDirty(false); }
  }

  void OnMouseDown(float, float, const IMouseMod&) override
  {
    if (mOnClick) mOnClick();
  }

private:
  std::string mLabel;
  bool mActive;
  bool mIsPill;
  bool mHover = false;
  std::function<void()> mOnClick;
};

/** Status bar shown in the pill row on the EASY tab (displays patch name and control hints). */
class SkEasyStrip final : public IControl
{
public:
  SkEasyStrip(const IRECT& bounds, const DeskState& st)
  : IControl(bounds)
  , mState(st)
  {
  }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(skmint::kWell, mRECT, 3.5f);
    g.DrawRoundRect(skmint::kLine, mRECT, 3.5f, 0, 1.f);
    const IRECT in = mRECT.GetHPadded(-8.f);
    char nm[11];
    PatchName(mState, nm);
    char badge[32];
    std::snprintf(badge, sizeof badge, "PATCH: %s", nm[0] ? nm : "-INIT-");
    const IRECT right = in.GetFromRight(140.f);
    const IRECT left = in.GetReducedFromRight(146.f);
    g.DrawText(IText(9.5f, skmint::kMid, skmint::kFont, EAlign::Near, EVAlign::Middle),
               "Easy Edit · 16 core InfeKt VA params · R-click: INIT · Shift: fine · Wheel: step",
               left);
    g.DrawText(IText(10.f, skmint::kAccent, skmint::kFont, EAlign::Far, EVAlign::Middle),
               badge, right);
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}

private:
  const DeskState& mState;
};

/** One Virus B/C patch byte: vector rotary knob (with bipolar center arc + formatted label) or
 *  clean toggle pill for 2-state switches. Reads and writes DeskState::patch. */
class SkPatchKnob final : public IControl
{
public:
  SkPatchKnob(const IRECT& bounds, DeskState& st, int byte, const char* label, const IVStyle& style)
  : IControl(bounds)
  , mState(st)
  , mByte(byte)
  , mLabel(label ? label : "")
  , mStyle(style)
  {
  }

  void Draw(IGraphics& g) override
  {
    const uint8_t val = mState.patch[(size_t) mByte];
    const TIParam* p = FindTIParam(mByte);
    const int mn = p ? (int) p->min : 0;
    const int mx = p ? (int) p->max : 127;
    const bool isBipolar = p && (p->isBipolar ||
                                 p->format == ValueFormat::Signed ||
                                 p->format == ValueFormat::Pan ||
                                 p->format == ValueFormat::OscShape ||
                                 p->format == ValueFormat::EnvSustainTime);
    const bool isToggle = p && (mx - mn == 1) && !isBipolar;

    const float cellH = mRECT.H();
    const float labH = std::clamp(cellH * 0.22f, 13.f, 19.f);
    const float valH = std::clamp(cellH * 0.23f, 14.f, 20.f);
    const IRECT labR = mRECT.GetFromTop(labH);
    const IRECT valR = mRECT.GetFromBottom(valH);
    const IRECT midR = mRECT.GetReducedFromTop(labH).GetReducedFromBottom(valH);

    // Subtle cell backing on hover/drag so active target pops clearly
    if (mDragging || mHover)
    {
      g.FillRoundRect(IColor(mDragging ? 48 : 26, skmint::kTheme.R, skmint::kTheme.G, skmint::kTheme.B),
                      mRECT, 4.f);
    }

    IText labText = mStyle.labelText;
    labText.mSize = std::min(10.5f, std::max(8.5f, labH * 0.72f));
    labText.mFGColor = mDragging ? skmint::kAccent : skmint::kText;
    labText.mAlign = EAlign::Center;
    labText.mVAlign = EVAlign::Middle;
    g.DrawText(labText, mLabel.c_str(), labR);

    char full[48];
    if (p)
      FormatDisplayValue(*p, (int) val, full, sizeof full);
    else
      std::snprintf(full, sizeof full, "%d", (int) val);

    if (isToggle)
    {
      const bool on = (int) val != mn;
      const float pillW = std::min(midR.W() - 10.f, 64.f);
      const float pillH = std::min(midR.H() - 4.f, 24.f);
      const IRECT pill = midR.GetCentredInside(pillW, pillH);
      g.FillRoundRect(on ? skmint::kTheme : skmint::kWell, pill, pillH * 0.45f);
      g.DrawRoundRect(mDragging || mHover ? skmint::kAccent : skmint::kTheme, pill, pillH * 0.45f, 0, 1.25f);
      const float dotX = on ? pill.R - pillH * 0.48f : pill.L + pillH * 0.48f;
      g.FillCircle(on ? skmint::kAccent : skmint::kDim, dotX, pill.MH(), pillH * 0.24f);
      const char* stateTxt = (p->format == ValueFormat::List) ? full : (on ? "ON" : "OFF");
      IText valText = mStyle.valueText;
      valText.mSize = std::min(10.f, std::max(8.5f, valH * 0.68f));
      valText.mFGColor = on ? skmint::kAccent : skmint::kMid;
      g.DrawText(valText, stateTxt, valR);
      return;
    }

    const float side = std::clamp(std::min(midR.W(), midR.H()) * 0.94f, 22.f, 54.f);
    const IRECT ring = midR.GetCentredInside(side);
    const float cx = ring.MW(), cy = ring.MH();
    const float rArc = ring.W() * 0.46f;
    const float rBody = ring.W() * 0.35f;
    const float norm = mx > mn ? std::clamp((float) ((int) val - mn) / (float) (mx - mn), 0.f, 1.f) : 0.f;
    const float angDeg = -135.f + norm * 270.f;

    // Base track arc (-135 to +135 deg)
    g.DrawArc(skmint::kLine, cx, cy, rArc, -135.f, 135.f, nullptr, 2.2f);
    // Active value arc (centre-out for bipolar, min-up for unipolar)
    const IColor arcCol = (p && p->format == ValueFormat::List) ? skmint::kAccent : skmint::kTheme;
    if (isBipolar)
    {
      const float a0 = std::min(0.f, angDeg);
      const float a1 = std::max(0.f, angDeg);
      if (a1 - a0 > 0.5f)
        g.DrawArc(arcCol, cx, cy, rArc, a0, a1, nullptr, 2.4f);
      // 12 o'clock centre tick
      g.DrawRadialLine(skmint::kMid, cx, cy, 0.f, rArc - 3.f, rArc + 3.f, nullptr, 1.f);
    }
    else if (norm > 0.004f)
    {
      g.DrawArc(arcCol, cx, cy, rArc, -135.f, angDeg, nullptr, 2.4f);
    }

    // Dial body and indicator pointer
    g.FillCircle(skmint::kWell, cx, cy, rBody);
    g.DrawCircle(mDragging || mHover ? skmint::kAccent : skmint::kTheme, cx, cy, rBody, nullptr, 1.2f);
    g.DrawRadialLine(skmint::kAccent, cx, cy, angDeg, rBody * 0.22f, rBody * 0.90f, nullptr, 2.f);

    // Value label scaled slightly for long modmatrixDest / enum strings
    const size_t len = std::strlen(full);
    const float maxFs = std::min(10.5f, std::max(8.5f, valH * 0.72f));
    IText valText = mStyle.valueText;
    valText.mSize = (len > 11) ? std::min(maxFs, 8.2f) : (len > 8 ? std::min(maxFs, 9.2f) : maxFs);
    valText.mFGColor = skmint::kAccent;
    valText.mAlign = EAlign::Center;
    valText.mVAlign = EVAlign::Middle;
    g.DrawText(valText, full, valR);
  }

  void OnMouseOver(float, float, const IMouseMod&) override
  {
    if (!mHover) { mHover = true; SetDirty(false); }
  }

  void OnMouseOut() override
  {
    if (mHover) { mHover = false; SetDirty(false); }
  }

  void OnMouseDown(float, float, const IMouseMod& mod) override
  {
    if (mod.R)
    {
      if (ResetByte(mState, mByte)) SetDirty(false);
      return;
    }
    const TIParam* p = FindTIParam(mByte);
    const int mn = p ? (int) p->min : 0;
    const int mx = p ? (int) p->max : 127;
    const bool isBipolar = p && (p->isBipolar || p->format == ValueFormat::Signed);
    if (p && (mx - mn == 1) && !isBipolar)
    {
      const int next = ((int) mState.patch[(size_t) mByte] == mn) ? mx : mn;
      if (SetByte(mState, mByte, next)) SetDirty(false);
      return;
    }
    mDrag = 0.f;
    mDragging = true;
    SetDirty(false);
  }

  void OnMouseUp(float, float, const IMouseMod&) override
  {
    if (mDragging) { mDragging = false; SetDirty(false); }
  }

  void OnMouseDrag(float, float, float, float dY, const IMouseMod& mod) override
  {
    const TIParam* p = FindTIParam(mByte);
    const int mn = p ? (int) p->min : 0;
    const int mx = p ? (int) p->max : 127;
    const int range = mx - mn;
    if (range <= 0) return;
    const float basePx = range <= 1 ? 12.f : (range <= 16 ? 7.f : (range <= 32 ? 4.5f : 2.8f));
    const float stepPx = basePx * (mod.S ? 2.5f : 1.f);
    mDrag += -dY;
    const int steps = (int) (mDrag / stepPx);
    if (!steps) return;
    mDrag -= steps * stepPx;
    if (SetByte(mState, mByte, (int) mState.patch[(size_t) mByte] + steps))
      SetDirty(false);
  }

  void OnMouseWheel(float, float, const IMouseMod& mod, float d) override
  {
    if (std::fabs(d) < 0.01f) return;
    const int dir = d > 0.f ? 1 : -1;
    const TIParam* p = FindTIParam(mByte);
    const int range = p ? (int) (p->max - p->min) : 127;
    const int step = (!mod.S && range > 64) ? 2 : 1;
    if (SetByte(mState, mByte, (int) mState.patch[(size_t) mByte] + dir * step))
      SetDirty(false);
  }

private:
  DeskState& mState;
  int mByte;
  std::string mLabel;
  IVStyle mStyle;
  float mDrag = 0.f;
  bool mHover = false;
  bool mDragging = false;
};

inline void AttachVirusDesk(const std::function<void(IControl*)>& attach,
                            const IRECT& body, const IVStyle& mintStyle, DeskState& st)
{
  if (st.page < 0 || st.page >= PageCount()) st.page = 0;
  const int curTab = TabForPage(st.page);
  st.lastSub[(size_t) curTab] = st.page;

  static constexpr float kPad = 4.f;
  static constexpr float kTabH = 24.f;
  static constexpr float kGap1 = 3.f;
  static constexpr float kPillH = 22.f;
  static constexpr float kGap2 = 4.f;

  const IRECT inner = body.GetPadded(-kPad);
  const IRECT tabBar = inner.GetFromTop(kTabH);
  const IRECT pillBar = inner.GetReducedFromTop(kTabH + kGap1).GetFromTop(kPillH);
  const IRECT gridWell = inner.GetReducedFromTop(kTabH + kGap1 + kPillH + kGap2);

  attach(new SkDeskFrame(body, gridWell));

  // Top Osirus 5-tab strip: EASY | OSC / FILTER | LFO / MATRIX | EFFECTS | ARP / VOICE
  for (int t = 0; t < kTITabCount; ++t)
  {
    const IRECT cell = tabBar.GetGridCell(t, 1, kTITabCount).GetHPadded(-2.f);
    attach(new SkDeskTab(cell, kTITabs[t].title, t == curTab, false, [&st, t]() {
      const int prev = st.page;
      const int next = SelectTab(st, t);
      if (next != prev && st.onPage) st.onPage(next);
    }));
  }

  // Sub-section pills for the active tab (proportional widths so all 9 OSC / FILTER pills fit)
  const TITab& tb = kTITabs[curTab];
  if (curTab == 0 || tb.npages <= 0)
  {
    attach(new SkEasyStrip(pillBar.GetHPadded(-2.f), st));
  }
  else
  {
    float totalW = 0.f;
    float weights[16] {};
    const int n = std::min((int) tb.npages, 16);
    for (int i = 0; i < n; ++i)
    {
      const char* lbl = ShortPillLabel(kTIPages[tb.pages0 + i].title);
      weights[i] = (float) std::strlen(lbl) + 4.5f;
      totalW += weights[i];
    }
    float x = pillBar.L + 2.f;
    const float avail = std::max(1.f, pillBar.W() - 4.f);
    for (int i = 0; i < n; ++i)
    {
      const float pw = avail * (weights[i] / totalW);
      const IRECT cell = IRECT(x, pillBar.T, x + pw, pillBar.B).GetHPadded(-1.5f);
      x += pw;
      const int targetPage = 1 + tb.pages0 + i;
      const char* lbl = ShortPillLabel(kTIPages[tb.pages0 + i].title);
      attach(new SkDeskTab(cell, lbl, targetPage == st.page, true, [&st, targetPage]() {
        if (targetPage == st.page) return;
        SelectPage(st, targetPage);
        if (st.onPage) st.onPage(targetPage);
      }));
    }
  }

  // Parameter grid inside the inset well: 2x8 for pages > 8 params, else 1 row (up to 8 cols).
  int bytes[16];
  const int nb = PageBytes(st, bytes, 16);
  const IRECT gIn = gridWell.GetPadded(-3.f);
  if (nb <= 0)
  {
    attach(new ITextControl(gIn.GetCentredInside(220.f, 20.f), "no single-patch parameters here",
      IText(12.f, skmint::kDim, skmint::kFont, EAlign::Center)));
    return;
  }

  if (nb > 8)
  {
    const int cols = 8;
    const int rows = 2;
    for (int i = 0; i < nb; ++i)
    {
      const IRECT cell = gIn.GetGridCell(i, rows, cols).GetPadded(-2.f);
      const TIParam* p = FindTIParam(bytes[i]);
      const char* lbl = p ? ShortParamLabel(*p) : "";
      attach(new SkPatchKnob(cell, st, bytes[i], lbl, mintStyle));
    }
  }
  else
  {
    const int cols = std::max(nb, 4);
    const float cellW = std::min(gIn.W() / (float) cols, 164.f);
    const float rowW = cellW * (float) nb;
    const float x0 = gIn.MW() - rowW * 0.5f;
    for (int i = 0; i < nb; ++i)
    {
      const IRECT cell = IRECT(x0 + cellW * (float) i, gIn.T, x0 + cellW * (float) (i + 1), gIn.B).GetPadded(-3.f);
      const TIParam* p = FindTIParam(bytes[i]);
      const char* lbl = p ? ShortParamLabel(*p) : "";
      attach(new SkPatchKnob(cell, st, bytes[i], lbl, mintStyle));
    }
  }
}

} // namespace skvirus
