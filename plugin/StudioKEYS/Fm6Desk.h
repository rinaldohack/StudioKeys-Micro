/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

#include "IControls.h"
#include "SkMint.h"
#include "SkQwerty.h"
#include "DeskParams.h"
#include "sk_host.h"
#include "../../firmware/src/fmx_types.h"
#include "../../firmware/src/lc_logo.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace iplug;
using namespace igraphics;

/** Dexed-style FM6 desk — the full 155-byte single voice edited byte by byte
 * through sk_host_fm6_*. Layout mirrors Dexed: the algorithm chart on the left
 * with the six operators as selectable blocks, the whole selected operator in
 * the middle (EG graph + every parameter), and the voice-global modules on the
 * right (pitch EG, LFO, transpose, name). Operator bytes are 0..20 relative to
 * an operator base; voice bytes are absolute 126..154 (fm6_core.c FP_*). */
namespace skfm6 {

/* fm6_core.c FP_* — operator 0 = OP6. */
enum : uint32_t {
  kOp = 21u,
  kR1 = 0, kL1 = 4, kBp = 8, kLd = 9, kRd = 10,
  kLc = 11, kRc = 12, kRs = 13,
  kAms = 14, kKvs = 15, kOl = 16, kMode = 17, kFc = 18, kFf = 19, kDet = 20,
  kPr1 = 126, kPl1 = 130, kAlg = 134, kFb = 135, kOks = 136,
  kLfs = 137, kLfd = 138, kLpmd = 139, kLamd = 140, kLks = 141, kLfw = 142,
  kLpms = 143, kTrnsp = 144, kName = 145
};

/* The operator the middle column edits (Dexed's OP select). 1..6. */
inline int& SelOp()
{
  static int s = 1;
  return s;
}

inline uint32_t OpBase(int op1to6)
{
  const int n = std::clamp(op1to6, 1, 6);
  return (uint32_t)(6 - n) * kOp;
}

/** An operator byte 0..20 is resolved against the current SelOp(). */
inline uint32_t Resolve(uint32_t off, bool opRel)
{
  return opRel ? OpBase(SelOp()) + off : off;
}

inline uint8_t MaxFor(uint32_t off)
{
  static const uint8_t kOpMax[21] = {
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 3, 3, 7, 3, 7, 99, 1, 31, 99, 14};
  static const uint8_t kVMax[19] = {
    99, 99, 99, 99, 99, 99, 99, 99, 31, 7, 1, 99, 99, 99, 99, 1, 5, 7, 48};
  if (off < 126u)
    return kOpMax[off % 21u];
  if (off < 145u)
    return kVMax[off - 126u];
  return 126u;
}

/* Eg graphs that must redraw the moment a voice byte changes (Dexed-style). */
inline std::vector<IControl*>& LiveEgGraphs()
{
  static std::vector<IControl*> s;
  return s;
}

inline void PulseEgGraphs()
{
  for (IControl* c : LiveEgGraphs())
  {
    if (c)
      c->SetDirty(false);
  }
}

/* Layout constants (shared with tools/check_fm6_layout.cpp). The FM6 desk is a
 * wide, short band, so the operator page is a dense grid and every module is a
 * computed sub-rect — nothing is placed at a fixed pixel size, so cells can
 * never overlap when the window scales. */
namespace fm6layout {
static constexpr float kLabelH = 11.f;   /* the strip a knob label lives in */
static constexpr float kPanelTitleH = 15.f;
static constexpr float kFmxPanelTitleH = 13.f;
static constexpr float kHeaderH = 22.f;
} // namespace fm6layout

/* Distinct mode badge accents: FM (DX7) teal/mint vs FM-X (8-OP) amber/gold. */
inline const IColor& FmBadgeColor()
{
  static const IColor c(255, 52, 206, 178);
  return c;
}

inline const IColor& FmxBadgeColor()
{
  static const IColor c(255, 245, 184, 52);
  return c;
}

/* Selected operator in FM-X mode (0..7 = OP1..OP8). */
inline int& FmxSelOp()
{
  static int s = 0;
  return s;
}

/** Dropdown-free value names for a byte (LFO wave). nullptr-terminated. */
inline const char* NamedValue(const char* const* names, uint8_t v)
{
  if (!names)
    return nullptr;
  for (uint32_t i = 0; names[i]; ++i)
  {
    if (i == v)
      return names[i];
  }
  return nullptr;
}

/* ------------------------------------------------------------- controls --- */

/** A byte knob. `opRel` binds the offset to the selected operator.
 * Ring shows the value; the label sits under the ring. Nothing overlaps: the
 * dial is sized from the live rect so any cell works. */
class ByteKnob final : public IControl
{
public:
  ByteKnob(const IRECT& bounds, uint32_t off, const char* label, float labelPt = 11.f,
           bool opRel = false, const char* const* names = nullptr)
  : IControl(bounds)
  , mOff(off)
  , mLabel(label ? label : "")
  , mLabelPt(labelPt)
  , mOpRel(opRel)
  , mNames(names)
  {
    Sync();
  }

  uint32_t Off() const { return Resolve(mOff, mOpRel); }

  void Sync()
  {
    if (mDragging)
      return;
    const uint8_t mx = MaxFor(Off());
    double v = mx ? (double)sk_host_fm6_get_byte(Off()) / (double)mx : 0.0;
    mValue = std::clamp(v, 0.0, 1.0);
  }

  void Draw(IGraphics& g) override
  {
    Sync();
    const bool hasLabel = !mLabel.empty();
    /* Label lives in a strip at the top; on a short cell the strip shrinks so
     * the dial keeps a usable size instead of being squeezed to nothing. */
    const float labH = hasLabel ? std::min(fm6layout::kLabelH, mRECT.H() * 0.34f) : 0.f;
    const IRECT dial = hasLabel ? mRECT.GetReducedFromTop(labH) : mRECT;
    const float side = std::min(dial.W(), dial.H()) * 0.96f;
    if (side <= 4.f)
      return;
    const IRECT ring = dial.GetCentredInside(side);
    g.FillEllipse(skmint::kWell, ring);
    g.DrawEllipse(skmint::kTheme, ring, 0, 1.25f);
    const float cx = ring.MW(), cy = ring.MH(), r = ring.W() * 0.36f;
    const float angle = -135.f + (float) mValue * 270.f;
    g.DrawRadialLine(skmint::kAccent, cx, cy, angle, 0.f, r, nullptr, std::max(1.5f, side * 0.05f));

    const uint8_t byteVal = sk_host_fm6_get_byte(Off());
    char vstr[16];
    const char* nm = NamedValue(mNames, byteVal);
    if (nm)
      snprintf(vstr, sizeof vstr, "%s", nm);
    else
      snprintf(vstr, sizeof vstr, "%u", (unsigned) byteVal);
    g.DrawText(IText(std::min(12.f, side * 0.36f), skmint::kInk, skmint::kFont, EAlign::Center, EVAlign::Middle),
               vstr, ring);

    if (hasLabel)
      g.DrawText(IText(std::min(mLabelPt, labH - 0.5f), skmint::kText, skmint::kFont,
                       EAlign::Center, EVAlign::Middle),
                 mLabel.c_str(), mRECT.GetFromTop(labH));
  }

  void OnMouseDown(float, float, const IMouseMod&) override { mDragging = true; }

  void OnMouseUp(float, float, const IMouseMod&) override
  {
    mDragging = false;
    Sync();
    SetDirty(false);
  }

  void OnMouseDrag(float, float, float, float dY, const IMouseMod& mod) override
  {
    const uint8_t mx = MaxFor(Off());
    /* Fine = shift; Dexed-like: every pixel step updates the host + EG graph. */
    const double sens = mod.S ? 0.0025 : 0.008;
    mValue = std::clamp(mValue - (double) dY * sens, 0.0, 1.0);
    sk_host_fm6_set_byte(Off(), (uint8_t) std::lround(mValue * (double) mx));
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs(); /* OP cards are registered here too; redraw them immediately */
  }

  void OnMouseWheel(float, float, const IMouseMod& mod, float d) override
  {
    const uint8_t mx = MaxFor(Off());
    const double step = mod.S ? (1.0 / std::max(1, (int) mx)) : (2.0 / std::max(1, (int) mx));
    mValue = std::clamp(mValue + (d > 0.f ? step : -step), 0.0, 1.0);
    sk_host_fm6_set_byte(Off(), (uint8_t) std::lround(mValue * (double) mx));
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

  void OnMouseDblClick(float, float, const IMouseMod&) override
  {
    sk_host_fm6_set_byte(Off(), 0);
    sk_host_ui_pump();
    Sync();
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

private:
  uint32_t mOff = 0;
  double mValue = 0.0;
  std::string mLabel;
  float mLabelPt = 11.f;
  bool mOpRel = false;
  const char* const* mNames = nullptr;
  bool mDragging = false;
};

/** Ratio / FIXED toggle (MODE 0). */
class ModeToggle final : public IControl
{
public:
  ModeToggle(const IRECT& bounds, uint32_t off, bool opRel = false)
  : IControl(bounds)
  , mOff(off)
  , mOpRel(opRel)
  {
  }

  void Draw(IGraphics& g) override
  {
    const bool fixed = sk_host_fm6_get_byte(Resolve(mOff, mOpRel)) != 0;
    const IRECT a = mRECT.GetFromLeft(mRECT.W() * 0.5f).GetPadded(-1.f);
    const IRECT b = mRECT.GetFromRight(mRECT.W() * 0.5f).GetPadded(-1.f);
    g.FillRoundRect(fixed ? skmint::kTheme : skmint::kWell, a, 3.f);
    g.FillRoundRect(!fixed ? skmint::kTheme : skmint::kWell, b, 3.f);
    g.DrawText(IText(11.f, fixed ? skmint::InkOn(skmint::kTheme) : skmint::kText,
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               "RATIO", a);
    g.DrawText(IText(11.f, !fixed ? skmint::InkOn(skmint::kTheme) : skmint::kText,
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               "FIXED", b);
  }

  void OnMouseDown(float x, float, const IMouseMod&) override
  {
    /* left = ratio (MODE 0), right = fixed freq (MODE 1). */
    sk_host_fm6_set_byte(Resolve(mOff, mOpRel), x < mRECT.MW() ? 0 : 1);
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
  }

private:
  uint32_t mOff = 0;
  bool mOpRel = false;
};

/** A 0/1 byte as a two-label toggle (LFO key sync, osc key sync). */
class ByteToggle final : public IControl
{
public:
  ByteToggle(const IRECT& bounds, uint32_t off, const char* offLabel, const char* onLabel, bool opRel = false)
  : IControl(bounds)
  , mOff(off)
  , mOffLabel(offLabel ? offLabel : "OFF")
  , mOnLabel(onLabel ? onLabel : "ON")
  , mOpRel(opRel)
  {
  }

  void Draw(IGraphics& g) override
  {
    const bool on = sk_host_fm6_get_byte(Resolve(mOff, mOpRel)) != 0;
    g.FillRoundRect(on ? skmint::kTheme : skmint::kWell, mRECT, 3.f);
    g.DrawRoundRect(skmint::kTheme, mRECT, 3.f, 0, 1.f);
    char t[24];
    snprintf(t, sizeof t, "%s %s", mOffLabel.c_str(), on ? mOnLabel.c_str() : "off");
    g.DrawText(IText(11.f, on ? skmint::InkOn(skmint::kTheme) : skmint::kText,
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               t, mRECT);
  }

  void OnMouseDown(float, float, const IMouseMod&) override
  {
    const uint32_t o = Resolve(mOff, mOpRel);
    sk_host_fm6_set_byte(o, sk_host_fm6_get_byte(o) ? 0 : 1);
    sk_host_ui_pump();
    SetDirty(false);
  }

private:
  uint32_t mOff = 0;
  std::string mOffLabel;
  std::string mOnLabel;
  bool mOpRel = false;
};

/** OP select (Dexed's 1..6 blocks): picks SelOp(); a fill shows output level. */
class OpSelectButton final : public IControl
{
public:
  OpSelectButton(const IRECT& bounds, int op1to6)
  : IControl(bounds)
  , mOp(std::clamp(op1to6, 1, 6))
  {
    LiveEgGraphs().push_back(this); /* share the per-byte immediate refresh pulse */
  }

  ~OpSelectButton() override
  {
    auto& v = LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    const bool sel = SelOp() == mOp;
    const uint32_t base = OpBase(mOp);
    const uint8_t lvl = sk_host_fm6_get_byte(base + kOl);
    const IColor ink = skmint::kText;

    g.FillRoundRect(skmint::kWell, mRECT, 4.f);
    g.DrawRoundRect(sel ? skmint::kAccent : skmint::kTheme, mRECT, 4.f, 0, sel ? 2.f : 1.f);

    /* Clear three-tier hierarchy: operator number, level meter, then its own
     * live envelope. The earlier label/mode rects overlapped and hid OP text. */
    const float labelH = std::min(13.f, mRECT.H() * 0.28f);
    const IRECT label = mRECT.GetFromTop(labelH);
    char t[8];
    snprintf(t, sizeof t, "OP%d", mOp);
    g.DrawText(IText(std::min(13.f, labelH), ink, skmint::kFont, EAlign::Center, EVAlign::Middle), t, label);

    const float meterH = std::max(3.f, std::min(5.f, mRECT.H() * 0.11f));
    const IRECT meter = IRECT(mRECT.L + 5.f, label.B + 1.f, mRECT.R - 5.f, label.B + 1.f + meterH);
    g.FillRoundRect(skmint::kSurf, meter, 2.f);
    const float frac = std::clamp((float) lvl / 99.f, 0.f, 1.f);
    if (frac > 0.f)
      g.FillRoundRect(skmint::kAccent, IRECT(meter.L, meter.T, meter.L + meter.W() * frac, meter.B), 2.f);
    char lvTxt[8];
    snprintf(lvTxt, sizeof lvTxt, "%u", (unsigned) lvl);
    g.DrawText(IText(8.f, ink, skmint::kFont, EAlign::Far, EVAlign::Middle),
               lvTxt, IRECT(mRECT.L, meter.T - 1.f, mRECT.R - 3.f, meter.B + 1.f));

    const IRECT eg = IRECT(mRECT.L + 5.f, meter.B + 2.f, mRECT.R - 5.f, mRECT.B - 4.f);
    if (eg.W() > 8.f && eg.H() > 4.f)
    {
      float rate[4], level[4];
      for (int i = 0; i < 4; ++i)
      {
        rate[i] = (float) sk_host_fm6_get_byte(base + kR1 + (uint32_t)i);
        level[i] = (float) sk_host_fm6_get_byte(base + kL1 + (uint32_t)i);
      }
      auto yAt = [&](float v) { return eg.B - eg.H() * (std::clamp(v, 0.f, 99.f) / 99.f); };
      auto segW = [&](float v) {
        const float slow = 1.f - std::clamp(v, 0.f, 99.f) / 99.f;
        return eg.W() * (0.08f + 0.22f * slow);
      };
      float px = eg.L;
      float py = yAt(level[3]);
      const float x0 = px;
      for (int i = 0; i < 4; ++i)
      {
        const float nx = std::min(eg.R, px + segW(rate[i]));
        const float ny = yAt(level[i]);
        g.DrawLine(ink, px, py, nx, ny, 0, 1.35f);
        px = nx;
        py = ny;
      }
      if (px < eg.R)
        g.DrawLine(ink, px, py, eg.R, py, 0, 1.f);
      (void) x0;
    }
  }

  void OnMouseDown(float, float, const IMouseMod&) override
  {
    SelOp() = mOp;
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
    SetDirty(false);
  }

private:
  int mOp = 1;
};

/** Amplitude EG graph of the selected operator (Dexed's draggable EG). */
class EgGraph final : public IControl
{
public:
  explicit EgGraph(const IRECT& bounds)
  : IControl(bounds)
  {
    LiveEgGraphs().push_back(this);
  }

  ~EgGraph() override
  {
    auto& v = LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    LayoutPoints();
    g.FillRect(skmint::kBg, mRECT);
    g.DrawRect(skmint::kTheme, mRECT);

    for (int i = 0; i < 4; ++i)
    {
      const float midX = (mX[i] + mX[i + 1]) * 0.5f;
      g.DrawLine(IColor(40, skmint::kTheme.R, skmint::kTheme.G, skmint::kTheme.B),
                 midX, mPlot.B, midX, (mY[i] + mY[i + 1]) * 0.5f, 0, 1.f);
    }
    for (int i = 0; i < 4; ++i)
      g.DrawLine(skmint::kTheme, mX[i], mY[i], mX[i + 1], mY[i + 1], 0, 2.f);
    if (mX[4] < mPlot.R)
      g.DrawLine(skmint::kTheme, mX[4], mY[4], mPlot.R, mY[4], 0, 1.25f);

    for (int i = 0; i < 5; ++i)
    {
      const bool hot = (mDragPt == i) || (mHoverPt == i);
      g.FillCircle(hot ? skmint::kAccent : skmint::kTheme, mX[i], mY[i], hot ? 4.5f : 3.f);
      if (hot)
        g.DrawCircle(skmint::kInk, mX[i], mY[i], 4.5f, 0, 1.f);
    }
  }

  void OnMouseOver(float x, float y, const IMouseMod&) override
  {
    LayoutPoints();
    const int hit = HitTest(x, y);
    if (hit != mHoverPt)
    {
      mHoverPt = hit;
      SetDirty(false);
    }
  }

  void OnMouseOut() override
  {
    if (mHoverPt >= 0)
    {
      mHoverPt = -1;
      SetDirty(false);
    }
  }

  void OnMouseDown(float x, float y, const IMouseMod&) override
  {
    LayoutPoints();
    mDragPt = HitTest(x, y);
    if (mDragPt < 0)
      mDragPt = NearestPoint(x, y); /* grab nearest if close enough to the curve */
    SetDirty(false);
  }

  void OnMouseUp(float, float, const IMouseMod&) override
  {
    mDragPt = -1;
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

  void OnMouseDrag(float x, float y, float, float, const IMouseMod&) override
  {
    if (mDragPt < 0)
      return;
    LayoutPoints(); /* keep mPlot current */

    /* Vertical -> level; horizontal -> rate of the segment into this point. */
    const float lv = LevelFromY(y);
    if (mDragPt == 0 || mDragPt == 4)
      sk_host_fm6_set_byte(LevelOff() + 3u, (uint8_t) std::lround(lv)); /* L4 */
    else
      sk_host_fm6_set_byte(LevelOff() + (uint32_t)(mDragPt - 1), (uint8_t) std::lround(lv));

    if (mDragPt >= 1)
    {
      const float prevX = mX[mDragPt - 1];
      const float w = std::clamp(x - prevX, mPlot.W() * 0.06f, mPlot.W() * 0.34f);
      sk_host_fm6_set_byte(RateOff() + (uint32_t)(mDragPt - 1), RateFromSegW(w));
    }

    sk_host_ui_pump();
    LayoutPoints();
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

private:
  uint32_t RateOff() const { return OpBase(SelOp()) + kR1; }
  uint32_t LevelOff() const { return OpBase(SelOp()) + kL1; }

  void LayoutPoints()
  {
    float rate[4], level[4];
    for (int i = 0; i < 4; ++i)
    {
      rate[i] = (float) sk_host_fm6_get_byte(RateOff() + (uint32_t) i);
      level[i] = (float) sk_host_fm6_get_byte(LevelOff() + (uint32_t) i);
    }
    mPlot = mRECT.GetPadded(-3.f);
    auto yAt = [&](float lv) { return mPlot.B - mPlot.H() * (std::clamp(lv, 0.f, 99.f) / 99.f); };
    auto segW = [&](float r) {
      const float t = 1.f - std::clamp(r, 0.f, 99.f) / 99.f;
      return mPlot.W() * (0.08f + 0.22f * t);
    };
    mX[0] = mPlot.L;
    mY[0] = yAt(level[3]);
    mX[1] = mX[0] + segW(rate[0]);
    mY[1] = yAt(level[0]);
    mX[2] = mX[1] + segW(rate[1]);
    mY[2] = yAt(level[1]);
    mX[3] = mX[2] + segW(rate[2]);
    mY[3] = yAt(level[2]);
    mX[4] = std::min(mPlot.R, mX[3] + segW(rate[3]));
    mY[4] = yAt(level[3]);
  }

  float LevelFromY(float y) const
  {
    if (mPlot.H() <= 1.f)
      return 0.f;
    return std::clamp((mPlot.B - y) / mPlot.H(), 0.f, 1.f) * 99.f;
  }

  uint8_t RateFromSegW(float w) const
  {
    if (mPlot.W() <= 1.f)
      return 0;
    const float nw = std::clamp(w / mPlot.W(), 0.08f, 0.30f);
    const float t = (nw - 0.08f) / 0.22f; /* 1 = slow/wide, 0 = fast/narrow */
    return (uint8_t) std::lround(std::clamp(99.f * (1.f - t), 0.f, 99.f));
  }

  int HitTest(float x, float y) const
  {
    const float hitR = 10.f;
    int best = -1;
    float bestD = hitR * hitR;
    for (int i = 0; i < 5; ++i)
    {
      const float dx = x - mX[i], dy = y - mY[i];
      const float d = dx * dx + dy * dy;
      if (d <= bestD)
      {
        bestD = d;
        best = i;
      }
    }
    return best;
  }

  int NearestPoint(float x, float y) const
  {
    int best = 0;
    float bestD = 1e9f;
    for (int i = 0; i < 5; ++i)
    {
      const float dx = x - mX[i], dy = y - mY[i];
      const float d = dx * dx + dy * dy;
      if (d < bestD)
      {
        bestD = d;
        best = i;
      }
    }
    return bestD < 10.f * 10.f ? best : -1;
  }

  IRECT mPlot;
  float mX[5] {}, mY[5] {};
  int mDragPt = -1;
  int mHoverPt = -1;
};

/** Pitch EG graph of the whole voice (FP_PR1..PR4 / FP_PL1..PL4). Levels are
 * drawn around the 50 centre line; drag a handle vertically for the level and
 * horizontally for the rate of the segment into it, exactly like the op EG. */
class PitchEgGraph final : public IControl
{
public:
  explicit PitchEgGraph(const IRECT& bounds)
  : IControl(bounds)
  {
    LiveEgGraphs().push_back(this);
  }

  ~PitchEgGraph() override
  {
    auto& v = LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    LayoutPoints();
    g.FillRect(skmint::kBg, mRECT);
    g.DrawRect(skmint::kTheme, mRECT);
    g.DrawLine(IColor(70, skmint::kTheme.R, skmint::kTheme.G, skmint::kTheme.B),
               mPlot.L, mYc, mPlot.R, mYc, 0, 1.f); /* 50 == centre */
    for (int i = 0; i < 4; ++i)
      g.DrawLine(skmint::kTheme, mX[i], mY[i], mX[i + 1], mY[i + 1], 0, 2.f);
    if (mX[4] < mPlot.R)
      g.DrawLine(skmint::kTheme, mX[4], mY[4], mPlot.R, mY[4], 0, 1.25f);
    for (int i = 0; i < 5; ++i)
    {
      const bool hot = (mDragPt == i) || (mHoverPt == i);
      g.FillCircle(hot ? skmint::kAccent : skmint::kTheme, mX[i], mY[i], hot ? 4.5f : 3.f);
      if (hot)
        g.DrawCircle(skmint::kInk, mX[i], mY[i], 4.5f, 0, 1.f);
    }
  }

  void OnMouseOver(float x, float y, const IMouseMod&) override
  {
    LayoutPoints();
    const int hit = HitTest(x, y);
    if (hit != mHoverPt)
    {
      mHoverPt = hit;
      SetDirty(false);
    }
  }

  void OnMouseOut() override
  {
    if (mHoverPt >= 0)
    {
      mHoverPt = -1;
      SetDirty(false);
    }
  }

  void OnMouseDown(float x, float y, const IMouseMod&) override
  {
    LayoutPoints();
    mDragPt = HitTest(x, y);
    if (mDragPt < 0)
      mDragPt = NearestPoint(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float, float, const IMouseMod&) override
  {
    mDragPt = -1;
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

  void OnMouseDrag(float x, float y, float, float, const IMouseMod&) override
  {
    if (mDragPt < 0)
      return;
    LayoutPoints();

    const float lv = LevelFromY(y);
    if (mDragPt == 0 || mDragPt == 4)
      sk_host_fm6_set_byte(kPl1 + 3u, (uint8_t) std::lround(lv)); /* PL4 */
    else
      sk_host_fm6_set_byte(kPl1 + (uint32_t)(mDragPt - 1), (uint8_t) std::lround(lv));

    if (mDragPt >= 1)
    {
      const float prevX = mX[mDragPt - 1];
      const float w = std::clamp(x - prevX, mPlot.W() * 0.06f, mPlot.W() * 0.34f);
      sk_host_fm6_set_byte(kPr1 + (uint32_t)(mDragPt - 1), RateFromSegW(w));
    }

    sk_host_ui_pump();
    LayoutPoints();
    SetDirty(false);
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

private:
  void LayoutPoints()
  {
    float rate[4], level[4];
    for (int i = 0; i < 4; ++i)
    {
      rate[i] = (float) sk_host_fm6_get_byte(kPr1 + (uint32_t) i);
      level[i] = (float) sk_host_fm6_get_byte(kPl1 + (uint32_t) i);
    }
    mPlot = mRECT.GetPadded(-3.f);
    mYc = mPlot.B - mPlot.H() * (50.f / 99.f); /* the 0..99 level's centre */
    auto yAt = [&](float lv) { return mPlot.B - mPlot.H() * (std::clamp(lv, 0.f, 99.f) / 99.f); };
    auto segW = [&](float r) {
      const float t = 1.f - std::clamp(r, 0.f, 99.f) / 99.f;
      return mPlot.W() * (0.08f + 0.22f * t);
    };
    mX[0] = mPlot.L;
    mY[0] = yAt(level[3]);
    mX[1] = mX[0] + segW(rate[0]);
    mY[1] = yAt(level[0]);
    mX[2] = mX[1] + segW(rate[1]);
    mY[2] = yAt(level[1]);
    mX[3] = mX[2] + segW(rate[2]);
    mY[3] = yAt(level[2]);
    mX[4] = std::min(mPlot.R, mX[3] + segW(rate[3]));
    mY[4] = yAt(level[3]);
  }

  float LevelFromY(float y) const
  {
    if (mPlot.H() <= 1.f)
      return 0.f;
    return std::clamp((mPlot.B - y) / mPlot.H(), 0.f, 1.f) * 99.f;
  }

  uint8_t RateFromSegW(float w) const
  {
    if (mPlot.W() <= 1.f)
      return 0;
    const float nw = std::clamp(w / mPlot.W(), 0.08f, 0.30f);
    const float t = (nw - 0.08f) / 0.22f;
    return (uint8_t) std::lround(std::clamp(99.f * (1.f - t), 0.f, 99.f));
  }

  int HitTest(float x, float y) const
  {
    const float hitR = 10.f;
    int best = -1;
    float bestD = hitR * hitR;
    for (int i = 0; i < 5; ++i)
    {
      const float dx = x - mX[i], dy = y - mY[i];
      const float d = dx * dx + dy * dy;
      if (d <= bestD)
      {
        bestD = d;
        best = i;
      }
    }
    return best;
  }

  int NearestPoint(float x, float y) const
  {
    int best = 0;
    float bestD = 1e9f;
    for (int i = 0; i < 5; ++i)
    {
      const float dx = x - mX[i], dy = y - mY[i];
      const float d = dx * dx + dy * dy;
      if (d < bestD)
      {
        bestD = d;
        best = i;
      }
    }
    return bestD < 10.f * 10.f ? best : -1;
  }

  IRECT mPlot;
  float mX[5] {}, mY[5] {};
  float mYc = 0.f;
  int mDragPt = -1;
  int mHoverPt = -1;
};

/* 32 FM algorithms (0..31), each specifies carrier layout and connections.
 * Copied from fm6_core.c / ui_graph.c so the VST draws the same chart. */
static const uint8_t FM6_CELL[32][6] = {
    {0x00, 0x10, 0x01, 0x11, 0x21, 0x31}, {0x00, 0x10, 0x02, 0x12, 0x22, 0x32}, {0x00, 0x10, 0x20, 0x01, 0x11, 0x21},
    {0x00, 0x10, 0x20, 0x01, 0x11, 0x21}, {0x00, 0x10, 0x01, 0x11, 0x02, 0x12}, {0x00, 0x10, 0x01, 0x11, 0x02, 0x12},
    {0x00, 0x10, 0x01, 0x11, 0x12, 0x22}, {0x00, 0x10, 0x01, 0x12, 0x11, 0x21}, {0x00, 0x10, 0x02, 0x12, 0x13, 0x23},
    {0x00, 0x10, 0x20, 0x01, 0x11, 0x12}, {0x00, 0x10, 0x20, 0x01, 0x11, 0x12}, {0x00, 0x10, 0x03, 0x12, 0x13, 0x14},
    {0x00, 0x10, 0x02, 0x11, 0x12, 0x13}, {0x00, 0x10, 0x01, 0x11, 0x20, 0x21}, {0x00, 0x10, 0x02, 0x12, 0x21, 0x22},
    {0x01, 0x10, 0x11, 0x21, 0x12, 0x22}, {0x01, 0x12, 0x10, 0x20, 0x11, 0x21}, {0x01, 0x10, 0x12, 0x11, 0x21, 0x31},
    {0x00, 0x10, 0x20, 0x01, 0x02, 0x11}, {0x00, 0x01, 0x10, 0x02, 0x12, 0x13}, {0x00, 0x01, 0x10, 0x02, 0x03, 0x12},
    {0x00, 0x10, 0x01, 0x02, 0x03, 0x12}, {0x00, 0x01, 0x11, 0x02, 0x03, 0x12}, {0x00, 0x01, 0x02, 0x03, 0x04, 0x13},
    {0x00, 0x01, 0x02, 0x03, 0x04, 0x13}, {0x00, 0x01, 0x11, 0x02, 0x12, 0x13}, {0x00, 0x01, 0x11, 0x03, 0x13, 0x14},
    {0x00, 0x10, 0x01, 0x11, 0x21, 0x02}, {0x00, 0x01, 0x02, 0x12, 0x03, 0x13}, {0x00, 0x01, 0x02, 0x12, 0x22, 0x03},
    {0x00, 0x01, 0x02, 0x03, 0x04, 0x14}, {0x00, 0x01, 0x02, 0x03, 0x04, 0x05}};

static const uint8_t FM6_ALG[32][6] = {
    {0xc1, 0x11, 0x11, 0x14, 0x01, 0x14}, {0x01, 0x11, 0x11, 0x14, 0xc1, 0x14}, {0xc1, 0x11, 0x14, 0x01, 0x11, 0x14},
    {0xc1, 0x11, 0x94, 0x01, 0x11, 0x14}, {0xc1, 0x14, 0x01, 0x14, 0x01, 0x14}, {0xc1, 0x94, 0x01, 0x14, 0x01, 0x14},
    {0xc1, 0x11, 0x05, 0x14, 0x01, 0x14}, {0x01, 0x11, 0xc5, 0x14, 0x01, 0x14}, {0x01, 0x11, 0x05, 0x14, 0xc1, 0x14},
    {0x01, 0x05, 0x14, 0xc1, 0x11, 0x14}, {0xc1, 0x05, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x05, 0x14, 0xc1, 0x14},
    {0xc1, 0x05, 0x05, 0x14, 0x01, 0x14}, {0xc1, 0x05, 0x11, 0x14, 0x01, 0x14}, {0x01, 0x05, 0x11, 0x14, 0xc1, 0x14},
    {0xc1, 0x11, 0x02, 0x25, 0x05, 0x14}, {0x01, 0x11, 0x02, 0x25, 0xc5, 0x14}, {0x01, 0x11, 0x11, 0xc5, 0x05, 0x14},
    {0xc1, 0x14, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x14, 0xc1, 0x14, 0x14}, {0x01, 0x14, 0x14, 0xc1, 0x14, 0x14},
    {0xc1, 0x14, 0x14, 0x14, 0x01, 0x14}, {0xc1, 0x14, 0x14, 0x01, 0x14, 0x04}, {0xc1, 0x14, 0x14, 0x14, 0x04, 0x04},
    {0xc1, 0x14, 0x14, 0x04, 0x04, 0x04}, {0xc1, 0x05, 0x14, 0x01, 0x14, 0x04}, {0x01, 0x05, 0x14, 0xc1, 0x14, 0x04},
    {0x04, 0xc1, 0x11, 0x14, 0x01, 0x14}, {0xc1, 0x14, 0x01, 0x14, 0x04, 0x04}, {0x04, 0xc1, 0x11, 0x14, 0x04, 0x04},
    {0xc1, 0x14, 0x04, 0x04, 0x04, 0x04}, {0xc4, 0x04, 0x04, 0x04, 0x04, 0x04}};

/* m[op] bit j: operator j modulates operator op (as fm6_routes). */
static void GetAlgRoutes(uint32_t a, uint8_t* m)
{
  const uint8_t* f = FM6_ALG[a & 31u];
  uint8_t bus[4] = {0, 0, 0, 0};
  for (uint32_t k = 0; k < 6u; k++)
  {
    uint32_t op = 5u - k, in = (f[k] >> 4) & 3u, o = f[k] & 3u;
    m[op] = in ? bus[in] : 0u;
    bus[o] = (uint8_t)(((f[k] & 0x08u) ? bus[o] : 0u) | 1u << op);
  }
}

static uint32_t GetAlgCarriers(uint32_t a)
{
  uint32_t r = 0;
  const uint8_t* f = FM6_ALG[a & 31u];
  for (uint32_t k = 0; k < 6u; k++)
    if ((f[k] & 3u) == 0)
      r |= 1u << (5u - k);
  return r;
}

/* the operator with the feedback loop (0..5), as fm6_fb_op. */
static uint32_t GetAlgFeedbackOp(uint32_t a)
{
  uint32_t k;
  for (k = 0; k < 5u && (FM6_ALG[a & 31u][5u - k] & 0xC0u) != 0xC0u; k++)
    ;
  return k;
}

/** The algorithm chart — Dexed-style routing with feedback loop and output bus.
 * Ports ui_graph.c:graph_fm6 to the widget. Click / wheel picks the algorithm. */
class AlgDiagram final : public IControl
{
public:
  explicit AlgDiagram(const IRECT& bounds)
  : IControl(bounds)
  {
    skfm6::LiveEgGraphs().push_back(this);
  }

  ~AlgDiagram() override
  {
    auto& v = skfm6::LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    const uint32_t sel = sk_host_selected_track();
    const int pE0 = sk_host_trk_param(sel, skdesk::kP_E0);
    const int curAlgByte = (int) sk_host_fm6_get_byte(kAlg) & 31;
    const int alg = (pE0 >= 1 && pE0 <= 32) ? (pE0 - 1) : curAlgByte;
    if (alg != curAlgByte)
      sk_host_fm6_set_byte(kAlg, (uint8_t) alg);

    g.FillRoundRect(skmint::kSurf, mRECT, 6.f);
    g.DrawRoundRect(IColor(90, skmint::kTheme.R, skmint::kTheme.G, skmint::kTheme.B), mRECT, 6.f, 0, 1.25f);

    /* The chart is designed on a 240 x 100 canvas (ui_graph.c). */
    const float cw = 240.f, ch = 104.f;
    const float s = std::min(mRECT.W() / cw, mRECT.H() / ch);
    const float ox = mRECT.MW() - cw * s * 0.5f;
    const float oy = mRECT.MH() - ch * s * 0.5f + 2.f * s;
    auto SX = [&](float x) { return ox + x * s; };
    auto SY = [&](float y) { return oy + y * s; };
    const float lw = std::max(1.f, s * 1.4f);

    auto vline = [&](float x, float ya, float yb, const IColor& c) {
      g.DrawLine(c, SX(x), SY(ya), SX(x), SY(yb), 0, lw);
    };
    auto hline = [&](float xa, float xb, float y, const IColor& c) {
      g.DrawLine(c, SX(xa), SY(y), SX(xb), SY(y), 0, lw);
    };
    auto dot = [&](float x, float y, const IColor& c) {
      g.FillCircle(c, SX(x), SY(y), std::max(1.5f, s * 1.4f));
    };

    uint8_t m[6];
    GetAlgRoutes((uint32_t) alg, m);
    const uint32_t car = GetAlgCarriers((uint32_t) alg);
    const uint32_t fbop = GetAlgFeedbackOp((uint32_t) alg);

    uint32_t top = 0, hi = 0;
    uint8_t fan[6] = {0, 0, 0, 0, 0, 0};
    for (int k = 0; k < 6; ++k)
    {
      const uint32_t col = FM6_CELL[alg][k] & 7u, row = FM6_CELL[alg][k] >> 4;
      hi = col > hi ? col : hi;
      top = row > top ? row : top;
      for (int j = 0; j < 6; ++j)
        fan[j] = (uint8_t)(fan[j] + ((m[k] >> j) & 1u));
    }

    const float BH = 17.f, BW = 21.f;
    const float bus = 50.f + (27.f + 23.f * (float) top) * 0.5f;
    float x[6], y[6];
    float cl = cw, cr = 0.f;
    for (int k = 0; k < 6; ++k)
    {
      x[k] = 120.f + (float)(FM6_CELL[alg][k] & 7u) * 24.f - (float) hi * 12.f;
      y[k] = bus - 6.f - BH - 23.f * (float)(FM6_CELL[alg][k] >> 4);
      if (car & (1u << k))
      {
        cl = x[k] < cl ? x[k] : cl;
        cr = x[k] > cr ? x[k] : cr;
      }
    }

    const IColor routeCol = skmint::kTheme;
    for (int k = 0; k < 6; ++k)
    {
      for (int j = 0; j < 6; ++j)
      {
        if ((m[k] >> j) & 1u)
        {
          /* down from j, across, down into k */
          const float jy = y[k] - 3.f;
          vline(x[j], y[j] + BH, jy, routeCol);
          hline(x[j], x[k], jy, routeCol);
          vline(x[k], jy, y[k], routeCol);
          if (fan[j] > 1u)
            dot(x[j], jy, routeCol);
          if (m[k] & (uint8_t)(m[k] - 1u))
            dot(x[k], jy, routeCol);
        }
      }
      if (car & (1u << k))
      {
        vline(x[k], y[k] + BH, bus, skmint::kTheme);
        if (x[k] != cl)
          dot(x[k], bus, skmint::kTheme);
      }
    }

    /* output bus and its arrow */
    hline(cl, cr + 24.f, bus, skmint::kTheme);
    g.DrawLine(skmint::kTheme, SX(cr + 20.f), SY(bus - 3.f), SX(cr + 23.f), SY(bus), 0, lw);
    g.DrawLine(skmint::kTheme, SX(cr + 20.f), SY(bus + 3.f), SX(cr + 23.f), SY(bus), 0, lw);

    /* feedback loop on its operator */
    {
      const float fx = x[fbop], fy = y[fbop];
      const uint8_t fb = sk_host_fm6_get_byte(kFb);
      const IColor fc = fb ? skmint::kAccent : skmint::kTheme;
      g.DrawLine(fc, SX(fx + 11.f), SY(fy + 5.f), SX(fx + 16.f), SY(fy + 5.f), 0, lw);
      g.DrawLine(fc, SX(fx + 16.f), SY(fy + 5.f), SX(fx + 16.f), SY(fy - 4.f), 0, lw);
      g.DrawLine(fc, SX(fx + 16.f), SY(fy - 4.f), SX(fx - 10.f), SY(fy - 4.f), 0, lw);
      g.DrawLine(fc, SX(fx - 10.f), SY(fy - 4.f), SX(fx - 10.f), SY(fy + 1.f), 0, lw);
    }

    for (int k = 0; k < 6; ++k)
    {
      const bool isCar = (car >> k) & 1u;
      const uint8_t ol = sk_host_fm6_get_byte(OpBase(k + 1) + kOl);
      const bool on = ol != 0;
      const IColor fill = (isCar && on) ? skmint::kTheme : skmint::kWell;
      const IRECT box(SX(x[k] - 10.f), SY(y[k]), SX(x[k] + 11.f), SY(y[k] + BH));
      g.FillRoundRect(fill, box, 3.f);
      g.DrawRoundRect(skmint::kTheme, box, 3.f, 0, 1.f);
      const IColor ink = (isCar && on) ? skmint::InkOn(skmint::kTheme)
                                       : (on ? skmint::kTheme : skmint::kWell);
      char n[2] = {(char)('1' + k), 0};
      g.DrawText(IText(std::max(9.f, s * 11.f), ink, skmint::kFont, EAlign::Center, EVAlign::Middle), n, box);
    }

    char lab[16];
    snprintf(lab, sizeof lab, "ALG %02d", alg + 1);
    g.DrawText(IText(14.f, skmint::kTheme, skmint::kFont, EAlign::Near, EVAlign::Top),
               lab, mRECT.GetPadded(-6.f));

    /* ALG 32 quick-pick: the all-carriers preset, one press instead of a 31-step sweep */
    const IRECT chip = ChipRect();
    const bool on32 = alg == 31;
    g.FillRoundRect(on32 ? skmint::kAccent : skmint::kWell, chip, 4.f);
    g.DrawRoundRect(on32 ? skmint::kAccent : skmint::kTheme, chip, 4.f, 0, 1.f);
    g.DrawText(IText(12.f, on32 ? skmint::InkOn(skmint::kAccent) : skmint::kText,
                     skmint::kFont, EAlign::Center, EVAlign::Middle), "32", chip);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (ChipRect().Contains(x, y))
    {
      const uint32_t sel = sk_host_selected_track();
      sk_host_fm6_set_byte(kAlg, 31);
      sk_host_set_trk_param(sel, skdesk::kP_E0, 32);
      sk_host_ui_pump();
      SetDirty(false);
      PulseEgGraphs();
      return;
    }
    mAlgMenu.Clear();
    const uint32_t sel = sk_host_selected_track();
    const int pE0 = sk_host_trk_param(sel, skdesk::kP_E0);
    const int curAlg = (pE0 >= 1 && pE0 <= 32) ? (pE0 - 1) : ((int) sk_host_fm6_get_byte(kAlg) & 31);
    for (int i = 0; i < 32; ++i)
    {
      char item[32];
      snprintf(item, sizeof item, "Algorithm %d", i + 1);
      mAlgMenu.AddItem(item);
    }
    mAlgMenu.SetChosenItemIdx(curAlg);
    if (GetUI())
    {
      skqwerty::release_all(GetUI());   /* SkQwerty.h: a native menu takes the key-ups while it is up */
      GetUI()->CreatePopupMenu(*this, mAlgMenu, mRECT);
    }
  }

  void OnPopupMenuSelection(IPopupMenu* pSelectedMenu, int valIdx) override
  {
    (void) valIdx;
    if (pSelectedMenu)
    {
      const int chosen = pSelectedMenu->GetChosenItemIdx();
      if (chosen >= 0 && chosen < 32)
      {
        const uint32_t sel = sk_host_selected_track();
        sk_host_fm6_set_byte(kAlg, (uint8_t) chosen);
        sk_host_set_trk_param(sel, skdesk::kP_E0, chosen + 1);
        sk_host_ui_pump();
        SetDirty(false);
        PulseEgGraphs();
      }
    }
  }

  void OnMouseWheel(float, float, const IMouseMod&, float d) override
  {
    const uint32_t sel = sk_host_selected_track();
    const int pE0 = sk_host_trk_param(sel, skdesk::kP_E0);
    const int curAlg = (pE0 >= 1 && pE0 <= 32) ? (pE0 - 1) : ((int) sk_host_fm6_get_byte(kAlg) & 31);
    const int next = std::clamp(curAlg + (d > 0.f ? 1 : -1), 0, 31);
    sk_host_fm6_set_byte(kAlg, (uint8_t) next);
    sk_host_set_trk_param(sel, skdesk::kP_E0, next + 1);
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
  }

private:
  /* the quick-pick chip: top-right of the chart, clear of the operator boxes */
  IRECT ChipRect() const
  {
    const float w = 40.f, h = 20.f, pad = 8.f;
    return IRECT(mRECT.R - w - pad, mRECT.T + pad, mRECT.R - pad, mRECT.T + pad + h);
  }

  IPopupMenu mAlgMenu;
};

using AlgGrid = AlgDiagram;

/** "OPERATOR n" header for the middle column. */
class OpHeader final : public IControl
{
public:
  explicit OpHeader(const IRECT& bounds)
  : IControl(bounds)
  {
  }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(skmint::kBg, mRECT, 3.f);
    g.DrawRoundRect(skmint::kTheme, mRECT, 3.f, 0, 1.f);
    char t[32];
    snprintf(t, sizeof t, "OPERATOR %d", SelOp());
    g.DrawText(IText(14.f, skmint::kTheme, skmint::kFont, EAlign::Near, EVAlign::Middle),
               t, mRECT.GetPadded(-8.f));
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}
};

/** A titled module panel (SkMint surface + accent title). */
class DeskPanel final : public IControl
{
public:
  DeskPanel(const IRECT& bounds, const char* title)
  : IControl(bounds)
  , mTitle(title ? title : "")
  {
  }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(skmint::kSurf, mRECT, 6.f);
    g.DrawRoundRect(IColor(90, skmint::kTheme.R, skmint::kTheme.G, skmint::kTheme.B), mRECT, 6.f, 0, 1.25f);
    if (!mTitle.empty())
      g.DrawText(IText(12.f, skmint::kAccent, skmint::kFont, EAlign::Near, EVAlign::Top),
                 mTitle.c_str(), mRECT.GetPadded(-8.f).GetFromTop(14.f));
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}

private:
  std::string mTitle;
};

/** The 10-character patch name (FP_NAME..FP_NAME+9). */
class PatchName final : public IControl
{
public:
  explicit PatchName(const IRECT& bounds)
  : IControl(bounds)
  {
  }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(skmint::kBg, mRECT, 3.f);
    g.DrawRoundRect(skmint::kTheme, mRECT, 3.f, 0, 1.f);
    char nm[11];
    for (int i = 0; i < 10; ++i)
    {
      const uint8_t c = sk_host_fm6_get_byte(kName + (uint32_t) i);
      nm[i] = (c >= 32u && c <= 126u) ? (char) c : ' ';
    }
    nm[10] = 0;
    for (int i = 9; i >= 0 && nm[i] == ' '; --i)
      nm[i] = 0;
    g.DrawText(IText(14.f, skmint::kInk, skmint::kFont, EAlign::Center, EVAlign::Middle), nm, mRECT);
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}
};

/* ------------------------------------------------------- FM / FM-X mode --- */

/** Mode strip at the top of the Left column:
 * - FM (DX7) teal badge + "-> FM-X" promote button + "INIT" chip
 * - FM-X (8-OP) amber badge + "-> FM..." converter button + "INIT" chip */
class FmModeStrip final : public IControl
{
public:
  FmModeStrip(const IRECT& bounds, std::function<void()> onModeChanged,
              std::function<void()> onConvertToDx7 = {})
  : IControl(bounds)
  , mOnModeChanged(std::move(onModeChanged))
  , mOnConvertToDx7(std::move(onConvertToDx7))
  {
  }

  void Draw(IGraphics& g) override
  {
    const bool fmx = sk_host_fm_is_fmx() != 0;
    const IRECT badge = BadgeRect();
    const IRECT act = ActionRect();
    const IRECT init = InitRect();

    const IColor badgeCol = fmx ? FmxBadgeColor() : FmBadgeColor();
    g.FillRoundRect(badgeCol, badge, 4.f);
    g.DrawText(IText(std::min(11.f, badge.H() * 0.62f), skmint::InkOn(badgeCol),
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               fmx ? "FM-X (8-OP)" : "FM (DX7)", badge);

    const IColor actCol = fmx ? FmBadgeColor() : FmxBadgeColor();
    g.FillRoundRect(skmint::kWell, act, 4.f);
    g.DrawRoundRect(actCol, act, 4.f, 0, 1.25f);
    g.DrawText(IText(std::min(10.5f, act.H() * 0.58f), actCol,
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               fmx ? "-> FM..." : "-> FM-X", act);

    g.FillRoundRect(skmint::kWell, init, 4.f);
    g.DrawRoundRect(skmint::kTheme, init, 4.f, 0, 1.f);
    g.DrawText(IText(std::min(10.5f, init.H() * 0.58f), skmint::kText,
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               "INIT", init);
  }

  void OnMouseDown(float x, float y, const IMouseMod&) override
  {
    const bool fmx = sk_host_fm_is_fmx() != 0;
    if (InitRect().Contains(x, y))
    {
      if (fmx)
        sk_host_fmx_init_voice();
      else
        sk_host_fm6_init_voice();
      sk_host_ui_pump();
      PulseEgGraphs();
      if (GetUI())
        GetUI()->SetAllControlsDirty();
      SetDirty(false);
      return;
    }
    if (ActionRect().Contains(x, y))
    {
      if (fmx)
      {
        if (mOnConvertToDx7)
        {
          auto convCb = mOnConvertToDx7;
          convCb();
          return;
        }
        auto modeCb = mOnModeChanged;
        sk_host_fm_set_mode(FM_MODE_DX7);
        sk_host_ui_pump();
        PulseEgGraphs();
        if (modeCb)
          modeCb();
        return;
      }
      auto modeCb = mOnModeChanged;
      sk_host_fm_promote_dx7_to_fmx();
      sk_host_ui_pump();
      PulseEgGraphs();
      if (modeCb)
        modeCb();
      return;
    }
  }

private:
  IRECT BadgeRect() const { return mRECT.GetFromLeft(mRECT.W() * 0.46f).GetPadded(-1.f); }
  IRECT ActionRect() const
  {
    const float x0 = mRECT.L + mRECT.W() * 0.46f;
    const float x1 = mRECT.L + mRECT.W() * 0.78f;
    return IRECT(x0, mRECT.T, x1, mRECT.B).GetPadded(-1.f);
  }
  IRECT InitRect() const { return mRECT.GetFromRight(mRECT.W() * 0.22f).GetPadded(-1.f); }

  std::function<void()> mOnModeChanged;
  std::function<void()> mOnConvertToDx7;
};

/* ----------------------------------------------------------- FM-X names --- */

static const char* const kFmxSpecShort[8] = {"SIN", "A1", "A2", "O1", "O2", "R1", "R2", nullptr};
static const char* const kFmxSpecFull[8]  = {"Sine", "All1", "All2", "Odd1", "Odd2", "Res1", "Res2", nullptr};
static const char* const kFmxLfoWaves[7]  = {"SINE", "TRI", "SAW DN", "SAW UP", "SQR", "S&H", nullptr};
static const char* const kFmxFilterTypes[23] = {
  "LPF24D", "LPF24A", "LPF18", "LPF18s", "LPF12", "LPF6",
  "HPF24D", "HPF12",
  "BPF12D", "BPF6", "BPFw",
  "BEF12", "BEF6",
  "DualLP", "DualHP", "DualBP", "DualBE",
  "LP12+H", "LP6+H", "LP+BP", "BP+BP",
  "THRU", nullptr
};

/* --------------------------------------------------------- FM-X controls -- */

/** Compact titled module panel for FM-X right column (amber accent title). */
class FmxDeskPanel final : public IControl
{
public:
  FmxDeskPanel(const IRECT& bounds, const char* title)
  : IControl(bounds)
  , mTitle(title ? title : "")
  {
  }

  void Draw(IGraphics& g) override
  {
    const IColor& amb = FmxBadgeColor();
    g.FillRoundRect(skmint::kSurf, mRECT, 6.f);
    g.DrawRoundRect(IColor(110, amb.R, amb.G, amb.B), mRECT, 6.f, 0, 1.25f);
    if (!mTitle.empty())
      g.DrawText(IText(10.5f, amb, skmint::kFont, EAlign::Near, EVAlign::Top),
                 mTitle.c_str(), IRECT(mRECT.L + 7.f, mRECT.T + 2.f, mRECT.R - 6.f, mRECT.T + 14.f));
  }

  void OnMouseDown(float, float, const IMouseMod&) override {}

private:
  std::string mTitle;
};

/** Parameter knob for FM-X globals (op=-1) and per-operator params (op=FmxSelOp()). */
class FmxKnob final : public IControl
{
public:
  FmxKnob(const IRECT& bounds, int paramId, const char* label, float labelPt,
          bool opRel, int minVal, int maxVal, int dispOffset = 0,
          const char* const* names = nullptr, int defVal = 0)
  : IControl(bounds)
  , mId(paramId)
  , mLabel(label ? label : "")
  , mLabelPt(labelPt)
  , mOpRel(opRel)
  , mMin(minVal)
  , mMax(maxVal)
  , mDispOffset(dispOffset)
  , mNames(names)
  , mDefault(std::clamp(defVal, minVal, maxVal))
  {
    Sync();
  }

  int OpIdx() const { return mOpRel ? std::clamp(FmxSelOp(), 0, 7) : -1; }

  void Sync()
  {
    if (mDragging)
      return;
    const int span = std::max(1, mMax - mMin);
    const int raw = std::clamp(sk_host_fmx_get_param(OpIdx(), mId), mMin, mMax);
    mValue = std::clamp((double)(raw - mMin) / (double) span, 0.0, 1.0);
  }

  void Draw(IGraphics& g) override
  {
    Sync();
    const bool hasLabel = !mLabel.empty();
    const float labH = hasLabel ? std::min(fm6layout::kLabelH, mRECT.H() * 0.34f) : 0.f;
    const IRECT dial = hasLabel ? mRECT.GetReducedFromTop(labH) : mRECT;
    const float side = std::min(dial.W(), dial.H()) * 0.96f;
    if (side <= 4.f)
      return;
    const IRECT ring = dial.GetCentredInside(side);
    const IColor& amb = FmxBadgeColor();
    g.FillEllipse(skmint::kWell, ring);
    g.DrawEllipse(IColor(175, amb.R, amb.G, amb.B), ring, 0, 1.25f);
    const float cx = ring.MW(), cy = ring.MH(), r = ring.W() * 0.36f;
    const float angle = -135.f + (float) mValue * 270.f;
    g.DrawRadialLine(amb, cx, cy, angle, 0.f, r, nullptr, std::max(1.5f, side * 0.05f));

    const int raw = std::clamp(sk_host_fmx_get_param(OpIdx(), mId), mMin, mMax);
    char vstr[20];
    const char* nm = (mNames && raw >= 0) ? NamedValue(mNames, (uint8_t) raw) : nullptr;
    if (nm)
      snprintf(vstr, sizeof vstr, "%s", nm);
    else if (mMin < 0 || mDispOffset < 0)
      snprintf(vstr, sizeof vstr, "%+d", raw + mDispOffset);
    else
      snprintf(vstr, sizeof vstr, "%d", raw + mDispOffset);

    const float vpt = nm ? std::min(9.5f, side * 0.30f) : std::min(11.5f, side * 0.35f);
    g.DrawText(IText(vpt, skmint::kInk, skmint::kFont, EAlign::Center, EVAlign::Middle),
               vstr, ring);

    if (hasLabel)
      g.DrawText(IText(std::min(mLabelPt, labH - 0.5f), skmint::kText, skmint::kFont,
                       EAlign::Center, EVAlign::Middle),
                 mLabel.c_str(), mRECT.GetFromTop(labH));
  }

  void OnMouseDown(float, float, const IMouseMod& mod) override
  {
    if (mod.R && mNames && GetUI())
    {
      mMenu.Clear();
      const int cur = std::clamp(sk_host_fmx_get_param(OpIdx(), mId), mMin, mMax);
      for (int i = 0; mNames[i]; ++i)
        mMenu.AddItem(mNames[i]);
      mMenu.SetChosenItemIdx(cur - mMin);
      skqwerty::release_all(GetUI());
      GetUI()->CreatePopupMenu(*this, mMenu, mRECT);
      return;
    }
    mDragging = true;
  }

  void OnPopupMenuSelection(IPopupMenu* pSelectedMenu, int) override
  {
    if (!pSelectedMenu)
      return;
    const int chosen = pSelectedMenu->GetChosenItemIdx();
    if (chosen >= 0)
    {
      const int v = std::clamp(mMin + chosen, mMin, mMax);
      sk_host_fmx_set_param(OpIdx(), mId, v);
      sk_host_ui_pump();
      Sync();
      SetDirty(false);
      PulseEgGraphs();
      if (GetUI())
        GetUI()->SetAllControlsDirty();
    }
  }

  void OnMouseUp(float, float, const IMouseMod&) override
  {
    mDragging = false;
    Sync();
    SetDirty(false);
  }

  void OnMouseDrag(float, float, float, float dY, const IMouseMod& mod) override
  {
    if (!mDragging)
      return;
    const int span = std::max(1, mMax - mMin);
    const double sens = mod.S ? 0.0025 : 0.008;
    mValue = std::clamp(mValue - (double) dY * sens, 0.0, 1.0);
    const int v = std::clamp(mMin + (int) std::lround(mValue * (double) span), mMin, mMax);
    sk_host_fmx_set_param(OpIdx(), mId, v);
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
  }

  void OnMouseWheel(float, float, const IMouseMod& mod, float d) override
  {
    const int cur = std::clamp(sk_host_fmx_get_param(OpIdx(), mId), mMin, mMax);
    const int span = std::max(1, mMax - mMin);
    const int step = (mNames || mod.S || span <= 32) ? 1 : std::max(1, span / 48);
    const int next = std::clamp(cur + (d > 0.f ? step : -step), mMin, mMax);
    sk_host_fmx_set_param(OpIdx(), mId, next);
    sk_host_ui_pump();
    Sync();
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

  void OnMouseDblClick(float, float, const IMouseMod&) override
  {
    sk_host_fmx_set_param(OpIdx(), mId, mDefault);
    sk_host_ui_pump();
    Sync();
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

private:
  int mId = 0;
  double mValue = 0.0;
  std::string mLabel;
  float mLabelPt = 10.f;
  bool mOpRel = false;
  int mMin = 0;
  int mMax = 99;
  int mDispOffset = 0;
  const char* const* mNames = nullptr;
  int mDefault = 0;
  bool mDragging = false;
  IPopupMenu mMenu;
};

/** 0/1 parameter toggle for FM-X (e.g. LFO KEY sync). */
class FmxToggle final : public IControl
{
public:
  FmxToggle(const IRECT& bounds, int paramId, const char* prefix, const char* onLabel, bool opRel = false)
  : IControl(bounds)
  , mId(paramId)
  , mPrefix(prefix ? prefix : "")
  , mOnLabel(onLabel ? onLabel : "ON")
  , mOpRel(opRel)
  {
  }

  int OpIdx() const { return mOpRel ? std::clamp(FmxSelOp(), 0, 7) : -1; }

  void Draw(IGraphics& g) override
  {
    const bool on = sk_host_fmx_get_param(OpIdx(), mId) != 0;
    const IColor& amb = FmxBadgeColor();
    g.FillRoundRect(on ? amb : skmint::kWell, mRECT, 3.f);
    g.DrawRoundRect(amb, mRECT, 3.f, 0, 1.f);
    char t[28];
    snprintf(t, sizeof t, "%s %s", mPrefix.c_str(), on ? mOnLabel.c_str() : "OFF");
    g.DrawText(IText(std::min(10.5f, mRECT.H() * 0.65f), on ? skmint::InkOn(amb) : skmint::kText,
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               t, mRECT);
  }

  void OnMouseDown(float, float, const IMouseMod&) override
  {
    const int op = OpIdx();
    sk_host_fmx_set_param(op, mId, sk_host_fmx_get_param(op, mId) ? 0 : 1);
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
  }

private:
  int mId = 0;
  std::string mPrefix;
  std::string mOnLabel;
  bool mOpRel = false;
};

/** FM-X RATIO / FIXED toggle (FMX_OP_FREQ_MODE: 0 = ratio, 1 = fixed). */
class FmxModeToggle final : public IControl
{
public:
  explicit FmxModeToggle(const IRECT& bounds)
  : IControl(bounds)
  {
  }

  void Draw(IGraphics& g) override
  {
    const bool fixed = sk_host_fmx_get_param(std::clamp(FmxSelOp(), 0, 7), FMX_OP_FREQ_MODE) != 0;
    const IColor& amb = FmxBadgeColor();
    const IRECT a = mRECT.GetFromLeft(mRECT.W() * 0.5f).GetPadded(-1.f);
    const IRECT b = mRECT.GetFromRight(mRECT.W() * 0.5f).GetPadded(-1.f);
    g.FillRoundRect(!fixed ? amb : skmint::kWell, a, 3.f);
    g.FillRoundRect(fixed ? amb : skmint::kWell, b, 3.f);
    const float pt = std::min(10.5f, mRECT.H() * 0.58f);
    g.DrawText(IText(pt, !fixed ? skmint::InkOn(amb) : skmint::kText,
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               "RATIO", a);
    g.DrawText(IText(pt, fixed ? skmint::InkOn(amb) : skmint::kText,
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               "FIXED", b);
  }

  void OnMouseDown(float x, float, const IMouseMod&) override
  {
    const int op = std::clamp(FmxSelOp(), 0, 7);
    sk_host_fmx_set_param(op, FMX_OP_FREQ_MODE, x < mRECT.MW() ? 0 : 1);
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
  }
};

/** FM-X selected operator header ("OP 1 .. OP 8" + quick ON/MUTE toggle). */
class FmxOpHeader final : public IControl
{
public:
  explicit FmxOpHeader(const IRECT& bounds)
  : IControl(bounds)
  {
    LiveEgGraphs().push_back(this);
  }

  ~FmxOpHeader() override
  {
    auto& v = LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    const int op = std::clamp(FmxSelOp(), 0, 7);
    const bool on = sk_host_fmx_get_param(op, FMX_OP_ENABLED) != 0;
    const IColor& amb = FmxBadgeColor();
    g.FillRoundRect(skmint::kBg, mRECT, 3.f);
    g.DrawRoundRect(on ? amb : skmint::kDim, mRECT, 3.f, 0, 1.f);
    char t[24];
    snprintf(t, sizeof t, "OP %d", op + 1);
    const IRECT chip = MuteChipRect();
    g.DrawText(IText(std::min(13.f, mRECT.H() * 0.68f), on ? amb : skmint::kMid,
                     skmint::kFont, EAlign::Near, EVAlign::Middle),
               t, IRECT(mRECT.L + 6.f, mRECT.T, chip.L - 2.f, mRECT.B));
    g.FillRoundRect(on ? amb : skmint::kWell, chip, 3.f);
    g.DrawText(IText(std::min(9.5f, chip.H() * 0.65f), on ? skmint::InkOn(amb) : skmint::kMid,
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               on ? "ON" : "MUTE", chip);
  }

  void OnMouseDown(float, float, const IMouseMod&) override
  {
    const int op = std::clamp(FmxSelOp(), 0, 7);
    sk_host_fmx_set_param(op, FMX_OP_ENABLED, sk_host_fmx_get_param(op, FMX_OP_ENABLED) ? 0 : 1);
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

private:
  IRECT MuteChipRect() const
  {
    const float w = std::min(36.f, mRECT.W() * 0.42f);
    return mRECT.GetFromRight(w).GetPadded(-2.f);
  }
};

/** FM-X Spectral Form selector pill (Sine / All1 / All2 / Odd1 / Odd2 / Res1 / Res2). */
class FmxSpecSelector final : public IControl
{
public:
  explicit FmxSpecSelector(const IRECT& bounds)
  : IControl(bounds)
  {
    LiveEgGraphs().push_back(this);
  }

  ~FmxSpecSelector() override
  {
    auto& v = LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    const int op = std::clamp(FmxSelOp(), 0, 7);
    const int form = std::clamp(sk_host_fmx_get_param(op, FMX_OP_SPEC_FORM), 0, 6);
    const IColor& amb = FmxBadgeColor();
    g.FillRoundRect(skmint::kWell, mRECT, 3.f);
    g.DrawRoundRect(form ? amb : skmint::kTheme, mRECT, 3.f, 0, 1.f);
    char txt[32];
    snprintf(txt, sizeof txt, "SPEC: %s", kFmxSpecFull[form]);
    g.DrawText(IText(std::min(11.f, mRECT.H() * 0.60f), form ? amb : skmint::kText,
                     skmint::kFont, EAlign::Center, EVAlign::Middle),
               txt, mRECT);
  }

  void OnMouseDown(float, float, const IMouseMod& mod) override
  {
    const int op = std::clamp(FmxSelOp(), 0, 7);
    const int cur = std::clamp(sk_host_fmx_get_param(op, FMX_OP_SPEC_FORM), 0, 6);
    if (mod.R)
    {
      sk_host_fmx_set_param(op, FMX_OP_SPEC_FORM, (cur + 1) % 7);
      sk_host_ui_pump();
      SetDirty(false);
      PulseEgGraphs();
      return;
    }
    mMenu.Clear();
    for (int i = 0; i < 7; ++i)
      mMenu.AddItem(kFmxSpecFull[i]);
    mMenu.SetChosenItemIdx(cur);
    if (GetUI())
    {
      skqwerty::release_all(GetUI());
      GetUI()->CreatePopupMenu(*this, mMenu, mRECT);
    }
  }

  void OnPopupMenuSelection(IPopupMenu* pSelectedMenu, int) override
  {
    if (!pSelectedMenu)
      return;
    const int chosen = pSelectedMenu->GetChosenItemIdx();
    if (chosen >= 0 && chosen < 7)
    {
      sk_host_fmx_set_param(std::clamp(FmxSelOp(), 0, 7), FMX_OP_SPEC_FORM, chosen);
      sk_host_ui_pump();
      SetDirty(false);
      PulseEgGraphs();
      if (GetUI())
        GetUI()->SetAllControlsDirty();
    }
  }

  void OnMouseWheel(float, float, const IMouseMod&, float d) override
  {
    const int op = std::clamp(FmxSelOp(), 0, 7);
    const int cur = std::clamp(sk_host_fmx_get_param(op, FMX_OP_SPEC_FORM), 0, 6);
    const int next = std::clamp(cur + (d > 0.f ? 1 : -1), 0, 6);
    sk_host_fmx_set_param(op, FMX_OP_SPEC_FORM, next);
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

private:
  IPopupMenu mMenu;
};

/** Live FM-X spectral waveform glyph driven by Spectral Form, Skirt (0..7), and Res (0..99). */
class FmxSpecGlyph final : public IControl
{
public:
  explicit FmxSpecGlyph(const IRECT& bounds)
  : IControl(bounds)
  {
    LiveEgGraphs().push_back(this);
  }

  ~FmxSpecGlyph() override
  {
    auto& v = LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    const int op = std::clamp(FmxSelOp(), 0, 7);
    const int form = std::clamp(sk_host_fmx_get_param(op, FMX_OP_SPEC_FORM), 0, 6);
    const int skirt = std::clamp(sk_host_fmx_get_param(op, FMX_OP_SPEC_SKIRT), 0, 7);
    const int res = std::clamp(sk_host_fmx_get_param(op, FMX_OP_SPEC_RES), 0, 99);
    const IColor& amb = FmxBadgeColor();

    g.FillRect(skmint::kBg, mRECT);
    g.DrawRect(IColor(140, amb.R, amb.G, amb.B), mRECT);

    const IRECT plot = mRECT.GetPadded(-4.f);
    if (plot.W() <= 6.f || plot.H() <= 6.f)
      return;
    const float yc = plot.MH();
    g.DrawLine(IColor(55, amb.R, amb.G, amb.B), plot.L, yc, plot.R, yc, 0, 1.f);

    static constexpr int kN = 48;
    float ys[kN];
    float peak = 0.001f;
    const float kTwoPi = 6.283185307f;
    const float skNorm = (float) skirt / 7.f;      /* 0 = narrow/steep, 1 = wide/bright */
    const float resHarm = 1.f + (float) res * 0.14f;
    const float bw = 0.8f + skNorm * 2.8f;

    for (int i = 0; i < kN; ++i)
    {
      const float t = kTwoPi * (float) i / (float)(kN - 1);
      float s = 0.f;
      if (form == FMX_SPEC_SINE)
      {
        s = std::sin(t);
      }
      else if (form == FMX_SPEC_ALL1 || form == FMX_SPEC_ALL2)
      {
        const float tilt = (form == FMX_SPEC_ALL1 ? 1.55f : 1.15f) - skNorm * 0.90f;
        const float ph = (form == FMX_SPEC_ALL2) ? 0.55f : 0.f;
        for (int h = 1; h <= 14; ++h)
          s += std::sin((float) h * t + ph * (float)(h - 1)) / std::pow((float) h, tilt);
      }
      else if (form == FMX_SPEC_ODD1 || form == FMX_SPEC_ODD2)
      {
        const float tilt = (form == FMX_SPEC_ODD1 ? 1.55f : 1.10f) - skNorm * 0.88f;
        for (int h = 1; h <= 15; h += 2)
        {
          const float sgn = (form == FMX_SPEC_ODD2 && ((h - 1) & 2)) ? -1.f : 1.f;
          s += sgn * std::sin((float) h * t) / std::pow((float) h, tilt);
        }
      }
      else /* FMX_SPEC_RES1 (all) / FMX_SPEC_RES2 (odd) */
      {
        const int step = (form == FMX_SPEC_RES2) ? 2 : 1;
        s = 0.45f * std::sin(t);
        for (int h = 1; h <= 16; h += step)
        {
          const float d = ((float) h - resHarm) / bw;
          const float w = 1.f / (1.f + d * d);
          s += w * std::sin((float) h * t);
        }
      }
      ys[i] = s;
      const float a = std::fabs(s);
      if (a > peak)
        peak = a;
    }

    const float amp = plot.H() * 0.42f / peak;
    for (int i = 0; i < kN - 1; ++i)
    {
      const float x0 = plot.L + plot.W() * ((float) i / (float)(kN - 1));
      const float x1 = plot.L + plot.W() * ((float)(i + 1) / (float)(kN - 1));
      g.DrawLine(amb, x0, yc - ys[i] * amp, x1, yc - ys[i + 1] * amp, 0, 1.65f);
    }

    char cap[24];
    if (form == FMX_SPEC_SINE)
      snprintf(cap, sizeof cap, "%s", kFmxSpecShort[form]);
    else
      snprintf(cap, sizeof cap, "%s S%d R%d", kFmxSpecShort[form], skirt, res);
    g.DrawText(IText(8.5f, skmint::kText, skmint::kFont, EAlign::Near, EVAlign::Top),
               cap, IRECT(mRECT.L + 3.f, mRECT.T + 1.f, mRECT.R - 3.f, mRECT.T + 11.f));
  }

  void OnMouseDown(float, float, const IMouseMod&) override
  {
    const int op = std::clamp(FmxSelOp(), 0, 7);
    const int cur = std::clamp(sk_host_fmx_get_param(op, FMX_OP_SPEC_FORM), 0, 6);
    sk_host_fmx_set_param(op, FMX_OP_SPEC_FORM, (cur + 1) % 7);
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

  void OnMouseWheel(float, float, const IMouseMod&, float d) override
  {
    const int op = std::clamp(FmxSelOp(), 0, 7);
    const int cur = std::clamp(sk_host_fmx_get_param(op, FMX_OP_SPEC_FORM), 0, 6);
    sk_host_fmx_set_param(op, FMX_OP_SPEC_FORM, std::clamp(cur + (d > 0.f ? 1 : -1), 0, 6));
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }
};

/** Compact FM-X operator select card (OP1..OP8): level bar, spectral tag, enable/mute toggle. */
class FmxOpSelectButton final : public IControl
{
public:
  FmxOpSelectButton(const IRECT& bounds, int op0to7)
  : IControl(bounds)
  , mOp(std::clamp(op0to7, 0, 7))
  {
    LiveEgGraphs().push_back(this);
  }

  ~FmxOpSelectButton() override
  {
    auto& v = LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    const bool sel = (FmxSelOp() == mOp);
    const bool enabled = sk_host_fmx_get_param(mOp, FMX_OP_ENABLED) != 0;
    const int lvl = std::clamp(sk_host_fmx_get_param(mOp, FMX_OP_LEVEL), 0, 99);
    const int form = std::clamp(sk_host_fmx_get_param(mOp, FMX_OP_SPEC_FORM), 0, 6);
    const IColor& amb = FmxBadgeColor();

    g.FillRoundRect(enabled ? skmint::kWell : skmint::kBg, mRECT, 4.f);
    g.DrawRoundRect(sel ? amb : (enabled ? skmint::kTheme : skmint::kDim), mRECT, 4.f, 0, sel ? 2.f : 1.f);

    /* Top strip: OP1..OP8 on left + clickable enable/mute dot on right */
    const float topH = std::min(13.f, mRECT.H() * 0.36f);
    const IRECT topR = mRECT.GetFromTop(topH);
    char opTxt[8];
    snprintf(opTxt, sizeof opTxt, "OP%d", mOp + 1);
    g.DrawText(IText(std::min(11.f, topH - 1.f), enabled ? skmint::kText : skmint::kDim,
                     skmint::kFont, EAlign::Near, EVAlign::Middle),
               opTxt, IRECT(topR.L + 4.f, topR.T, topR.R - 14.f, topR.B));

    const IRECT dotR = MuteRect();
    const float dotRad = std::max(2.5f, std::min(4.f, dotR.H() * 0.32f));
    g.FillCircle(enabled ? amb : skmint::kDim, dotR.MW(), dotR.MH(), dotRad);

    /* Middle strip: spectral tag + level number */
    const float midH = std::min(11.f, mRECT.H() * 0.32f);
    const IRECT midR(mRECT.L + 4.f, topR.B, mRECT.R - 4.f, topR.B + midH);
    g.DrawText(IText(std::min(9.f, midH - 0.5f), form ? amb : skmint::kMid,
                     skmint::kFont, EAlign::Near, EVAlign::Middle),
               kFmxSpecShort[form], midR);
    char lvTxt[8];
    snprintf(lvTxt, sizeof lvTxt, "%d", lvl);
    g.DrawText(IText(std::min(9.f, midH - 0.5f), enabled ? skmint::kText : skmint::kDim,
                     skmint::kFont, EAlign::Far, EVAlign::Middle),
               lvTxt, midR);

    /* Bottom strip: output level meter */
    const float meterH = std::max(3.f, std::min(5.f, mRECT.H() * 0.16f));
    const IRECT meter(mRECT.L + 4.f, mRECT.B - meterH - 3.f, mRECT.R - 4.f, mRECT.B - 3.f);
    g.FillRoundRect(skmint::kSurf, meter, 2.f);
    const float frac = std::clamp((float) lvl / 99.f, 0.f, 1.f);
    if (frac > 0.f)
      g.FillRoundRect(enabled ? amb : skmint::kDim,
                      IRECT(meter.L, meter.T, meter.L + meter.W() * frac, meter.B), 2.f);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (mod.R || MuteRect().Contains(x, y))
    {
      sk_host_fmx_set_param(mOp, FMX_OP_ENABLED, sk_host_fmx_get_param(mOp, FMX_OP_ENABLED) ? 0 : 1);
      sk_host_ui_pump();
      PulseEgGraphs();
      if (GetUI())
        GetUI()->SetAllControlsDirty();
      SetDirty(false);
      return;
    }
    FmxSelOp() = mOp;
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
    SetDirty(false);
  }

private:
  IRECT MuteRect() const
  {
    const float s = std::min(15.f, mRECT.H() * 0.42f);
    return IRECT(mRECT.R - s - 2.f, mRECT.T + 1.f, mRECT.R - 1.f, mRECT.T + 1.f + s);
  }

  int mOp = 0;
};

/** Interactive FM-X AEG graph (Hold / Attack / Decay1 / Decay2 / Release + 4 levels). */
class FmxAegGraph final : public IControl
{
public:
  explicit FmxAegGraph(const IRECT& bounds)
  : IControl(bounds)
  {
    LiveEgGraphs().push_back(this);
  }

  ~FmxAegGraph() override
  {
    auto& v = LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    LayoutPoints();
    const IColor& amb = FmxBadgeColor();
    g.FillRect(skmint::kBg, mRECT);
    g.DrawRect(IColor(140, amb.R, amb.G, amb.B), mRECT);

    /* Subtle hold region highlight from xStart to mX[0] */
    if (mX[0] > mPlot.L + 1.f)
    {
      g.FillRect(IColor(28, amb.R, amb.G, amb.B), IRECT(mPlot.L, mPlot.T, mX[0], mPlot.B));
      g.DrawLine(IColor(160, amb.R, amb.G, amb.B), mPlot.L, mY[0], mX[0], mY[0], 0, 1.5f);
    }

    for (int i = 0; i < 4; ++i)
    {
      const float midX = (mX[i] + mX[i + 1]) * 0.5f;
      g.DrawLine(IColor(35, amb.R, amb.G, amb.B),
                 midX, mPlot.B, midX, (mY[i] + mY[i + 1]) * 0.5f, 0, 1.f);
      g.DrawLine(amb, mX[i], mY[i], mX[i + 1], mY[i + 1], 0, 2.f);
    }
    if (mX[4] < mPlot.R)
      g.DrawLine(amb, mX[4], mY[4], mPlot.R, mY[4], 0, 1.25f);

    for (int i = 0; i < 5; ++i)
    {
      const bool hot = (mDragPt == i) || (mHoverPt == i);
      g.FillCircle(hot ? skmint::kInk : amb, mX[i], mY[i], hot ? 4.2f : 2.8f);
      if (hot)
        g.DrawCircle(amb, mX[i], mY[i], 4.2f, 0, 1.25f);
    }

    g.DrawText(IText(8.5f, skmint::kMid, skmint::kFont, EAlign::Far, EVAlign::Top),
               "AEG  H·A·D1·D2·R", IRECT(mRECT.L + 4.f, mRECT.T + 1.f, mRECT.R - 4.f, mRECT.T + 11.f));
  }

  void OnMouseOver(float x, float y, const IMouseMod&) override
  {
    LayoutPoints();
    const int hit = HitTest(x, y);
    if (hit != mHoverPt)
    {
      mHoverPt = hit;
      SetDirty(false);
    }
  }

  void OnMouseOut() override
  {
    if (mHoverPt >= 0)
    {
      mHoverPt = -1;
      SetDirty(false);
    }
  }

  void OnMouseDown(float x, float y, const IMouseMod&) override
  {
    LayoutPoints();
    mDragPt = HitTest(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float, float, const IMouseMod&) override
  {
    mDragPt = -1;
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

  void OnMouseDrag(float x, float y, float, float, const IMouseMod&) override
  {
    if (mDragPt < 0)
      return;
    LayoutPoints();
    const int op = std::clamp(FmxSelOp(), 0, 7);
    const int lv = (int) std::lround(LevelFromY(y));
    static const int kLvlIds[4] = {FMX_OP_AEG_AL, FMX_OP_AEG_D1L, FMX_OP_AEG_D2L, FMX_OP_AEG_RL};
    static const int kTimIds[4] = {FMX_OP_AEG_AT, FMX_OP_AEG_D1T, FMX_OP_AEG_D2T, FMX_OP_AEG_RT};

    if (mDragPt == 0)
    {
      /* Handle 0: horizontal = Hold Time (HT), vertical = RL baseline */
      const float hw = std::clamp(x - mPlot.L, 0.f, mPlot.W() * 0.16f);
      const int ht = (int) std::lround(std::clamp(hw / std::max(1.f, mPlot.W() * 0.16f), 0.f, 1.f) * 99.f);
      sk_host_fmx_set_param(op, FMX_OP_AEG_HT, ht);
      sk_host_fmx_set_param(op, FMX_OP_AEG_RL, lv);
    }
    else
    {
      const int seg = mDragPt - 1;
      sk_host_fmx_set_param(op, kLvlIds[seg], lv);
      const float prevX = mX[mDragPt - 1];
      const float w = std::clamp(x - prevX, mPlot.W() * 0.05f, mPlot.W() * 0.24f);
      const float tNorm = (w / std::max(1.f, mPlot.W()) - 0.05f) / 0.19f;
      sk_host_fmx_set_param(op, kTimIds[seg], (int) std::lround(std::clamp(tNorm, 0.f, 1.f) * 99.f));
    }
    sk_host_ui_pump();
    LayoutPoints();
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

private:
  void LayoutPoints()
  {
    const int op = std::clamp(FmxSelOp(), 0, 7);
    const float ht  = (float) std::clamp(sk_host_fmx_get_param(op, FMX_OP_AEG_HT), 0, 99);
    const float at  = (float) std::clamp(sk_host_fmx_get_param(op, FMX_OP_AEG_AT), 0, 99);
    const float d1t = (float) std::clamp(sk_host_fmx_get_param(op, FMX_OP_AEG_D1T), 0, 99);
    const float d2t = (float) std::clamp(sk_host_fmx_get_param(op, FMX_OP_AEG_D2T), 0, 99);
    const float rt  = (float) std::clamp(sk_host_fmx_get_param(op, FMX_OP_AEG_RT), 0, 99);
    const float al  = (float) std::clamp(sk_host_fmx_get_param(op, FMX_OP_AEG_AL), 0, 99);
    const float d1l = (float) std::clamp(sk_host_fmx_get_param(op, FMX_OP_AEG_D1L), 0, 99);
    const float d2l = (float) std::clamp(sk_host_fmx_get_param(op, FMX_OP_AEG_D2L), 0, 99);
    const float rl  = (float) std::clamp(sk_host_fmx_get_param(op, FMX_OP_AEG_RL), 0, 99);

    mPlot = mRECT.GetPadded(-3.f);
    auto yAt = [&](float v) { return mPlot.B - mPlot.H() * (v / 99.f); };
    /* FM-X time: 0 = fast/narrow, 99 = slow/wide */
    auto segW = [&](float t) { return mPlot.W() * (0.05f + 0.16f * (t / 99.f)); };

    mX[0] = mPlot.L + mPlot.W() * (0.14f * (ht / 99.f));
    mY[0] = yAt(rl);
    mX[1] = mX[0] + segW(at);
    mY[1] = yAt(al);
    mX[2] = mX[1] + segW(d1t);
    mY[2] = yAt(d1l);
    mX[3] = mX[2] + segW(d2t);
    mY[3] = yAt(d2l);
    mX[4] = std::min(mPlot.R, mX[3] + segW(rt));
    mY[4] = yAt(rl);
  }

  float LevelFromY(float y) const
  {
    if (mPlot.H() <= 1.f)
      return 0.f;
    return std::clamp((mPlot.B - y) / mPlot.H(), 0.f, 1.f) * 99.f;
  }

  int HitTest(float x, float y) const
  {
    int best = -1;
    float bestD = 11.f * 11.f;
    for (int i = 0; i < 5; ++i)
    {
      const float dx = x - mX[i], dy = y - mY[i];
      const float d = dx * dx + dy * dy;
      if (d <= bestD)
      {
        bestD = d;
        best = i;
      }
    }
    return best;
  }

  IRECT mPlot;
  float mX[5] {}, mY[5] {};
  int mDragPt = -1;
  int mHoverPt = -1;
};

/** Compact interactive FM-X global Pitch EG graph (5 levels 0..100 around 50, 4 times 0..99). */
class FmxPitchEgGraph final : public IControl
{
public:
  explicit FmxPitchEgGraph(const IRECT& bounds)
  : IControl(bounds)
  {
    LiveEgGraphs().push_back(this);
  }

  ~FmxPitchEgGraph() override
  {
    auto& v = LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    LayoutPoints();
    const IColor& amb = FmxBadgeColor();
    g.FillRect(skmint::kBg, mRECT);
    g.DrawRect(IColor(130, amb.R, amb.G, amb.B), mRECT);
    g.DrawLine(IColor(65, amb.R, amb.G, amb.B), mPlot.L, mYc, mPlot.R, mYc, 0, 1.f);
    for (int i = 0; i < 4; ++i)
      g.DrawLine(amb, mX[i], mY[i], mX[i + 1], mY[i + 1], 0, 1.75f);
    if (mX[4] < mPlot.R)
      g.DrawLine(amb, mX[4], mY[4], mPlot.R, mY[4], 0, 1.1f);
    for (int i = 0; i < 5; ++i)
    {
      const bool hot = (mDragPt == i) || (mHoverPt == i);
      g.FillCircle(hot ? skmint::kInk : amb, mX[i], mY[i], hot ? 4.f : 2.6f);
    }
  }

  void OnMouseOver(float x, float y, const IMouseMod&) override
  {
    LayoutPoints();
    const int hit = HitTest(x, y);
    if (hit != mHoverPt)
    {
      mHoverPt = hit;
      SetDirty(false);
    }
  }

  void OnMouseOut() override
  {
    if (mHoverPt >= 0)
    {
      mHoverPt = -1;
      SetDirty(false);
    }
  }

  void OnMouseDown(float x, float y, const IMouseMod&) override
  {
    LayoutPoints();
    mDragPt = HitTest(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float, float, const IMouseMod&) override
  {
    mDragPt = -1;
    SetDirty(false);
    PulseEgGraphs();
    if (GetUI())
      GetUI()->SetAllControlsDirty();
  }

  void OnMouseDrag(float x, float y, float, float, const IMouseMod&) override
  {
    if (mDragPt < 0)
      return;
    LayoutPoints();
    static const int kL[5] = {FMX_G_PEG_L0, FMX_G_PEG_L1, FMX_G_PEG_L2, FMX_G_PEG_L3, FMX_G_PEG_L4};
    static const int kT[4] = {FMX_G_PEG_T0, FMX_G_PEG_T1, FMX_G_PEG_T2, FMX_G_PEG_T3};
    const int lv = (int) std::lround(std::clamp((mPlot.B - y) / std::max(1.f, mPlot.H()), 0.f, 1.f) * 100.f);
    sk_host_fmx_set_param(-1, kL[mDragPt], lv);
    if (mDragPt >= 1)
    {
      const float w = std::clamp(x - mX[mDragPt - 1], mPlot.W() * 0.06f, mPlot.W() * 0.28f);
      const float tNorm = (w / std::max(1.f, mPlot.W()) - 0.06f) / 0.22f;
      sk_host_fmx_set_param(-1, kT[mDragPt - 1], (int) std::lround(std::clamp(tNorm, 0.f, 1.f) * 99.f));
    }
    sk_host_ui_pump();
    LayoutPoints();
    SetDirty(false);
    PulseEgGraphs();
  }

private:
  void LayoutPoints()
  {
    static const int kL[5] = {FMX_G_PEG_L0, FMX_G_PEG_L1, FMX_G_PEG_L2, FMX_G_PEG_L3, FMX_G_PEG_L4};
    static const int kT[4] = {FMX_G_PEG_T0, FMX_G_PEG_T1, FMX_G_PEG_T2, FMX_G_PEG_T3};
    float lv[5], tm[4];
    for (int i = 0; i < 5; ++i)
      lv[i] = (float) std::clamp(sk_host_fmx_get_param(-1, kL[i]), 0, 100);
    for (int i = 0; i < 4; ++i)
      tm[i] = (float) std::clamp(sk_host_fmx_get_param(-1, kT[i]), 0, 99);

    mPlot = mRECT.GetPadded(-3.f);
    mYc = mPlot.B - mPlot.H() * 0.5f;
    auto yAt = [&](float v) { return mPlot.B - mPlot.H() * (v / 100.f); };
    auto segW = [&](float t) { return mPlot.W() * (0.06f + 0.18f * (t / 99.f)); };

    mX[0] = mPlot.L;
    mY[0] = yAt(lv[0]);
    for (int i = 0; i < 4; ++i)
    {
      mX[i + 1] = std::min(mPlot.R, mX[i] + segW(tm[i]));
      mY[i + 1] = yAt(lv[i + 1]);
    }
  }

  int HitTest(float x, float y) const
  {
    int best = -1;
    float bestD = 10.f * 10.f;
    for (int i = 0; i < 5; ++i)
    {
      const float dx = x - mX[i], dy = y - mY[i];
      const float d = dx * dx + dy * dy;
      if (d <= bestD)
      {
        bestD = d;
        best = i;
      }
    }
    return best;
  }

  IRECT mPlot;
  float mX[5] {}, mY[5] {};
  float mYc = 0.f;
  int mDragPt = -1;
  int mHoverPt = -1;
};

/** Interactive 88-algorithm FM-X routing diagram driven by sk_host_fm_alg_info(1, alg, ...). */
class FmxAlgDiagram final : public IControl
{
public:
  explicit FmxAlgDiagram(const IRECT& bounds)
  : IControl(bounds)
  {
    LiveEgGraphs().push_back(this);
  }

  ~FmxAlgDiagram() override
  {
    auto& v = LiveEgGraphs();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }

  void Draw(IGraphics& g) override
  {
    const int alg = std::clamp(sk_host_fmx_get_param(-1, FMX_G_ALG), 0, (int) FMX_NUM_ALGS - 1);
    const IColor& amb = FmxBadgeColor();

    g.FillRoundRect(skmint::kSurf, mRECT, 6.f);
    g.DrawRoundRect(IColor(110, amb.R, amb.G, amb.B), mRECT, 6.f, 0, 1.25f);

    uint8_t carriers = 0;
    int8_t fbOp = -1;
    int8_t eFrom[16], eTo[16];
    std::memset(eFrom, -1, sizeof eFrom);
    std::memset(eTo, -1, sizeof eTo);
    const int nEdgesRaw = sk_host_fm_alg_info(1, alg, &carriers, &fbOp, eFrom, eTo);
    const int nEdges = std::clamp(nEdgesRaw, 0, 16);

    /* Compute topological row (0 = bottom/carrier, higher = modulator layers). */
    int row[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (int iter = 0; iter < 8; ++iter)
    {
      for (int e = 0; e < nEdges; ++e)
      {
        const int u = eFrom[e], v = eTo[e];
        if (u >= 0 && u < 8 && v >= 0 && v < 8 && u != v)
          if (row[u] < row[v] + 1)
            row[u] = std::min(7, row[v] + 1);
      }
    }
    int maxRow = 0;
    for (int k = 0; k < 8; ++k)
      if (row[k] > maxRow)
        maxRow = row[k];

    /* Inner plot rectangle leaves top header clear for "ALG xx" + "88" chip. */
    const IRECT plot(mRECT.L + 6.f, mRECT.T + 18.f, mRECT.R - 6.f, mRECT.B - 8.f);
    const int nRows = maxRow + 1;
    const float vGap = (nRows > 3) ? 4.f : 6.f;
    const float boxH = std::clamp((plot.H() - 5.f - vGap * (float)(nRows - 1)) / (float) nRows, 9.5f, 16.f);
    const float busY = plot.B - 1.f;
    const float baseBotY = busY - 5.f;

    /* Count max boxes on any single row to pick a guaranteed non-overlapping box width. */
    int rowCount[8] = {};
    for (int k = 0; k < 8; ++k)
      rowCount[row[k]]++;
    int maxCols = 1;
    for (int r = 0; r < nRows; ++r)
      if (rowCount[r] > maxCols)
        maxCols = rowCount[r];

    const float hPitchMax = plot.W() / (float) std::max(1, maxCols);
    const float boxW = std::clamp(hPitchMax - 4.f, 12.f, 21.f);

    /* Place each row bottom-up, aligning modulators above their targets' average X. */
    float cx[8] {}, by[8] {};
    for (int r = 0; r < nRows; ++r)
    {
      int ops[8];
      int cnt = 0;
      for (int k = 0; k < 8; ++k)
        if (row[k] == r)
          ops[cnt++] = k;
      if (cnt == 0)
        continue;

      float des[8];
      for (int i = 0; i < cnt; ++i)
      {
        const int u = ops[i];
        float sumX = 0.f;
        int nTgt = 0;
        if (r > 0)
        {
          for (int e = 0; e < nEdges; ++e)
          {
            const int v = eTo[e];
            if (eFrom[e] == u && v >= 0 && v < 8 && row[v] < r)
            {
              sumX += cx[v];
              ++nTgt;
            }
          }
        }
        des[i] = nTgt ? (sumX / (float) nTgt)
                      : (plot.L + plot.W() * ((float)(i + 0.5f) / (float) cnt));
      }
      /* Stable insertion sort by desired X */
      for (int i = 1; i < cnt; ++i)
      {
        const int ko = ops[i];
        const float kd = des[i];
        int j = i - 1;
        while (j >= 0 && des[j] > kd)
        {
          ops[j + 1] = ops[j];
          des[j + 1] = des[j];
          --j;
        }
        ops[j + 1] = ko;
        des[j + 1] = kd;
      }

      /* Spread row cleanly with minimum pitch and center if sparse */
      const float minPitch = boxW + 4.f;
      float xs[8];
      if (r == 0)
      {
        const float span = minPitch * (float)(cnt - 1);
        const float useSpan = std::min(plot.W() - boxW, std::max(span, plot.W() * 0.65f));
        const float step = cnt > 1 ? useSpan / (float)(cnt - 1) : 0.f;
        const float x0 = plot.MW() - 0.5f * step * (float)(cnt - 1);
        for (int i = 0; i < cnt; ++i)
          xs[i] = x0 + step * (float) i;
      }
      else
      {
        const float lo = plot.L + boxW * 0.5f;
        const float hi = plot.R - boxW * 0.5f;
        for (int i = 0; i < cnt; ++i)
          xs[i] = std::clamp(des[i], lo, hi);
        for (int i = 1; i < cnt; ++i)
          if (xs[i] < xs[i - 1] + minPitch)
            xs[i] = xs[i - 1] + minPitch;
        if (xs[cnt - 1] > hi)
        {
          const float shift = xs[cnt - 1] - hi;
          for (int i = 0; i < cnt; ++i)
            xs[i] -= shift;
          for (int i = cnt - 2; i >= 0; --i)
            if (xs[i] > xs[i + 1] - minPitch)
              xs[i] = xs[i + 1] - minPitch;
        }
      }

      const float topY = baseBotY - boxH - (float) r * (boxH + vGap);
      for (int i = 0; i < cnt; ++i)
      {
        cx[ops[i]] = xs[i];
        by[ops[i]] = topY;
      }
    }

    /* Draw modulation edges */
    const float lw = 1.25f;
    uint8_t inDeg[8] = {}, outDeg[8] = {};
    for (int e = 0; e < nEdges; ++e)
    {
      const int u = eFrom[e], v = eTo[e];
      if (u >= 0 && u < 8 && v >= 0 && v < 8 && u != v)
      {
        outDeg[u]++;
        inDeg[v]++;
      }
    }
    const IColor routeCol = IColor(190, amb.R, amb.G, amb.B);
    for (int e = 0; e < nEdges; ++e)
    {
      const int u = eFrom[e], v = eTo[e];
      if (u < 0 || u >= 8 || v < 0 || v >= 8 || u == v)
        continue;
      const float jy = by[v] - vGap * 0.45f;
      g.DrawLine(routeCol, cx[u], by[u] + boxH, cx[u], jy, 0, lw);
      g.DrawLine(routeCol, cx[u], jy, cx[v], jy, 0, lw);
      g.DrawLine(routeCol, cx[v], jy, cx[v], by[v], 0, lw);
      if (outDeg[u] > 1)
        g.FillCircle(routeCol, cx[u], jy, 1.8f);
      if (inDeg[v] > 1)
        g.FillCircle(routeCol, cx[v], jy, 1.8f);
    }

    /* Carrier drops + output bus */
    float cl = plot.R, cr = plot.L;
    bool anyCar = false;
    for (int k = 0; k < 8; ++k)
    {
      if ((carriers >> k) & 1u)
      {
        anyCar = true;
        g.DrawLine(amb, cx[k], by[k] + boxH, cx[k], busY, 0, lw);
        cl = std::min(cl, cx[k]);
        cr = std::max(cr, cx[k]);
      }
    }
    if (anyCar)
    {
      const float arrX = std::min(plot.R, cr + 14.f);
      g.DrawLine(amb, cl, busY, arrX, busY, 0, lw);
      g.DrawLine(amb, arrX - 3.f, busY - 2.5f, arrX, busY, 0, lw);
      g.DrawLine(amb, arrX - 3.f, busY + 2.5f, arrX, busY, 0, lw);
    }

    /* Feedback loop on fbOp */
    if (fbOp >= 0 && fbOp < 8)
    {
      const int fb = sk_host_fmx_get_param(-1, FMX_G_FB);
      const IColor fc = fb > 0 ? skmint::kAccent : skmint::kMid;
      const float rx = cx[fbOp] + boxW * 0.5f;
      const float lx = cx[fbOp] - boxW * 0.5f;
      const float ty = by[fbOp];
      g.DrawLine(fc, rx, ty + boxH * 0.45f, rx + 4.f, ty + boxH * 0.45f, 0, lw);
      g.DrawLine(fc, rx + 4.f, ty + boxH * 0.45f, rx + 4.f, ty - 3.f, 0, lw);
      g.DrawLine(fc, rx + 4.f, ty - 3.f, lx - 3.f, ty - 3.f, 0, lw);
      g.DrawLine(fc, lx - 3.f, ty - 3.f, lx - 3.f, ty + 2.f, 0, lw);
    }

    /* Draw operator boxes and cache hit rects */
    const int selOp = std::clamp(FmxSelOp(), 0, 7);
    for (int k = 0; k < 8; ++k)
    {
      const IRECT box(cx[k] - boxW * 0.5f, by[k], cx[k] + boxW * 0.5f, by[k] + boxH);
      mOpBoxes[k] = box;
      const bool isCar = ((carriers >> k) & 1u) != 0;
      const bool en = sk_host_fmx_get_param(k, FMX_OP_ENABLED) != 0;
      const bool on = en && sk_host_fmx_get_param(k, FMX_OP_LEVEL) > 0;
      const IColor fill = (isCar && on) ? amb : (en ? skmint::kWell : skmint::kBg);
      const IColor border = (k == selOp) ? skmint::kInk : (en ? amb : skmint::kDim);
      g.FillRoundRect(fill, box, 2.5f);
      g.DrawRoundRect(border, box, 2.5f, 0, (k == selOp) ? 1.75f : 1.f);
      const IColor ink = (isCar && on) ? skmint::InkOn(amb) : (on ? skmint::kText : skmint::kDim);
      char n[2] = {(char)('1' + k), 0};
      g.DrawText(IText(std::clamp(boxH * 0.72f, 8.f, 11.f), ink, skmint::kFont, EAlign::Center, EVAlign::Middle),
                 n, box);
    }

    char lab[16];
    snprintf(lab, sizeof lab, "ALG %02d", alg + 1);
    g.DrawText(IText(12.f, amb, skmint::kFont, EAlign::Near, EVAlign::Top),
               lab, IRECT(mRECT.L + 6.f, mRECT.T + 2.f, mRECT.R - 44.f, mRECT.T + 17.f));

    /* "88" quick picker chip */
    const IRECT chip = ChipRect();
    g.FillRoundRect(skmint::kWell, chip, 3.5f);
    g.DrawRoundRect(amb, chip, 3.5f, 0, 1.f);
    g.DrawText(IText(10.5f, amb, skmint::kFont, EAlign::Center, EVAlign::Middle), "88", chip);
  }

  void OnMouseDown(float x, float y, const IMouseMod&) override
  {
    if (!ChipRect().Contains(x, y))
    {
      for (int k = 0; k < 8; ++k)
      {
        if (mOpBoxes[k].Contains(x, y))
        {
          FmxSelOp() = k;
          PulseEgGraphs();
          if (GetUI())
            GetUI()->SetAllControlsDirty();
          SetDirty(false);
          return;
        }
      }
    }
    OpenAlgMenu();
  }

  void OnPopupMenuSelection(IPopupMenu* pSelectedMenu, int) override
  {
    if (!pSelectedMenu)
      return;
    static const int kStarts[6] = {0, 16, 32, 48, 64, 80};
    static const int kEnds[6]   = {16, 32, 48, 64, 80, 88};
    int alg = -1;
    for (int g = 0; g < 6; ++g)
    {
      if (pSelectedMenu == &mSubMenus[g])
      {
        const int idx = pSelectedMenu->GetChosenItemIdx();
        if (idx >= 0 && kStarts[g] + idx < kEnds[g])
          alg = kStarts[g] + idx;
        break;
      }
    }
    if (alg >= 0 && alg < (int) FMX_NUM_ALGS)
    {
      sk_host_fmx_set_param(-1, FMX_G_ALG, alg);
      sk_host_ui_pump();
      SetDirty(false);
      PulseEgGraphs();
      if (GetUI())
        GetUI()->SetAllControlsDirty();
    }
  }

  void OnMouseWheel(float, float, const IMouseMod&, float d) override
  {
    const int cur = std::clamp(sk_host_fmx_get_param(-1, FMX_G_ALG), 0, (int) FMX_NUM_ALGS - 1);
    const int next = std::clamp(cur + (d > 0.f ? 1 : -1), 0, (int) FMX_NUM_ALGS - 1);
    sk_host_fmx_set_param(-1, FMX_G_ALG, next);
    sk_host_ui_pump();
    SetDirty(false);
    PulseEgGraphs();
  }

private:
  IRECT ChipRect() const
  {
    const float w = 30.f, h = 15.f, pad = 4.f;
    return IRECT(mRECT.R - w - pad, mRECT.T + 2.f, mRECT.R - pad, mRECT.T + 2.f + h);
  }

  void OpenAlgMenu()
  {
    mAlgMenu.Clear();
    const int cur = std::clamp(sk_host_fmx_get_param(-1, FMX_G_ALG), 0, (int) FMX_NUM_ALGS - 1);
    static const int kStarts[6] = {0, 16, 32, 48, 64, 80};
    static const int kEnds[6]   = {16, 32, 48, 64, 80, 88};
    for (int g = 0; g < 6; ++g)
    {
      mSubMenus[g].Clear();
      for (int a = kStarts[g]; a < kEnds[g]; ++a)
      {
        char item[32];
        snprintf(item, sizeof item, "Algorithm %02d", a + 1);
        mSubMenus[g].AddItem(item);
      }
      if (cur >= kStarts[g] && cur < kEnds[g])
        mSubMenus[g].SetChosenItemIdx(cur - kStarts[g]);
      char grp[24];
      snprintf(grp, sizeof grp, "Alg %02d - %02d", kStarts[g] + 1, kEnds[g]);
      mAlgMenu.AddItem(grp, &mSubMenus[g]);
    }
    if (GetUI())
    {
      skqwerty::release_all(GetUI());
      GetUI()->CreatePopupMenu(*this, mAlgMenu, mRECT);
    }
  }

  IRECT mOpBoxes[8] {};
  IPopupMenu mAlgMenu;
  IPopupMenu mSubMenus[6];
};

/* --------------------------------------------------------------- layout --- */

/** Place `n` controls across `row` and hand each its cell to `fn`. */
template <class Fn>
inline void GridRow(const IRECT& row, int n, float pad, Fn&& fn)
{
  for (int i = 0; i < n; ++i)
    fn(row.GetGridCell(i, 1, n).GetPadded(-pad), i);
}

/** One of `n` stacked rows of `area`. */
inline IRECT StackedRow(const IRECT& area, int i, int n)
{
  const float rh = area.H() / (float) std::max(1, n);
  return IRECT(area.L, area.T + (float) i * rh, area.R, area.T + (float)(i + 1) * rh);
}

/* Layout constants live near the top of the file (before ByteKnob). */

inline void AttachFmxDesk(const std::function<void(IControl*)>& attach,
                          const IRECT& body, const IVStyle& mintStyle,
                          std::function<void()> onModeChanged,
                          std::function<void()> onConvertToDx7 = {})
{
  (void) mintStyle;
  const float W = body.W();
  const float H = body.H();
  if (W < 60.f || H < 60.f)
    return;

  /* Clean Dexed-style 3-column layout: 0.28 | 0.44 | 0.28 */
  const float c0w = W * 0.28f;
  const float c1w = W * 0.44f;
  const IRECT c0(body.L, body.T, body.L + c0w, body.B);
  const IRECT c1(body.L + c0w, body.T, body.L + c0w + c1w, body.B);
  const IRECT c2(body.L + c0w + c1w, body.T, body.R, body.B);

  /* ---- Left column (0.28 W): Mode strip, 88-Alg diagram, 8x OP cards, 4 globals ---- */
  {
    const IRECT col = c0.GetPadded(-2.f);
    const float modeH = std::clamp(col.H() * 0.085f, 18.f, 22.f);
    const IRECT modeStrip = col.GetFromTop(modeH);
    attach(new FmModeStrip(modeStrip, std::move(onModeChanged), std::move(onConvertToDx7)));

    const IRECT rem = col.GetReducedFromTop(modeH + 3.f);
    const float gH = std::max(36.f, rem.H() * 0.185f);
    const IRECT gRow = rem.GetFromBottom(gH).GetPadded(-1.f);
    const IRECT top = rem.GetReducedFromBottom(gH + 3.f);

    const float algH = top.H() * 0.50f;
    const IRECT algArea = top.GetFromTop(algH);
    attach(new FmxAlgDiagram(algArea.GetPadded(-1.f)));

    const IRECT selArea = top.GetReducedFromTop(algH + 3.f);
    for (int op = 0; op < 8; ++op)
      attach(new FmxOpSelectButton(selArea.GetGridCell(op, 2, 4).GetPadded(-2.f), op));

    struct GSpec { int id; const char* lab; int lo; int hi; int off; int def; };
    static const GSpec kGlob[4] = {
      {FMX_G_ALG,          "ALG",   0,  87, 1, 0},
      {FMX_G_FB,           "FB",    0,   7, 0, 0},
      {FMX_G_FM_DEPTH,     "DEPTH", -99, 99, 0, 0},
      {FMX_G_FM_HARMONICS, "HARM",  -99, 99, 0, 0},
    };
    GridRow(gRow, 4, 2.f, [&](const IRECT& cell, int i) {
      attach(new FmxKnob(cell, kGlob[i].id, kGlob[i].lab, 10.f, false,
                         kGlob[i].lo, kGlob[i].hi, kGlob[i].off, nullptr, kGlob[i].def));
    });
  }

  /* ---- Middle column (0.44 W): Selected operator (OP1..OP8) ---- */
  {
    const IRECT col = c1.GetPadded(-3.f);
    const float hdrH = std::clamp(col.H() * 0.085f, 20.f, 24.f);
    const IRECT hdr = col.GetFromTop(hdrH);
    const float wOp = hdr.W() * 0.28f;
    const float wMode = std::min(126.f, hdr.W() * 0.34f);
    const IRECT hdrOp = hdr.GetFromLeft(wOp).GetPadded(-1.f);
    const IRECT hdrMode = hdr.GetFromRight(wMode).GetPadded(-1.f);
    const IRECT hdrSpec(hdr.L + wOp + 2.f, hdr.T + 1.f, hdr.R - wMode - 2.f, hdr.B - 1.f);
    attach(new FmxOpHeader(hdrOp));
    attach(new FmxSpecSelector(hdrSpec));
    attach(new FmxModeToggle(hdrMode));

    const IRECT rest = col.GetReducedFromTop(hdrH + 3.f);
    const IRECT visBand = rest.GetFromTop(rest.H() * 0.28f);
    const float glyphW = visBand.W() * 0.28f;
    const IRECT aegArea = visBand.GetReducedFromRight(glyphW + 3.f).GetPadded(-1.f);
    const IRECT glyphArea = visBand.GetFromRight(glyphW).GetPadded(-1.f);
    attach(new FmxAegGraph(aegArea));
    attach(new FmxSpecGlyph(glyphArea));

    const IRECT grid = rest.GetReducedFromTop(visBand.H() + 3.f);
    const IRECT r0 = StackedRow(grid, 0, 4).GetPadded(-1.f);
    const IRECT r1 = StackedRow(grid, 1, 4).GetPadded(-1.f);
    const IRECT r2 = StackedRow(grid, 2, 4).GetPadded(-1.f);
    const IRECT r3 = StackedRow(grid, 3, 4).GetPadded(-1.f);

    struct OpSpec { int id; const char* lab; int lo; int hi; int off; int def; };
    static const OpSpec kAeg[9] = {
      {FMX_OP_AEG_HT,  "HT",  0, 99, 0, 0},
      {FMX_OP_AEG_AT,  "AT",  0, 99, 0, 0},
      {FMX_OP_AEG_D1T, "D1T", 0, 99, 0, 40},
      {FMX_OP_AEG_D2T, "D2T", 0, 99, 0, 60},
      {FMX_OP_AEG_RT,  "RT",  0, 99, 0, 40},
      {FMX_OP_AEG_AL,  "AL",  0, 99, 0, 99},
      {FMX_OP_AEG_D1L, "D1L", 0, 99, 0, 80},
      {FMX_OP_AEG_D2L, "D2L", 0, 99, 0, 60},
      {FMX_OP_AEG_RL,  "RL",  0, 99, 0, 0},
    };
    static const OpSpec kTone[6] = {
      {FMX_OP_LEVEL,      "LEVEL",  0,  99,   0, 99},
      {FMX_OP_COARSE,     "COARSE", 0,  31,   0,  1},
      {FMX_OP_FINE,       "FINE",   0, 127,   0,  0},
      {FMX_OP_DETUNE,     "DETUNE", 0,  30, -15, 15},
      {FMX_OP_SPEC_SKIRT, "SKIRT",  0,   7,   0,  0},
      {FMX_OP_SPEC_RES,   "RES",    0,  99,   0,  0},
    };
    static const OpSpec kScale[6] = {
      {FMX_OP_LVEL_SENS, "VEL",   0, 14, -7,  7},
      {FMX_OP_PKF_SENS,  "PKF",   0, 99,  0, 99},
      {FMX_OP_LS_BP,     "LS BP", 0, 99,  0, 39},
      {FMX_OP_LS_LO_D,   "LS LO", 0, 99,  0,  0},
      {FMX_OP_LS_HI_D,   "LS HI", 0, 99,  0,  0},
      {FMX_OP_AEG_TKF,   "TKF",   0,  7,  0,  0},
    };
    static const OpSpec kOpPeg[6] = {
      {FMX_OP_PEG_INIT,  "PEG I",  0, 100, -50, 50},
      {FMX_OP_PEG_ATK,   "PEG A",  0, 100, -50, 50},
      {FMX_OP_PEG_AT,    "PEG AT", 0,  99,   0,  0},
      {FMX_OP_PEG_DT,    "PEG DT", 0,  99,   0,  0},
      {FMX_OP_AMS,       "AMS",    0,   7,   0,  0},
      {FMX_OP_PVEL_SENS, "PVEL",   0,  14,  -7,  7},
    };

    GridRow(r0, 9, 1.5f, [&](const IRECT& cell, int i) {
      attach(new FmxKnob(cell, kAeg[i].id, kAeg[i].lab, 9.5f, true,
                         kAeg[i].lo, kAeg[i].hi, kAeg[i].off, nullptr, kAeg[i].def));
    });
    GridRow(r1, 6, 1.5f, [&](const IRECT& cell, int i) {
      attach(new FmxKnob(cell, kTone[i].id, kTone[i].lab, 9.5f, true,
                         kTone[i].lo, kTone[i].hi, kTone[i].off, nullptr, kTone[i].def));
    });
    GridRow(r2, 6, 1.5f, [&](const IRECT& cell, int i) {
      attach(new FmxKnob(cell, kScale[i].id, kScale[i].lab, 9.f, true,
                         kScale[i].lo, kScale[i].hi, kScale[i].off, nullptr, kScale[i].def));
    });
    GridRow(r3, 6, 1.5f, [&](const IRECT& cell, int i) {
      attach(new FmxKnob(cell, kOpPeg[i].id, kOpPeg[i].lab, 9.f, true,
                         kOpPeg[i].lo, kOpPeg[i].hi, kOpPeg[i].off, nullptr, kOpPeg[i].def));
    });
  }

  /* ---- Right column (0.28 W): Compact PITCH EG, FM-X FILTER, LFO ---- */
  {
    const IRECT col = c2.GetPadded(-3.f);
    const IRECT peg = col.GetFromTop(col.H() * 0.25f);
    const IRECT flt = col.GetReducedFromTop(peg.H() + 3.f).GetFromTop(col.H() * 0.27f);
    const IRECT lfo = col.GetReducedFromTop(peg.H() + 3.f + flt.H() + 3.f);

    /* PITCH EG (5L/4T graph + DEPTH) */
    attach(new FmxDeskPanel(peg, "PITCH EG"));
    {
      const IRECT in = peg.GetReducedFromTop(fm6layout::kFmxPanelTitleH).GetPadded(-3.f);
      const float kw = std::max(44.f, in.W() * 0.28f);
      const IRECT gph = in.GetReducedFromRight(kw + 3.f).GetPadded(-1.f);
      const IRECT dpth = in.GetFromRight(kw).GetPadded(-1.f);
      attach(new FmxPitchEgGraph(gph));
      attach(new FmxKnob(dpth, FMX_G_PEG_DEPTH, "DEPTH", 9.5f, false, 0, 99, 0, nullptr, 0));
    }

    /* FM-X FILTER (TYPE 22-mode / CUT / RES / HPF / FEG) */
    attach(new FmxDeskPanel(flt, "FILTER"));
    {
      const IRECT in = flt.GetReducedFromTop(fm6layout::kFmxPanelTitleH).GetPadded(-3.f);
      struct FSpec { int id; const char* lab; int lo; int hi; const char* const* nm; int def; };
      static const FSpec kFlt[5] = {
        {FMX_G_FLT_TYPE,      "TYPE",  0,   21, kFmxFilterTypes, 21},
        {FMX_G_FLT_CUTOFF,    "CUT",   0, 1023, nullptr,       1023},
        {FMX_G_FLT_RESO,      "RES",   0,  127, nullptr,          0},
        {FMX_G_FLT_HPF,       "HPF",   0, 1023, nullptr,          0},
        {FMX_G_FLT_FEG_DEPTH, "FEG", -64,   63, nullptr,          0},
      };
      GridRow(in.GetPadded(-1.f), 5, 1.5f, [&](const IRECT& cell, int i) {
        attach(new FmxKnob(cell, kFlt[i].id, kFlt[i].lab, 9.5f, false,
                           kFlt[i].lo, kFlt[i].hi, 0, kFlt[i].nm, kFlt[i].def));
      });
    }

    /* LFO (WAVE / SPD / DLY / PMD / AMD / FMD + KEY) */
    attach(new FmxDeskPanel(lfo, "LFO"));
    {
      const IRECT in = lfo.GetReducedFromTop(fm6layout::kFmxPanelTitleH).GetPadded(-3.f);
      const float togH = std::clamp(in.H() * 0.17f, 14.f, 18.f);
      const IRECT tog = in.GetFromBottom(togH);
      const IRECT lbody = in.GetReducedFromBottom(togH + 2.f);
      const IRECT rows = lbody.GetFromTop(std::min(lbody.H(), 2.f * 64.f));

      struct LSpec { int id; const char* lab; int hi; const char* const* nm; };
      static const LSpec kLfo[6] = {
        {FMX_G_LFO_WAVE,  "WAVE",  5, kFmxLfoWaves},
        {FMX_G_LFO_SPEED, "SPD",  99, nullptr},
        {FMX_G_LFO_DELAY, "DLY",  99, nullptr},
        {FMX_G_LFO_PMD,   "PMD",  99, nullptr},
        {FMX_G_LFO_AMD,   "AMD",  99, nullptr},
        {FMX_G_LFO_FMD,   "FMD",  99, nullptr},
      };
      GridRow(StackedRow(rows, 0, 2).GetPadded(-1.f), 3, 1.5f, [&](const IRECT& cell, int i) {
        attach(new FmxKnob(cell, kLfo[i].id, kLfo[i].lab, 9.5f, false,
                           0, kLfo[i].hi, 0, kLfo[i].nm, 0));
      });
      GridRow(StackedRow(rows, 1, 2).GetPadded(-1.f), 3, 1.5f, [&](const IRECT& cell, int i) {
        attach(new FmxKnob(cell, kLfo[i + 3].id, kLfo[i + 3].lab, 9.5f, false,
                           0, kLfo[i + 3].hi, 0, kLfo[i + 3].nm, 0));
      });
      attach(new FmxToggle(tog.GetPadded(-1.f), FMX_G_LFO_KSYNC, "LFO", "KEY"));
    }
  }
}

inline void AttachFm6Desk(const std::function<void(IControl*)>& attach,
                          const IRECT& body, const IVStyle& mintStyle,
                          std::function<void()> onModeChanged = {},
                          std::function<void()> onConvertToDx7 = {})
{
  if (sk_host_fm_is_fmx() != 0)
  {
    AttachFmxDesk(attach, body, mintStyle, std::move(onModeChanged), std::move(onConvertToDx7));
    return;
  }

  (void) mintStyle;
  const float W = body.W();
  const float H = body.H();
  if (W < 60.f || H < 60.f)
    return;

  /* Three columns: mode strip + algorithm chart + OP select + globals | operator page |
   * pitch EG + LFO. */
  const float c0w = W * 0.26f;
  const float c1w = W * 0.44f;
  const IRECT c0(body.L, body.T, body.L + c0w, body.B);
  const IRECT c1(body.L + c0w, body.T, body.L + c0w + c1w, body.B);
  const IRECT c2(body.L + c0w + c1w, body.T, body.R, body.B);

  /* ---- Left column: mode strip, algorithm chart, OP select, globals ---- */
  {
    const IRECT col = c0.GetPadded(-2.f);
    const float modeH = std::clamp(col.H() * 0.085f, 18.f, 22.f);
    const IRECT modeStrip = col.GetFromTop(modeH);
    attach(new FmModeStrip(modeStrip, std::move(onModeChanged)));

    const IRECT rem = col.GetReducedFromTop(modeH + 3.f);
    const float gH = std::max(38.f, rem.H() * 0.19f);
    const IRECT gRow = rem.GetFromBottom(gH).GetPadded(-1.f);
    const IRECT top = rem.GetReducedFromBottom(gH + 3.f);

    const float algH = top.H() * 0.48f;
    const IRECT algArea = top.GetFromTop(algH);
    attach(new AlgDiagram(algArea.GetPadded(-2.f)));

    const IRECT selArea = top.GetReducedFromTop(algH + 3.f);
    for (int op = 1; op <= 6; ++op)
      attach(new OpSelectButton(selArea.GetGridCell(op - 1, 2, 3).GetPadded(-3.f), op));

    /* Globals: ALG (numeric), feedback, transpose. */
    static const uint32_t kGOff[3] = {kAlg, kFb, kTrnsp};
    static const char* kGLab[3] = {"ALG", "FEEDBACK", "TRANSPOSE"};
    GridRow(gRow, 3, 3.f, [&](const IRECT& cell, int i) {
      attach(new ByteKnob(cell, kGOff[i], kGLab[i], 11.f));
    });
  }

  /* ---- Middle column: the selected operator (Dexed's operator page) ---- */
  {
    const IRECT col = c1.GetPadded(-3.f);
    const IRECT hdr = col.GetFromTop(fm6layout::kHeaderH);
    attach(new OpHeader(hdr.GetReducedFromRight(std::min(150.f, hdr.W() * 0.42f))));
    attach(new ModeToggle(hdr.GetFromRight(std::min(150.f, hdr.W() * 0.42f)).GetPadded(-2.f), kMode, true));

    const IRECT rest = col.GetReducedFromTop(fm6layout::kHeaderH + 4.f);
    const IRECT egBand = rest.GetFromTop(rest.H() * 0.30f);
    const IRECT egArea = egBand.GetPadded(-1.f);
    attach(new EgGraph(egArea));

    const IRECT grid = rest.GetReducedFromTop(egBand.H() + 3.f);
    /* Four deliberate rows keep frequency tuning easy to find:
     * EG rates/levels; output + coarse/fine/detune; keyboard scaling; curves/sens. */
    static const uint32_t kEgOff[8] = {kR1, kR1 + 1, kR1 + 2, kR1 + 3, kL1, kL1 + 1, kL1 + 2, kL1 + 3};
    static const char* kEgLab[8] = {"R1", "R2", "R3", "R4", "L1", "L2", "L3", "L4"};
    static const uint32_t kFreqOff[4] = {kOl, kFc, kFf, kDet};
    static const char* kFreqLab[4] = {"LEVEL", "COARSE", "FINE", "TUNE"};
    static const uint32_t kScaleOff[4] = {kBp, kLd, kRd, kRs};
    static const char* kScaleLab[4] = {"BRK PT", "L DEPTH", "R DEPTH", "RATE SCALE"};
    static const uint32_t kSensOff[4] = {kLc, kRc, kAms, kKvs};
    static const char* kSensLab[4] = {"L CURVE", "R CURVE", "AMS", "KVS"};

    const float rowH = grid.H() * 0.25f;
    const IRECT row0(grid.L, grid.T, grid.R, grid.T + rowH);
    const IRECT row1(grid.L, grid.T + rowH, grid.R, grid.T + rowH * 2.f);
    const IRECT row2(grid.L, grid.T + rowH * 2.f, grid.R, grid.T + rowH * 3.f);
    const IRECT row3(grid.L, grid.T + rowH * 3.f, grid.R, grid.B);
    GridRow(row0.GetPadded(-1.f), 8, 2.f, [&](const IRECT& cell, int i) {
      attach(new ByteKnob(cell, kEgOff[i], kEgLab[i], 10.f, true));
    });
    GridRow(row1.GetPadded(-1.f), 4, 2.f, [&](const IRECT& cell, int i) {
      attach(new ByteKnob(cell, kFreqOff[i], kFreqLab[i], 10.f, true));
    });
    GridRow(row2.GetPadded(-1.f), 4, 2.f, [&](const IRECT& cell, int i) {
      attach(new ByteKnob(cell, kScaleOff[i], kScaleLab[i], 9.f, true));
    });
    GridRow(row3.GetPadded(-1.f), 4, 2.f, [&](const IRECT& cell, int i) {
      attach(new ByteKnob(cell, kSensOff[i], kSensLab[i], 9.f, true));
    });
  }

  /* ---- Right column: pitch EG, LFO ---- */
  {
    static const char* kLfoWave[7] = {"TRI", "SAW DN", "SAW UP", "SQUARE", "SINE", "S&H", nullptr};

    const IRECT col = c2.GetPadded(-3.f);
    /* Compute the top module first, then let LFO take exactly what is left. */
    const IRECT peg = col.GetFromTop(col.H() * 0.40f);
    /* P5g: the VOICE strip (patch name + key-sync toggles) is gone — the firmware's PATCHNAME row
     * already carries the sound's name, so the panel was a duplicate. The LFO takes the space. */
    const IRECT lfo = col.GetReducedFromTop(peg.H() + 4.f);

    /* PITCH EG */
    attach(new DeskPanel(peg, "PITCH EG"));
    {
      const IRECT in = peg.GetReducedFromTop(fm6layout::kPanelTitleH).GetPadded(-4.f);
      const IRECT gph = in.GetFromLeft(in.W() * 0.40f).GetPadded(-2.f).GetMidVPadded(in.H() * 0.34f);
      attach(new PitchEgGraph(gph));
      const IRECT kn = in.GetFromRight(in.W() * 0.58f);
      static const uint32_t kPr[4] = {kPr1, kPr1 + 1, kPr1 + 2, kPr1 + 3};
      static const uint32_t kPl[4] = {kPl1, kPl1 + 1, kPl1 + 2, kPl1 + 3};
      static const char* kPrN[4] = {"PR1", "PR2", "PR3", "PR4"};
      static const char* kPlN[4] = {"PL1", "PL2", "PL3", "PL4"};
      GridRow(StackedRow(kn, 0, 2).GetPadded(-1.f), 4, 2.f, [&](const IRECT& cell, int i) {
        attach(new ByteKnob(cell, kPr[i], kPrN[i], 10.f));
      });
      GridRow(StackedRow(kn, 1, 2).GetPadded(-1.f), 4, 2.f, [&](const IRECT& cell, int i) {
        attach(new ByteKnob(cell, kPl[i], kPlN[i], 10.f));
      });
    }

    /* LFO */
    attach(new DeskPanel(lfo, "LFO"));
    {
      static const char* kLfoNames[6] = {"WAVE", "SPEED", "DELAY", "PMD", "AMD", "PMS"};
      const uint32_t off[6] = {kLfw, kLfs, kLfd, kLpmd, kLamd, kLpms};
      const IRECT in = lfo.GetReducedFromTop(fm6layout::kPanelTitleH).GetPadded(-4.f);
      /* P5g: the VOICE panel used to carry the two key-sync switches beside the (duplicate) patch
       * name. They are not duplicates — a DX7 voice's LFO and operator key sync are real settings —
       * so they moved here, into the space the VOICE strip gave up: one row under the dials. */
      const float togH = std::clamp(in.H() * 0.16f, 14.f, 24.f);
      const IRECT tog = in.GetFromBottom(togH);
      const IRECT lbody = in.GetReducedFromBottom(togH + 2.f);
      /* Two rows of three, kept to a comfortable height in the taller panel (the dials are sized by
       * the cell, so a stretched cell would blow them up past the operator knobs). */
      const IRECT rows = lbody.GetFromTop(std::min(lbody.H(), 2.f * 74.f));
      GridRow(StackedRow(rows, 0, 2).GetPadded(-1.f), 3, 2.f, [&](const IRECT& cell, int i) {
        attach(new ByteKnob(cell, off[i], kLfoNames[i], 10.f, false, i == 0 ? kLfoWave : nullptr));
      });
      GridRow(StackedRow(rows, 1, 2).GetPadded(-1.f), 3, 2.f, [&](const IRECT& cell, int i) {
        attach(new ByteKnob(cell, off[i + 3], kLfoNames[i + 3], 10.f));
      });
      attach(new ByteToggle(tog.GetGridCell(0, 1, 2).GetPadded(-2.f), kLks, "LFO", "KEY"));
      attach(new ByteToggle(tog.GetGridCell(1, 1, 2).GetPadded(-2.f), kOks, "OSC", "KEY"));
    }
  }
}

/* ------------------------------------------------------- shared pieces --- */

/** LangitCinta! mark — 4-bit coverage (firmware lc_logo.h). */
class LogoMark final : public IControl
{
public:
  explicit LogoMark(const IRECT& bounds)
  : IControl(bounds)
  {
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(skmint::kWell, mRECT);
    const float cellW = mRECT.W() / (float) LC_LOGO_W;
    const float cellH = mRECT.H() / (float) LC_LOGO_H;
    const float scale = std::min(cellW, cellH);
    const float ox = mRECT.MW() - 0.5f * LC_LOGO_W * scale;
    const float oy = mRECT.MH() - 0.5f * LC_LOGO_H * scale;
    /* Tight nibble pack (cv_alpha): odd width does NOT pad to a byte per row. */
    for (uint32_t y = 0; y < LC_LOGO_H; ++y)
    {
      for (uint32_t x = 0; x < LC_LOGO_W; ++x)
      {
        const uint32_t k = y * LC_LOGO_W + x;
        const uint8_t packed = LC_LOGO[k >> 1];
        const uint8_t nib = (k & 1u) ? (packed & 0x0Fu) : (packed >> 4);
        if (!nib)
          continue;
        const int a = 255 * (int) nib / 15;
        g.FillRect(IColor(a, skmint::kTheme.R, skmint::kTheme.G, skmint::kTheme.B),
                   IRECT(ox + x * scale, oy + y * scale,
                         ox + (x + 1) * scale, oy + (y + 1) * scale));
      }
    }
  }
};

} // namespace skfm6
