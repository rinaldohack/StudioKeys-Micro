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
#include <functional>

namespace skvirus {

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

/** The number a knob shows: a parameter centred in its range (default strictly inside) as its
 *  offset from the default, so the middle reads 0 rather than the raw byte (e.g. 64). */
inline int DisplayValue(const TIParam& p, int v)
{
  return (p.def > p.min && p.def < p.max) ? v - p.def : v;
}

/** The patch a reset starts from: the engine's INIT (init_patch.h), not the TI model's defaults -
 *  the two disagree on 46 bytes, and INIT is what the engine is actually loaded with. */
inline const uint8_t* InitPatch() { return INIT_PATCH; }

/** Reset one byte to INIT's and report whether it moved (the desk's knob reset). */
inline bool ResetByte(DeskState& st, int byte)
{
  if (byte < 0 || byte > 255 || st.patch[(size_t) byte] == INIT_PATCH[byte]) return false;
  st.patch[(size_t) byte] = INIT_PATCH[byte];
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
