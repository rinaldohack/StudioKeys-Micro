/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

/* The Osirus-style Virus B/C desk's logic, apart from its drawing (VirusDesk.h): the 256-byte
 * patch state, tab/sub-section navigation, byte lookup in the generated Osirus parameter table,
 * value formatting (value lists + bipolar displays), Easy Edit order, and ED_VA 7-bit packing.
 * Pure C++ with no iPlug2, so the host suite can test it (tests/virus_desk_test.cpp). */

#include "VirusParams.gen.h"
#include "init_patch.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>

namespace skvirus {

/** Editor link protocol commands for the 256-byte patch (firmware/src/editor_va.c). */
static constexpr uint8_t kEdVaGet = 74;
static constexpr uint8_t kEdVaPut = 75;

/** Pack a 256-byte patch into 512 7-bit SysEx payload bytes (low 7 bits, then bit 7). */
inline void PackVaPatch512(const uint8_t patch[256], uint8_t out[512])
{
  for (int i = 0; i < 256; ++i)
  {
    out[2 * i] = (uint8_t) (patch[i] & 0x7Fu);
    out[2 * i + 1] = (uint8_t) ((patch[i] >> 7) & 0x01u);
  }
}

/** Unpack 512 7-bit SysEx payload bytes back into a 256-byte patch (per-field 7-bit mask). */
inline void UnpackVaPatch512(const uint8_t in[512], uint8_t patch[256])
{
  for (int i = 0; i < 256; ++i)
    patch[i] = (uint8_t) ((in[2 * i] & 0x7Fu) | ((uint32_t) (in[2 * i + 1] & 0x7Fu) << 7));
}

/** The patch and what to do when it moves. Owned by the editor (it survives desk rebuilds). */
struct DeskState
{
  std::array<uint8_t, 256> patch {};
  bool loaded = false;
  int page = 0; /* 0 = EASY, 1..kTIPageCount = kTIPages[page - 1] */
  std::array<int, kTITabCount> lastSub {}; /* remembered page per top-level Osirus tab */
  std::function<void()> onEdit;            /* a byte changed: push it (engine, editor link) */
  std::function<void(int)> onPage;         /* the page changed: owner rebuilds (never in mouse handler) */
};

/** Total number of navigable pages (0 = EASY, 1..kTIPageCount = sub-sections across tabs 1..4). */
inline constexpr int PageCount() { return 1 + kTIPageCount; }

/** The Osirus top-level tab index (0..kTITabCount-1) that owns `page`. */
inline int TabForPage(int page)
{
  if (page <= 0 || page > kTIPageCount) return 0;
  const int t = (int) kTIPages[page - 1].tab;
  return (t >= 0 && t < kTITabCount) ? t : 0;
}

/** The first page index belonging to Osirus tab `tab` (0 for EASY). */
inline int FirstPageOfTab(int tab)
{
  if (tab <= 0 || tab >= kTITabCount) return 0;
  const TITab& tb = kTITabs[tab];
  if (tb.pages0 < 0 || tb.npages <= 0) return 0;
  return 1 + tb.pages0;
}

/** Whether `page` belongs to Osirus tab `tab`. */
inline bool PageInTab(int page, int tab)
{
  if (tab <= 0 || tab >= kTITabCount) return page == 0;
  const TITab& tb = kTITabs[tab];
  if (tb.pages0 < 0 || tb.npages <= 0) return false;
  const int lo = 1 + tb.pages0;
  return page >= lo && page < lo + tb.npages;
}

/** Switch to Osirus tab `tab`, remembering the current sub-section and restoring the last visited
 *  sub-section in `tab` if valid. Returns the resulting page index. */
inline int SelectTab(DeskState& st, int tab)
{
  if (tab < 0 || tab >= kTITabCount) tab = 0;
  const int curTab = TabForPage(st.page);
  if (curTab >= 0 && curTab < kTITabCount) st.lastSub[(size_t) curTab] = st.page;
  int target = st.lastSub[(size_t) tab];
  if (!PageInTab(target, tab)) target = FirstPageOfTab(tab);
  st.page = target;
  st.lastSub[(size_t) tab] = target;
  return target;
}

/** Switch directly to sub-section `page` and remember it on its owning tab. */
inline int SelectPage(DeskState& st, int page)
{
  if (page < 0 || page >= PageCount()) page = 0;
  st.page = page;
  st.lastSub[(size_t) TabForPage(page)] = page;
  return page;
}

/** The InfeKt-aligned Osirus entry of a byte, or null when omitted / non-parameter. */
inline const TIParam* FindTIParam(int byte)
{
  for (int i = 0; i < kTIParamCount; ++i)
    if (kTIParams[i].byte == byte) return &kTIParams[i];
  return nullptr;
}

/** Page 0: Easy Edit (fills all 16 slots of the 2x8 grid, matching eng_infekt.c va_map):
 *  WAVE, DETUNE, MIX, NOISE, CUTOFF, RESO, SAT, KEYTRK, AMP ADSR, FILTER ADSR. */
inline const int* EasyBytes(int* n)
{
  static const int kEasy[] = {
    17, 26, 33, 37,
    40, 42, 49, 46,
    59, 60, 61, 63,
    54, 55, 56, 58,
  };
  *n = (int) (sizeof kEasy / sizeof kEasy[0]);
  return kEasy;
}

/** Integer display offset for tests and simple numeric callers: centred ranges read 0 at midpoint
 *  (v - def), others show the raw byte. Use FormatDisplayValue() for full Osirus labels. */
inline int DisplayValue(const TIParam& p, int v)
{
  return (p.def > p.min && p.def < p.max) ? v - p.def : v;
}

/** Format a Virus B/C parameter value using Osirus ValueFormat / kValueLists metadata so knobs
 *  display real synth labels (`LowPass`, `Saw`, `Up&Down`, `Center`, `-12`, `120 BPM`, etc.). */
inline const char* FormatDisplayValue(const TIParam& p, int v, char* out, size_t cap)
{
  if (!out || cap == 0) return "";
  switch (p.format)
  {
    case ValueFormat::Unsigned:
      std::snprintf(out, cap, "%d", v);
      return out;
    case ValueFormat::UnsignedOne:
      std::snprintf(out, cap, "%d", v + 1);
      return out;
    case ValueFormat::Signed:
    {
      const int s = v - 64;
      std::snprintf(out, cap, s > 0 ? "+%d" : "%d", s);
      return out;
    }
    case ValueFormat::Pan:
    {
      if (v == 0) std::snprintf(out, cap, "Left");
      else if (v == 64) std::snprintf(out, cap, "Center");
      else if (v == 127) std::snprintf(out, cap, "Right");
      else
      {
        const int s = v - 64;
        std::snprintf(out, cap, s > 0 ? "+%d" : "%d", s);
      }
      return out;
    }
    case ValueFormat::OscShape:
    {
      if (v == 0) std::snprintf(out, cap, "Wave");
      else if (v == 64) std::snprintf(out, cap, "Saw");
      else if (v == 127) std::snprintf(out, cap, "Pulse");
      else
      {
        const int s = v - 64;
        std::snprintf(out, cap, s > 0 ? "+%d" : "%d", s);
      }
      return out;
    }
    case ValueFormat::EnvSustainTime:
    {
      if (v == 0) std::snprintf(out, cap, "Infinite");
      else if (v == 64) std::snprintf(out, cap, "Fall");
      else if (v == 127) std::snprintf(out, cap, "Rise");
      else
      {
        const int s = v - 64;
        std::snprintf(out, cap, s > 0 ? "+%d" : "%d", s);
      }
      return out;
    }
    case ValueFormat::OscWave:
    {
      if (v == 0) std::snprintf(out, cap, "Sine");
      else if (v == 1) std::snprintf(out, cap, "Triangle");
      else std::snprintf(out, cap, "Wave %d", v + 1);
      return out;
    }
    case ValueFormat::Bpm:
      std::snprintf(out, cap, "%d BPM", 63 + v);
      return out;
    case ValueFormat::ArpSwing:
      std::snprintf(out, cap, "%d%%", 50 + (v * 25 + 63) / 127);
      return out;
    case ValueFormat::NoteName:
    {
      static const char* const kNotes[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
      };
      const int nv = v < 0 ? 0 : (v > 127 ? 127 : v);
      std::snprintf(out, cap, "%s%d", kNotes[nv % 12], (nv / 12) - 2);
      return out;
    }
    case ValueFormat::List:
    {
      const char* item = ValueListItem(p.valueList, v);
      if (item && item[0])
        std::snprintf(out, cap, "%s", item);
      else if (item)
        std::snprintf(out, cap, "Off");
      else
        std::snprintf(out, cap, "%d", v);
      return out;
    }
  }
  std::snprintf(out, cap, "%d", v);
  return out;
}

/** Read the 10-character Virus patch name from B112..B121 (bytes 240..249). */
inline const char* PatchName(const DeskState& st, char out[11])
{
  if (!out) return "";
  for (int i = 0; i < 10; ++i)
  {
    const uint8_t ch = st.patch[(size_t) (128 + 112 + i)];
    out[i] = (ch >= 32 && ch <= 126) ? (char) ch : ' ';
  }
  out[10] = '\0';
  int end = 9;
  while (end >= 0 && out[end] == ' ') out[end--] = '\0';
  return out;
}

/** Concise label for sub-section pills so all 9 pills in OSC / FILTER fit cleanly at 800 px. */
inline const char* ShortPillLabel(const char* title)
{
  if (!title) return "";
  if (std::strcmp(title, "Sub / Noise / Ring") == 0) return "Sub/Noise";
  if (std::strcmp(title, "Filter Common") == 0) return "Flt Common";
  if (std::strcmp(title, "Filter Env") == 0) return "Flt Env";
  if (std::strcmp(title, "Amp Env") == 0) return "Amp Env";
  if (std::strcmp(title, "Mod Matrix 1-3") == 0) return "Matrix 1-3";
  if (std::strcmp(title, "Mod Matrix 4-6") == 0) return "Matrix 4-6";
  if (std::strcmp(title, "Distortion / Sat") == 0) return "Dist/Sat";
  if (std::strcmp(title, "EQ / Boost") == 0) return "EQ/Boost";
  if (std::strcmp(title, "Delay / Reverb") == 0) return "Dly/Rev";
  if (std::strcmp(title, "Arpeggiator") == 0) return "Arp";
  if (std::strcmp(title, "Voice / Pitch") == 0) return "Voice/Pitch";
  if (std::strcmp(title, "Amp / Output") == 0) return "Output";
  return title;
}

/** Concise parameter label for compact knob cells while preserving TIParam::name verbatim. */
inline const char* ShortParamLabel(const TIParam& p)
{
  switch (p.byte)
  {
    case 5:   return "Porta Time";
    case 18:  return "Osc1 PW";
    case 19:  return "Osc1 Wave";
    case 20:  return "Osc1 Semi";
    case 21:  return "Osc1 Keytrk";
    case 23:  return "Osc2 PW";
    case 24:  return "Osc2 Wave";
    case 25:  return "Osc2 Semi";
    case 26:  return "Osc2 Detune";
    case 27:  return "Osc2 FM Amt";
    case 29:  return "Osc2 FltEnv";
    case 30:  return "FM FltEnv";
    case 31:  return "Osc2 Keytrk";
    case 34:  return "Sub Osc Vol";
    case 35:  return "Sub Shape";
    case 36:  return "Osc MainVol";
    case 37:  return "Noise Vol";
    case 38:  return "Ringmod Vol";
    case 42:  return "Flt1 Reso";
    case 43:  return "Flt2 Reso";
    case 44:  return "Flt1 EnvAmt";
    case 45:  return "Flt2 EnvAmt";
    case 46:  return "Flt1 Keytrk";
    case 47:  return "Flt2 Keytrk";
    case 48:  return "Flt Balance";
    case 49:  return "Sat Curve";
    case 51:  return "Flt1 Mode";
    case 52:  return "Flt2 Mode";
    case 53:  return "Flt Routing";
    case 54:  return "Flt Attack";
    case 55:  return "Flt Decay";
    case 56:  return "Flt Sustain";
    case 57:  return "Flt SusTime";
    case 58:  return "Flt Release";
    case 59:  return "Amp Attack";
    case 60:  return "Amp Decay";
    case 61:  return "Amp Sustain";
    case 62:  return "Amp SusTime";
    case 63:  return "Amp Release";
    case 69:  return "Lfo1 EnvMd";
    case 72:  return "Lfo1 Keyflw";
    case 73:  return "Lfo1 Keytrg";
    case 74:  return "Lfo1 > Osc1";
    case 75:  return "Lfo1 > Osc2";
    case 76:  return "Lfo1 > PW";
    case 77:  return "Lfo1 > Reso";
    case 78:  return "Lfo1 > Gain";
    case 81:  return "Lfo2 EnvMd";
    case 84:  return "Lfo2 Keyflw";
    case 85:  return "Lfo2 Keytrg";
    case 86:  return "Lfo2 > Shp";
    case 87:  return "Lfo2 > FM";
    case 88:  return "Lfo2 > Cut1";
    case 89:  return "Lfo2 > Cut2";
    case 90:  return "Lfo2 > Pan";
    case 99:  return "Uni Spread";
    case 100: return "Uni Phase";
    case 109: return "Chorus Fdbk";
    case 110: return "Chorus LFO";
    case 112: return "Dly/Rev Md";
    case 113: return "FX Send";
    case 115: return "Delay Fdbk";
    case 116: return "Rate/Decay";
    case 118: return "Delay LFO";
    case 130: return "Arp Pattern";
    case 131: return "Arp Octaves";
    case 132: return "Arp Hold";
    case 133: return "Arp Length";
    case 138: return "Lfo3 Keyflw";
    case 139: return "Lfo3 Dest";
    case 140: return "Lfo3 > Osc";
    case 141: return "Lfo3 FadeIn";
    case 144: return "Tempo";
    case 153: return "Smooth Mode";
    case 154: return "Bend Up";
    case 155: return "Bend Down";
    case 158: return "Flt1 EnvPol";
    case 159: return "Flt2 EnvPol";
    case 160: return "Flt2 Link";
    case 161: return "Flt KeyBase";
    case 163: return "Init Phase";
    case 164: return "Punch Int";
    case 171: return "Osc3 Semi";
    case 173: return "LowEQ Freq";
    case 174: return "HiEQ Freq";
    case 175: return "Osc1 ShpVel";
    case 176: return "Osc2 ShpVel";
    case 177: return "PW Velocity";
    case 178: return "FM Amt Vel";
    case 182: return "Flt1 EnvVel";
    case 183: return "Flt2 EnvVel";
    case 184: return "Reso1 Vel";
    case 185: return "Reso2 Vel";
    case 186: return "Sec Out Bal";
    case 189: return "Pan Vel";
    case 192: return "Asgn1 Src";
    case 193: return "Asgn1 Dest";
    case 194: return "Asgn1 Amt";
    case 195: return "Asgn2 Src";
    case 196: return "Asgn2 Dst1";
    case 197: return "Asgn2 Amt1";
    case 198: return "Asgn2 Dst2";
    case 199: return "Asgn2 Amt2";
    case 200: return "Asgn3 Src";
    case 201: return "Asgn3 Dst1";
    case 202: return "Asgn3 Amt1";
    case 203: return "Asgn3 Dst2";
    case 204: return "Asgn3 Amt2";
    case 205: return "Asgn3 Dst3";
    case 206: return "Asgn3 Amt3";
    case 207: return "LFO1 Dst";
    case 208: return "LFO1 Amt";
    case 209: return "LFO2 Dst";
    case 210: return "LFO2 Amt";
    case 216: return "Phaser Freq";
    case 217: return "Phaser Fdbk";
    case 218: return "Phaser Sprd";
    case 220: return "MidEQ Gain";
    case 221: return "MidEQ Freq";
    case 222: return "MidEQ Q";
    case 223: return "LowEQ Gain";
    case 224: return "HiEQ Gain";
    case 225: return "Bass Int";
    case 227: return "In Ringmod";
    case 228: return "Dist Curve";
    case 229: return "Dist Int";
    case 231: return "Asgn4 Src";
    case 232: return "Asgn4 Dest";
    case 233: return "Asgn4 Amt";
    case 234: return "Asgn5 Src";
    case 235: return "Asgn5 Dest";
    case 236: return "Asgn5 Amt";
    case 237: return "Asgn6 Src";
    case 238: return "Asgn6 Dest";
    case 239: return "Asgn6 Amt";
    default:  return p.name;
  }
}

/** The patch a reset starts from: the engine's INIT (init_patch.h). */
inline const uint8_t* InitPatch() { return INIT_PATCH; }

/** Replace all 256 patch bytes (preserves non-knob metadata like B112..B121). */
inline void ApplyPatch(DeskState& st, const uint8_t patch[256])
{
  if (!patch) return;
  std::memcpy(st.patch.data(), patch, 256);
  st.loaded = true;
}

/** Set one byte clamped to its TIParam range (or 0..127 if unmapped) and fire onEdit if moved. */
inline bool SetByte(DeskState& st, int byte, int value)
{
  if (byte < 0 || byte > 255) return false;
  const TIParam* p = FindTIParam(byte);
  const int mn = p ? (int) p->min : 0;
  const int mx = p ? (int) p->max : 127;
  const int v = value < mn ? mn : value > mx ? mx : value;
  if ((int) st.patch[(size_t) byte] == v) return false;
  st.patch[(size_t) byte] = (uint8_t) v;
  st.loaded = true;
  if (st.onEdit) st.onEdit();
  return true;
}

/** Reset one byte to INIT's and report whether it moved (the desk's knob reset). */
inline bool ResetByte(DeskState& st, int byte)
{
  if (byte < 0 || byte > 255 || st.patch[(size_t) byte] == INIT_PATCH[byte]) return false;
  st.patch[(size_t) byte] = INIT_PATCH[byte];
  st.loaded = true;
  if (st.onEdit) st.onEdit();
  return true;
}

/** The bytes a desk page shows, in order (at most 16): Easy Edit on page 0, else the sub-section's
 *  runs, one byte per step. A page past the end is clamped to 0 first. Returns the count. */
inline int PageBytes(DeskState& st, int* bytes, int cap)
{
  if (st.page < 0 || st.page >= PageCount()) st.page = 0;
  int nb = 0;
  if (st.page == 0)
  {
    int nEasy = 0;
    const int* easy = EasyBytes(&nEasy);
    for (int i = 0; i < nEasy && nb < cap; ++i) bytes[nb++] = easy[i];
    return nb;
  }
  const TIPage& pg = kTIPages[st.page - 1];
  for (int r = 0; r < pg.nruns && nb < cap; ++r)
  {
    const int16_t* run = kTIPageRuns[pg.runs0 + r];
    for (int b = run[0]; b <= run[1] && nb < cap; ++b) bytes[nb++] = b;
  }
  return nb;
}

} // namespace skvirus
