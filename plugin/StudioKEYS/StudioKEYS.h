/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "IControls.h"
#include "MidiCables.h"
#include "HostEngine.h"
#include "DeskParams.h"
#include "PageInspector.h"
#include "Librarian.h"
#include "ImportBay.h"
#include "LockSession.h"
#include "SurfaceCard.h"
#include "UsbMidiLink.h"
#include "BayDrag.h"
#include "SkMint.h"
#include "SettingsDesk.h"
#include "PatchOverlays.h"
#include "MontageFmxImportWindow.h"
#include "FmxToDx7ConvertWindow.h"
#include "GameWindow.h"
#include "UndoBar.h"
#include "Fm6Desk.h"
#include "VirusDesk.h"
#include "WheelDesk.h"
#include "LofiDesk.h"
#include "SampleDesk.h"
#include "VoiceDesk.h"
#include "TrioDesk.h"
#include "GrainDesk.h"
#include "PhysDesk.h"
#include "NoiseDesk.h"
#include "PhaseDesk.h"
#include "WavetableDesk.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

const int kNumPresets = 1;

enum EParams
{
  kParamGain = 0,
  kParamUnleashed,
  kParamDesk,
  kParamColor,
  kParamLang, /* 0 EN, 1 ID — CFW MENU > LANG */
  kParamGlide,
  kParamGlMode,
  kParamAttack,
  kParamDecay,
  kParamSustain,
  kParamRelease,
  kParamE0,
  kParamE1,
  kParamE2,
  kParamE3,
  kParamE4,
  kParamE5,
  kParamE6,
  kParamE7,
  kParamLevel,
  kParamPan,
  kParamVoice,
  kParamPrio,
  kParamAlloc,
  kParamDetune,
  kParamExtClock,
  kNumParams
};

enum EControlTags
{
  kCtrlTagMeter = 0,
  kCtrlTagScope,
  kCtrlTagKeyboard,
  kCtrlTagBender,
  kCtrlTagModWheel,
  kCtrlTagScreen,
  kCtrlTagStatus,
  kCtrlTagMasterFader,
  kCtrlTagSyncWindow, /* P12: the LINK window (port selector + sync direction) */
  kCtrlTagLinkBtn,    /* P12: the chrome LINK button */
  kCtrlTagUndoBtn,      /* P18: the chrome UNDO chip */
  kCtrlTagRedoBtn,      /* P18: the chrome REDO chip */
  kCtrlTagPolyWarn,
  kCtrlTagDeskTitle,
  kCtrlTagSurfaceStatus,
  kCtrlTagPageTitle,
  kCtrlTagPageKnob0,
  kCtrlTagPageKnob7 = kCtrlTagPageKnob0 + 7,
  kCtrlTagBayDrag,
  kCtrlTagEnc0,
  kCtrlTagEnc7 = kCtrlTagEnc0 + 7,
  kCtrlTagFader0,
  kCtrlTagFader3 = kCtrlTagFader0 + 3,
  kCtrlTagDeskPanel,
  kCtrlTagGameWindow, /* P19/P20: the FLAPPY / TETRIS companion window */
  kCtrlTagAboutPanel, /* sksettings::ModalOverlay (About + UBOOT roast) */
  kCtrlTagPatchBay,      /* skoverlay::PatchBayWindow (presets+user+imports) */
  kCtrlTagMontageImport, /* skoverlay::MontageFmxImportWindow (Montage M FM-X importer) */
  kCtrlTagFmxConvert,    /* skoverlay::FmxToDx7ConvertWindow (FM-X -> FM DX7 converter) */
  kCtrlTagSmkPanel,
  kCtrlTagSmkBtn0, /* P6c: the 18 printed buttons (SkHoldButton scribble strips) */
  kCtrlTagSmkBtn17 = kCtrlTagSmkBtn0 + 17,
  kCtrlTagPad0, /* P5f: the 16 pad buttons (SkPadControl) — refreshed by OnIdle like the scribbles */
  kCtrlTagPad15 = kCtrlTagPad0 + 15,
  kCtrlTagSettingsPanel, /* the SETTINGS cards: their UBOOT notice closes on a timer (OnGUIIdle) */
  kCtrlTagLogo,
  kCtrlTagPadModePill,
  kCtrlTagFaderModePill,
  kCtrlTagDeskKnob0,
  kNumCtrlTags = kCtrlTagDeskKnob0 + 200
};

using namespace iplug;
using namespace igraphics;

class StudioKEYS final : public Plugin
{
public:
  StudioKEYS(const InstanceInfo& info);
  ~StudioKEYS() override;

#if IPLUG_DSP
  void ProcessBlock(sample** inputs, sample** outputs, int nFrames) override;
  void ProcessMidiMsg(const IMidiMsg& msg) override;
  void OnReset() override;
  void OnActivate(bool active) override;
  void OnParamChange(int paramIdx) override;
  void OnParamChangeUI(int paramIdx, EParamSource source) override;
  void OnIdle() override;
  void OnUIClose() override;   /* SkQwerty.h: a letter held when the editor closes must not ring on */
  bool OnMessage(int msgTag, int ctrlTag, int dataSize, const void* pData) override;
  bool SerializeState(IByteChunk& chunk) const override;
  int UnserializeState(const IByteChunk& chunk, int startPos) override;

  /* H3: push the DAW's stashed NOR blob into the device once sk_host_init has run. Retried from
   * OnReset, LayoutUI and OnIdle so it lands whichever order the host does setState / init in. */
  void ApplyPendingRestore();

private:
  void DrainCableQueues();
  void LayoutUI(IGraphics* pGraphics) override;
  void RebuildDesk(IGraphics* pGraphics);
  void ShowSyncDialog(bool show);
  void ShowGameWindow(bool show);   /* P19/P20: open/close the easter-egg window */
  bool mGameWinOpen = false;
  void DoUndo();               /* P18: swap the selected track's sound back */
  void DoRedo();               /* P18: and forward again */
  void ShowPatchWindow();      /* open the single combined patch window */
  void ShowMontageImportWindow(bool show, const std::string& filePath = {}); /* Montage M FM-X importer modal */
  void ShowFmxConvertWindow(const fmx_patch_t& patch); /* FM-X -> FM (DX7) converter modal */
  void ShowAbout(bool show);
  void ShowUbootModal(bool hwMode);
  void ShowBtModal();                          /* P6e: the BT key's roast in the companion */
  void ShowTestModal();                        /* MENU > SYSTEM > TEST MODE: the companion has no panel, so it roasts */
  void ShowWcalModal(int wheel);               /* MENU > SYSTEM > CALIBRATE ...: no pot to measure, so it roasts */
  void SetDeskHiddenForModal(bool hide);
  bool AnyModalOpen() const;   /* any window/overlay currently open (desk stays hidden) */
  void RaiseModalOverlay(IGraphics* pGraphics = nullptr);
  void UpdateStatusText();
  void UpdateSurfaceStatus(const char* msg);
  void PushButtonMask();
  void ApplyMintFromHost();
  void ApplyLargeScale();
  void SendDeviceUboot();
  sksettings::ModalOverlay* Modal();
  skoverlay::PatchBayWindow* PatchBay();
  skoverlay::MontageFmxImportWindow* MontageImport();
  skoverlay::FmxToDx7ConvertWindow* FmxConvert();
  void RaisePatchWindows(); /* re-attach the patch window on top (z-order) */
  void RefreshPatchWindows(); /* rebuild the combined list + repaint the window */
  void OnPatchLoaded();       /* desk swap + UI refresh after a bank load */
  /* Load a factory/user patch by bank data into the selected track, swap the
   * desk to its engine, and refresh the UI. Shared by the windows. */
  void ApplyBankPreset(unsigned engineRankOrUser, int isUser, unsigned index);
  void RefreshAfterLoad();

  HostEngine mHost;
  LockSession mLock;
  ImportBay mBay;
  sksurface::SurfaceBridge mSurf;
  skusb::MidiLink mUsb;
  IPeakAvgSender<2> mMeterSender;
  skmidi::MidiRouter mMidi;
  uint32_t mBtnMask = 0;
  uint32_t mExtraMask = 0;
  /* Live channel-aftertouch per pad while held (mouse, UI thread). */
  int mPadPressure[16] {};
  uint32_t mLastScreenDraws = 0;
  bool mLinkCable = false;
  /* P12: the MIDI endpoint the user picked for the CFW link ("" = name-based auto-detect).
   * Persisted in the plugin state and re-opened in OnActivate(). */
  std::string mUsbPort;
  bool mContinuousSave = false;
  /* Frames since the audio thread last asked OnIdle() for a locked-session autosave. */
  uint32_t mAutosaveAccum = 0;
  std::vector<float> mProcessBufL, mProcessBufR;
  /* Which patch window is open (drives the desk-hide + rebuild guard). */
  bool mPatchWinOpen = false;       /* PatchBayWindow */
  bool mMontageWinOpen = false;     /* MontageFmxImportWindow */
  bool mFmxConvertWinOpen = false;  /* FmxToDx7ConvertWindow */
  bool mAboutWinOpen = false;
  bool mPendingUboot = false;
  bool mPendingAbout = false;
  bool mPendingTest = false;         /* MENU > SYSTEM > TEST MODE clicked: the roast, raised in OnIdle (UI thread) */
  int mPendingWcal = 0;              /* the same for CALIBRATE PITCH BEND / MOD WHEEL (1 pitch, 2 mod) */
  /* Deferred modal opens (set from PatchBayWindow / Fm6Desk mouse handlers; executed in OnIdle so
   * RaisePatchWindows never destroys a window while its own OnMouseDown is still on the stack). */
  bool mPendingMontageOpen = false;
  std::string mPendingMontagePath;
  bool mPendingFmxConvert = false;
  fmx_patch_t mPendingFmxConvertPatch {};
  /* H3: the DAW's project NOR blob. UnserializeState only stashes it (message thread); it is pushed
   * into the device by ApplyPendingRestore(), which retries until sk_host_init has run — so the
   * restore wins over the disk nor.bin whichever order the host calls setState / OnReset in. */
  std::vector<uint8_t> mPendingRestore;
  bool mRestoreArmed = false;
  std::array<uint8_t, 64> mPendingWtPatch {};
  bool mPendingWtPatchArmed = false;
  std::array<uint8_t, 256> mPendingVaPatch {};
  bool mPendingVaPatchArmed = false;
  std::vector<uint8_t> mPendingFmxState;
  bool mPendingFmxStateArmed = false;
  std::atomic<int> mDeskIndex {0};   /* written from OnParamChange (AUDIO thread), read by OnIdle */
  int mLastDeskBuilt = -1;
  int mLastHostDesk = -2;
  /* Follow the firmware's selected track and page: `<`/`>` select a track and GLO
   * / family buttons change the page, neither of which changes the desk rank, so
   * without these the companion kept showing the previous track/page. */
  int mLastHostSel = -2;
  int mLastHostPage = -2;
  int mLastPalette = -1;
  /* P6c: the last button hints drawn, so the strips are only redrawn when the firmware changes
   * what a button does (page, layer, menu, transport). */
  std::string mBtnHintName[18];
  std::string mBtnHintAct[18];
  std::string mBtnHintHold[18];
  bool mPaletteSavePrimed = false;
  int mLastLang = -1;
  int mLastLarge = -1;
  uint32_t mLastUndoStamp = 0; /* P18: the undo/redo stacks, so the two chrome chips relight */
  uint32_t mLastStateSig = 0;  /* P8b: the firmware state the desk draws, so any edit on the
                                * keyboard repaints it at once (see sk_host_state_sig) */
  uint32_t mLastFlashWrites = 0;
  int mPageIndex = 0;
  bool mDeskSynced = false;   /* P5f: the first SyncDeskFromHost() always takes the firmware's desk */
  /* P5g: the external-clock parameter is adopted once (that is a saved session's intent); after that
   * the firmware's G_CLOCK is the truth, so turning sync off on the keyboard is not undone by the DAW. */
  bool mClockSynced = false;
  std::vector<int> mDeskCtrlTags;
  void SyncDeskFromHost();
  /* Repaint the desk controls that read firmware state in Draw() (desk knobs, menus, custom
   * views, page inspector). Called when mLastStateSig moves; the encoders / faders / pads /
   * buttons poll themselves in RefreshPanelScribbles(). */
  void MarkDeskDirty();
  void PullHostParamToUI(int paramIdx, double raw);
  void RefreshPanelScribbles();
  /* Single source of truth for "which desk is showing" — used by both OnIdle()
   * change-detection and RebuildDesk(). They used different formulas before, so
   * the rebuild never triggered correctly (wrong card / stale card). */
  int CurrentDeskBuildKey() const;
  /* Audio thread → UI thread keybed note state (never touch IGraphics off-thread). */
  struct KbNote { int note; bool on; };
  static constexpr int kKbNoteCap = 64;
  KbNote mKbNoteBuf[kKbNoteCap] {};
  std::atomic<int> mKbNoteHead {0};
  std::atomic<int> mKbNoteTail {0};
  void PushKbNote(int note, bool on)
  {
    const int t = mKbNoteTail.load(std::memory_order_relaxed);
    const int next = (t + 1) % kKbNoteCap;
    if (next == mKbNoteHead.load(std::memory_order_acquire))
      return; /* drop if the UI is behind */
    mKbNoteBuf[t] = {note, on};
    mKbNoteTail.store(next, std::memory_order_release);
  }
  /* Written from the audio thread (OnParamChange) / read+cleared on the UI thread
   * (OnIdle). Must be atomic so the two never race on a torn read. */
  std::atomic<bool> mRebuildPending {false};
  /* Audio thread requests the desk follow the current engine; UI thread applies. */
  std::atomic<bool> mDeskDirty {false};
  std::atomic<bool> mVaPatchPending {false};   /* the Virus desk edited any page: push the 256-byte patch */
  std::atomic<bool> mWtPatchPending {false};   /* the WTABLE desk edited the 64-byte patch: push in OnIdle */
  std::atomic<bool> mWtAdditivePending {false};/* additive drawbars dragged: push FSWT in OnIdle */
  /* The ANALOG desk's 256-byte Virus patch and page: owned here so a desk rebuild (page change,
   * engine switch) does not lose an edit. Only the UI thread touches it. */
  skvirus::DeskState mVirusDesk;
  skwtable::DeskState mWtDesk;
  /* Audio thread asked for a locked-session autosave; OnIdle() runs it (it does
   * a 1 MiB CRC + flash write and must never run on the audio thread). */
  std::atomic<bool> mAutosavePending {false};
  bool mPullingHost = false;
#endif
};
