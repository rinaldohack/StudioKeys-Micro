/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

#include "IControls.h"
#include "EngineDeskUI.h"
#include "SkMint.h"
#include "SkPanelControls.h"
#include "VirusParams.gen.h"

#include <array>
#include <cstdio>
#include <functional>

/** The OsTIrus-style multi-page editor for ANALOG: the 256-byte Virus patch is the unit of state,
 *  and every page is the upstream's own parameter grouping (VirusParams.gen.h, from
 *  vendor/ti-params). Page 0 is the Easy Edit the 8-knob window had, on the same patch bytes.
 *  Layout reference only: no Virus TI ROM, no Access artwork or branding. */
namespace skvirus {

using namespace iplug;
using namespace igraphics;

/** The patch and what to do when it moves. Owned by the editor (it survives desk rebuilds). */
struct DeskState
{
  std::array<uint8_t, 256> patch {};
  int page = 0;
  std::function<void()> onEdit;      /* a byte changed: push it (engine, editor link) */
  std::function<void(int)> onPage;   /* the page changed: the owner rebuilds (never from a handler) */
};

/** The OsTIrus entry of a byte, or null (A38 and B122 have none). */
inline const TIParam* FindTIParam(int byte)
{
  for (int i = 0; i < kTIParamCount; ++i)
    if (kTIParams[i].byte == byte) return &kTIParams[i];
  return nullptr;
}

/** Page 0: the old Easy Edit's bytes, in its order (WAVE, DETUNE, MIX, SUB, CUTOFF, RESO, DRIVE,
 *  KEYTRK, then ATK, DEC, SUS, REL), so the familiar page is still one page away. */
inline const int* EasyBytes(int* n)
{
  static const int kEasy[] = {17, 26, 33, 37, 40, 42, 49, 46, 59, 60, 61, 63};
  *n = (int) (sizeof kEasy / sizeof kEasy[0]);
  return kEasy;
}

/** One patch byte: a knob that reads and writes DeskState::patch and reports the change. */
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
    const int mn = p ? p->min : 0, mx = p ? p->max : 127;

    const float cellH = mRECT.H();
    const float labH = std::min(20.f, cellH * 0.30f);
    const float valH = std::min(18.f, cellH * 0.24f);
    const IRECT dial = mRECT.GetReducedFromTop(labH).GetReducedFromBottom(valH);
    const float side = std::min(dial.W(), dial.H()) * 0.92f;
    const IRECT ring = dial.GetCentredInside(side);

    g.FillEllipse(skmint::kWell, ring);
    g.DrawEllipse(skmint::kTheme, ring, 0, 1.5f);
    const float cx = ring.MW(), cy = ring.MH(), r = ring.W() * 0.34f;
    const float norm = mx > mn ? std::clamp((float) (val - mn) / (float) (mx - mn), 0.f, 1.f) : 0.f;
    g.DrawRadialLine(skmint::kAccent, cx, cy, -135.f + norm * 270.f, 0.f, r, nullptr, 2.f);

    IText labText = mStyle.labelText;
    IText valText = mStyle.valueText;
    labText.mSize = std::min(labText.mSize, std::max(9.f, labH * 0.92f));
    valText.mSize = std::min(valText.mSize, std::max(9.f, valH * 0.92f));
    g.DrawText(labText, mLabel.c_str(), mRECT.GetFromTop(labH));
    char full[24];
    snprintf(full, sizeof full, "%d", (int) val);
    g.DrawText(valText, full, mRECT.GetFromBottom(valH));
  }

  void OnMouseDown(float, float, const IMouseMod&) override { mDrag = 0.f; }

  void OnMouseDrag(float, float, float, float dY, const IMouseMod&) override
  {
    const TIParam* p = FindTIParam(mByte);
    const int mn = p ? p->min : 0, mx = p ? p->max : 127;
    mDrag += dY;
    const int steps = (int) (mDrag / 4.f);
    if (!steps) return;
    mDrag -= steps * 4.f;
    int v = (int) mState.patch[(size_t) mByte] + steps;
    v = v < mn ? mn : v > mx ? mx : v;
    if (v == (int) mState.patch[(size_t) mByte]) return;
    mState.patch[(size_t) mByte] = (uint8_t) v;
    if (mState.onEdit) mState.onEdit();
    SetDirty(false);
  }

private:
  DeskState& mState;
  int mByte;
  std::string mLabel;
  IVStyle mStyle;
  float mDrag = 0.f;
};

inline void AttachVirusDesk(const std::function<void(IControl*)>& attach,
                            const IRECT& body, const IVStyle& mintStyle, DeskState& st)
{
  const int pageCount = 1 + kTIPageCount;
  if (st.page < 0 || st.page >= pageCount) st.page = 0;

  // Left column: where you are, and the way to the other pages. A handler only reports the
  // intent (onPage): the owner schedules the rebuild, it never runs from the mouse.
  const IRECT nav = body.GetFromLeft(body.W() * 0.24f).GetPadded(-3.f);
  attach(new skengui::ModulePanel(nav, "PAGES"));
  {
    const IRECT in = nav.GetReducedFromTop(26.f).GetPadded(-4.f);
    char title[64] = "Easy Edit";
    const char* group = "Performance";
    if (st.page > 0) {
      group = kTIPages[st.page - 1].group;
      title[0] = 0;
      snprintf(title, sizeof title, "%s", kTIPages[st.page - 1].title);
    }
    attach(new ITextControl(in.GetFromTop(16.f), group,
      IText(11.f, skmint::kMid, skmint::kFont, EAlign::Near)));
    attach(new ITextControl(in.GetFromTop(20.f), title,
      IText(15.f, skmint::kTheme, skmint::kFont, EAlign::Near)));

    const IRECT btns = in.GetFromBottom(40.f);
    auto mk = [&](const IRECT& r, const char* t, int d) {
      attach(new IVButtonControl(r.GetPadded(-2.f), [&st, d, pageCount](IControl*) {
        if (st.onPage) st.onPage((st.page + d + pageCount) % pageCount);
      }, t, DEFAULT_STYLE));
    };
    mk(btns.GetGridCell(0, 1, 2), "< PREV", -1);
    mk(btns.GetGridCell(1, 1, 2), "NEXT >", 1);

    // the page number, and how many parameters the page gathers
    char sub[48];
    if (st.page == 0)
      snprintf(sub, sizeof sub, "page 0 of %d", pageCount);
    else
      snprintf(sub, sizeof sub, "page %d of %d - %d runs", st.page, pageCount, kTIPages[st.page - 1].nruns);
    attach(new ITextControl(in.GetFromBottom(66.f).GetFromTop(16.f), sub,
      IText(10.f, skmint::kDim, skmint::kFont, EAlign::Near)));
  }

  // Right: the page's knobs, 4 x 4
  const IRECT grid = body.GetReducedFromLeft(body.W() * 0.24f).GetPadded(-3.f);
  int nEasy = 0;
  const int* easy = EasyBytes(&nEasy);
  int bytes[16];
  int nb = 0;
  if (st.page == 0) {
    for (int i = 0; i < nEasy && nb < 16; ++i) bytes[nb++] = easy[i];
  } else {
    const TIPage& pg = kTIPages[st.page - 1];
    for (int r = 0; r < pg.nruns && nb < 16; ++r) {
      const int16_t* run = kTIPageRuns[pg.runs0 + r];
      for (int b = run[0]; b <= run[1] && nb < 16; ++b) bytes[nb++] = b;
    }
  }
  for (int i = 0; i < nb; ++i) {
    const IRECT cell = grid.GetGridCell(i, 4, 4).GetPadded(-4.f);
    const TIParam* p = FindTIParam(bytes[i]);
    attach(new SkPatchKnob(cell, st, bytes[i], p ? p->name : "", mintStyle));
  }
  if (!nb)
    attach(new ITextControl(grid.GetCentredInside(200.f, 20.f), "no single-patch parameters here",
      IText(12.f, skmint::kDim, skmint::kFont, EAlign::Center)));
}

} // namespace skvirus
