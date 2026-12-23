/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

/* The Virus desk's page logic, apart from its drawing (VirusDesk.h): the patch state, the byte
 * lookup in the generated TI model, the Easy Edit's byte order and the bytes a page gathers. Pure
 * C++ with no iPlug2, so the host suite can test it (tests/virus_desk_test.cpp). */

#include "VirusParams.gen.h"
#include "init_patch.h"

#include <array>
#include <cstdint>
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
  int page = 0;
  std::function<void()> onEdit;      /* a byte changed: push it (engine, editor link) */
  std::function<void(int)> onPage;   /* the page changed: the owner rebuilds (never from a handler) */
};

/** The InfeKt-aligned OsTIrus entry of a byte, or null when omitted / non-parameter. */
inline const TIParam* FindTIParam(int byte)
{
  for (int i = 0; i < kTIParamCount; ++i)
    if (kTIParams[i].byte == byte) return &kTIParams[i];
  return nullptr;
}

/** Page 0: Easy Edit (fills all 16 slots of the 4x4 grid, matching eng_infekt.c va_map):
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

/** The number a knob shows: a parameter centred in its range (default strictly inside) as its
 *  offset from the default, so the middle reads 0 rather than the raw byte (e.g. 64). */
inline int DisplayValue(const TIParam& p, int v)
{
  return (p.def > p.min && p.def < p.max) ? v - p.def : v;
}

/** The patch a reset starts from: the engine's INIT (init_patch.h), not the TI model's defaults -
 *  the two disagree on 46 bytes, and INIT is what the engine is actually loaded with. */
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

/** The bytes a desk page shows, in order (at most 16): the Easy Edit's on page 0, else the page's
 * runs, one byte per step. A page past the end is clamped to 0 first. Returns the count. */
inline int PageBytes(DeskState& st, int* bytes, int cap)
{
  const int pageCount = 1 + kTIPageCount;
  if (st.page < 0 || st.page >= pageCount) st.page = 0;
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
