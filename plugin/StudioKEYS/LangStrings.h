/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

#include "sk_host.h"
#include <cstring>

/** CFW MENU > LANG (EN / ID). Labels only — param names (CUTOFF, ATK, …) stay English.
 * Tone: informal daily Indonesian, short. Mirrors firmware menu_items.c lang_str(). */
namespace sklang {

inline bool IsId() { return sk_host_lang() != 0; }

inline const char* T(const char* en)
{
  static const char* const kMap[][2] = {
    /* CFW menu_items.c MAP (keys here must match it: tests/menu_sync_test.py checks the shared ones) */
    {"COLOR", "WARNA"},
    {"LANG", "BAHASA"},
    {"DISPLAY", "LAYAR"},
    {"CONTROL", "KONTROL"},
    {"AUDIO", "SUARA"},
    {"SYSTEM", "SISTEM"},
    {"TEST MODE", "MODE TESTING"},
    {"RESTART TO EXIT", "RESTART BUAT KELUAR"},
    {"START TEST MODE?", "MULAI MODE TESTING?"},
    {"ENTER UBOOT MODE?", "MASUK MODE UBOOT?"},
    {"POWER CYCLE TO EXIT", "RESTART BUAT KELUAR"},
    {"ABOUT", "TENTANG"},
    {"ABOUT / CREDITS", "TENTANG / KREDIT"},
    {"CALIBRATION", "KALIBRASI"},
    {"HARDWARE + KNOBS", "HARDWARE + KNOB"},
    {"CALIBRATE PITCH BEND", "KALIBRASI PITCH BEND"},
    {"CALIBRATE MOD WHEEL", "KALIBRASI MOD WHEEL"},
    {"STYLE", "STYLE"},
    {"LARGE", "BESAR"},
    {"ANIM", "ANIMASI"},
    {"LEDS", "LED"},
    {"HOLD", "TAHAN"},
    {"KNOB ACCEL", "KNOB ACCEL"},
    {"FX LATCH", "FX LATCH"},
    {"BPM SYNC", "BPM SYNC"},
    {"FADER MODE", "FADER MODE"},
    {"METRO", "METRO"},
    {"COUNT-IN", "COUNT-IN"},
    {"USB LEVEL", "USB LEVEL"},
    {"USB SERIAL", "USB SERIAL"},
    {"SETTINGS", "PENGATURAN"},
    {"MASTER EQ", "MASTER EQ"}, /* musician term — keep */
    {"DEBUG PORT", "DEBUG PORT"},
    {"AUDIO OUT ON REMOTE MODE", "AUDIO OUT PAS REMOTE"},
    {"MIDI CH", "CH MIDI"},
    {"CLOCK", "CLOCK"},
    {"TUNE", "TUNE"},
    /* Plugin chrome (informal) */
    {"Locked", "Terkunci"},
    {"Unlocked", "Bebas"},
    {"Sync?", "Sinkron?"},
    {"Limited", "Terbatas"},
    {"Unleashed", "Lepas"},
    {"Polyphony won’t match the keyboard", "Polifoni keyboard nggak bakal nyusul"},
    {"Polyphony won't match the keyboard", "Polifoni keyboard nggak bakal nyusul"},
    {"Keyboard not connected — Live/MCU leave on the keyboard's ports.",
     "Keyboard belum nyambung — Live/MCU lewat port keyboard."},
    {"Refuse: another instance already owns a keyboard lock.",
     "Ditolak: instance lain udah pegang lock keyboard."},
    {"Unplugged. Plugin is the whole instrument.",
     "Dicabut. Plugin jalan sendiri."},
    {"VST-only — will not fit the keyboard", "VST-only — nggak muat di keyboard"},
    {"SETTINGS — COLOR paints panel+screen; other rows live in the firmware MENU",
     "PENGATURAN — WARNA ganti warna panel+layar; sisanya di MENU firmware"},
    {"SETTINGS · SYSTEM & HARDWARE CONFIGURATION",
     "PENGATURAN · SISTEM & HARDWARE"},
    {"SETTINGS — COLOR paints panel+screen; LANG matches CFW MENU > LANG",
     "PENGATURAN — WARNA ganti warna panel+layar; BAHASA ikut MENU > LANG di CFW"},
    {"SAMPLE — live waveform / start / end / audition",
     "SAMPLE — waveform live / start / end / audition"},
    /* Kept verbatim so tests/menu_sync_test.py's regex over menu_items.c (which matches
     * STYLE_N / MENU_FLAGS pairs too) passes; sklang::T() is never called on these value names. */
    {"EN", "ID"},                  /* MENU_FLAGS MI_LANG */
    {"FLAT", "LINE"},              /* STYLE_N */
    {"MASTER", "FIXED"},           /* MENU_FLAGS MI_USB */
    {"ON", "OFF"}, {"OFF", "ON"},  /* MENU_FLAGS toggles */
    {"TOP", "ATAS"}, {"CENTRE", "TENGAH"}, {"BOTTOM", "BAWAH"},   /* CALIBRATE PITCH BEND's steps */
    {"Surface: synth", "Surface: synth"},
    {"Surface: keyboard offline", "Surface: keyboard offline"},
    {"Import bay", "Import bay"},
    {"Librarian · Hardware-ready / VST-only · per-patch glide/glmode/mono",
     "Librarian · Siap hardware / VST-only · glide/glmode/mono per patch"},
    {"MENU", "MENU"},
    {"VST POLYPHONY", "POLIFONI VST"},
    {"MASTER VOLUME", "MASTER VOLUME"},
    {"Use external MIDI clock", "Pakai MIDI clock eksternal"},
    {"UBOOT REJECTED", "UBOOT DITOLAK"},
    {"DEVICE DISCONNECTED", "DEVICE TERPUTUS"},
    {"WHEEL CALIBRATION", "KALIBRASI WHEEL"},
    {"Close", "Tutup"},
  };
  if (!IsId() || !en || !en[0])
    return en;
  for (const auto& row : kMap)
  {
    if (std::strcmp(row[0], en) == 0)
      return row[1];
  }
  return en;
}

} // namespace sklang
