/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* Host test of the companion's surface bridge (SurfaceCard.h) and MIDI cable router
 * (MidiCables.h): the SKS frames the plugin sends over the link cable, the refusal when no
 * keyboard is connected, the hold pulse that puts the keyboard into Live/MCU, face/keys/bank
 * state, and the four cable queues (Link rejects notes; Link/Performance/Live/Hui independent).
 *
 * Build: c++ -std=c++17 -Iplugin/StudioKEYS -Ihost tests/surface_card_test.cpp
 */
#include "SurfaceCard.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
void sk_host_smk_extra(uint32_t down_mask);
void sk_host_link_push(const uint8_t* src, uint32_t n);
}

namespace {

int g_fails = 0;

void check(const char* what, bool ok)
{
  std::printf("surface: %-66s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok)
    ++g_fails;
}

std::vector<uint8_t> g_pushed;
uint32_t g_extra = 0;
uint32_t g_extra_seen = 0;

} // namespace

extern "C" {
void sk_host_smk_extra(uint32_t down_mask)
{
  g_extra = down_mask;
  ++g_extra_seen;
}
void sk_host_link_push(const uint8_t* src, uint32_t n)
{
  g_pushed.assign(src, src + n);
}
}

// put the bridge in a mode the way the panel does: hold the > (Live) or FADER (MCU) side key
static void enter_mode(sksurface::SurfaceBridge& b, sksurface::Mode want)
{
  if (b.GetMode() == want) return;
  b.PulseHold(want);
  for (int i = 0; i < 230; ++i) b.Tick();
}

int main()
{
  using namespace sksurface;
  sksurface::SurfaceBridge b;
  skmidi::MidiRouter midi;
  std::string refuse;

  /* no keyboard: every send is refused and names the keyboard */
  check("offline: a Live note is refused with a message",
        !b.SendLiveNote(36, 100, midi, refuse) && !refuse.empty() &&
            refuse.find("keyboard") != std::string::npos);
  check("offline: nothing was pushed to the link", g_pushed.empty());
  check("offline: status says keyboard offline", std::strstr(b.StatusLine(), "offline") != nullptr);

  b.SetKeyboardConnected(true);
  check("connected: status says synth, mode Off", b.GetMode() == Mode::Off && std::strstr(b.StatusLine(), "synth"));

  /* Live note / CC frames: SKS header F0 7D 53 4B 53 <cmd> <a> <b> F7 */
  check("Live note -> SKS 01 note vel",
        b.SendLiveNote(38, 127, midi, refuse) && g_pushed.size() == 9 && g_pushed[0] == 0xF0 &&
            g_pushed[1] == 0x7D && g_pushed[2] == 0x53 && g_pushed[3] == 0x4B && g_pushed[4] == 0x53 &&
            g_pushed[5] == SK_SKS_LIVE_NOTE && g_pushed[6] == 38 && g_pushed[7] == 127 && g_pushed[8] == 0xF7);
  check("Live CC -> SKS 02 cc val",
        b.SendLiveCc(21, 64, midi, refuse) && g_pushed[5] == SK_SKS_LIVE_CC && g_pushed[6] == 21 && g_pushed[7] == 64);
  check("MCU fader -> SKS 11 strip val",
        b.SendHuiStrip(3, 99, midi, refuse) && g_pushed[5] == SK_SKS_HUI_FADER && g_pushed[6] == 3 && g_pushed[7] == 99);
  check("MCU note -> SKS 12 note vel",
        b.SendHuiNote(0x5E, 127, midi, refuse) && g_pushed[5] == SK_SKS_HUI_NOTE && g_pushed[6] == 0x5E && g_pushed[7] == 127);

  /* wire mirror gets the same bytes as the host link */
  std::vector<uint8_t> wire;
  b.SetWire([&](const uint8_t* d, uint32_t n) { wire.assign(d, d + n); });
  b.SendLiveNote(40, 10, midi, refuse);
  check("SetWire: the USB mirror receives the frame", wire == g_pushed && wire.size() == 9);

  /* face / keys toggles carry the matching notes and move the state */
  enter_mode(b, Mode::Live);
  b.ToggleFace(midi, refuse);
  check("ToggleFace: sends Live face note 70, face -> Mixer",
        g_pushed[5] == SK_SKS_LIVE_NOTE && g_pushed[6] == kFace && b.GetFace() == LiveFace::Mixer);
  b.ToggleKeys(midi, refuse);
  check("ToggleKeys: sends note 72, keys->Live on",
        g_pushed[6] == kKeys && b.KeysToLive() && std::strstr(b.StatusLine(), "keys"));
  b.ToggleFace(midi, refuse);
  check("ToggleFace again: back to Session", b.GetFace() == LiveFace::Session);

  /* bank left/right and transport use the Live map in Live mode */
  b.BankRight(midi, refuse);
  b.BankRight(midi, refuse);
  b.BankLeft(midi, refuse);
  check("bank: right increments, left decrements from 2 -> 1", b.Bank() == 1);
  b.Transport(0, midi, refuse);
  check("transport play -> note 80 (Live)", g_pushed[6] == kPlay);
  b.Transport(1, midi, refuse);
  check("transport stop -> note 81", g_pushed[6] == kStop);
  b.Transport(2, midi, refuse);
  check("transport rec -> note 82", g_pushed[6] == kRec);

  /* in MCU mode the transport notes and bank notes are the MCU ones; faders bend strips */
  enter_mode(b, Mode::Hui);
  b.Transport(0, midi, refuse);
  check("MCU transport play -> note 0x5E", g_pushed[5] == SK_SKS_HUI_NOTE && g_pushed[6] == kHuiPlay);
  b.BankLeft(midi, refuse);
  check("MCU bank left -> note 0x2E", g_pushed[5] == SK_SKS_HUI_NOTE && g_pushed[6] == kHuiBankL);
  b.Fader(0, 64, midi, refuse);
  check("MCU fader 0 in bank 0 -> strip 0, SKS 11", g_pushed[5] == SK_SKS_HUI_FADER && g_pushed[6] == 0 && g_pushed[7] == 64);

  /* out-of-range controls are refused without sending */
  g_pushed.clear();
  check("Macro(8) and PadClip(-1) refused, nothing sent",
        !b.Macro(8, 10, midi, refuse) && !b.PadClip(-1, 10, midi, refuse) && g_pushed.empty());
  check("SendPad(-1) and SendPad(16) refused, nothing sent",
        !b.SendPad(-1, 100, midi, refuse) && !b.SendPad(16, 100, midi, refuse) && g_pushed.empty());

  /* SendPad: the panel's 16 pads in the surface's own map (sk_live_poll / sk_hui_poll) */
  {
    /* Live Session: both rows repeat the 8 clip pads */
    enter_mode(b, Mode::Live);
    b.SendPad(0, 100, midi, refuse);
    check("SendPad Live Session: pad 0 -> note 36, pad 11 -> note 39",
          g_pushed[5] == SK_SKS_LIVE_NOTE && g_pushed[6] == kPad0 &&
              (b.SendPad(11, 100, midi, refuse), g_pushed[6] == kPad0 + 3));
    b.SendPad(15, 0, midi, refuse);
    check("SendPad Live Session: pad 15 release -> note 43 vel 0",
          g_pushed[5] == SK_SKS_LIVE_NOTE && g_pushed[6] == kPad0 + 7 && g_pushed[7] == 0);

    /* Live Mixer: 0-3 mute, 4-7 solo, 8-11 arm, 12-15 sel */
    b.ToggleFace(midi, refuse);
    b.SendPad(0, 127, midi, refuse);
    const bool m0 = g_pushed[6] == kMute0;
    b.SendPad(4, 127, midi, refuse);
    const bool s1 = g_pushed[6] == kSolo0;
    b.SendPad(8, 127, midi, refuse);
    const bool a2 = g_pushed[6] == kArm0;
    b.SendPad(15, 127, midi, refuse);
    check("SendPad Live Mixer: p0 mute 48, p4 solo 52, p8 arm 56, p15 sel 63",
          m0 && s1 && a2 && g_pushed[6] == kSel0 + 3);
    b.ToggleFace(midi, refuse);                /* back to Session */

    /* MCU: 0-3 sel, 4-7 mute, 8-11 solo, 12-15 rec on the current 4-strip window */
    enter_mode(b, Mode::Hui);
    b.BankRight(midi, refuse);
    const int base = (b.Bank() * 4) & 7;
    b.SendPad(0, 127, midi, refuse);
    const bool ms0 = g_pushed[5] == SK_SKS_HUI_NOTE && g_pushed[6] == kHuiSel0 + base;
    b.SendPad(4, 127, midi, refuse);
    const bool mm1 = g_pushed[6] == kHuiMute0 + base;
    b.SendPad(8, 127, midi, refuse);
    const bool mo2 = g_pushed[6] == kHuiSolo0 + base;
    b.SendPad(15, 127, midi, refuse);
    check("SendPad MCU: p0 sel base, p4 mute base, p8 solo base, p15 rec base+3",
          ms0 && mm1 && mo2 && g_pushed[6] == kHuiRec0 + base + 3);
    b.BankLeft(midi, refuse);
  }

  /* SyncMode: adopts the keyboard's own remote mode (host smk_remote) */
  {
    sksurface::SurfaceBridge b2;
    b2.SetKeyboardConnected(true);
    check("SyncMode(0): synth, status says synth", (b2.SyncMode(0), b2.GetMode() == Mode::Off &&
          std::strstr(b2.StatusLine(), "synth") != nullptr));
    check("SyncMode(1): Live, status names Live", (b2.SyncMode(1), b2.GetMode() == Mode::Live &&
          std::strstr(b2.StatusLine(), "Live") != nullptr));
    check("SyncMode(2): MCU", (b2.SyncMode(2), b2.GetMode() == Mode::Hui));
    /* pads follow the synced mode: Live Session -> clip notes */
    std::vector<uint8_t> w2;
    b2.SetWire([&](const uint8_t* d, uint32_t n) { w2.assign(d, d + n); });
    b2.SyncMode(1);
    b2.SendPad(2, 100, midi, refuse);
    check("SyncMode makes the pads live: pad 2 -> Live note 38",
          w2.size() == 9 && w2[5] == SK_SKS_LIVE_NOTE && w2[6] == kPad0 + 2);
    b2.SyncMode(2);
    b2.SendPad(0, 100, midi, refuse);
    check("SyncMode makes the pads MCU: pad 0 -> MCU sel note",
          w2[5] == SK_SKS_HUI_NOTE && w2[6] == kHuiSel0);
  }

  /* PulseHold: drives the > extra bit for the hold length, then flips the mode */
  const uint32_t before = g_extra_seen;
  b.PulseHold(Mode::Live);
  b.Tick();
  check("PulseHold(Live): drives SK_X_RIGHT on the first tick",
        g_extra == (1u << SK_X_RIGHT) && g_extra_seen == before + 1);
  for (int i = 0; i < 230; ++i)
    b.Tick();
  check("PulseHold: after the hold the mask drops and mode becomes Live",
        g_extra == 0 && b.GetMode() == Mode::Live);
  b.PulseHold(Mode::Live);
  for (int i = 0; i < 230; ++i)
    b.Tick();
  check("PulseHold(Live) again toggles back to Off", b.GetMode() == Mode::Off);

  /* MIDI router: per-cable rings, Link never carries notes */
  check("router: Link rejects a note", !midi.Enqueue(skmidi::Cable::Link, 0x90, 60, 100));
  check("router: Live accepts a note", midi.Enqueue(skmidi::Cable::Live, 0x90, 60, 100));
  check("router: Link accepts a CC", midi.Enqueue(skmidi::Cable::Link, 0xB0, 7, 100));
  check("router: Performance queue is separate from Live",
        midi.Enqueue(skmidi::Cable::Performance, 0x80, 60, 0));
  uint8_t st = 0, d1 = 0, d2 = 0, cab = 0;
  check("router: Live pop returns the note on the Live cable",
        midi.Queue(skmidi::Cable::Live).Pop(st, d1, d2, cab) && st == 0x90 && d1 == 60 && d2 == 100 &&
            cab == static_cast<uint8_t>(skmidi::Cable::Live));
  check("router: Performance pop is the note-off", midi.Queue(skmidi::Cable::Performance).Pop(st, d1, d2, cab) &&
                                                      st == 0x80 && d1 == 60 && d2 == 0);
  check("router: Link pop is the CC", midi.Queue(skmidi::Cable::Link).Pop(st, d1, d2, cab) && st == 0xB0 && d1 == 7);
  check("router: empty queues return false", !midi.Queue(skmidi::Cable::Hui).Pop(st, d1, d2, cab));

  /* cable names */
  check("cable names", std::strcmp(skmidi::CableName(skmidi::Cable::Performance), "Performance") == 0 &&
                           std::strcmp(skmidi::CableName(skmidi::Cable::Live), "Live") == 0 &&
                           std::strcmp(skmidi::CableName(skmidi::Cable::Hui), "MCU") == 0 &&
                           std::strcmp(skmidi::CableName(skmidi::Cable::Link), "Link") == 0);
  check("AcceptsNotes: Link false, others true", !skmidi::AcceptsNotes(skmidi::Cable::Link) &&
                                                     skmidi::AcceptsNotes(skmidi::Cable::Performance) &&
                                                     skmidi::AcceptsNotes(skmidi::Cable::Live) &&
                                                     skmidi::AcceptsNotes(skmidi::Cable::Hui));

  /* ClearAll empties every cable */
  midi.Enqueue(skmidi::Cable::Live, 0xB0, 21, 64);
  midi.ClearAll();
  check("ClearAll: queues empty", !midi.Queue(skmidi::Cable::Live).Pop(st, d1, d2, cab));

  std::printf("%s\n", g_fails ? "SURFACE CARD TEST FAILED" : "surface card test passed");
  return g_fails ? 1 : 0;
}
