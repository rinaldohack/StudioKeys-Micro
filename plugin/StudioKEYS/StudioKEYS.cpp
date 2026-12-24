/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#include "StudioKEYS.h"
#include "IPlug_include_in_plug_src.h"
#include "SkPanelControls.h"
#include "SkQwerty.h"
#include "SettingsDesk.h"
#include "PanelLayout.h"
#include "LangStrings.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <vector>

namespace {

static std::atomic<int> gProcessInstanceCount {0};

IVStyle MintStyle()
{
  return DEFAULT_STYLE
    .WithColor(kBG, skmint::kSurf)
    .WithColor(kFG, skmint::kTheme)
    .WithColor(kPR, skmint::kAccent)
    .WithColor(kFR, skmint::kSurf)
    .WithColor(kSH, IColor(40, 0, 0, 0))
    .WithLabelText(IText(14.f, skmint::kText, skmint::kFont))
    .WithValueText(IText(14.f, skmint::kText, skmint::kFont));
}

/* PATCH button for the shared per-patch strip. It shows the selected track's
 * current sound and opens the PATCH BROWSER window, which browses the keyboard's
 * own preset bank (the board's PRESETS / USER pages): every engine's factory
 * presets in ENGINE_ORDER, then the NOR user slots, with the CFW FAV star and
 * LIST ALL|FAV filter. Selecting a factory preset of another engine swaps the
 * desk. The adjacent LIB / BAY buttons open their windows. */
class PatchSelector final : public IControl
{
public:
  using ActionFn = std::function<void()>;

  PatchSelector(const IRECT& bounds, ActionFn onOpen)
  : IControl(bounds)
  , mOnOpen(std::move(onOpen))
  {
  }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(skmint::kWell, mRECT, 4.f);
    g.DrawRoundRect(skmint::kTheme, mRECT, 4.f, 0, 1.25f);
    g.DrawText(IText(13.f, skmint::kInk, skmint::kFont, EAlign::Near), "PATCH", mRECT.GetFromTop(18.f).GetPadded(-3.f));

    const char* name = sk_host_trk_name(sk_host_selected_track());
    const IRECT valueRect = mRECT.GetFromBottom(22.f).GetPadded(-3.f);
    g.DrawText(IText(14.f, skmint::kAccent, skmint::kFont, EAlign::Near),
      name && name[0] ? name : "Browse…", valueRect.GetReducedFromRight(14.f));
    const float cx = mRECT.R - 9.f;
    const float cy = valueRect.MH();
    g.FillTriangle(skmint::kTheme, cx - 3.f, cy - 2.f, cx + 3.f, cy - 2.f, cx, cy + 3.f);
  }

  void OnMouseDown(float, float, const IMouseMod&) override
  {
    if (mOnOpen)
      mOnOpen();
  }

private:
  ActionFn mOnOpen;
};

static int FwEditId(int i)
{
  static const int kIds[] = {
    skdesk::kP_E0, skdesk::kP_E1, skdesk::kP_E2, skdesk::kP_E3,
    skdesk::kP_E4, skdesk::kP_E5, skdesk::kP_E6, skdesk::kP_E7
  };
  return kIds[i & 7];
}

/* Remove one control by tag WITHOUT dangling pointers.
 *
 * IGraphics::RemoveControlWithTag() is NOT safe for dynamically rebuilt UI:
 * it calls WDL_PtrList<IControl>::DeletePtr() directly and never touches the
 * graphics bookkeeping that still references the freed object —
 *   mMouseOver / mMouseOverIdx, mCapturedMap, mInPopupMenu, mInTextEntry.
 * Because LayoutUI() calls EnableMouseOver(true), mousemoves keep mMouseOver
 * pointing at whatever is under the cursor. Tearing down desk controls while the
 * pointer sits on one, then moving the mouse, makes IGraphics::OnMouseOver()
 * call mMouseOver->OnMouseOut() on freed memory → SIGSEGV at vtable +0x38.
 *
 * IGraphics::RemoveControl(IControl*) does the full cleanup (ReleaseMouseCapture
 * + ClearMouseOver + popup/text-entry reset + tag erase), so always remove by
 * pointer. We look the control up by tag first so callers can keep using tags.
 * Calling ClearMouseOver/ReleaseMouseCapture directly is not an option: both are
 * private/insufficient (ReleaseMouseCapture leaves mMouseOver dangling). */
static void SafeRemoveControlByTag(IGraphics* g, int tag)
{
  if (!g)
    return;
  if (IControl* c = g->GetControlWithTag(tag))
    g->RemoveControl(c);
}

} // namespace

StudioKEYS::StudioKEYS(const InstanceInfo& info)
: iplug::Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
  GetParam(kParamGain)->InitDouble("Gain", 80., 0., 100.0, 0.01, "%");
  GetParam(kParamUnleashed)->InitBool("Unleashed", false);
  GetParam(kParamDesk)->InitEnum("Desk", 0, skdesk::kNumEngines + 1);
  for (int i = 0; i < skdesk::kNumEngines; ++i)
    GetParam(kParamDesk)->SetDisplayText(i, skdesk::kEngines[i].name);
  GetParam(kParamDesk)->SetDisplayText(skdesk::kNumEngines, "SETTINGS");
  GetParam(kParamColor)->InitInt("COLOR", 0, 0, (int) sk_host_npalettes() - 1);
  GetParam(kParamGlide)->InitInt("Glide", 0, 0, 127);
  GetParam(kParamGlMode)->InitInt("GlMode", 0, 0, 1); /* the firmware's N_GLMODE: RATE, TIME */
  GetParam(kParamVoice)->InitEnum("Voice", 0, 4); /* 0 POLY, 1 MONO, 2 LEG, 3 UNI (P_VOICE) */
  GetParam(kParamAttack)->InitDouble("Attack", 10., 0., 127., 1.);
  GetParam(kParamDecay)->InitDouble("Decay", 70., 0., 127., 1.);
  GetParam(kParamSustain)->InitDouble("Sustain", 90., 0., 127., 1.);
  GetParam(kParamRelease)->InitDouble("Release", 60., 0., 127., 1.);
  static const char* kEn[] = {"E0", "E1", "E2", "E3", "E4", "E5", "E6", "E7"};
  for (int i = 0; i < 8; ++i)
    GetParam(kParamE0 + i)->InitDouble(kEn[i], 64., 0., 127., 1.);
  GetParam(kParamExtClock)->InitBool("Use external MIDI clock", true);

  gProcessInstanceCount.fetch_add(1, std::memory_order_relaxed);

#if IPLUG_EDITOR
  mMakeGraphicsFunc = [&]() {
    return MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS, GetScaleForScreen(PLUG_WIDTH, PLUG_HEIGHT));
  };
  mLayoutFunc = [&](IGraphics* pGraphics) { LayoutUI(pGraphics); };
#endif
}

StudioKEYS::~StudioKEYS()
{
  gProcessInstanceCount.fetch_sub(1, std::memory_order_relaxed);
  mLock.Release();
}

#if IPLUG_DSP

void StudioKEYS::ApplyMintFromHost()
{
  skmint::SyncFromHost();
}

void StudioKEYS::LayoutUI(IGraphics* pGraphics)
{
  mHost.Init();
  ApplyPendingRestore();          /* H3: before the splash, so it shows the restored project */
  mLock.Claim();
  ApplyMintFromHost();
  mLastStateSig = sk_host_state_sig();
  /* P6f: the boot splash: the mark on the screen and the 16 pads as a red loading bar, all green for
   * the last 0.2 s (the same second the CFW runs at power-on). The firmware's own frames resume when
   * it ends. The host plays it once per power-on and says 0 afterwards, so reopening the window (a new
   * IGraphics every time) shows the live screen instead of parking on the splash - which is what used
   * to happen whenever the host had the silent device suspended and the splash's clock never moved. */
  (void) sk_host_boot_anim();

  pGraphics->AttachCornerResizer(EUIResizerMode::Scale, false);
  pGraphics->AttachPanelBackground(skmint::kBg);
  pGraphics->EnableMouseOver(true);
  skmint::EnsureFont(pGraphics);

  const IVStyle mintStyle = MintStyle();
  const IRECT b = pGraphics->GetBounds().GetPadded(-10.f);

  /* Top chrome bar (FL Studio style top strip). Kept minimal: the wordmark, a bare horizontal
   * VU meter, the live status line and the LINK button. The MASTER fader and the
   * Unleashed/Limited toggle live on the SETTINGS card, their natural home. The old top-right
   * chip row (status + polyphony warning overlapping each other) is gone: each element now owns
   * a fixed slice of the bar, laid out left to right. */
  const IRECT chrome = b.GetFromTop(sklayout::kChromeH);
  pGraphics->AttachControl(new SkBrandTitleControl(chrome.GetFromLeft(250.f)));
  /* Horizontal VU meter right beside the logo/wordmark. No dB markings: the
   * value text ("-xx dB") is suppressed (WithShowValue(false)) — the LED bar
   * alone reads the level, which is what we want. */
  IVStyle vuStyle = mintStyle.WithColor(kFG, skmint::kTheme).WithColor(kBG, skmint::kWell).WithShowValue(false);
  const IRECT vuRect = chrome.GetReducedFromLeft(258.f).GetFromLeft(200.f).GetMidVPadded(7.f);
  pGraphics->AttachControl(new IVLEDMeterControl<2>(vuRect, "", vuStyle, EDirection::Horizontal), kCtrlTagMeter);

  /* Chrome right: [ status ........ ][ poly warn ][ LINK ]. LINK is 88 px so the 14 pt label
   * fits with its padding (the old 64 px box clipped it). */
  const IRECT linkRect = chrome.GetFromRight(88.f).GetMidVPadded(4.f);
  pGraphics->AttachControl(new SkLinkButton(linkRect,
    [this]() { return mUsb.IsOpen(); },
    [this]() {
      mSurf.SetKeyboardConnected(mUsb.IsOpen());
      ShowSyncDialog(true);
      UpdateStatusText();
    }), kCtrlTagLinkBtn);

  const IRECT polyRect = chrome.GetReducedFromRight(92.f).GetFromRight(96.f).GetMidVPadded(6.f);
  pGraphics->AttachControl(new ITextControl(polyRect,
    "", IText(12.f, skmint::kAccent, skmint::kFont, EAlign::Far)), kCtrlTagPolyWarn);
  /* P18: UNDO / REDO at the right end of the status line — the CFW's SAVE-held swap on the
   * current patch (engine, preset, parameters, FM6 patch). */
  const IRECT redoRect(polyRect.L - 8.f - 52.f, chrome.T + 4.f, polyRect.L - 8.f, chrome.B - 4.f);
  const IRECT undoRect(redoRect.L - 6.f - 52.f, chrome.T + 4.f, redoRect.L - 6.f, chrome.B - 4.f);
  pGraphics->AttachControl(new skundo::UndoButton(undoRect, skundo::Mode::Undo,
    [this]() { DoUndo(); }), kCtrlTagUndoBtn);
  pGraphics->AttachControl(new skundo::UndoButton(redoRect, skundo::Mode::Redo,
    [this]() { DoRedo(); }), kCtrlTagRedoBtn);
  const IRECT statusRect(chrome.L + 466.f, chrome.T + 4.f, undoRect.L - 8.f, chrome.B - 4.f);
  pGraphics->AttachControl(new ITextControl(statusRect,
    "", IText(13.f, skmint::kText, skmint::kFont, EAlign::Near)), kCtrlTagStatus);

  /* P18: the standard undo/redo shortcuts. Cmd on macOS, Ctrl on Windows/Linux (IKeyPress::C);
   * Shift+Cmd/Ctrl+Z and Ctrl+Y redo. Handled after the focused control, so a name field keeps
   * its own undo. */
  pGraphics->SetKeyHandlerFunc([this](const IKeyPress& key, bool isUp) -> bool {
    if (isUp || !key.C || key.A)
      return false;
    const char c = key.utf8[0];
    if (c == 'z' || c == 'Z' || key.VK == 90)
    {
      if (key.S)
        DoRedo();
      else
        DoUndo();
      return true;
    }
    if (c == 'y' || c == 'Y' || key.VK == 89)
    {
      DoRedo();
      return true;
    }
    return false;
  });

  /* Desk band — hero editor and DMA debugger */
  const IRECT deskBand = b.GetReducedFromTop(sklayout::kChromeH + 4.f).GetFromTop(b.H() * sklayout::kDeskFrac);
  pGraphics->AttachControl(new SkThemedPanel(deskBand, SkThemedPanel::Style::Surface, 6.f), kCtrlTagDeskPanel);
  /* Top of desk band: Desk selector & title on left, Quick actions on right */
  const IRECT deskHdr = deskBand.GetFromTop(28.f).GetPadded(-3.f);
  pGraphics->AttachControl(new IVMenuButtonControl(deskHdr.GetFromLeft(140.f).GetPadded(-2.f),
    kParamDesk, "", mintStyle));
  pGraphics->AttachControl(new ITextControl(deskHdr.GetReducedFromLeft(148.f).GetFromLeft(220.f).GetPadded(-2.f),
    "ANALOG", IText(16.f, skmint::kTheme, skmint::kFont, EAlign::Near)), kCtrlTagDeskTitle);

  /* Quick action buttons on desk top right: Init / Load / Save / Store */
  const IRECT actR = deskHdr.GetFromRight(310.f).GetPadded(-2.f);
  /* Live CFW mode pills beside the action buttons (mirrors HOME's mode bar) */
  auto markHudDirty = [this]() {
    IGraphics* g = GetUI();
    if (!g)
      return;
    for (int i = 0; i < 16; ++i)
      if (auto* p = dynamic_cast<SkPadControl*>(g->GetControlWithTag(kCtrlTagPad0 + i)))
        if (p->RefreshFromHost())
          p->SetDirty(false);
    for (int i = 0; i < 4; ++i)
      if (auto* f = dynamic_cast<SkFaderControl*>(g->GetControlWithTag(kCtrlTagFader0 + i)))
        if (f->RefreshFromHost())
          f->SetDirty(false);
    if (auto* s = g->GetControlWithTag(kCtrlTagScreen))
      s->SetDirty(false);
  };
  const IRECT fdrPillR(actR.L - 8.f - 116.f, actR.T + 1.f, actR.L - 8.f, actR.B - 1.f);
  const IRECT padPillR(fdrPillR.L - 6.f - 112.f, actR.T + 1.f, fdrPillR.L - 6.f, actR.B - 1.f);
  pGraphics->AttachControl(new SkModePillControl(padPillR, SkModePillControl::Kind::PadMode, markHudDirty),
                           kCtrlTagPadModePill);
  pGraphics->AttachControl(new SkModePillControl(fdrPillR, SkModePillControl::Kind::FaderMode, markHudDirty),
                           kCtrlTagFaderModePill);
  pGraphics->AttachControl(new IVButtonControl(actR.GetGridCell(0, 1, 4).GetPadded(-2.f),
    [this](IControl*) {
      for (int i = 0; i < 8; ++i)
        sk_host_set_param((uint32_t) skdesk::kP_E0 + i, 64);
      sk_host_set_param((uint32_t) skdesk::kP_ATK, 10);
      sk_host_set_param((uint32_t) skdesk::kP_DEC, 70);
      sk_host_set_param((uint32_t) skdesk::kP_SUS, 90);
      sk_host_set_param((uint32_t) skdesk::kP_REL, 60);
      sk_host_ui_pump();
      SyncDeskFromHost();
      UpdateStatusText();
    }, "Init", mintStyle));
  pGraphics->AttachControl(new IVButtonControl(actR.GetGridCell(1, 1, 4).GetPadded(-2.f),
    [this](IControl*) {
      /* Load the selected track's own first factory preset of its engine —
       * a real keyboard sound, not the plugin's demo library. */
      const unsigned rank = sk_host_sel_engine_rank();
      if (rank < (unsigned) skdesk::kNumEngines && sk_host_engine_factory_count(rank))
        ApplyBankPreset(rank, 0, 0);
      else
        RefreshAfterLoad();
    }, "Load", mintStyle));
  pGraphics->AttachControl(new IVButtonControl(actR.GetGridCell(2, 1, 4).GetPadded(-2.f),
    [this](IControl*) {
      if (mLock.State() == SK_LOCK_ON)
        mLock.Autosave();
      UpdateStatusText();
    }, "Save", mintStyle));
  pGraphics->AttachControl(new IVButtonControl(actR.GetGridCell(3, 1, 4).GetPadded(-2.f),
    [this](IControl*) {
      if (mLock.State() == SK_LOCK_ON)
        mLock.Autosave();
      UpdateStatusText();
    }, "Store", mintStyle));

  /* Invisible tags for backwards compatibility */
  pGraphics->AttachControl(new ITextControl(IRECT(), "", IText(12.f, skmint::kText, skmint::kFont)), kCtrlTagSurfaceStatus)->Hide(true);

  /* The single combined patch window (browser + user + imports). Created once;
   * the strip's PATCH button opens it. RaisePatchWindows re-attaches it on top
   * (iPlug2 z-order). */
  RaisePatchWindows();

  /* Compact hardware SMK37 faceplate below desk */
  const float panelTop = sklayout::kChromeH + 4.f + deskBand.H() + 4.f;
  const IRECT panel = b.GetReducedFromTop(panelTop).GetReducedFromBottom(sklayout::kKeybedH + 6.f);
  pGraphics->AttachControl(new SkThemedPanel(panel, SkThemedPanel::Style::DeepBlack, 6.f), kCtrlTagSmkPanel);

  const IRECT screenCol = panel.GetFromLeft(panel.W() * sklayout::kScreenColFrac).GetPadded(-4.f);
  const IRECT btnUnder = screenCol.GetFromBottom(sklayout::kUnderScreenH);
  const float screenSide = std::min(screenCol.W() - 2.f, screenCol.H() - sklayout::kUnderScreenH - 2.f);
  const IRECT screenR = screenCol.GetReducedFromBottom(sklayout::kUnderScreenH)
                          .GetCentredInside(screenSide, screenSide);
  pGraphics->AttachControl(new SkScreenControl(screenR), kCtrlTagScreen);

  auto onBit = [this](uint32_t bit, bool down) {
    if (down)
      mBtnMask |= (1u << bit);
    else
      mBtnMask &= ~(1u << bit);
    PushButtonMask();
  };
  auto onExtra = [this](uint32_t x, bool down) {
    if (down)
      mExtraMask |= (1u << x);
    else
      mExtraMask &= ~(1u << x);
    sk_host_smk_extra(mExtraMask);
    if (down && x == SK_X_RIGHT)
      UpdateSurfaceStatus(mSurf.KeyboardConnected()
        ? "Hold > for Live…" : "Keyboard not connected — Live/MCU leave on the keyboard's ports.");
    if (down && x == SK_X_BT)
      ShowBtModal();                                  /* P6e: no radio in the companion */
    if (down && x == SK_X_FADER)
      UpdateSurfaceStatus(mSurf.KeyboardConnected()
        ? "Hold FADER for MCU…" : "Keyboard not connected — Live/MCU leave on the keyboard's ports.");
  };

  /* Under screen: 2 columns × 3 rows
   *   BANK | FADER
   *   <    | >
   *   OCT- | OCT+ */
  struct UnderScreenBtn { const char* title; uint32_t bit; bool extra; };
  static const UnderScreenBtn kUnderScreen[6] = {
    {"KNOB BANK", kBtnHOME, false},
    {"FADER BANK", SK_X_FADER, true},
    {"<", SK_X_LEFT, true},
    {">", SK_X_RIGHT, true},
    {"OCT-", kBtnOCTDN, false},
    {"OCT+", kBtnOCTUP, false},
  };
  for (int i = 0; i < 6; ++i)
  {
    const IRECT cell = btnUnder.GetGridCell(i, 3, 2).GetPadded(-2.f);
    const int tag = kCtrlTagSmkBtn0 + 12 + i;      /* P6c: labels 12..17 (KNOB BANK .. OCT+) */
    if (kUnderScreen[i].extra)
      pGraphics->AttachControl(new SkHoldButton(cell, kUnderScreen[i].bit,
        kUnderScreen[i].title, onExtra), tag);
    else
      pGraphics->AttachControl(new SkHoldButton(cell, kUnderScreen[i].bit,
        kUnderScreen[i].title, onBit), tag);
  }

  /* Columns tile the faceplate: the mid column starts exactly where the screen column ends and
   * stops where the fader column starts (PanelLayout.h). The old hard-coded 0.20 start predates
   * P9's 0.24 screen column, which left the pad grid and the leftmost knob 51 px inside the
   * under-screen buttons — pad 1 / pad 9 were drawn over KNOB BANK / FADER BANK. */
  const IRECT mid = panel.GetReducedFromLeft(panel.W() * sklayout::kScreenColFrac)
                      .GetReducedFromRight(panel.W() * sklayout::kRightFrac).GetPadded(-4.f);
  const IRECT knobsRow = mid.GetFromTop(mid.H() * sklayout::kKnobsBandFrac);
  for (int i = 0; i < 8; ++i)
  {
    const IRECT cell = knobsRow.GetGridCell(i, 1, 8).GetPadded(-2.f);
    const float side = std::min({cell.W(), cell.H(), sklayout::kKnobSize + 30.f});
    pGraphics->AttachControl(new SkEncKnob(cell.GetCentredInside(side, side), (uint32_t) i),
                             kCtrlTagEnc0 + i);
  }

  const IRECT padsRow = mid.GetFromBottom(mid.H() * sklayout::kPadsBandFrac);
  /* Pads are page-aware action buttons (plan P4/P5b): SkPadControl injects the edge with
   * sk_host_pad(), and the firmware's pad map (ui_pads.c) owns what a tap does — a drawbar step, a
   * switch, a drum strike. The old mirror of the panel scan also sent 0x93/0xD3 notes, which made
   * every pad play the selected track's engine as well (a drawbar pad sounded a note). Only the
   * Live/HUI surfaces still emit their own notes: there a pad is a clip / transport key. */  auto onPad = [this](int pad, SkPadEvent ev, int value) {
    (void) value;
    if (mSurf.GetMode() == sksurface::Mode::Live || mSurf.GetMode() == sksurface::Mode::Hui)
    {
      const uint8_t vel = (ev == SkPadEvent::Hit) ? (uint8_t) kPadFixedVelocity : 0;
      std::string refuse;
      if (!mSurf.SendPad(pad, vel, mMidi, refuse))
        UpdateSurfaceStatus(refuse.c_str());
      return;
    }
    /* Synth mode: the action already ran in SkPadControl (sk_host_pad), so there is nothing to send. */
  };
  for (int i = 0; i < 16; ++i)
  {
    /* P5f: row order is the wiring datasheet's (genkigenki/fm1-to-smk37, 01-hardware.md 6.3,
     * verified with `padtest`): the TOP row is hardware pads 0..7 (printed 1..8) and the BOTTOM
     * row 8..15 (9..16), both left to right. The old code had it upside down, so U01 sat in the
     * second row and U09 in the first while the CFW's legend and the perf page counted 1..8 on
     * top. Pad *number* is the printed one, and it is also the firmware's pad index. */
    const IRECT cell = padsRow.GetGridCell(i / 8, i % 8, 2, 8).GetPadded(-2.f);
    pGraphics->AttachControl(new SkPadControl(cell, i, onPad), kCtrlTagPad0 + i);
  }

  const IRECT right = panel.GetFromRight(panel.W() * sklayout::kRightFrac).GetPadded(-4.f);
  const IRECT faders = right.GetFromTop(right.H() * sklayout::kFaderBandFrac);
  for (int i = 0; i < 4; ++i)
  {
    pGraphics->AttachControl(
      new SkFaderControl(faders.GetGridCell(i, 1, 4).GetPadded(-4.f), i), kCtrlTagFader0 + i);
  }

  /* Side keys: 12 buttons under faders */
  const IRECT btn12 = right.GetFromBottom(right.H() * sklayout::kBtn12BandFrac);
  struct UnderFaderBtn { const char* title; uint32_t bit; bool extra; };
  /* P6b: the real SMK-37 printed names. Row 1 = ARP | NOTE REPEAT | SCALE | CHORD | GLOBAL | BT,
   * row 2 = PATCH | PARA | FX | SEQ | SEQ PLAY | SEQ REC. The printed PATCH button is the firmware's
   * B_SAVE role; PARA is B_EDIT. */
  static const UnderFaderBtn kUnderFaders[12] = {
    {"ARP", kBtnARP, false},
    {"NOTE REPEAT", SK_X_REPEAT, true},
    {"SCALE", kBtnSCL, false},
    {"CHORD", SK_X_CHORD, true},
    {"GLOBAL", kBtnGLO, false},
    {"BT", SK_X_BT, true},
    {"PATCH", kBtnSAVE, false},
    {"PARA", kBtnEDIT, false},
    {"FX", kBtnFX, false},
    {"SEQ", kBtnSEQ, false},
    {"SEQ PLAY", kBtnPLAY, false},
    {"SEQ REC", kBtnREC, false},
  };
  for (int i = 0; i < 12; ++i)
  {
    const IRECT cell = btn12.GetGridCell(i, 2, 6).GetPadded(-2.f);
    const int tag = kCtrlTagSmkBtn0 + i;           /* P6c: labels 0..11 (ARP .. SEQ REC) */
    if (kUnderFaders[i].extra)
      pGraphics->AttachControl(new SkHoldButton(cell, kUnderFaders[i].bit,
        kUnderFaders[i].title, onExtra), tag);
    else
      pGraphics->AttachControl(new SkHoldButton(cell, kUnderFaders[i].bit,
        kUnderFaders[i].title, onBit), tag);
  }

  /* P12: one self-drawing LINK window (MIDI port selector + first-sync direction), attached last
   * so it draws above the desk. The desk controls are hidden while it is open, so a desk rebuild
   * can never bury it (the old five-control dialog could sit under the rebuilt desk). */
  skoverlay::LinkWindow::Hooks linkHooks;
  linkHooks.ports = []() { return skusb::MidiLink::ListPorts(); };
  linkHooks.current = [this]() { return mUsb.PortName(); };
  linkHooks.linked = [this]() { return mUsb.IsOpen(); };
  linkHooks.connect = [this](const std::string& port) {
    if (!mUsb.OpenNamed(port))
      mSurf.SetKeyboardConnected(false);
    else
    {
      mSurf.SetKeyboardConnected(true);
      mLock.OnPlugDetected();
      mLinkCable = true;
    }
    mLinkCable = mUsb.IsOpen();
    UpdateStatusText();
    if (auto* b = GetUI() ? GetUI()->GetControlWithTag(kCtrlTagLinkBtn) : nullptr)
      b->SetDirty(false);
  };
  linkHooks.disconnect = [this]() {
    mUsb.Close();
    mLinkCable = false;
    mSurf.SetKeyboardConnected(false);
    UpdateStatusText();
    if (auto* b = GetUI() ? GetUI()->GetControlWithTag(kCtrlTagLinkBtn) : nullptr)
      b->SetDirty(false);
  };
  linkHooks.rescan = []() {};
  linkHooks.pluginToHw = [this]() {
    mLock.ChoosePluginToHw();
    mContinuousSave = mLock.State() == SK_LOCK_ON;
    UpdateStatusText();
  };
  linkHooks.hwToPlugin = [this]() {
    mLock.ChooseHwToPlugin();
    mContinuousSave = mLock.State() == SK_LOCK_ON;
    UpdateStatusText();
  };
  linkHooks.status = [this]() {
    if (mUsb.IsOpen())
    {
      const char* lock = mLock.State() == SK_LOCK_ON ? "locked" : (mLock.State() == SK_LOCK_ASK ? "sync?" : "unlocked");
      std::string s = "Connected · " + mUsb.PortName() + " · " + lock;
      /* P6h: the keyboard's own output clock and pitch lock, as it reports them over the link. */
      const int32_t ppm = sk_host_hw_rate_ppm();
      const int32_t trim = sk_host_hw_rate_trim();
      if (mLock.State() == SK_LOCK_ON && (ppm || trim))
      {
        char b[96];
        snprintf(b, sizeof b, " · clk %.1f kHz (%+.0f ppm) · lock %+.3f %%",
                 44.1 * (1.0 + ppm / 1e6), (double) ppm, trim / 655.36);
        s += b;
      }
      return s;
    }
    if (!mUsb.Error().empty())
      return mUsb.Error();
    return std::string("Not linked — pick the keyboard's MIDI port, then Connect.");
  };
  /* The modal windows are attached at the END of LayoutUI (after the faceplate, pads, faders
   * and keybed): iPlug2 draws and hit-tests controls in attach order, so attaching last is what
   * puts a window on top. They are NOT removed and re-attached when opened — RemoveControl
   * deletes the control, so re-attaching the same pointer was a use-after-free (the
   * ShowGameWindow SIGSEGV on 2026-10-19). */
  auto* linkWin = new skoverlay::LinkWindow(pGraphics->GetBounds(), linkHooks,
    [this]() { SetDeskHiddenForModal(false); UpdateStatusText(); });

  /* P19/P20: FLAPPY / TETRIS, the same game the CFW plays, in a bigger window. */
  auto* gameWin = new skgame::GameWindow(pGraphics->GetBounds(),
    [this]() {
      mGameWinOpen = false;
      sk_host_game_close();
      SetDeskHiddenForModal(false);
      if (IGraphics* g = GetUI())
        g->SetAllControlsDirty();
    });

  IRECT keyboardBounds = b.GetFromBottom(sklayout::kKeybedH);
  IRECT wheelsBounds = keyboardBounds.ReduceFromLeft(90.f).GetPadded(-4.f);
  pGraphics->AttachControl(new SkKeyboardControl(keyboardBounds, 21, 108), kCtrlTagKeyboard);
  pGraphics->AttachControl(new IWheelControl(wheelsBounds.FracRectHorizontal(0.5)), kCtrlTagBender);
  pGraphics->AttachControl(new IWheelControl(wheelsBounds.FracRectHorizontal(0.5, true),
    IMidiMsg::EControlChangeMsg::kModWheel), kCtrlTagModWheel);

  /* Last attached = topmost (IGraphics draws / hit-tests in attach order). */
  pGraphics->AttachControl(linkWin, kCtrlTagSyncWindow);
  pGraphics->AttachControl(gameWin, kCtrlTagGameWindow);

  pGraphics->SetKeyHandlerFunc([pGraphics](const IKeyPress& key, bool isUp) {
    /* SkQwerty.h: the letters' notes, in a table the popups can release before a native menu takes
     * the key-ups (the "played notes, opened a dropdown, the note stuck" bug). The keybed highlight
     * comes from the notes themselves (ProcessMidiMsg -> PushKbNote), as for any other note. */
    return skqwerty::handle(pGraphics, key, isUp);
  });

  /* —— About / UBOOT roast modal (single self-drawing overlay) —— */
  mAboutWinOpen = false;

  mLastDeskBuilt = -1;
  RebuildDesk(pGraphics);

  mLastLarge = (int) sk_host_menu_get(sksettings::kMiLarge);
  ApplyLargeScale();

  UpdateStatusText();
}

int StudioKEYS::CurrentDeskBuildKey() const
{
  /* One formula for both RebuildDesk() and OnIdle()'s change check. Mixing the
   * two (rank*64+track vs engine*32+desk) meant the rebuild no-op guard never
   * matched and the desk could stay on the previous card. */
  sk_host_ui_t u {};
  sk_host_ui_get(&u);
  const int desk = GetParam(kParamDesk)->Int();
  if (desk >= skdesk::kNumEngines)
    return 1000; /* SETTINGS */
  if (std::strcmp(u.page_title, "GLOBAL") == 0)
    return 2001;
  if (std::strcmp(u.page_title, "SYSTEM") == 0)
    return 2002;
  if (desk >= 0 && desk < skdesk::kNumEngines &&
      std::strcmp(skdesk::kEngines[desk].name, "FM6") == 0 &&
      sk_host_fm_is_fmx() != 0)
    return desk + 100; /* FM-X 8-op mode on FM6 desk */
  return desk; /* engine desk indexed by ENGINE_ORDER rank */
}

void StudioKEYS::RebuildDesk(IGraphics* pGraphics)
{
  IGraphics* g = pGraphics ? pGraphics : GetUI();
  if (!g)
    return;

  const int desk = GetParam(kParamDesk)->Int();
  sk_host_ui_t ui {};
  sk_host_ui_get(&ui);
  const bool globalPage = (std::strcmp(ui.page_title, "GLOBAL") == 0 || std::strcmp(ui.page_title, "SYSTEM") == 0);
  const int buildKey = CurrentDeskBuildKey();

  if (auto* t = g->GetControlWithTag(kCtrlTagDeskTitle))
  {
    if (globalPage)
      t->As<ITextControl>()->SetStr(ui.page_title[0] ? ui.page_title : "GLOBAL");
    else
      t->As<ITextControl>()->SetStr(desk >= skdesk::kNumEngines ? "SETTINGS" : skdesk::kEngines[desk].name);
  }

  /* Cleanly remove previous desk controls when desk view changes. */
  if (mLastDeskBuilt == buildKey && !mDeskCtrlTags.empty())
    return;

  /* Tear down by POINTER (SafeRemoveControlByTag → IGraphics::RemoveControl),
   * never RemoveControlWithTag: the latter frees the control but leaves
   * IGraphics::mMouseOver / mCapturedMap / mInPopupMenu pointing at it, and the
   * next mousemove or mouseup dereferences freed memory (SIGSEGV). */
  g->ReleaseMouseCapture();
  for (int tag : mDeskCtrlTags)
    SafeRemoveControlByTag(g, tag);
  mDeskCtrlTags.clear();
  mLastDeskBuilt = buildKey;

  const IVStyle mintStyle = MintStyle();
  const IRECT b = g->GetBounds().GetPadded(-10.f);
  const IRECT deskBand = b.GetReducedFromTop(sklayout::kChromeH + 4.f).GetFromTop(b.H() * sklayout::kDeskFrac);
  const IRECT body = deskBand.GetReducedFromTop(32.f).GetPadded(-8.f);
  const bool settings = desk >= skdesk::kNumEngines;
  const skdesk::EngineDesk* eng = settings ? nullptr : &skdesk::kEngines[std::clamp(desk, 0, skdesk::kNumEngines - 1)];
  int tag = kCtrlTagDeskKnob0;

  auto attach = [&](IControl* c) {
    g->AttachControl(c, tag);
    mDeskCtrlTags.push_back(tag++);
  };

  auto attachParam = [&](const IRECT& r, uint32_t ei) {
    if (ei >= (uint32_t)eng->nParams)
      return;
    const char* lab = sk_host_edit_label((uint32_t) desk, (uint32_t) ei);
    if (!lab || !lab[0] || lab[0] == '-')
      lab = eng->params[ei];
    if (lab && lab[0] == '-')
      return;

    const uint32_t fwId = sk_host_pe0_id() + ei;
    struct sk_host_param_info info = {0};
    if (sk_host_get_param_info(fwId, &info) && (info.names || info.fmt == 8))
    {
      attach(new SkParamMenu(r.GetCentredInside(std::min(r.W() - 4.f, 96.f), 42.f), fwId, lab, mintStyle));
    }
    else
    {
      attach(new SkParamKnob(r.GetCentredInside(58.f), fwId, lab, mintStyle));
    }
  };

  if (settings)
  {
    attach(new ITextControl(body.GetFromTop(20.f),
      sklang::T("SETTINGS · SYSTEM & HARDWARE CONFIGURATION"),
      IText(16.f, skmint::kTheme, skmint::kFont, EAlign::Near)));
    {
      /* P5f: own tag, so OnIdle can tick its timer. IGraphics only dispatches IControl::OnGUIIdle
       * under USE_IDLE_CALLS (never defined here), so a SettingsPanel attached through the generic
       * helper never ran its UBOOT notice's auto-close. */
      auto* sp = new sksettings::SettingsPanel(body.GetReducedFromTop(24.f),
      [this](uint32_t row) {
        if (row == sksettings::kMiAbout)
          mPendingAbout = true; /* defer: SettingsPanel fires this from OnMouseDown */
        else if (row == sksettings::kMiUpdate)
          mPendingUboot = true;
        else if (row == sksettings::kMiFlappy)
          sk_host_game_open(SK_GAME_FLAPPY);
        else if (row == sksettings::kMiTetris)
          sk_host_game_open(SK_GAME_TETRIS);
        else if (row == sksettings::kMiTest)
          mPendingTest = true; /* defer: SettingsPanel fires this from OnMouseDown; the roast is a modal */
        else if (row == sksettings::kCalPitch)
          mPendingWcal = 1;    /* CALIBRATE PITCH BEND: same, there is no pot here to measure */
        else if (row == sksettings::kCalMod)
          mPendingWcal = 2;    /* CALIBRATE MOD WHEEL */
        else if (row == sksettings::kMiExtClock)
        {
          const bool cur = GetParam(kParamExtClock)->Bool();
          GetParam(kParamExtClock)->Set(!cur);
          sk_host_set_gparam(2 /* G_CLOCK */, !cur ? 1 : 0);
        }
        else if (row == sksettings::kCalHardware)
        {
          sk_host_set_desk(skdesk::kNumEngines);
          sk_host_ui_pump();
          mBtnMask |= (1u << kBtnOCTUP);
          PushButtonMask();
          mBtnMask &= ~(1u << kBtnOCTUP);
          PushButtonMask();
        }
      });
      g->AttachControl(sp, kCtrlTagSettingsPanel);
      mDeskCtrlTags.push_back(kCtrlTagSettingsPanel);
    }
  }
  else
  {
    /* Hero area: engine desk on top, a shared per-patch VOICE module along the
     * bottom. Reserve the strip first so every engine desk lays out above it. */
    const IRECT heroBox = body.GetFromLeft(body.W() * 0.76f).GetPadded(-4.f);
    constexpr float kVoiceStripH = 92.f;
    const IRECT voiceRect = heroBox.GetFromBottom(kVoiceStripH).GetPadded(-2.f);
    const IRECT heroBody = heroBox.GetReducedFromBottom(kVoiceStripH + 8.f);
    const IRECT outCol = body.GetFromRight(body.W() * 0.24f).GetPadded(-4.f);

    // Single-patch output & FX sends column on the right (24% width)
    attach(new skengui::ModulePanel(outCol, "PATCH OUTPUT"));
    /* P8: reserve a strip at the bottom of the column for the live 8-up
     * PAGE inspector — the same PAGES[] the OLED is on (P8b lock). */
    const float kPageInspH = std::clamp(outCol.H() * 0.36f, 96.f, 124.f);
    const IRECT pageBox = outCol.GetFromBottom(kPageInspH).GetPadded(-2.f);
    const IRECT outArea = outCol.GetReducedFromBottom(kPageInspH + 4.f).GetReducedFromTop(24.f).GetPadded(-4.f);
    attach(new skengui::ModulePanel(pageBox, "PAGE"));
    {
      const IRECT pg = pageBox.GetReducedFromTop(22.f).GetPadded(-4.f);
      for (int i = 0; i < 8; ++i)
      {
        const IRECT cell = pg.GetGridCell(i, 2, 4).GetPadded(-3.f);
        g->AttachControl(new SkPageKnob(cell, (uint32_t) i), kCtrlTagPageKnob0 + i);
        mDeskCtrlTags.push_back(kCtrlTagPageKnob0 + i);
      }
    }
    {
      struct OutKnob { uint32_t fwId; const char* label; };
      static constexpr OutKnob kOut[6] = {
        { 0u,  "LVL"  },  /* P_LEVEL */
        { 39u, "PAN"  },  /* P_PAN */
        { 33u, "DIST" },  /* P_DIST */
        { 34u, "CHOR" },  /* P_CHOR */
        { 35u, "DLY"  },  /* P_DLY */
        { 36u, "REV"  },  /* P_REV */
      };
      for (int i = 0; i < 6; ++i)
      {
        const IRECT cell = outArea.GetGridCell(i, 3, 2).GetPadded(-2.f);
        const float sz = std::clamp(std::min(cell.W(), cell.H()) - 2.f, 36.f, 58.f);
        attach(new SkParamKnob(cell.GetCentredInside(sz), kOut[i].fwId, kOut[i].label, mintStyle));
      }
    }

    // Hero Engine Editor on the left (76% width)
    if (eng && std::strcmp(eng->name, "ANALOG") == 0)
    {
      attach(new ITextControl(heroBody.GetFromTop(18.f), "ANALOG — InfeKt VA · VIRUS B/C EDITOR (OSIRUS LAYOUT)",
        IText(15.f, skmint::kTheme, skmint::kFont, EAlign::Near)));
      /* Osirus-style 5-tab Virus B/C desk over the 256-byte patch (VirusParams.gen.h, filtered to
       * the 186 active InfeKt parameters from parameterDescriptions_C.json). Tab 0 is the 16-slot
       * Easy Edit (matching eng_infekt.c va_map); tabs 1..4 expose 24 sub-section pills covering
       * every remaining InfeKt byte with no dead TI-BIOS no-ops.
       * Every page pushes the full 256-byte patch via sk_host_infekt_load_patch (debounced in
       * OnIdle and flushed before any rebuild) so no page clobbers another. */
      const IRECT vArea = heroBody.GetReducedFromTop(22.f).GetPadded(-2.f);
      mVirusDesk.onPage = [this](int pg) {
        skvirus::SelectPage(mVirusDesk, pg);
        mRebuildPending.store(true);
      };
      mVirusDesk.onEdit = [this]() {
        mVaPatchPending.store(true);
        mDeskDirty.store(true);
      };
      {
        /* Sync from the engine's authoritative 256-byte patch (never overwrite raw Virus bytes
         * from the 12-value firmware window, which uses mapped WAVE/DTN/DRV/KTR encodings). */
        std::array<uint8_t, 256> pw {};
        if (sk_host_infekt_read_patch(pw.data(), 256u))
          skvirus::ApplyPatch(mVirusDesk, pw.data());
        else if (!mVirusDesk.loaded)
          skvirus::ApplyPatch(mVirusDesk, skvirus::InitPatch());
      }
      skvirus::AttachVirusDesk(attach, vArea, mintStyle, mVirusDesk);
    }
    else if (eng && std::strcmp(eng->name, "FM6") == 0)
    {
      const bool isFmx = sk_host_fm_is_fmx() != 0;
      attach(new ITextControl(heroBody.GetFromTop(18.f),
        isFmx ? "FM-X — MONTAGE M 8-OP SYNTHESIZER · 88 ALGORITHMS · SPECTRAL FORMS"
              : "FM6 — DX7 6-OP SYNTHESIZER · ROUTING MATRIX & OPERATORS",
        IText(15.f, isFmx ? skoverlay::badge::kFmxBorder : skmint::kTheme, skmint::kFont, EAlign::Near)));
      const IRECT fmArea = heroBody.GetReducedFromTop(22.f).GetPadded(-2.f);
      skfm6::AttachFm6Desk(attach, fmArea, mintStyle,
        [this]() {
          mLastDeskBuilt = -1;
          mRebuildPending.store(true);
        },
        [this]() {
          fmx_patch_t patch {};
          if (sk_host_fmx_get_patch(&patch, sizeof(patch)) >= (int) sizeof(patch))
          {
            mPendingFmxConvertPatch = patch;
            mPendingFmxConvert = true;
          }
        });
    }
    else if (eng && std::strcmp(eng->name, "WHEEL") == 0)
    {
      attach(new ITextControl(heroBody.GetFromTop(18.f), "WHEEL — HAMMOND B3 TONEWHEEL ORGAN · 9 DRAWBARS · LESLIE ROTARY · PERCUSSION",
        IText(15.f, skmint::kTheme, skmint::kFont, EAlign::Near)));
      const IRECT wheelArea = heroBody.GetReducedFromTop(22.f).GetPadded(-2.f);
      skwheel::AttachWheelDesk(attach, wheelArea, mintStyle, kParamAttack, kParamDecay, kParamSustain, kParamRelease);
    }
    else if (eng && std::strcmp(eng->name, "PHASE") == 0)
    {
      attach(new ITextControl(heroBody.GetFromTop(18.f), "PHASE — multi-waveform synthesizer with crossfeed and drone",
        IText(15.f, skmint::kTheme, skmint::kFont, EAlign::Near)));
      const IRECT phaseArea = heroBody.GetReducedFromTop(22.f).GetPadded(-2.f);
      const skengui::AttachParamFn putParam = [&](const IRECT& r, uint32_t ei) { attachParam(r, ei); };
      skphase::AttachPhaseDesk(attach, putParam, phaseArea, mintStyle, kParamAttack, kParamDecay,
                               kParamSustain, kParamRelease);
    }
    else if (eng && std::strcmp(eng->name, "WTABLE") == 0)
    {
      attach(new ITextControl(heroBody.GetFromTop(16.f), "WTABLE — 16 TABLES · 32 WARPS · 12 FILTERS · 10x10 MOD · FSWT",
        IText(12.f, skwtable::pal::kLime, skmint::kFont, EAlign::Near)));
      mWtDesk.patchLoaded = false;
      skwtable::EnsurePatchLoaded(mWtDesk);
      mWtDesk.onTab = [this](int tab) {
        mWtDesk.tab = tab;
        mRebuildPending.store(true);
      };
      mWtDesk.onPatchEdit = [this]() {
        mWtPatchPending.store(true);
        mDeskDirty.store(true);
      };
      mWtDesk.onRebuild = [this]() {
        mRebuildPending.store(true);
      };
      mWtDesk.onSynthTable = [this](int kind) {
        if (kind == 3)
        {
          mWtDesk.table = {};
          mWtDesk.tableName = "FSWT / BASIC";
          sk_host_sample_slot_clear(0);
          mWtDesk.status = "Cleared slot 0 — using built-in multi-frame tables.";
          mRebuildPending.store(true);
          return;
        }
        skwt::Table tbl;
        if (kind == 0)
        {
          tbl = skwt::AdditiveTable(mWtDesk.additiveHarmonics.data(), 16);
          mWtDesk.tableName = "ADDITIVE 16H";
        }
        else
        {
          tbl = skwt::RuleTable(kind == 1 ? 30u : 90u, mWtDesk.fswtBit16 ? 8u : 16u);
          mWtDesk.tableName = kind == 1 ? "RULE 30" : "RULE 90";
        }
        std::vector<uint8_t> fswt;
        if (skwtable::PackFswt(tbl, fswt, mWtDesk.fswtBit16) &&
            sk_host_load_wt_fswt(fswt.data(), (uint32_t) fswt.size()) == 0)
        {
          mWtDesk.table = std::move(tbl);
          mWtDesk.status = "Loaded " + mWtDesk.tableName + " (" + std::to_string(fswt[6]) +
                           (mWtDesk.fswtBit16 ? "F FSWT v2 16-bit) to slot 0." : "F FSWT v1 8-bit) to slot 0.");
        }
        else
        {
          mWtDesk.status = "Failed to load table into FSWT slot 0.";
        }
        mRebuildPending.store(true);
      };
      mWtDesk.onImportWav = [this]() {
        IGraphics* gr = GetUI();
        if (!gr) return;
        WDL_String path, dir;
        gr->PromptForFile(path, dir, EFileAction::Open, "wav");
        if (!path.GetLength()) return;
        skwt::Table tbl;
        std::string err;
        if (!skwt::Load(path.Get(), tbl, err) || tbl.frames.empty())
        {
          mWtDesk.status = err.empty() ? "WAV import failed." : err;
          mRebuildPending.store(true);
          return;
        }
        std::vector<uint8_t> fswt;
        if (skwtable::PackFswt(tbl, fswt, mWtDesk.fswtBit16) &&
            sk_host_load_wt_fswt(fswt.data(), (uint32_t) fswt.size()) == 0)
        {
          const char* p = path.Get();
          const char* slash = std::strrchr(p, '/');
          mWtDesk.tableName = slash ? (slash + 1) : p;
          mWtDesk.table = std::move(tbl);
          mWtDesk.status = "Imported " + mWtDesk.tableName + " (" + std::to_string(fswt[6]) +
                           (mWtDesk.fswtBit16 ? "F FSWT v2 16-bit) to slot 0." : "F FSWT v1 8-bit) to slot 0.");
        }
        else
        {
          mWtDesk.status = "Failed to pack/load FSWT image.";
        }
        mRebuildPending.store(true);
      };
      mWtDesk.onAdditiveChange = [this]() {
        mWtAdditivePending.store(true);
        mDeskDirty.store(true);
      };
      mWtDesk.onSavePatch = [this]() {
        IGraphics* gr = GetUI();
        if (!gr) return;
        WDL_String path, dir;
        gr->PromptForFile(path, dir, EFileAction::Save, "skwt");
        if (!path.GetLength()) return;
        uint8_t buf[68];
        std::memcpy(buf, "SKWT", 4u);
        if (sk_host_wt_patch_get(buf + 4, 64u) != 64)
          std::memcpy(buf + 4, mWtDesk.patch.data(), 64u);
        if (FILE* f = std::fopen(path.Get(), "wb"))
        {
          const bool ok = std::fwrite(buf, 1u, sizeof buf, f) == sizeof buf;
          std::fclose(f);
          mWtDesk.status = ok ? "Saved 68-byte .skwt patch." : "Failed writing .skwt file.";
        }
        else
        {
          mWtDesk.status = "Could not open .skwt file for writing.";
        }
        mRebuildPending.store(true);
      };
      mWtDesk.onLoadPatch = [this]() {
        IGraphics* gr = GetUI();
        if (!gr) return;
        WDL_String path, dir;
        gr->PromptForFile(path, dir, EFileAction::Open, "skwt");
        if (!path.GetLength()) return;
        uint8_t buf[68] = {};
        if (FILE* f = std::fopen(path.Get(), "rb"))
        {
          const size_t nr = std::fread(buf, 1u, sizeof buf, f);
          std::fclose(f);
          if (nr == sizeof buf && std::memcmp(buf, "SKWT", 4u) == 0 && buf[4] == 1u &&
              sk_host_wt_patch_set(buf + 4, 64u) == 0)
          {
            std::memcpy(mWtDesk.patch.data(), buf + 4, 64u);
            mWtDesk.patchLoaded = true;
            mWtDesk.status = "Loaded .skwt patch.";
          }
          else
          {
            mWtDesk.status = "Invalid .skwt patch file.";
          }
        }
        else
        {
          mWtDesk.status = "Could not open .skwt file for reading.";
        }
        mRebuildPending.store(true);
      };
      mWtDesk.onLoadPortTables = [this]() {
        IGraphics* gr = GetUI();
        if (!gr) return;
        WDL_String path, dir;
        gr->PromptForFile(path, dir, EFileAction::Open, "bin");
        if (!path.GetLength()) return;
        std::vector<skwt::RefTable> ts;
        if (!skwt::LoadRefBin(path.Get(), ts) || ts.empty())
        {
          mWtDesk.status = "Not a table bank (.bin: SHTB 66-table or SHSB bank set).";
        }
        else
        {
          mWtDesk.portTables = std::move(ts);
          mWtDesk.portIdx = -1;
          mWtDesk.portName = "-";
          mWtDesk.status = "Loaded " + std::to_string(mWtDesk.portTables.size()) + " tables (TBL < / > sends one as FSWT v3).";
        }
        mRebuildPending.store(true);
      };
      mWtDesk.onPortTable = [this](int step) {
        auto& ts = mWtDesk.portTables;
        if (ts.empty())
        {
          mWtDesk.status = "Load tables.bin or bank_tables.bin first (LOAD .BIN).";
          mRebuildPending.store(true);
          return;
        }
        const int n = (int) ts.size();
        mWtDesk.portIdx = ((mWtDesk.portIdx + step) % n + n) % n;
        const skwt::RefTable& t = ts[(size_t) mWtDesk.portIdx];
        std::vector<uint8_t> img;
        if (skwt::PackRefTable(t, img) && sk_host_load_wt_fswt(img.data(), (uint32_t) img.size()) == 0)
        {
          mWtDesk.portName = t.name;
          mWtDesk.tableName = t.bank + " / " + t.name;
          skwt::Table prev;                     /* level-0 frames resampled for the 3D scope */
          prev.frames.assign(t.frames, std::vector<float>(skwt::kFrame, 0.f));
          for (uint32_t f = 0; f < t.frames; f++)
            for (uint32_t i = 0; i < skwt::kFrame; i++)
            {
              const uint32_t x = i * 8u;        /* 2048 -> 256: 8 steps a frame sample */
              const uint32_t i0 = (x >> 3) & 255u, i1 = (i0 + 1u) & 255u;
              const float a = (float) (x & 7u) / 8.f;
              const float s0 = t.data[(size_t) f * 256u + i0] / 128.f;
              const float s1 = t.data[(size_t) f * 256u + i1] / 128.f;
              prev.frames[f][i] = s0 + (s1 - s0) * a;
            }
          mWtDesk.table = std::move(prev);
          mWtDesk.status = "Sent " + mWtDesk.tableName + " (" + std::to_string(t.frames) + "F FSWT v3) to slot 0.";
        }
        else
        {
          mWtDesk.status = "Failed to pack/send " + t.name + ".";
        }
        mRebuildPending.store(true);
      };
      mWtDesk.onLoadPortPresets = [this]() {
        IGraphics* gr = GetUI();
        if (!gr) return;
        WDL_String path, dir;
        gr->PromptForFile(path, dir, EFileAction::Open, "bin");
        if (!path.GetLength()) return;
        std::vector<skwt::RefPreset> ps;
        if (!skwt::LoadRefPresetBin(path.Get(), ps) || ps.empty())
        {
          mWtDesk.status = "Not a preset bank (.bin: SHPB bank_patches).";
        }
        else
        {
          mWtDesk.portPresets = std::move(ps);
          mWtDesk.portPresetIdx = -1;
          mWtDesk.portPresetName = "-";
          mWtDesk.status = "Loaded " + std::to_string(mWtDesk.portPresets.size()) + " presets (PRE < / > applies one).";
        }
        mRebuildPending.store(true);
      };
      mWtDesk.onPortPreset = [this](int step) {
        auto& ps = mWtDesk.portPresets;
        if (ps.empty())
        {
          mWtDesk.status = "Load bank_patches.bin first (LOAD PRE .BIN).";
          mRebuildPending.store(true);
          return;
        }
        const int n = (int) ps.size();
        mWtDesk.portPresetIdx = ((mWtDesk.portPresetIdx + step) % n + n) % n;
        const skwt::RefPreset& pr = ps[(size_t) mWtDesk.portPresetIdx];
        if (sk_host_wt_patch_set(pr.patch.data(), 64u) == 0)
        {
          mWtDesk.patch = pr.patch;
          mWtDesk.patchLoaded = true;
          mWtDesk.portPresetName = pr.name;
          mWtDesk.status = "Preset " + pr.bank + " / " + pr.name + " (" +
                           std::to_string(mWtDesk.portPresetIdx + 1) + "/" + std::to_string(n) + ").";
        }
        else
        {
          mWtDesk.status = "Failed to apply " + pr.name + ".";
        }
        mRebuildPending.store(true);
      };
      skwtable::AttachWavetableDesk(attach, heroBody.GetReducedFromTop(18.f).GetPadded(-1.f),
                                    mintStyle, mWtDesk, kParamAttack, kParamDecay, kParamSustain, kParamRelease);
    }
   else if (eng)
    {
      /* P7: every engine has its own desk - a titled header with the engine's own subtitle,
       * a purpose-built visualiser, grouped module panels with real knobs/menus and the shared
       * ADSR strip. The visualisers read the same firmware params the knobs write. */
      const skengui::AttachParamFn putParam = [&](const IRECT& r, uint32_t ei) { attachParam(r, ei); };
      const int pAtk = skdesk::kP_ATK, pDec = skdesk::kP_DEC, pSus = skdesk::kP_SUS, pRel = skdesk::kP_REL;

      struct DeskRoute
      {
        const char* engine;
        const char* subtitle;
        void (*attach)(const skengui::AttachFn&, const skengui::AttachParamFn&, const IRECT&,
                       const IVStyle&, int, int, int, int);
      };
      static const DeskRoute kDesks[] = {
        {"LOFI",   "CHIP VOICE · 4-BIT WAVE RAM · QUANTISED OUTPUT · STEPPED ENVELOPE", sklofi::AttachLofiDesk},
        {"SAMPLE", "SAMPLE PLAYER · TUNE / BITS / LOOP · TONE FILTER", sksam::AttachSampleDesk},
        {"VOICE",  "FORMANT SYNTHESIZER · KLATT CASCADE · F1–F4 VOWEL MORPH", skvoice::AttachVoiceDesk},
        {"TRIO",   "THREE OSCILLATORS · RING / SYNC · MULTIMODE FILTER", sktrio::AttachTrioDesk},
        {"GRAIN",  "GRANULAR · POSITION / SIZE / DENSITY · SPRAY & RANDOM", skgrain::AttachGrainDesk},
        {"PHYS",   "PHYSICAL MODEL · MODAL / STRING / MEMBRANE / SYMPATHETIC", skphys::AttachPhysDesk},
        {"NOISE",  "NOISE SOURCE · COLOUR / RESONANCE · TRACK & DRIFT", sknoise::AttachNoiseDesk},
      };
      const DeskRoute* route = nullptr;
      for (const DeskRoute& d : kDesks)
        if (!std::strcmp(eng->name, d.engine)) { route = &d; break; }

      WDL_String title;
      if (route)
      {
        title.SetFormatted(200, "%s — %s", eng->name, route->subtitle);
        attach(new ITextControl(heroBody.GetFromTop(18.f), title.Get(),
          IText(15.f, skmint::kTheme, skmint::kFont, EAlign::Near)));
        route->attach(attach, putParam, heroBody.GetReducedFromTop(22.f).GetPadded(-2.f),
                      mintStyle, pAtk, pDec, pSus, pRel);
      }
      else
      {
        /* Unknown engine (a firmware addition): the grouped two-panel desk, never a bare grid. */
        int ngroups = 0;
        const skengui::GroupDef* groups = skengui::GroupsFor(eng->name, ngroups);
        title.SetFormatted(160, "%s — %s", eng->name,
          ngroups >= 2 ? groups[0].title : "EDIT PARAMETERS");
        attach(new ITextControl(heroBody.GetFromTop(18.f), title.Get(),
          IText(15.f, skmint::kTheme, skmint::kFont, EAlign::Near)));
        const IRECT wave = heroBody.GetReducedFromTop(20.f).GetFromTop(40.f).GetPadded(-2.f);
        attach(new skengui::HeaderWave(wave));
        const IRECT kArea = heroBody.GetReducedFromTop(64.f).GetPadded(-2.f);
        const int shown = ngroups < 1 ? 1 : ngroups;
        for (int gi = 0; gi < shown; ++gi)
        {
          const skengui::GroupDef gd = ngroups < 1 ? skengui::GroupDef{"EDIT PARAMETERS", 0, (int)eng->nParams}
                                                  : groups[gi];
          const IRECT col = kArea.GetGridCell(gi, 1, shown).GetPadded(-3.f);
          attach(new skengui::ModulePanel(col, gd.title));
          const IRECT cells = col.GetReducedFromTop(22.f).GetPadded(-4.f);
          /* up to 4 knobs in a 2x2, or one row when the group has 3 (WTABLE's) */
          const int rows = gd.count <= 3 ? 1 : 2, cols = gd.count <= 3 ? 3 : 2;
          for (int i = 0; i < gd.count && i < 4; ++i)
          {
            const int ei = gd.start + i;
            if (ei >= (int)eng->nParams)
              break;
            if (rows == 1)
              attachParam(cells.GetGridCell(i, 1, cols).GetPadded(-4.f), (uint32_t)ei);
            else
              attachParam(cells.GetGridCell(i, 2, 2).GetPadded(-4.f), (uint32_t)ei);
          }
        }
      }
    }

    /* Shared per-patch VOICE strip: the PATCH button opens the single patch
     * window (the keyboard's own preset bank + user slots + import bay). */
    attach(new skengui::ModulePanel(voiceRect, "PATCH · VOICE MODE · PORTAMENTO"));
    const IRECT vIn = voiceRect.GetReducedFromTop(22.f).GetPadded(-6.f);

    const IRECT patchCell = vIn.GetFromLeft(vIn.W() * 0.28f);
    attach(new PatchSelector(patchCell.GetCentredInside(std::min(220.f, patchCell.W() - 4.f), 46.f),
      [this]() { ShowPatchWindow(); }));

    const IRECT modeCell = vIn.GetReducedFromLeft(vIn.W() * 0.41f).GetFromLeft(vIn.W() * 0.19f);
    attach(new SkParamMenu(modeCell.GetCentredInside(104.f, 46.f),
      (uint32_t) skdesk::kP_VOICE, "MODE", mintStyle));
    const IRECT glideCell = vIn.GetReducedFromLeft(vIn.W() * 0.61f).GetFromLeft(vIn.W() * 0.18f);
    attach(new SkParamKnob(glideCell.GetCentredInside(60.f),
      (uint32_t) skdesk::kP_GLIDE, "GLIDE", mintStyle));
    const IRECT glModeCell = vIn.GetReducedFromLeft(vIn.W() * 0.80f);
    attach(new SkParamMenu(glModeCell.GetCentredInside(104.f, 46.f),
      (uint32_t) skdesk::kP_GLMODE, "GL MODE", mintStyle));
  }

  /* The rebuilt desk controls are new pointers, attached after the windows: re-create the patch
   * window (it carries the focused row and the scroll) and re-raise the About overlay last, so
   * both sit above the desk, About on top. SetDeskHiddenForModal()'s guard then hides every desk
   * control while any window is still open — one path for LINK / GAME / PATCH /
   * ABOUT instead of a check per window. */
  if (mPatchWinOpen || mMontageWinOpen || mFmxConvertWinOpen)
    RaisePatchWindows();
  RaiseModalOverlay(g);
  SetDeskHiddenForModal(false);
}

void StudioKEYS::ShowSyncDialog(bool show)
{
  IGraphics* g = GetUI();
  if (!g)
    return;
  auto* c = g->GetControlWithTag(kCtrlTagSyncWindow);
  auto* win = c ? static_cast<skoverlay::LinkWindow*>(c) : nullptr;
  if (win)
  {
    if (show)
    {
      win->Reload();
      win->Open();
      SetDeskHiddenForModal(true);
    }
    else
    {
      win->CloseWin();
      SetDeskHiddenForModal(false);
    }
  }
  if (auto* b = g->GetControlWithTag(kCtrlTagLinkBtn))
    b->SetDirty(false);
}

void StudioKEYS::ShowGameWindow(bool show)
{
  IGraphics* g = GetUI();
  if (!g)
    return;
  auto* c = g->GetControlWithTag(kCtrlTagGameWindow);
  if (!c)
    return;
  auto* win = static_cast<skgame::GameWindow*>(c);
  if (show)
  {
    if (mGameWinOpen)
      return;
    mGameWinOpen = true;
    /* The desk is hidden while the window is open (SetDeskHiddenForModal), so the
     * window needs no z-order raise. Re-attaching the same pointer is a use-after-free:
     * RemoveControl deletes the control (SIGSEGV in AttachControl). */
    win->Open();
    SetDeskHiddenForModal(true);
  }
  else
  {
    if (!mGameWinOpen)
      return;
    mGameWinOpen = false;
    win->CloseWin();
    SetDeskHiddenForModal(false);
  }
  g->SetAllControlsDirty();
}

void StudioKEYS::UpdateSurfaceStatus(const char* msg)
{
  IGraphics* g = GetUI();
  if (!g || !msg)
    return;
  if (auto* c = g->GetControlWithTag(kCtrlTagSurfaceStatus))
    c->As<ITextControl>()->SetStr(msg);
  if (msg[0])
    if (auto* s = g->GetControlWithTag(kCtrlTagStatus))
      s->As<ITextControl>()->SetStr(msg);
}

void StudioKEYS::UpdateStatusText()
{
  IGraphics* g = GetUI();
  if (!g)
    return;
  const int lock = mLock.State();
  const char* lockStr = lock == SK_LOCK_ON ? "Locked" : (lock == SK_LOCK_ASK ? "Sync?" : "Unlocked");
  WDL_String s;
  static const char* const kSurf[3] = {"synth", "Live", "MCU"};
  const uint32_t rmd = sk_host_remote_mode();
  mSurf.SyncMode(rmd);          /* the keyboard's hold keys decide the surface mode, not the plugin */
  const char* surf = rmd < 3u ? kSurf[rmd] : "?";
  if (sk_host_unleashed())
  {
    const uint32_t bud = sk_host_voice_budget();
    const uint32_t ceil = sk_host_voice_ceiling();
    if (bud >= ceil)
      s.SetFormatted(256, "%s · Unleashed · %s · surf %s · link %s · save %s · %s",
        sk_host_version(), lockStr, surf, mUsb.IsOpen() ? (mUsb.PortName().empty() ? "linked" : mUsb.PortName().c_str()) : "—",
        mContinuousSave ? "●" : "○", mLock.Message().c_str());
    else
      s.SetFormatted(256, "%s · Unleashed (CPU→%u) · %s · surf %s · link %s · save %s · %s",
        sk_host_version(), bud, lockStr, surf, mUsb.IsOpen() ? (mUsb.PortName().empty() ? "linked" : mUsb.PortName().c_str()) : "—",
        mContinuousSave ? "●" : "○", mLock.Message().c_str());
  }
  else
  {
    s.SetFormatted(256, "%s · Limited · %u voices · %s · surf %s · link %s · save %s · %s",
      sk_host_version(), sk_host_voice_budget(), lockStr, surf, mUsb.IsOpen() ? (mUsb.PortName().empty() ? "linked" : mUsb.PortName().c_str()) : "—",
      mContinuousSave ? "●" : "○", mLock.Message().c_str());
  }
  if (auto* c = g->GetControlWithTag(kCtrlTagStatus))
    c->As<ITextControl>()->SetStr(s.Get());
  if (auto* w = g->GetControlWithTag(kCtrlTagPolyWarn))
    w->As<ITextControl>()->SetStr(sk_host_unleashed() ? "Polyphony won’t match the keyboard" : "");
}

void StudioKEYS::PushButtonMask()
{
  sk_host_buttons(mBtnMask);
}

void StudioKEYS::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  (void) inputs;
  mHost.Init();
  mSurf.Tick();
  DrainCableQueues();

  /* P5g: whose tempo is it? song.g[G_CLOCK] is (the chip in SETTINGS, the device's MENU > EXT CLOCK and
   * a locked session all write it). The parameter is only adopted once, on the first block of a session,
   * so a saved "external clock" choice survives a reload — but after that the DAW cannot turn the sync
   * back on behind the player's back, which is what happened when the toggle read OFF and the tempo
   * still followed the host. */
  if (!mClockSynced)
  {
    mClockSynced = true;
    sk_host_set_gparam(2 /* G_CLOCK */, GetParam(kParamExtClock)->Bool() ? 1 : 0);
  }
  if (sk_host_get_gparam(2 /* G_CLOCK */) != 0 && mLock.State() != SK_LOCK_ON)
  {
    double dawBpm = GetTempo();
    if (dawBpm >= 40.0 && dawBpm <= 240.0)
    {
      int targetBpm = (int)std::lround(dawBpm);
      if (sk_host_get_gparam(0 /* G_BPM */) != targetBpm)
      {
        sk_host_set_gparam(0 /* G_BPM */, targetBpm);
      }
    }
  }

  if (mProcessBufL.size() < (size_t)nFrames) {
    mProcessBufL.resize((size_t)nFrames);
    mProcessBufR.resize((size_t)nFrames);
  }
  float* fouts[2] = { mProcessBufL.data(), mProcessBufR.data() };
  mHost.Process(fouts, nFrames);
  const float gain = (float) (GetParam(kParamGain)->Value() / 100.0);
  for (int i = 0; i < nFrames; ++i)
  {
    outputs[0][i] = (sample) (mProcessBufL[(size_t) i] * gain);
    outputs[1][i] = (sample) (mProcessBufR[(size_t) i] * gain);
  }

  mMeterSender.ProcessBlock(outputs, nFrames, kCtrlTagMeter);
  if (mLock.State() == SK_LOCK_ON)
  {
    mContinuousSave = true;
    /* Not here: Autosave is a CRC over the whole 1 MiB NOR image plus a flash write, and this is
     * the audio callback. OnIdle() runs it on the UI thread; ask it at most twice a second. */
    mAutosaveAccum += (uint32_t) nFrames;
    const uint32_t due = (uint32_t) (GetSampleRate() * 0.5);
    if (due && mAutosaveAccum >= due)
    {
      mAutosaveAccum = 0;
      mAutosavePending.store(true);
    }
  }
}

void StudioKEYS::OnUIClose()
{
  /* SkQwerty.h: closing the window (or switching to another plug-in's editor) with a letter down
   * would keep its note on: the key-up is never delivered. Let the held letters go first. */
  if (IGraphics* g = GetUI())
    skqwerty::release_all(g);
}

void StudioKEYS::OnIdle()
{
  mMeterSender.TransmitData(*this);
  ApplyPendingRestore();          /* H3: last-resort retry if every earlier one was deferred */
  /* Mirror the NOR image to disk whenever the firmware wrote flash (a settings save). This is
   * what makes the theme/panel/prefs survive a process exit or a new instance; infer_erase +
   * load happen in sk_host_init(). */
  {
    const uint32_t fw = sk_host_flash_writes();
    if (fw != mLastFlashWrites)
    {
      mLastFlashWrites = fw;
      sk_host_state_save();
    }
  }
#if IPLUG_EDITOR
  if (GetUI())
  {
    /* SkQwerty.h: a letter whose key-up went to another window (or to a native menu) is let go,
     * rather than sounding until the next sound load. */
    skqwerty::watchdog(GetUI());
    /* Keep palette in sync with host/firmware (SETTINGS menu or CFW change). */
    const int curPalette = (int) sk_host_palette();
    if (curPalette != mLastPalette)
    {
      mLastPalette = curPalette;
      GetParam(kParamColor)->Set(curPalette);
      ApplyMintFromHost();
      GetUI()->SetAllControlsDirty();
      /* Persist the new palette to NOR. The companion SETTINGS desk is not the
       * device MENU, so menu_close() (which saves on hardware) never runs here;
       * without this the theme is lost on reload. UI thread, once per change. */
      if (mPaletteSavePrimed)
        sk_host_settings_save();
      mPaletteSavePrimed = true;
    }

    SyncDeskFromHost();

    /* P8b: whatever the keyboard changed — a knob on the virtual panel, a pad, a preset load,
     * an undo, a link event — repaints the desk at once. The pull list in SyncDeskFromHost()
     * only covers the parameters the plug-in exposes to the DAW; every other control draws the
     * firmware's state directly, and used to stay stale until an unrelated redraw. */
    {
      const uint32_t sig = sk_host_state_sig();
      if (sig != mLastStateSig)
      {
        mLastStateSig = sig;
        MarkDeskDirty();
      }
    }

    /* P18: the undo/redo stacks changed (a load, a knob sweep, a chip, an undo) — relight both
     * chips so their depth and their enabled/disabled look are current. */
    {
      const uint32_t ustamp = sk_host_undo_stamp();
      if (ustamp != mLastUndoStamp)
      {
        mLastUndoStamp = ustamp;
        if (auto* ub = GetUI()->GetControlWithTag(kCtrlTagUndoBtn))
          ub->SetDirty(false);
        if (auto* rb = GetUI()->GetControlWithTag(kCtrlTagRedoBtn))
          rb->SetDirty(false);
      }
    }

    /* P11: the Program Bay's USER column mirrors the CFW user bank. A save on the keyboard (or
     * from the librarian) changes the bank hash, and the next idle rebuilds the open window. */
    if (auto* pb = PatchBay())
      pb->SyncFromHost();

    /* P19/P20: the easter eggs. The firmware's MENU opens the game (on either side); this window
     * follows it, draws the shared state and, while locked, ships it to the keyboard. */
    sk_host_game_poll();
    {
      const bool gameOn = sk_host_game_kind() != 0;
      if (gameOn != mGameWinOpen)
        ShowGameWindow(gameOn);
      else if (gameOn)
        if (auto* gw = GetUI()->GetControlWithTag(kCtrlTagGameWindow))
          static_cast<skgame::GameWindow*>(gw)->RefreshState();
    }

    /* Follow the virtual keyboard's page so GLO/family button changes repaint the
     * encoders, page strip and screen even when the desk rank did not change. */
    {
      sk_host_ui_t u {};
      sk_host_ui_get(&u);
      if ((int)u.sel != mLastHostSel || (int)u.page != mLastHostPage)
      {
        mLastHostSel = (int)u.sel;
        mLastHostPage = (int)u.page;
        GetUI()->SetAllControlsDirty();
      }
    }

    const int buildKey = CurrentDeskBuildKey();

    /* RebuildDesk() tears the desk down and re-attaches controls. Teardown now
     * goes through SafeRemoveControlByTag → IGraphics::RemoveControl, which
     * keeps IGraphics bookkeeping (capture, mouse-over, popup/text-entry)
     * consistent, so a rebuild is safe even while the cursor hovers a desk
     * control. We still defer while a mouse GESTURE is active (button held) so
     * OnMouseUp never lands on a control freed mid-gesture, but we do NOT defer
     * on plain hover: the cursor sits over the plugin almost always and that
     * would freeze the desk on a stale card. */
    IGraphics* gui = GetUI();
    const bool uiBusy = gui && gui->ControlIsCaptured();

    /* Flush any pending 256-byte Virus/InfeKt edit BEFORE a desk rebuild can re-read the old
     * patch from the engine (otherwise dragging a knob then clicking NEXT > clobbers the edit). */
    if (!uiBusy && mVaPatchPending.exchange(false))
      sk_host_infekt_load_patch(mVirusDesk.patch.data(), 256u);

    const bool wantRebuild = mRebuildPending.exchange(false) || (buildKey != mLastDeskBuilt);
    if (wantRebuild)
    {
      if (uiBusy)
      {
        /* Defer to a later OnIdle once the mouse gesture has finished. */
        mRebuildPending.store(true);
      }
      else
      {
        RebuildDesk(gui);
        mDeskDirty.store(false);
      }
    }
    else if (mDeskDirty.exchange(false) && gui && !uiBusy)
    {
      if (mWtPatchPending.exchange(false))
        sk_host_wt_patch_set(mWtDesk.patch.data(), skwtable::kPatchBytes);
      if (mWtAdditivePending.exchange(false))
      {
        skwt::Table tbl = skwt::AdditiveTable(mWtDesk.additiveHarmonics.data(), 16);
        std::vector<uint8_t> fswt;
        if (skwtable::PackFswt(tbl, fswt, mWtDesk.fswtBit16) &&
            sk_host_load_wt_fswt(fswt.data(), (uint32_t) fswt.size()) == 0)
        {
          mWtDesk.table = std::move(tbl);
          mWtDesk.tableName = "ADDITIVE 16H";
          mWtDesk.status = "Updated ADDITIVE 16H (" + std::to_string(fswt[6]) +
                           (mWtDesk.fswtBit16 ? "F FSWT v2 16-bit)." : "F FSWT v1 8-bit).");
        }
      }
      ApplyMintFromHost();
      gui->SetAllControlsDirty();
    }
    if (mPendingWtPatchArmed && !mRestoreArmed)
    {
      if (sk_host_wt_patch_set(mPendingWtPatch.data(), 64u) == 0)
      {
        mPendingWtPatchArmed = false;
        mWtDesk.patchLoaded = false;
        if (gui) gui->SetAllControlsDirty();
      }
    }
    if (mPendingVaPatchArmed && !mRestoreArmed)
    {
      if (sk_host_infekt_load_patch(mPendingVaPatch.data(), 256u))
      {
        mPendingVaPatchArmed = false;
        skvirus::ApplyPatch(mVirusDesk, mPendingVaPatch.data());
        mVaPatchPending.store(false);
        if (gui) gui->SetAllControlsDirty();
      }
    }
    if (mPendingFmxStateArmed && !mRestoreArmed && !mPendingFmxState.empty())
    {
      const int fmxRc = sk_host_fmx_unserialize_state(mPendingFmxState.data(), mPendingFmxState.size());
      mPendingFmxStateArmed = false;
      mPendingFmxState.clear();
      if (fmxRc > 0)
      {
        mLastDeskBuilt = -1;
        mRebuildPending.store(true);
        if (gui) gui->SetAllControlsDirty();
      }
    }

    /* Locked-session autosave requested from the audio thread: run it here (UI
     * thread) so the 1 MiB CRC + flash write never blocks the audio callback. */
    if (mAutosavePending.exchange(false) && mLock.State() == SK_LOCK_ON)
      mLock.Autosave();

    const uint32_t draws = sk_host_screen_draws();
    if (draws != mLastScreenDraws)
    {
      mLastScreenDraws = draws;
      if (auto* s = GetUI()->GetControlWithTag(kCtrlTagScreen))
        s->SetDirty(false);
    }

    /* Apply buffered keybed note state (pushed from the audio thread). */
    if (mKbNoteHead.load(std::memory_order_acquire) != mKbNoteTail.load(std::memory_order_acquire))
    {
      if (auto* kb = dynamic_cast<IVKeyboardControl*>(GetUI()->GetControlWithTag(kCtrlTagKeyboard)))
      {
        int h = mKbNoteHead.load(std::memory_order_relaxed);
        const int t = mKbNoteTail.load(std::memory_order_acquire);
        while (h != t)
        {
          kb->SetNoteFromMidi(mKbNoteBuf[h].note, mKbNoteBuf[h].on);
          h = (h + 1) % kKbNoteCap;
        }
        mKbNoteHead.store(h, std::memory_order_release);
      }
      else
      {
        mKbNoteHead.store(mKbNoteTail.load(std::memory_order_acquire), std::memory_order_release);
      }
    }

    if (mPendingUboot && !uiBusy)
    {
      mPendingUboot = false;
      const bool hw = sk_host_device_present() != 0;
      sk_host_menu_uboot();
      ShowUbootModal(hw);
    }
    if (mPendingAbout && !uiBusy)
    {
      mPendingAbout = false;
      ShowAbout(true);
    }
    if (mPendingMontageOpen && !uiBusy)
    {
      mPendingMontageOpen = false;
      const std::string p = std::move(mPendingMontagePath);
      mPendingMontagePath.clear();
      ShowMontageImportWindow(true, p);
    }
    if (mPendingFmxConvert && !uiBusy)
    {
      mPendingFmxConvert = false;
      const fmx_patch_t patch = mPendingFmxConvertPatch;
      ShowFmxConvertWindow(patch);
    }
    /* MENU > SYSTEM > TEST MODE from the OLED menu (its own OCT+), not the settings card: the firmware raised the
     * request (menu_items.c sk_test_start), the companion answers with the same roast. */
    if (sk_host_test_take())
      mPendingTest = true;
    if (mPendingTest && !uiBusy)
    {
      mPendingTest = false;
      ShowTestModal();
    }
    /* MENU > SYSTEM > CALIBRATE PITCH BEND / MOD WHEEL from the OLED menu: same request, same roast
     * (menu_items.c has no panel in the companion, ui_input.c raises it). */
    {
      const int wcal = sk_host_wheel_cal_take();
      if (wcal)
        mPendingWcal = wcal;
    }
    if (mPendingWcal && !uiBusy)
    {
      const int wcal = mPendingWcal;
      mPendingWcal = 0;
      ShowWcalModal(wcal);
    }
    if (sk_host_uboot_hw_take())
      SendDeviceUboot();

    /* MENU > LARGE → scale the whole companion window. */
    {
      const int large = (int) sk_host_menu_get(sksettings::kMiLarge);
      if (large != mLastLarge)
      {
        mLastLarge = large;
        ApplyLargeScale();
      }
    }

    /* MENU > LANG → redraw controls when language toggles. */
    {
      const int curLang = sk_host_lang();
      if (curLang != mLastLang)
      {
        mLastLang = curLang;
        if (IGraphics* g = GetUI())
          g->SetAllControlsDirty();
      }
    }

    /* Keep About modal in sync with firmware ABOUT (OCT- on panel closes both). */
    {
      auto* m = Modal();
      const bool fwAbout = sk_host_about_is_open() != 0;
      if (fwAbout && !mAboutWinOpen && !uiBusy)
        ShowAbout(true);
      else if (!fwAbout && mAboutWinOpen && m && m->IsAbout())
      {
        m->Hide(true);
        mAboutWinOpen = false;
        SetDeskHiddenForModal(false);
      }
      if (m)
        m->OnGUIIdle();
    }

    RefreshPanelScribbles();
    UpdateStatusText();
  }
#endif
}

void StudioKEYS::OnActivate(bool active)
{
  /* P12: open the link on activation (the saved port, or name-based auto-detect) and close it
   * when the host deactivates the plug-in, so the endpoint is not held while bypassed. */
  if (active)
  {
    if (!mUsb.IsOpen())
      mUsb.OpenNamed(mUsbPort);
    mLinkCable = mUsb.IsOpen();
    mSurf.SetKeyboardConnected(mLinkCable);
  }
  else
  {
    mUsb.Close();
    mLinkCable = false;
    mSurf.SetKeyboardConnected(false);
  }
}

void StudioKEYS::OnReset()
{
  mHost.Init();
  mHost.SetSampleRate(GetSampleRate());
  ApplyPendingRestore();          /* H3: the device just booted, so a DAW restore can land now */
  mLock.Claim();
  mMeterSender.Reset(GetSampleRate());
  mMidi.ClearAll();
  /* the link frames mirror onto the USB wire (Stage 5d): SKL from the lock session, SKS from the
   * surface, both on cable 3 (the plugin link port), when the port is open */
  auto wire = [this](const uint8_t* d, uint32_t n) {
    if (mUsb.IsOpen())
      mUsb.Send(d, n);
  };
  mLock.SetWire(wire);
  mSurf.SetWire(wire);
  sk_host_set_gparam(14 /* G_ROUTE */, 0);
}

void StudioKEYS::ProcessMidiMsg(const IMidiMsg& msg)
{
  TRACE;
  const uint8_t status = (uint8_t) msg.mStatus;
  const uint8_t d1 = (uint8_t) msg.mData1;
  const uint8_t d2 = (uint8_t) msg.mData2;
  mHost.Midi(status, d1, d2);

  /* P21: with an easter egg open every output is muted, so the note stream is free input: a
   * note-on from the DAW or a MIDI keyboard flaps / moves the piece. It is consumed here (not
   * forwarded to the desk) so playing the panel does not also edit a parameter. */
  if (msg.StatusMsg() == IMidiMsg::kNoteOn && d2 > 0 && sk_host_game_kind() != 0)
    sk_host_game_note((int) d1);

  switch (msg.StatusMsg())
  {
    case IMidiMsg::kNoteOn:
    case IMidiMsg::kNoteOff:
    case IMidiMsg::kPolyAftertouch:
    case IMidiMsg::kControlChange:
    case IMidiMsg::kProgramChange:
    case IMidiMsg::kChannelAftertouch:
    case IMidiMsg::kPitchWheel:
      SendMidiMsg(msg);
      break;
    default:
      break;
  }

#if IPLUG_EDITOR
  /* Do NOT touch IGraphics from ProcessMidiMsg — it runs on the audio thread.
   * Buffer the note on/off and let OnIdle() drive the on-screen keybed. */
  if (msg.StatusMsg() == IMidiMsg::kNoteOn || msg.StatusMsg() == IMidiMsg::kNoteOff)
  {
    if (msg.Channel() == 0 || msg.Channel() == (int)sk_host_selected_track() + 1)
      PushKbNote(msg.NoteNumber(), msg.StatusMsg() == IMidiMsg::kNoteOn);
  }
#endif
}

void StudioKEYS::DrainCableQueues()
{
  /* Surface / DAW fragments on the link queue — forward as raw bytes if they
   * look like SysEx starts; SKL frames are pushed by LockSession directly. */
  uint8_t status, d1, d2, cable;
  while (mMidi.Queue(skmidi::Cable::Link).Pop(status, d1, d2, cable))
  {
    (void) cable;
    if (status == 0xF0)
    {
      uint8_t buf[3] = {status, d1, d2};
      sk_host_link_push(buf, 3);
    }
  }
  mLock.Drain();
}

void StudioKEYS::OnParamChange(int paramIdx)
{
  /* WARNING: In this VST3 (non-distributed single-component) build, IPlug calls
   * OnParamChange(...) from ProcessParameterChanges() ON THE AUDIO THREAD.
   * Touching the GUI (RebuildDesk/GetUI/SetStr/SetAllControlsDirty/UpdateStatusText)
   * here races the UI thread and crashes the host. Everything GUI-related is
   * deferred: set a flag here, apply it in OnIdle() / OnParamChangeUI(). */
  if (mPullingHost)
    return;
  if (paramIdx == kParamUnleashed)
  {
    sk_host_set_unleashed(GetParam(kParamUnleashed)->Bool() ? 1 : 0);
    mRebuildPending.store(true); /* relabel limited/unleashed readouts on the UI thread */
  }
  if (paramIdx == kParamExtClock)
  {
    /* P5g: the SETTINGS chip and the device's MENU > EXT CLOCK both write G_CLOCK. When the host
     * moves this parameter (chip click, automation, session recall) it has to move that grid too,
     * otherwise the toggle reads OFF while G_CLOCK still says "follow the DAW". */
    mClockSynced = true;
    sk_host_set_gparam(2 /* G_CLOCK */, GetParam(kParamExtClock)->Bool() ? 1 : 0);
    mDeskDirty.store(true);
  }
  if (paramIdx == kParamDesk)
  {
    mDeskIndex = GetParam(kParamDesk)->Int();
    sk_host_set_desk((uint32_t) mDeskIndex);
    sk_host_ui_pump();
    mRebuildPending.store(true);
  }
  if (paramIdx == kParamColor)
  {
    sk_host_set_palette((uint32_t) GetParam(kParamColor)->Int());
    sk_host_ui_pump();
    /* NEVER call mLock.Autosave() here: OnParamChange runs on the AUDIO thread
     * in this VST3 build, and Autosave does a CRC over the whole 1 MiB NOR image
     * plus a flash write — that stalls the audio thread and freezes the DAW.
     * Defer it to OnIdle() on the UI thread. */
    mAutosavePending.store(true);
    mDeskDirty.store(true); /* OnIdle() applies ApplyMintFromHost + repaint on the UI thread */
  }
  auto setAndLog = [this](uint32_t id, int32_t v) {
    if (mLock.State() == SK_LOCK_ON && id == skdesk::kP_ATK) return; // skip if locked to prevent hang
    sk_host_set_param(id, v);
    sk_host_ui_pump();
    if (mLock.State() == SK_LOCK_ON)
      mLock.LogParam(id, v);
  };
  if (paramIdx == kParamGlide)
    setAndLog(skdesk::kP_GLIDE, GetParam(kParamGlide)->Int());
  if (paramIdx == kParamGlMode)
    setAndLog(skdesk::kP_GLMODE, GetParam(kParamGlMode)->Int());
  if (paramIdx == kParamVoice)
    setAndLog(skdesk::kP_VOICE, GetParam(kParamVoice)->Int());
  if (paramIdx == kParamAttack)
    setAndLog(skdesk::kP_ATK, (int32_t) GetParam(kParamAttack)->Value());
  if (paramIdx == kParamDecay)
    setAndLog(skdesk::kP_DEC, (int32_t) GetParam(kParamDecay)->Value());
  if (paramIdx == kParamSustain)
    setAndLog(skdesk::kP_SUS, (int32_t) GetParam(kParamSustain)->Value());
  if (paramIdx == kParamRelease)
    setAndLog(skdesk::kP_REL, (int32_t) GetParam(kParamRelease)->Value());
  if (paramIdx >= kParamE0 && paramIdx <= kParamE7)
    setAndLog((uint32_t) FwEditId(paramIdx - kParamE0),
               (int32_t) GetParam(paramIdx)->Value());
}

#if IPLUG_EDITOR
void StudioKEYS::OnParamChangeUI(int paramIdx, EParamSource source)
{
  (void) source;
  /* Always called on the main/UI thread. Safe place to touch IGraphics. */
  if (paramIdx == kParamUnleashed ||
      paramIdx == kParamGlide || paramIdx == kParamGlMode ||
      paramIdx == kParamVoice ||
      paramIdx == kParamAttack || paramIdx == kParamDecay ||
      paramIdx == kParamSustain || paramIdx == kParamRelease ||
      (paramIdx >= kParamE0 && paramIdx <= kParamE7))
  {
    UpdateStatusText();
  }
}
#else
void StudioKEYS::OnParamChangeUI(int paramIdx, EParamSource source)
{
  (void) paramIdx;
  (void) source;
}
#endif

bool StudioKEYS::OnMessage(int msgTag, int ctrlTag, int dataSize, const void* pData)
{
  (void) msgTag;
  (void) ctrlTag;
  (void) dataSize;
  (void) pData;
  return false;
}

bool StudioKEYS::SerializeState(IByteChunk& chunk) const
{
  sk_host_state_save();
  const uint8_t* nor = Librarian::Nor();
  const uint32_t n = Librarian::NorSize();
  chunk.Put(&n);
  if (nor && n)
    chunk.PutBytes(nor, (int) n);
  /* P12: the companion <-> CFW MIDI port rides with the plug-in state, tagged so older states
   * (which end right after the NOR blob) still load. */
  const uint32_t portMagic = 0x31504B53u; /* "SKP1" */
  const uint32_t portLen = (uint32_t) std::min<size_t>(mUsbPort.size(), 255u);
  chunk.Put(&portMagic);
  chunk.Put(&portLen);
  if (portLen)
    chunk.PutBytes(mUsbPort.data(), (int) portLen);
  /* Tagged 64-byte WTABLE patch ("SKW1") so DAW projects restore full WT state. */
  uint8_t wtBuf[64] = {};
  if (sk_host_wt_patch_get(wtBuf, 64u) == 64)
  {
    const uint32_t wtMagic = 0x31574B53u; /* "SKW1" */
    const uint32_t wtLen = 64u;
    chunk.Put(&wtMagic);
    chunk.Put(&wtLen);
    chunk.PutBytes(wtBuf, 64);
  }
  /* Tagged 256-byte InfeKt/Virus patch ("SKV1") so DAW projects restore all 5 tabs / 24 sections. */
  uint8_t vaBuf[256] = {};
  if (sk_host_infekt_read_patch(vaBuf, 256u))
  {
    const uint32_t vaMagic = 0x31564B53u; /* "SKV1" */
    const uint32_t vaLen = 256u;
    chunk.Put(&vaMagic);
    chunk.Put(&vaLen);
    chunk.PutBytes(vaBuf, 256);
  }
  /* Tagged FM-X state ("SKX1") so DAW projects restore FM/FM-X mode, patch, and user FM-X slots. */
  std::vector<uint8_t> fmxBuf(131072u);
  const int fmxLen = sk_host_fmx_serialize_state(fmxBuf.data(), fmxBuf.size());
  if (fmxLen > 0)
  {
    const uint32_t fmxMagic = 0x31584B53u; /* "SKX1" */
    const uint32_t len32 = (uint32_t) fmxLen;
    chunk.Put(&fmxMagic);
    chunk.Put(&len32);
    chunk.PutBytes(fmxBuf.data(), fmxLen);
  }
  return true;
}

int StudioKEYS::UnserializeState(const IByteChunk& chunk, int startPos)
{
  uint32_t n = 0;
  startPos = chunk.Get(&n, startPos);
  if (n && n <= Librarian::NorSize())
  {
    std::vector<uint8_t> tmp(n);
    startPos = chunk.GetBytes(tmp.data(), (int) n, startPos);
    /* H3: don't just memcpy into the NOR buffer — a bare NorWrite changed bytes the running
     * firmware had already parsed, and was wiped by sk_host_init if it came in before boot. Stash
     * the blob and push it through sk_host_restore(), which reboots the device onto it. */
    mPendingRestore.assign(tmp.begin(), tmp.end());
    mRestoreArmed = true;
    ApplyPendingRestore();
  }

  /* P12: the optional tagged MIDI-port block after the NOR blob. */
  if (startPos > 0)
  {
    uint32_t magic = 0;
    const int afterMagic = chunk.GetBytes(&magic, 4, startPos);
    if (afterMagic > 0 && magic == 0x31504B53u)
    {
      uint32_t len = 0;
      const int afterLen = chunk.GetBytes(&len, 4, afterMagic);
      if (afterLen > 0 && len <= 255u)
      {
        if (len == 0)
        {
          mUsbPort.clear();
          startPos = afterLen;
        }
        else
        {
          std::string port(len, '\0');
          const int afterPort = chunk.GetBytes(port.data(), (int) len, afterLen);
          if (afterPort > 0)
          {
            mUsbPort = port;
            startPos = afterPort;
          }
        }
      }
    }
  }
  /* Optional tagged 64-byte WTABLE patch ("SKW1"). */
  if (startPos > 0)
  {
    uint32_t magic = 0;
    const int afterMagic = chunk.GetBytes(&magic, 4, startPos);
    if (afterMagic > 0 && magic == 0x31574B53u)
    {
      uint32_t len = 0;
      const int afterLen = chunk.GetBytes(&len, 4, afterMagic);
      if (afterLen > 0 && len == 64u)
      {
        const int afterWt = chunk.GetBytes(mPendingWtPatch.data(), 64, afterLen);
        if (afterWt > 0)
        {
          mPendingWtPatchArmed = true;
          startPos = afterWt;
        }
      }
    }
  }
  /* Optional tagged 256-byte InfeKt/Virus patch ("SKV1"). */
  if (startPos > 0)
  {
    uint32_t magic = 0;
    const int afterMagic = chunk.GetBytes(&magic, 4, startPos);
    if (afterMagic > 0 && magic == 0x31564B53u)
    {
      uint32_t len = 0;
      const int afterLen = chunk.GetBytes(&len, 4, afterMagic);
      if (afterLen > 0 && len == 256u)
      {
        const int afterVa = chunk.GetBytes(mPendingVaPatch.data(), 256, afterLen);
        if (afterVa > 0)
        {
          mPendingVaPatchArmed = true;
          startPos = afterVa;
        }
      }
    }
  }
  /* Optional tagged FM-X state ("SKX1"). */
  if (startPos > 0)
  {
    uint32_t magic = 0;
    const int afterMagic = chunk.GetBytes(&magic, 4, startPos);
    if (afterMagic > 0 && magic == 0x31584B53u)
    {
      uint32_t len = 0;
      const int afterLen = chunk.GetBytes(&len, 4, afterMagic);
      if (afterLen > 0 && len > 0 && len <= (1u << 20))
      {
        std::vector<uint8_t> fmx(len);
        const int afterFmx = chunk.GetBytes(fmx.data(), (int) len, afterLen);
        if (afterFmx > 0)
        {
          mPendingFmxState = std::move(fmx);
          mPendingFmxStateArmed = true;
          startPos = afterFmx;
        }
      }
    }
  }
  return startPos;
}

/* H3: push the DAW's stashed NOR blob into the device. Safe to call repeatedly: until sk_host_init
 * has run, sk_host_restore keeps it deferred and returns 1, so we retry from OnReset / LayoutUI /
 * OnIdle and the restore wins over the disk image whichever order the host calls things in. */
void StudioKEYS::ApplyPendingRestore()
{
  if (!mRestoreArmed || mPendingRestore.empty())
    return;
  const int rc = sk_host_restore(mPendingRestore.data(), (uint32_t) mPendingRestore.size());
  if (rc == 0)
  {
    mRestoreArmed = false;
    if (mPendingWtPatchArmed && sk_host_wt_patch_set(mPendingWtPatch.data(), 64u) == 0)
    {
      mPendingWtPatchArmed = false;
      mWtDesk.patchLoaded = false;
    }
    if (mPendingFmxStateArmed && !mPendingFmxState.empty())
    {
      const int fmxRc = sk_host_fmx_unserialize_state(mPendingFmxState.data(), mPendingFmxState.size());
      mPendingFmxStateArmed = false;
      mPendingFmxState.clear();
      (void) fmxRc;
    }
    mLastStateSig = sk_host_state_sig();   /* the desk repaints from the restored project */
    mDeskSynced = false;
    mLastDeskBuilt = -1;
  }
  /* rc == 1 (device not booted yet) leaves mRestoreArmed set for the next retry. */
}

#if IPLUG_EDITOR
sksettings::ModalOverlay* StudioKEYS::Modal()
{
  IGraphics* g = GetUI();
  if (!g)
    return nullptr;
  if (auto* c = g->GetControlWithTag(kCtrlTagAboutPanel))
    return static_cast<sksettings::ModalOverlay*>(c);
  return nullptr;
}

bool StudioKEYS::AnyModalOpen() const
{
  const IGraphics* g = GetUI();
  if (!g)
    return false;
  /* Every self-drawing window/overlay: while any of these is up, the desk must stay hidden so a
   * rebuild cannot put fresh desk controls on top of it. */
  const int kModalTags[] = {kCtrlTagAboutPanel, kCtrlTagPatchBay, kCtrlTagMontageImport,
                            kCtrlTagFmxConvert, kCtrlTagSyncWindow, kCtrlTagGameWindow};
  for (int tag : kModalTags)
    if (auto* c = g->GetControlWithTag(tag); c && !c->IsHidden())
      return true;
  return false;
}

void StudioKEYS::SetDeskHiddenForModal(bool hide)
{
  IGraphics* g = GetUI();
  if (!g)
    return;
  /* A close callback's `false` must not uncover the desk while another window is still open
   * (e.g. SPLIT closed from the top of a stacked pair). */
  if (!hide && AnyModalOpen())
    hide = true;
  for (int tag : mDeskCtrlTags)
  {
    if (auto* c = g->GetControlWithTag(tag))
      c->Hide(hide);
  }
}

void StudioKEYS::RaiseModalOverlay(IGraphics* pGraphics)
{
  IGraphics* g = pGraphics ? pGraphics : GetUI();
  if (!g)
    return;

  bool open = false, about = true, hw = false, bt = false, test = false;
  int wcal = 0;
  uint32_t autoMs = 0, openedAt = 0;
  if (auto* c = g->GetControlWithTag(kCtrlTagAboutPanel))
  {
    auto* m = static_cast<sksettings::ModalOverlay*>(c);
    open = m->IsOpen();
    about = m->IsAbout();
    hw = m->IsUbootHw();
    bt = m->IsBtRoast();
    test = m->IsTestRoast();
    wcal = m->IsWcalRoast() ? m->WcalWheel() : 0;
    autoMs = m->AutoCloseMs();
    openedAt = m->OpenedAt();
    /* By pointer: RemoveControlWithTag would dangle mMouseOver if the overlay
     * (or a control the cursor sits on) were freed by tag here. */
    SafeRemoveControlByTag(g, kCtrlTagAboutPanel);
  }
  auto* neu = new sksettings::ModalOverlay(g->GetBounds(), [this]() {
    mAboutWinOpen = false;
    SetDeskHiddenForModal(false);
  });
  g->AttachControl(neu, kCtrlTagAboutPanel);
  if (open)
    neu->Restore(about, hw, bt, test, wcal, autoMs, openedAt, true);
}

void StudioKEYS::ShowAbout(bool show)
{
  RaiseModalOverlay();
  auto* m = Modal();
  if (!m)
    return;
  mAboutWinOpen = show;
  if (show)
  {
    m->SetAbout();
    m->Open();
    SetDeskHiddenForModal(true);
  }
  else
  {
    m->Close();
    SetDeskHiddenForModal(false);
  }
  if (IGraphics* g = GetUI())
    g->SetAllControlsDirty();
}

void StudioKEYS::ShowUbootModal(bool hwMode)
{
  RaiseModalOverlay();
  auto* m = Modal();
  if (!m)
    return;
  mAboutWinOpen = true;
  m->SetUbootRoast(hwMode);
  m->Open();
  SetDeskHiddenForModal(true);
  if (IGraphics* g = GetUI())
    g->SetAllControlsDirty();
}

void StudioKEYS::ShowBtModal()
{
  RaiseModalOverlay();
  auto* m = Modal();
  if (!m)
    return;
  mAboutWinOpen = true;
  m->SetBtRoast();
  m->Open();
  SetDeskHiddenForModal(true);
  if (IGraphics* g = GetUI())
    g->SetAllControlsDirty();
}

void StudioKEYS::ShowTestModal()
{
  RaiseModalOverlay();
  auto* m = Modal();
  if (!m)
    return;
  mAboutWinOpen = true;
  m->SetTestRoast();
  m->Open();
  SetDeskHiddenForModal(true);
  if (IGraphics* g = GetUI())
    g->SetAllControlsDirty();
}

void StudioKEYS::ShowWcalModal(int wheel)
{
  RaiseModalOverlay();
  auto* m = Modal();
  if (!m)
    return;
  mAboutWinOpen = true;
  m->SetWcalRoast(wheel);
  m->Open();
  SetDeskHiddenForModal(true);
  if (IGraphics* g = GetUI())
    g->SetAllControlsDirty();
}

skoverlay::PatchBayWindow* StudioKEYS::PatchBay()
{
  IGraphics* g = GetUI();
  if (!g)
    return nullptr;
  if (auto* c = g->GetControlWithTag(kCtrlTagPatchBay))
    return static_cast<skoverlay::PatchBayWindow*>(c);
  return nullptr;
}

skoverlay::MontageFmxImportWindow* StudioKEYS::MontageImport()
{
  IGraphics* g = GetUI();
  if (!g)
    return nullptr;
  if (auto* c = g->GetControlWithTag(kCtrlTagMontageImport))
    return static_cast<skoverlay::MontageFmxImportWindow*>(c);
  return nullptr;
}

skoverlay::FmxToDx7ConvertWindow* StudioKEYS::FmxConvert()
{
  IGraphics* g = GetUI();
  if (!g)
    return nullptr;
  if (auto* c = g->GetControlWithTag(kCtrlTagFmxConvert))
    return static_cast<skoverlay::FmxToDx7ConvertWindow*>(c);
  return nullptr;
}

/* iPlug2 draws later-attached controls on top. The windows are created early in
 * LayoutUI (so the strip button owns construction), but the desk and About
 * overlay are attached after them. Re-attach on show so PatchBayWindow,
 * MontageFmxImportWindow, and FmxToDx7ConvertWindow sit above the desk
 * (converter topmost), preserving open state, selections, filters, and loaded data. */
void StudioKEYS::RaisePatchWindows()
{
  IGraphics* g = GetUI();
  if (!g)
    return;

  int selCol = 0, selRow = 0;
  float scroll[3] = {0.f, 0.f, 0.f};
  skoverlay::badge::FmFilter fmFilter = skoverlay::badge::FmFilter::All;
  if (auto* old = PatchBay())
  {
    selCol = old->SelCol();
    selRow = old->SelRow();
    fmFilter = old->Filter();
    for (int c = 0; c < 3; ++c)
      scroll[c] = old->Scroll(c);
    SafeRemoveControlByTag(g, kCtrlTagPatchBay);
  }

  bool hadMontage = false;
  skoverlay::MontageFmxImportWindow::ViewState montageState;
  if (auto* oldM = MontageImport())
  {
    hadMontage = true;
    montageState = oldM->CaptureState();
    SafeRemoveControlByTag(g, kCtrlTagMontageImport);
  }

  bool hadConvert = false;
  skoverlay::FmxToDx7ConvertWindow::ViewState convertState;
  if (auto* oldC = FmxConvert())
  {
    hadConvert = true;
    convertState = oldC->CaptureState();
    SafeRemoveControlByTag(g, kCtrlTagFmxConvert);
  }

  auto closeCb = [this](bool* flag) {
    return [this, flag]() {
      *flag = false;
      SetDeskHiddenForModal(false);
      if (IGraphics* gg = GetUI())
        gg->SetAllControlsDirty();
    };
  };

  auto* pw = new skoverlay::PatchBayWindow(g->GetBounds(), &mBay,
    [this]() { OnPatchLoaded(); },
    [this]() { RefreshPatchWindows(); },
    closeCb(&mPatchWinOpen),
    [this](const std::string& p) {
      mPendingMontagePath = p;
      mPendingMontageOpen = true;
    },
    [this](const fmx_patch_t& patch) {
      mPendingFmxConvertPatch = patch;
      mPendingFmxConvert = true;
    });
  g->AttachControl(pw, kCtrlTagPatchBay);

  auto* mw = new skoverlay::MontageFmxImportWindow(g->GetBounds(), &mBay,
    [this]() { OnPatchLoaded(); },
    [this]() {
      if (auto* pb = PatchBay())
        pb->Refresh();
      if (IGraphics* gg = GetUI())
        gg->SetAllControlsDirty();
    },
    [this]() {
      mMontageWinOpen = false;
      if (auto* pb = PatchBay())
        pb->Refresh();
      SetDeskHiddenForModal(false);
      if (IGraphics* gg = GetUI())
        gg->SetAllControlsDirty();
    });
  g->AttachControl(mw, kCtrlTagMontageImport);

  auto* cw = new skoverlay::FmxToDx7ConvertWindow(g->GetBounds(), &mBay,
    [this]() { OnPatchLoaded(); },
    [this]() {
      if (auto* pb = PatchBay())
        pb->Refresh();
      if (IGraphics* gg = GetUI())
        gg->SetAllControlsDirty();
    },
    [this]() {
      mFmxConvertWinOpen = false;
      if (auto* pb = PatchBay())
        pb->Refresh();
      SetDeskHiddenForModal(false);
      if (IGraphics* gg = GetUI())
        gg->SetAllControlsDirty();
    });
  g->AttachControl(cw, kCtrlTagFmxConvert);

  if (mPatchWinOpen)
  {
    pw->Open();
    /* Keep the focused row, FM filter, and each column's scroll across the recreate,
     * so a LOAD (which rebuilds the desk and thus this window) never snaps the list
     * back to the top mid-audition. */
    pw->RestoreView(selCol, selRow, scroll, fmFilter);
  }
  if (hadMontage)
    mw->RestoreState(montageState);
  if (mMontageWinOpen)
    mw->Open();
  if (hadConvert)
    cw->RestoreState(convertState);
  if (mFmxConvertWinOpen)
    cw->Open();
}

void StudioKEYS::ShowMontageImportWindow(bool show, const std::string& filePath)
{
  IGraphics* g = GetUI();
  if (!g)
    return;
  if (show)
  {
    mMontageWinOpen = true;
    RaisePatchWindows();
    if (!filePath.empty())
      if (auto* mw = MontageImport())
        mw->OpenWithFile(filePath);
    SetDeskHiddenForModal(true);
    g->SetAllControlsDirty();
  }
  else
  {
    mMontageWinOpen = false;
    if (auto* mw = MontageImport())
      mw->CloseWin();
    SetDeskHiddenForModal(false);
    g->SetAllControlsDirty();
  }
}

void StudioKEYS::ShowFmxConvertWindow(const fmx_patch_t& patch)
{
  IGraphics* g = GetUI();
  if (!g)
    return;
  mFmxConvertWinOpen = true;
  RaisePatchWindows();
  if (auto* cw = FmxConvert())
    cw->OpenWithPatch(patch);
  SetDeskHiddenForModal(true);
  g->SetAllControlsDirty();
}

/* Rebuild the combined list + repaint the window (after a bank mutation). */
void StudioKEYS::RefreshPatchWindows()
{
  if (auto* pw = PatchBay())
    pw->Refresh();
  if (IGraphics* g = GetUI())
    g->SetAllControlsDirty();
}

/* A keyboard-bank sound was loaded: swap the desk to its engine and refresh. */
void StudioKEYS::OnPatchLoaded()
{
  /* A bay row loaded from a Virus TI dump carries its whole 256-byte page (ImportBay.h
   * BayRow::tiPage): the desk edits every byte, so it takes the page, not only the 24-byte
   * ANALOG blob the firmware got. The next desk rebuild shows it. */
  if (auto* pw = PatchBay())
  {
    const int bayIdx = pw->SelectedBayIndex();
    if (bayIdx >= 0 && (size_t) bayIdx < mBay.Rows().size())
    {
      const BayRow& r = mBay.Rows()[(size_t) bayIdx];
      if (r.tiPage.size() == 256)
      {
        skvirus::ApplyPatch(mVirusDesk, r.tiPage.data());
        mVaPatchPending.store(false);
        std::array<uint8_t, 256> cur {};
        if (!sk_host_infekt_read_patch(cur.data(), 256u) ||
            std::memcmp(cur.data(), r.tiPage.data(), 256) != 0)
          sk_host_infekt_load_patch(r.tiPage.data(), 256u);
      }
    }
  }
  const int desk = (int) sk_host_sel_engine_rank();
  if (desk >= 0 && desk < skdesk::kNumEngines)
  {
    sk_host_set_desk((uint32_t) desk);
    sk_host_ui_pump();
    GetParam(kParamDesk)->Set(desk);
    mDeskIndex = desk;
  }
  mLastDeskBuilt = -1;
  RefreshAfterLoad();
}

/* Load a keyboard-bank sound into the selected track, switch the desk to its
 * engine, then refresh the editor. isUser=1 loads NOR slot `index`; else factory
 * preset `index` (shown order) of the engine at desk rank `engineRankOrUser`. */
void StudioKEYS::ApplyBankPreset(unsigned engineRankOrUser, int isUser, unsigned index)
{
  int desk = (int) engineRankOrUser;
  if (isUser)
    sk_host_user_apply(index);
  else
  {
    if (!sk_host_engine_factory_apply(engineRankOrUser, index))
      return;
  }

  if (!isUser)
    desk = (int) engineRankOrUser;
  else
    desk = (int) sk_host_sel_engine_rank(); /* user sound's own engine */

  if (desk >= 0 && desk < skdesk::kNumEngines)
  {
    sk_host_set_desk((uint32_t) desk);
    sk_host_ui_pump();
    GetParam(kParamDesk)->Set(desk);
    mDeskIndex = desk;
  }

  RefreshAfterLoad();
}

void StudioKEYS::RefreshAfterLoad()
{
  sk_host_ui_pump();
  SyncDeskFromHost();
  mRebuildPending.store(true);
  if (IGraphics* g = GetUI())
    g->SetAllControlsDirty();
  UpdateStatusText();
}

/* P18: the chrome chips and the shortcuts both land here. sk_host_undo()/redo() swap the selected
 * track's sound (engine, preset, parameters, FM6 patch, motion) and return 0 when their stack is
 * empty — or when the motion restore does not fit, so nothing is half-applied. The desk then
 * follows the restored engine exactly as it follows a patch load. */
void StudioKEYS::DoUndo()
{
  if (sk_host_undo())
    RefreshAfterLoad();
  else if (IGraphics* g = GetUI())
  {
    if (auto* b = g->GetControlWithTag(kCtrlTagUndoBtn))
      b->SetDirty(false);
  }
}

void StudioKEYS::DoRedo()
{
  if (sk_host_redo())
    RefreshAfterLoad();
  else if (IGraphics* g = GetUI())
  {
    if (auto* b = g->GetControlWithTag(kCtrlTagRedoBtn))
      b->SetDirty(false);
  }
}

/* Open the single combined PATCH · USER · IMPORTS window on top. */
void StudioKEYS::ShowPatchWindow()
{
  IGraphics* g = GetUI();
  if (!g)
    return;
  mPatchWinOpen = true;
  RaisePatchWindows(); /* re-attach on top; Open() restores the window */
  SetDeskHiddenForModal(true);
  g->SetAllControlsDirty();
}

void StudioKEYS::ApplyLargeScale()
{
  IGraphics* g = GetUI();
  if (!g)
    return;
  const bool large = sk_host_menu_get(sksettings::kMiLarge) != 0;
  const float scale = large ? 1.25f : 1.0f;
  if (std::fabs(g->GetDrawScale() - scale) < 0.01f)
    return;
  g->Resize(sklayout::kPlugW, sklayout::kPlugH, scale);
}

void StudioKEYS::SendDeviceUboot()
{
  static const uint8_t kUbootKey[6] = {0xF0, 0x22, 0x24, 0x35, 0x7D, 0xF7};
  if (mUsb.IsOpen())
    mUsb.Send(kUbootKey, sizeof kUbootKey);
  UpdateSurfaceStatus("UBOOT SysEx sent to keyboard");
}

void StudioKEYS::PullHostParamToUI(int paramIdx, double raw)
{
  IParam* p = GetParam(paramIdx);
  if (!p)
    return;
  if (std::abs(p->Value() - raw) > 1e-4)
  {
    mPullingHost = true;
    p->Set(raw);
    mPullingHost = false;
    SendParameterValueFromDelegate(paramIdx, raw, false);
  }
}

void StudioKEYS::MarkDeskDirty()
{
  IGraphics* g = GetUI();
  if (!g)
    return;
  /* Every desk control: the engine editors (custom views + SkParamKnob / SkParamMenu), the
   * output column, the page inspector, the SETTINGS cards. They all draw the firmware's live
   * values in Draw(), so a repaint is all they need. */
  for (int tag : mDeskCtrlTags)
    if (auto* c = g->GetControlWithTag(tag))
      c->SetDirty(false);
  if (auto* c = g->GetControlWithTag(kCtrlTagDeskTitle))
    c->SetDirty(false);
}

void StudioKEYS::SyncDeskFromHost()
{
  sk_host_ui_t ui {};
  sk_host_ui_get(&ui);

  int targetDesk = mDeskIndex;
  if (ui.desk == 0xFFu || ui.menu != 0)
    targetDesk = skdesk::kNumEngines; /* 13 = SETTINGS */
  else if (ui.desk < skdesk::kNumEngines)
  {
    /* P5f: the PERFORM page is a recall surface, not an engine page. Recalling a slot loads that
     * sound into the selected track, and following its engine here threw the player out of the
     * live set and into that engine's editor on every pad press. Stay on the desk the player left
     * the PERFORM page on; leaving PERFORM re-syncs to the (now recalled) engine. The first sync
     * after a reboot still takes the firmware's desk, even if it is on PERFORM. */
    if (!mDeskSynced || !sk_host_ui_is_perf())
      targetDesk = (int) ui.desk;
  }
  mDeskSynced = true;

  if (targetDesk != mDeskIndex)
  {
    mDeskIndex = targetDesk;
    mPullingHost = true;
    GetParam(kParamDesk)->Set(mDeskIndex);
    mPullingHost = false;
    /* Defer: SyncDeskFromHost() is reachable from button mouse-up callbacks and
     * from OnIdle. Only OnIdle may safely rebuild the desk (it waits for the
     * mouse gesture to end first). */
    mRebuildPending.store(true);
  }

  /* Sync parameters to UI controls if not captured by mouse */
  PullHostParamToUI(kParamGlide, sk_host_get_param(skdesk::kP_GLIDE));
  PullHostParamToUI(kParamGlMode, sk_host_get_param(skdesk::kP_GLMODE));
  PullHostParamToUI(kParamVoice, sk_host_get_param(skdesk::kP_VOICE));
  PullHostParamToUI(kParamAttack, sk_host_get_param(skdesk::kP_ATK));
  PullHostParamToUI(kParamDecay, sk_host_get_param(skdesk::kP_DEC));
  PullHostParamToUI(kParamSustain, sk_host_get_param(skdesk::kP_SUS));
  PullHostParamToUI(kParamRelease, sk_host_get_param(skdesk::kP_REL));
  for (int i = 0; i < 8; ++i)
    PullHostParamToUI(kParamE0 + i, sk_host_get_param((uint32_t) FwEditId(i)));
}

void StudioKEYS::RefreshPanelScribbles()
{
  IGraphics* g = GetUI();
  if (!g)
    return;
  /* P5f: the SETTINGS panel's own timer (the UBOOT notice's auto-close). Same dead OnGUIIdle. */
  if (auto* c = g->GetControlWithTag(kCtrlTagSettingsPanel))
    c->OnGUIIdle();
  /* P5f: the 16 pads. They are not parameter-bound: their colour and legend come from the firmware's
   * page-aware map (ui_pads.c), so without this they froze at whatever the map said when the editor
   * was built — a chorus / Leslie toggle or an engine switch never lit them. */
  for (int i = 0; i < 16; ++i)
  {
    if (auto* c = g->GetControlWithTag(kCtrlTagPad0 + i))
    {
      if (auto* p = dynamic_cast<SkPadControl*>(c))
        p->Tick();
    }
  }
  for (int i = 0; i < 8; ++i)
  {
    if (auto* c = g->GetControlWithTag(kCtrlTagEnc0 + i))
    {
      if (auto* k = dynamic_cast<SkEncKnob*>(c))
      {
        if (k->RefreshFromHost())
          c->SetDirty(false);
      }
    }
  }
  for (int i = 0; i < 4; ++i)
  {
    if (auto* c = g->GetControlWithTag(kCtrlTagFader0 + i))
    {
      if (auto* f = dynamic_cast<SkFaderControl*>(c))
      {
        if (f->RefreshFromHost())
          c->SetDirty(false);
      }
    }
  }
  if (auto* c = g->GetControlWithTag(kCtrlTagPadModePill))
    if (auto* mp = dynamic_cast<SkModePillControl*>(c))
      if (mp->RefreshFromHost())
        c->SetDirty(false);
  if (auto* c = g->GetControlWithTag(kCtrlTagFaderModePill))
    if (auto* mf = dynamic_cast<SkModePillControl*>(c))
      if (mf->RefreshFromHost())
        c->SetDirty(false);
  /* The top-bar MASTER cap follows the same ADC the firmware reads, so a change from anywhere
   * (the SETTINGS card, a linked panel) moves it instead of leaving the mouse's last position. */
  if (auto* c = g->GetControlWithTag(kCtrlTagMasterFader))
    if (auto* m = dynamic_cast<SkMasterFader*>(c))
      if (m->RefreshFromHost())
        c->SetDirty(false);
  /* P6c: the 18 printed buttons. Line 1 is the printed name, line 2 what the button does now,
   * from the firmware's own ui_hints() (the same conditions its handlers test), so the strip
   * follows the page / layer / menu / transport and cannot drift from the CFW. */
  {
    sk_host_btn_hint_t h[SK_HOST_NBTN] {};
    const uint32_t n = sk_host_button_hints(h, SK_HOST_NBTN);
    for (uint32_t i = 0; i < n && i < SK_HOST_NBTN; ++i)
    {
      if (mBtnHintAct[i] == h[i].act && mBtnHintHold[i] == h[i].hold)
        continue;
      mBtnHintName[i] = h[i].name;
      mBtnHintAct[i] = h[i].act;
      mBtnHintHold[i] = h[i].hold;
      if (auto* c = g->GetControlWithTag(kCtrlTagSmkBtn0 + (int) i))
      {
        if (auto* btn = dynamic_cast<SkHoldButton*>(c))
          btn->SetHints(h[i].act, h[i].hold);
      }
    }
  }
  skfm6::PulseEgGraphs();
}
#endif

#endif // IPLUG_DSP
