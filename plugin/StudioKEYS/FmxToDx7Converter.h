/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

/* FM-X (8-operator Montage M) -> FM (6-operator DX7) analyzer & converter.
 *
 * Pure header-only C++17, zero external dependencies.
 *   - Scores all 8 FM-X operators to recommend the best 2 operators to drop
 *     (disabled / level-0 ops first, then dead modulators, lowest-impact mods,
 *     and redundant carriers) while honoring any user-selected 2-bit dropMask.
 *   - Matches the kept 6-op FM-X subgraph against all 32 classic DX7 algorithms
 *     (exact FM6_ALG bus routing + exact 6! = 720 bijection search) returning
 *     the top 4 DX7 algorithm candidates with fidelity percentages.
 *   - Emits actionable Suggestions (Info / Warning / Lossy) for every FM-X-only
 *     feature (dropped ops, spectral forms All1..Res2 + skirt/res, part filter,
 *     AEG Hold, per-op PEG, FM Depth/Harmonics/Texture/EG, extended LFO, scaling).
 *   - Converts fmx_patch_t into a valid, sanitized 155-byte DX7 VCED voice AND
 *     128-byte DX7 VBLK packed voice ready for ImportBay / DX7 .syx export.
 */

#include "../../firmware/src/fmx_types.h"
#include "../../firmware/src/fmx_alg_table.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <string>
#include <vector>

namespace skfmx2dx7 {

struct ConvertOptions
{
  uint8_t dropMask = 0;            /* bitmask of 2 ops (0..7) to drop; 0 or !=2 bits => auto */
  int dx7Alg = -1;                 /* 0..31 DX7 algorithm override; -1 => auto best match */
  bool compensateSpectral = true;  /* boost mod/feedback when flattening non-sine spectral forms */
  bool compensateFilter = true;    /* tame modulator levels when active part filter != Thru */
  bool foldOpPegToGlobal = true;   /* fold strongest active per-op PEG into DX7 global Pitch EG */
  bool foldHoldToDecay = true;     /* fold AEG Hold time into slower DX7 R2 rate */
};

struct Suggestion
{
  enum class Severity { Info, Warning, Lossy };
  Severity severity = Severity::Info;
  std::string category;
  std::string message;
  int opIndex = -1;                /* 0..7 for operator-specific, -1 for global */
};

struct AlgCandidate
{
  int dx7Alg = 0;                  /* 0..31 (UI displays dx7Alg + 1 = 1..32) */
  int scorePct = 0;                /* 0..100 topology match score */
  uint8_t carriers = 0;            /* 6-bit mask (bit 0 = OP6 .. bit 5 = OP1) */
  int fbOp = 0;                    /* 0..5 (0 = OP6 .. 5 = OP1) */
  std::string note;
};

struct Analysis
{
  uint8_t suggestedDropMask = 0;   /* always has exactly 2 bits set in 0..7 */
  std::string opDropReason[8];     /* short role/drop rationale for OP1..OP8 */
  int suggestedDx7Alg = 0;         /* 0..31 */
  std::vector<AlgCandidate> topAlgs; /* top 4 DX7 candidates sorted descending by scorePct */
  int mappedOpForDx7[6] {};        /* mappedOpForDx7[dx7Op] = FM-X op (0..7), dx7Op 0=OP6..5=OP1 */
  std::vector<Suggestion> suggestions;
  int fidelityScorePct = 100;      /* 0..100 overall estimated fidelity */
};

namespace detail {

enum { kOb1 = 1, kOb2 = 2, kOadd = 4, kIb1 = 16, kIb2 = 32, kFbin = 64, kFbout = 128 };

/* Exact classic DX7 32-algorithm bus table (matches firmware/src/fm6_core.c FM6_ALG[32][6]). */
static constexpr uint8_t kDx7Alg[32][6] = {
  {0xc1, 0x11, 0x11, 0x14, 0x01, 0x14}, {0x01, 0x11, 0x11, 0x14, 0xc1, 0x14},
  {0xc1, 0x11, 0x14, 0x01, 0x11, 0x14}, {0xc1, 0x11, 0x94, 0x01, 0x11, 0x14},
  {0xc1, 0x14, 0x01, 0x14, 0x01, 0x14}, {0xc1, 0x94, 0x01, 0x14, 0x01, 0x14},
  {0xc1, 0x11, 0x05, 0x14, 0x01, 0x14}, {0x01, 0x11, 0xc5, 0x14, 0x01, 0x14},
  {0x01, 0x11, 0x05, 0x14, 0xc1, 0x14}, {0x01, 0x05, 0x14, 0xc1, 0x11, 0x14},
  {0xc1, 0x05, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x05, 0x14, 0xc1, 0x14},
  {0xc1, 0x05, 0x05, 0x14, 0x01, 0x14}, {0xc1, 0x05, 0x11, 0x14, 0x01, 0x14},
  {0x01, 0x05, 0x11, 0x14, 0xc1, 0x14}, {0xc1, 0x11, 0x02, 0x25, 0x05, 0x14},
  {0x01, 0x11, 0x02, 0x25, 0xc5, 0x14}, {0x01, 0x11, 0x11, 0xc5, 0x05, 0x14},
  {0xc1, 0x14, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x14, 0xc1, 0x14, 0x14},
  {0x01, 0x14, 0x14, 0xc1, 0x14, 0x14}, {0xc1, 0x14, 0x14, 0x14, 0x01, 0x14},
  {0xc1, 0x14, 0x14, 0x01, 0x14, 0x04}, {0xc1, 0x14, 0x14, 0x14, 0x04, 0x04},
  {0xc1, 0x14, 0x14, 0x04, 0x04, 0x04}, {0xc1, 0x05, 0x14, 0x01, 0x14, 0x04},
  {0x01, 0x05, 0x14, 0xc1, 0x14, 0x04}, {0x04, 0xc1, 0x11, 0x14, 0x01, 0x14},
  {0xc1, 0x14, 0x01, 0x14, 0x04, 0x04}, {0x04, 0xc1, 0x11, 0x14, 0x04, 0x04},
  {0xc1, 0x14, 0x04, 0x04, 0x04, 0x04}, {0xc4, 0x04, 0x04, 0x04, 0x04, 0x04}
};

struct Dx7Graph
{
  uint8_t carriers = 0;      /* 6-bit mask (bit 0 = OP6 .. bit 5 = OP1) */
  int fbOp = 0;              /* 0..5 feedback source op */
  uint8_t dstMask[6] {};     /* dstMask[s] bit d => s modulates d */
};

inline Dx7Graph BuildDx7Graph(int alg) noexcept
{
  Dx7Graph g;
  const uint8_t* row = kDx7Alg[(unsigned) alg & 31u];
  uint8_t bus1 = 0, bus2 = 0;
  for (int k = 0; k < 6; ++k)
  {
    const uint8_t f = row[k];
    if ((f & 3u) == 0u)
      g.carriers |= (uint8_t) (1u << k);
    if (f & kFbout)
      g.fbOp = k;
    if (f & kIb1)
    {
      for (int s = 0; s < 6; ++s)
        if (bus1 & (1u << s))
          g.dstMask[s] |= (uint8_t) (1u << k);
    }
    if (f & kIb2)
    {
      for (int s = 0; s < 6; ++s)
        if (bus2 & (1u << s))
          g.dstMask[s] |= (uint8_t) (1u << k);
    }
    if (f & kOb1)
      bus1 = (f & kOadd) ? (uint8_t) (bus1 | (1u << k)) : (uint8_t) (1u << k);
    if (f & kOb2)
      bus2 = (f & kOadd) ? (uint8_t) (bus2 | (1u << k)) : (uint8_t) (1u << k);
  }
  return g;
}

inline int PopCount8(uint8_t x) noexcept
{
  int c = 0;
  for (int i = 0; i < 8; ++i)
    c += (int) ((x >> i) & 1u);
  return c;
}

inline int ClampInt(int v, int lo, int hi) noexcept
{
  return v < lo ? lo : (v > hi ? hi : v);
}

inline const char* SpectralFormName(uint8_t form) noexcept
{
  switch (form)
  {
  case FMX_SPEC_SINE: return "Sine";
  case FMX_SPEC_ALL1: return "All1";
  case FMX_SPEC_ALL2: return "All2";
  case FMX_SPEC_ODD1: return "Odd1";
  case FMX_SPEC_ODD2: return "Odd2";
  case FMX_SPEC_RES1: return "Res1";
  case FMX_SPEC_RES2: return "Res2";
  default: return "Unknown";
  }
}

/* Compute which ops can reach at least one active carrier in the FM-X DAG. */
inline uint8_t ActiveCarrierReachMask(const fmx_patch_t& src, const fmx_alg_t& alg) noexcept
{
  uint8_t reach = 0;
  /* Reverse topological pass (7 down to 0, since every edge has s < d). */
  for (int s = 7; s >= 0; --s)
  {
    const bool active = src.op[s].enabled != 0u && src.op[s].level > 0u;
    if (!active)
      continue;
    if ((alg.carriers >> s) & 1u)
    {
      reach |= (uint8_t) (1u << s);
      continue;
    }
    if ((alg.dst_mask[s] & reach) != 0u)
      reach |= (uint8_t) (1u << s);
  }
  return reach;
}

struct AlgMatchResult
{
  int dx7Alg = 0;
  int scorePct = 0;
  uint8_t carriers = 0;
  int fbOp = 0;
  int mappedOpForDx7[6] {};
  int carrierMatches = 0;
  int activeCarriers = 0;
  int edgeMatches = 0;
  int edgeDiffs = 0;
  bool fbMatched = true;
  bool exactMapHint = false;
};

/* Find the globally optimal bijection between 6 kept FM-X ops and DX7 algorithm `dxAlg` (6! = 720). */
inline AlgMatchResult MatchSubgraphToDx7(const fmx_patch_t& src, const int kept[6], int dxAlg) noexcept
{
  const fmx_alg_t& fa = FMX_ALGS[src.alg < 88u ? src.alg : 0u];
  const Dx7Graph dg = BuildDx7Graph(dxAlg);

  bool srcActive[6] {};
  bool srcCar[6] {};
  bool srcEdge[6][6] {};
  int srcFbIdx = -1;
  for (int i = 0; i < 6; ++i)
  {
    const int k = kept[i];
    srcActive[i] = src.op[k].enabled != 0u && src.op[k].level > 0u;
    srcCar[i] = ((fa.carriers >> k) & 1u) != 0u;
    if ((int) fa.fb_op == k)
      srcFbIdx = i;
    for (int j = 0; j < 6; ++j)
      srcEdge[i][j] = ((fa.dst_mask[k] >> kept[j]) & 1u) != 0u;
  }

  /* Check exact inverse of FMX_DX7_MAP[dxAlg] first (guarantees 1:1 round-trip of DX7 Promote). */
  bool exactHint = false;
  int hintPerm[6] {};
  if (src.alg == FMX_DX7_MAP[dxAlg].fmx_alg)
  {
    bool ok = true;
    for (int d = 0; d < 6; ++d)
    {
      const int wantFmx = FMX_DX7_MAP[dxAlg].op_map[d];
      int found = -1;
      for (int i = 0; i < 6; ++i)
        if (kept[i] == wantFmx)
          found = i;
      if (found < 0)
      {
        ok = false;
        break;
      }
      hintPerm[d] = found;
    }
    exactHint = ok;
  }

  auto evalPerm = [&](const int perm[6], int& outCarMatch, int& outActCar,
                      int& outEdgeMatch, int& outEdgeDiff, bool& outFbMatch) -> int {
    int score = 0;
    int maxScore = 0;
    outCarMatch = 0;
    outActCar = 0;
    outEdgeMatch = 0;
    outEdgeDiff = 0;
    outFbMatch = true;

    for (int d = 0; d < 6; ++d)
    {
      const int u = perm[d];
      const bool dCar = ((dg.carriers >> d) & 1u) != 0u;
      const int w = srcActive[u] ? 24 : 6;
      maxScore += w;
      if (srcCar[u])
      {
        if (srcActive[u])
          ++outActCar;
        if (dCar)
        {
          score += w;
          if (srcActive[u])
            ++outCarMatch;
        }
        else
        {
          score -= srcActive[u] ? 28 : 4;
        }
      }
      else
      {
        if (!dCar)
          score += w;
        else
          score -= srcActive[u] ? 22 : 4;
      }
    }

    if (src.feedback > 0u && srcFbIdx >= 0 && srcActive[srcFbIdx])
    {
      maxScore += 28;
      if (perm[dg.fbOp] == srcFbIdx)
      {
        score += 28;
        outFbMatch = true;
      }
      else
      {
        score -= 14;
        outFbMatch = false;
      }
    }

    for (int d1 = 0; d1 < 6; ++d1)
    {
      const int u1 = perm[d1];
      const int w = srcActive[u1] ? 24 : 4;
      for (int d2 = 0; d2 < 6; ++d2)
      {
        if (d1 == d2)
          continue;
        const int u2 = perm[d2];
        const bool sE = srcEdge[u1][u2];
        const bool dE = ((dg.dstMask[d1] >> d2) & 1u) != 0u;
        if (sE && dE)
        {
          maxScore += w;
          score += w;
          if (srcActive[u1])
            ++outEdgeMatch;
        }
        else if (sE && !dE)
        {
          maxScore += w;
          score -= srcActive[u1] ? 18 : 2;
          if (srcActive[u1])
            ++outEdgeDiff;
        }
        else if (!sE && dE)
        {
          maxScore += (srcActive[u1] ? 16 : 2);
          score -= srcActive[u1] ? 14 : 1;
          if (srcActive[u1])
            ++outEdgeDiff;
        }
      }
    }

    /* Perfect active topology check => exact 100%. */
    const bool perfectActive = (outCarMatch == outActCar) && (outEdgeDiff == 0) && outFbMatch;
    if (perfectActive)
    {
      /* Verify no active modulator accidentally turned into a carrier. */
      bool modOk = true;
      for (int d = 0; d < 6; ++d)
      {
        const int u = perm[d];
        if (srcActive[u] && !srcCar[u] && (((dg.carriers >> d) & 1u) != 0u))
          modOk = false;
      }
      if (modOk)
        return 10000; /* 100.00% */
    }
    if (maxScore <= 0)
      return 10000;
    const int pct100 = ClampInt((score * 10000) / maxScore, 0, 9900);
    return pct100;
  };

  AlgMatchResult best;
  best.dx7Alg = dxAlg;
  best.carriers = dg.carriers;
  best.fbOp = dg.fbOp;
  best.exactMapHint = exactHint;

  int bestRaw = -1000000;
  int bestPerm[6] = {0, 1, 2, 3, 4, 5};

  if (exactHint)
  {
    int cm = 0, ac = 0, em = 0, ed = 0;
    bool fb = true;
    const int sc = evalPerm(hintPerm, cm, ac, em, ed, fb);
    bestRaw = sc + 5; /* gentle tie-break for canonical DX7<->FM-X map */
    std::memcpy(bestPerm, hintPerm, sizeof(bestPerm));
    best.carrierMatches = cm;
    best.activeCarriers = ac;
    best.edgeMatches = em;
    best.edgeDiffs = ed;
    best.fbMatched = fb;
  }

  int p[6] = {0, 1, 2, 3, 4, 5};
  do
  {
    int cm = 0, ac = 0, em = 0, ed = 0;
    bool fb = true;
    const int sc = evalPerm(p, cm, ac, em, ed, fb);
    /* Tiny order tie-breaker for deterministic mapping among symmetric branches. */
    int orderBonus = 0;
    for (int d = 0; d < 6; ++d)
      if (p[d] == d)
        ++orderBonus;
    const int ranked = sc * 8 + orderBonus;
    if (ranked > bestRaw * 8)
    {
      bestRaw = sc;
      std::memcpy(bestPerm, p, sizeof(bestPerm));
      best.carrierMatches = cm;
      best.activeCarriers = ac;
      best.edgeMatches = em;
      best.edgeDiffs = ed;
      best.fbMatched = fb;
    }
  } while (std::next_permutation(p, p + 6));

  best.scorePct = ClampInt(bestRaw / 100, 0, 100);
  for (int d = 0; d < 6; ++d)
    best.mappedOpForDx7[d] = kept[bestPerm[d]];
  return best;
}

inline void SanitizeDx7Voice155(uint8_t v[155]) noexcept
{
  static const uint8_t kOpMax[21] = {
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 3, 3, 7, 3, 7, 99, 1, 31, 99, 14};
  static const uint8_t kVoiceMax[19] = {
    99, 99, 99, 99, 99, 99, 99, 99, 31, 7, 1, 99, 99, 99, 99, 1, 5, 7, 48};
  for (int i = 0; i < 155; ++i)
  {
    if (i >= 145)
      v[i] = (v[i] < 32u || v[i] > 126u) ? (uint8_t) ' ' : v[i];
    else if (i < 126)
    {
      const uint8_t m = kOpMax[i % 21];
      if (v[i] > m)
        v[i] = m;
    }
    else
    {
      const uint8_t m = kVoiceMax[i - 126];
      if (v[i] > m)
        v[i] = m;
    }
  }
}

inline void Pack155To128(const uint8_t voice[155], uint8_t packed[128]) noexcept
{
  for (int k = 0; k < 6; ++k)
  {
    const uint8_t* o = voice + k * 21;
    uint8_t* d = packed + k * 17;
    for (int i = 0; i < 11; ++i)
      d[i] = o[i] & 0x7Fu;
    d[11] = (uint8_t) ((o[11] & 3u) | ((o[12] & 3u) << 2));
    d[12] = (uint8_t) ((o[13] & 7u) | ((o[20] & 15u) << 3));
    d[13] = (uint8_t) ((o[14] & 3u) | ((o[15] & 7u) << 2));
    d[14] = o[16] & 0x7Fu;
    d[15] = (uint8_t) ((o[17] & 1u) | ((o[18] & 31u) << 1));
    d[16] = o[19] & 0x7Fu;
  }
  for (int i = 0; i < 9; ++i)
    packed[102 + i] = voice[126 + i] & 0x7Fu;
  packed[110] &= 31u;
  packed[111] = (uint8_t) ((voice[135] & 7u) | ((voice[136] & 1u) << 3));
  for (int i = 0; i < 4; ++i)
    packed[112 + i] = voice[137 + i] & 0x7Fu;
  packed[116] = (uint8_t) ((voice[141] & 1u) | ((voice[142] & 7u) << 1) | ((voice[143] & 7u) << 4));
  packed[117] = voice[144] & 0x7Fu;
  for (int i = 0; i < 10; ++i)
  {
    const uint8_t c = voice[145 + i] & 0x7Fu;
    packed[118 + i] = (c < 32u || c > 126u) ? (uint8_t) ' ' : c;
  }
}

} // namespace detail

inline Analysis Analyze(const fmx_patch_t& src, const ConvertOptions& opt = {})
{
  Analysis an;
  const uint8_t srcAlg = (src.alg < 88u) ? src.alg : 0u;
  const fmx_alg_t& fa = FMX_ALGS[srcAlg];
  const uint8_t reachMask = detail::ActiveCarrierReachMask(src, fa);

  int activeCarrierCount = 0;
  for (int k = 0; k < 8; ++k)
    if (src.op[k].enabled && src.op[k].level > 0u && ((fa.carriers >> k) & 1u))
      ++activeCarrierCount;

  /* 1. Score all 8 ops to recommend the best 2 ops to drop. */
  struct OpRank
  {
    int op = 0;
    int importance = 0;
  };
  OpRank ranks[8];
  for (int k = 0; k < 8; ++k)
  {
    const fmx_op_t& o = src.op[k];
    const bool enabled = o.enabled != 0u;
    const bool active = enabled && o.level > 0u;
    const bool isCar = ((fa.carriers >> k) & 1u) != 0u;
    const bool isFb = ((int) fa.fb_op == k) && (src.feedback > 0u);
    const bool reachesCar = ((reachMask >> k) & 1u) != 0u;

    int imp = 0;
    if (!enabled)
    {
      imp = k;
      an.opDropReason[k] = "Disabled";
    }
    else if (o.level == 0u)
    {
      imp = 16 + k;
      an.opDropReason[k] = "Inactive (Lvl 0)";
    }
    else if (!isCar && !reachesCar)
    {
      imp = 100 + (int) o.level;
      an.opDropReason[k] = "Unused Mod (no carrier)";
    }
    else if (!isCar && !isFb)
    {
      imp = 500 + (int) o.level * 4 + (o.spectral_form != FMX_SPEC_SINE ? 60 : 0);
      an.opDropReason[k] = "Modulator (Lvl " + std::to_string((int) o.level) + ")";
    }
    else if (!isCar && isFb)
    {
      imp = 900 + (int) o.level * 4 + (int) src.feedback * 30;
      an.opDropReason[k] = "Feedback Mod (Lvl " + std::to_string((int) o.level) + ")";
    }
    else if (activeCarrierCount > 1)
    {
      bool hasModIn = false;
      for (int s = 0; s < k; ++s)
        if (src.op[s].enabled && src.op[s].level > 0u && ((fa.dst_mask[s] >> k) & 1u))
          hasModIn = true;
      imp = 1200 + (int) o.level * 5 + (hasModIn ? 200 : 0);
      an.opDropReason[k] = "Carrier (Lvl " + std::to_string((int) o.level) + ")";
    }
    else
    {
      imp = 5000 + (int) o.level * 5;
      an.opDropReason[k] = "Primary Carrier";
    }
    (void) active;
    ranks[k] = {k, imp};
  }

  std::sort(ranks, ranks + 8, [](const OpRank& a, const OpRank& b) {
    return (a.importance != b.importance) ? (a.importance < b.importance) : (a.op < b.op);
  });
  an.suggestedDropMask = (uint8_t) ((1u << ranks[0].op) | (1u << ranks[1].op));

  const uint8_t effectiveDropMask =
    (detail::PopCount8(opt.dropMask) == 2) ? opt.dropMask : an.suggestedDropMask;

  int kept[6] {};
  int ki = 0;
  for (int k = 0; k < 8; ++k)
    if (((effectiveDropMask >> k) & 1u) == 0u && ki < 6)
      kept[ki++] = k;

  /* 2. Match kept 6-op subgraph against all 32 DX7 algorithms. */
  std::vector<detail::AlgMatchResult> matches;
  matches.reserve(32u);
  for (int a = 0; a < 32; ++a)
    matches.push_back(detail::MatchSubgraphToDx7(src, kept, a));

  std::sort(matches.begin(), matches.end(),
            [](const detail::AlgMatchResult& a, const detail::AlgMatchResult& b) {
              if (a.scorePct != b.scorePct)
                return a.scorePct > b.scorePct;
              if (a.exactMapHint != b.exactMapHint)
                return a.exactMapHint;
              if (a.edgeDiffs != b.edgeDiffs)
                return a.edgeDiffs < b.edgeDiffs;
              return a.dx7Alg < b.dx7Alg;
            });

  an.suggestedDx7Alg = matches[0].dx7Alg;
  an.topAlgs.clear();
  for (size_t i = 0; i < 4u && i < matches.size(); ++i)
  {
    const auto& m = matches[i];
    AlgCandidate c;
    c.dx7Alg = m.dx7Alg;
    c.scorePct = m.scorePct;
    c.carriers = m.carriers;
    c.fbOp = m.fbOp;
    const int nCar = detail::PopCount8(m.carriers);
    if (m.scorePct == 100)
      c.note = "Exact 6-op topology match (" + std::to_string(nCar) + " car)";
    else if (m.edgeDiffs == 0 && !m.fbMatched)
      c.note = std::to_string(nCar) + " car, feedback op shifted";
    else
      c.note = std::to_string(nCar) + " car, " + std::to_string(m.edgeDiffs) + " edge diff";
    an.topAlgs.push_back(std::move(c));
  }

  /* Select active match (honoring opt.dx7Alg override when in 0..31). */
  const detail::AlgMatchResult* chosen = &matches[0];
  if (opt.dx7Alg >= 0 && opt.dx7Alg < 32)
  {
    for (const auto& m : matches)
    {
      if (m.dx7Alg == opt.dx7Alg)
      {
        chosen = &m;
        break;
      }
    }
  }
  for (int d = 0; d < 6; ++d)
    an.mappedOpForDx7[d] = chosen->mappedOpForDx7[d];

  /* 3. Emit actionable suggestions and compute fidelity score. */
  int penalty = 0;

  /* 3a. Dropped operators */
  for (int k = 0; k < 8; ++k)
  {
    if (((effectiveDropMask >> k) & 1u) == 0u)
      continue;
    const fmx_op_t& o = src.op[k];
    const bool active = o.enabled != 0u && o.level > 0u;
    const bool isCar = ((fa.carriers >> k) & 1u) != 0u;
    if (!active)
    {
      an.suggestions.push_back({Suggestion::Severity::Info, "Operators",
                                "OP" + std::to_string(k + 1) +
                                  " is inactive (Lvl 0) — dropped with no audio loss.",
                                k});
    }
    else
    {
      const int pen = isCar ? (12 + (int) o.level / 8) : (6 + (int) o.level / 12);
      penalty += pen;
      an.suggestions.push_back({Suggestion::Severity::Lossy, "Operators",
                                "OP" + std::to_string(k + 1) + " (" +
                                  std::string(isCar ? "Carrier" : "Mod") + ", Lvl " +
                                  std::to_string((int) o.level) +
                                  ") disabled to fit 6-op DX7 limit.",
                                k});
    }
  }

  /* 3b. Algorithm topology */
  if (chosen->scorePct == 100)
  {
    an.suggestions.push_back({Suggestion::Severity::Info, "Algorithm",
                              "FM-X Alg #" + std::to_string((int) srcAlg + 1) +
                                " maps 1:1 to DX7 Alg #" + std::to_string(chosen->dx7Alg + 1) + ".",
                              -1});
  }
  else
  {
    penalty += (100 - chosen->scorePct) * 40 / 100;
    const Suggestion::Severity sev =
      (chosen->scorePct >= 75) ? Suggestion::Severity::Warning : Suggestion::Severity::Lossy;
    an.suggestions.push_back({sev, "Algorithm",
                              "FM-X Alg #" + std::to_string((int) srcAlg + 1) +
                                " -> DX7 Alg #" + std::to_string(chosen->dx7Alg + 1) +
                                " (" + std::to_string(chosen->scorePct) +
                                "% match) — routing adapted.",
                              -1});
  }

  /* 3c. Per-operator FM-X-only features on kept active ops */
  int rescaledCount = 0;
  for (int i = 0; i < 6; ++i)
  {
    const int k = kept[i];
    const fmx_op_t& o = src.op[k];
    if (!o.enabled || o.level == 0u)
      continue;

    if (o.spectral_form != FMX_SPEC_SINE)
    {
      penalty += opt.compensateSpectral ? 6 : 11;
      std::string msg = "OP" + std::to_string(k + 1) + " uses " +
                        detail::SpectralFormName(o.spectral_form) +
                        " (Skirt " + std::to_string((int) o.spectral_skirt) +
                        ", Res " + std::to_string((int) o.spectral_res) +
                        "); DX7 is Sine-only";
      msg += opt.compensateSpectral ? " — compensated via mod/FB boost."
                                    : " — enable Spectral Comp to retain brightness.";
      an.suggestions.push_back({Suggestion::Severity::Lossy, "Spectral", std::move(msg), k});
    }

    if (o.aeg_ht > 0u)
    {
      penalty += opt.foldHoldToDecay ? 2 : 4;
      std::string msg = "OP" + std::to_string(k + 1) + " has AEG Hold=" +
                        std::to_string((int) o.aeg_ht) + " (no Hold on DX7)";
      msg += opt.foldHoldToDecay ? " — folded into slower R2 decay."
                                 : " — dropped unless Hold Fold is enabled.";
      an.suggestions.push_back({Suggestion::Severity::Warning, "AEG Hold", std::move(msg), k});
    }

    if (o.peg_init_lvl != 50u || o.peg_atk_lvl != 50u)
    {
      penalty += opt.foldOpPegToGlobal ? 3 : 6;
      std::string msg = "OP" + std::to_string(k + 1) + " uses per-operator Pitch EG";
      msg += opt.foldOpPegToGlobal ? " — folded into DX7 global Pitch EG."
                                   : " — dropped unless Op PEG Fold is enabled.";
      an.suggestions.push_back({Suggestion::Severity::Warning, "Op PEG", std::move(msg), k});
    }

    if (o.fine > 99u || o.detune < 8u || o.detune > 22u || o.level_vel_sens < 7u)
      ++rescaledCount;
  }

  /* 3d. Part Filter */
  if (src.flt_type < 21u || src.flt_hpf > 0u)
  {
    penalty += opt.compensateFilter ? 5 : 10;
    std::string msg = "Part Filter active (Type " + std::to_string((int) src.flt_type) +
                      ", Cut " + std::to_string((int) src.flt_cutoff) +
                      ", Res " + std::to_string((int) src.flt_reso) +
                      "); DX7 has no part filter";
    msg += opt.compensateFilter ? " — modulator brightness attenuated to compensate."
                                : " — enable Filter Comp to tame brightness.";
    an.suggestions.push_back({Suggestion::Severity::Lossy, "Filter", std::move(msg), -1});
  }

  /* 3e. FM Common Depth / Harmonics / Texture / FM EG */
  if (src.fm_depth != 0 || src.fm_harmonics != 0 || src.fm_texture != 0 ||
      src.fm_atk != 0 || src.fm_dec != 0 || src.fm_sus != 0 || src.fm_rel != 0)
  {
    penalty += 4;
    an.suggestions.push_back({Suggestion::Severity::Warning, "FM Common",
                              "FM Depth/Harmonics/Texture/EG offsets are FM-X-only; static depth folded into modulator levels.",
                              -1});
  }

  /* 3f. Extended LFO / Filter LFO */
  if (src.lfo_ext_speed > 0u || src.lfo_fmd > 0u)
  {
    penalty += 3;
    an.suggestions.push_back({Suggestion::Severity::Warning, "LFO",
                              "Extended LFO speed / Filter LFO depth mapped to DX7 LFO range (0..99).",
                              -1});
  }

  /* 3g. Parameter scaling notices */
  if (rescaledCount > 0)
  {
    penalty += 1;
    an.suggestions.push_back({Suggestion::Severity::Info, "Scaling",
                              std::to_string(rescaledCount) +
                                " op(s) rescaled from FM-X ranges (Fine 0..127, Detune 0..30, Vel 0..14) to DX7.",
                              -1});
  }

  an.fidelityScorePct = detail::ClampInt(100 - penalty, 5, 100);
  return an;
}

inline bool Convert(const fmx_patch_t& src, const ConvertOptions& opt,
                    uint8_t out155[155], uint8_t outPacked128[128],
                    Analysis* outAnalysis = nullptr)
{
  if (!out155 || !outPacked128)
    return false;

  const Analysis an = Analyze(src, opt);
  if (outAnalysis)
    *outAnalysis = an;

  const int dxAlg = (opt.dx7Alg >= 0 && opt.dx7Alg < 32) ? opt.dx7Alg : an.suggestedDx7Alg;
  const detail::Dx7Graph dg = detail::BuildDx7Graph(dxAlg);

  std::memset(out155, 0, 155u);

  /* Global LFO wave inverse of fmx_promote_from_dx7:
   * DX7: 0=Tri, 1=SawDn, 2=SawUp, 3=Sqr, 4=Sin, 5=S&H
   * FM-X: 0=Sin, 1=Tri, 2=SawDn, 3=SawUp, 4=Sqr, 5=S&H */
  static const uint8_t kFmxWaveToDx7[6] = {4u, 0u, 1u, 2u, 3u, 5u};

  /* Filter cutoff attenuation (when LPF/BPF filter is active and compensateFilter is enabled) */
  int filterModAtten = 0;
  if (opt.compensateFilter && src.flt_type < 21u && src.flt_cutoff < 850u)
    filterModAtten = detail::ClampInt((850 - (int) src.flt_cutoff) / 60, 0, 14);

  /* Static FM-common depth offset for modulators */
  const int fmDepthDelta = detail::ClampInt((int) src.fm_depth / 6, -12, 12);

  /* Check if any kept op uses key_on_reset */
  bool anyKeyReset = false;
  bool fbOpNonSine = false;

  /* 1. Convert each DX7 operator slot d = 0..5 (0=OP6 .. 5=OP1) */
  for (int d = 0; d < 6; ++d)
  {
    const int fk = an.mappedOpForDx7[d];
    const fmx_op_t& s = src.op[fk >= 0 && fk < 8 ? fk : 0];
    uint8_t* o = out155 + d * 21;
    const bool isDxCar = ((dg.carriers >> d) & 1u) != 0u;

    if (s.key_on_reset)
      anyKeyReset = true;
    if (d == dg.fbOp && s.spectral_form != FMX_SPEC_SINE && s.enabled && s.level > 0u)
      fbOpNonSine = true;

    /* AEG times (FM-X time 0=fast..99=slow -> DX7 rate 99=fast..0=slow) */
    int r1 = detail::ClampInt(99 - (int) s.aeg_at, 0, 99);
    int r2 = detail::ClampInt(99 - (int) s.aeg_d1t, 0, 99);
    int r3 = detail::ClampInt(99 - (int) s.aeg_d2t, 0, 99);
    int r4 = detail::ClampInt(99 - (int) s.aeg_rt, 0, 99);
    if (opt.foldHoldToDecay && s.aeg_ht > 0u)
      r2 = detail::ClampInt(r2 - (int) s.aeg_ht / 4, 0, 99);

    o[0] = (uint8_t) r1;
    o[1] = (uint8_t) r2;
    o[2] = (uint8_t) r3;
    o[3] = (uint8_t) r4;
    o[4] = (uint8_t) detail::ClampInt((int) s.aeg_al, 0, 99);
    o[5] = (uint8_t) detail::ClampInt((int) s.aeg_d1l, 0, 99);
    o[6] = (uint8_t) detail::ClampInt((int) s.aeg_d2l, 0, 99);
    o[7] = (uint8_t) detail::ClampInt((int) s.aeg_rl, 0, 99);

    /* Level scaling */
    o[8] = (uint8_t) detail::ClampInt((int) s.ls_bp, 0, 99);
    o[9] = (uint8_t) detail::ClampInt((int) s.ls_lo_depth, 0, 99);
    o[10] = (uint8_t) detail::ClampInt((int) s.ls_hi_depth, 0, 99);
    o[11] = (uint8_t) (s.ls_lo_curve & 3u);
    o[12] = (uint8_t) (s.ls_hi_curve & 3u);
    o[13] = (uint8_t) (s.aeg_time_kf & 7u);
    o[14] = (uint8_t) detail::ClampInt((int) s.ams, 0, 3);
    o[15] = (uint8_t) detail::ClampInt((int) s.level_vel_sens - 7, 0, 7);

    /* Output level + optional spectral / filter / fm_depth compensations */
    int lvl = s.enabled ? (int) s.level : 0;
    if (lvl > 0 && !isDxCar)
    {
      lvl += fmDepthDelta;
      lvl -= filterModAtten;
      if (opt.compensateSpectral && s.spectral_form != FMX_SPEC_SINE)
      {
        const int boost = 4 + (int) s.spectral_skirt / 2 + (int) s.spectral_res / 25;
        lvl += boost;
      }
      lvl = detail::ClampInt(lvl, 0, 99);
    }
    o[16] = (uint8_t) detail::ClampInt(lvl, 0, 99);

    /* Frequency & tuning */
    o[17] = (uint8_t) (s.freq_mode & 1u);
    o[18] = (uint8_t) (s.coarse & 31u);
    o[19] = (uint8_t) ((s.fine <= 99u) ? s.fine : (uint8_t) (((int) s.fine * 99) / 127));
    o[20] = (uint8_t) detail::ClampInt((int) s.detune - 15 + 7, 0, 14);
  }

  /* 2. Global Pitch EG (126..133: PR1..4, PL1..4) */
  bool partPegActive = (src.peg_lvl[0] != 50u || src.peg_lvl[1] != 50u ||
                        src.peg_lvl[2] != 50u || src.peg_lvl[3] != 50u ||
                        src.peg_lvl[4] != 50u);
  if (partPegActive)
  {
    for (int i = 0; i < 4; ++i)
      out155[126 + i] = (uint8_t) detail::ClampInt(99 - (int) src.peg_time[i], 0, 99);
    out155[130] = (uint8_t) detail::ClampInt((int) src.peg_lvl[1], 0, 99);
    out155[131] = (uint8_t) detail::ClampInt((int) src.peg_lvl[2], 0, 99);
    out155[132] = (uint8_t) detail::ClampInt((int) src.peg_lvl[3], 0, 99);
    out155[133] = (uint8_t) detail::ClampInt((int) src.peg_lvl[4], 0, 99);
  }
  else
  {
    /* Flat DX7 PEG defaults */
    out155[126] = 99; out155[127] = 99; out155[128] = 99; out155[129] = 99;
    out155[130] = 50; out155[131] = 50; out155[132] = 50; out155[133] = 50;

    if (opt.foldOpPegToGlobal)
    {
      int bestOp = -1;
      int bestSpan = 0;
      for (int d = 0; d < 6; ++d)
      {
        const int fk = an.mappedOpForDx7[d];
        const fmx_op_t& s = src.op[fk];
        if (!s.enabled || s.level == 0u)
          continue;
        const int span = std::abs((int) s.peg_init_lvl - 50) + std::abs((int) s.peg_atk_lvl - 50);
        if (span > bestSpan)
        {
          bestSpan = span;
          bestOp = fk;
        }
      }
      if (bestOp >= 0 && bestSpan > 0)
      {
        const fmx_op_t& s = src.op[bestOp];
        out155[126] = (uint8_t) detail::ClampInt(99 - (int) s.peg_atk_time, 0, 99);
        out155[127] = (uint8_t) detail::ClampInt(99 - (int) s.peg_dec_time, 0, 99);
        out155[128] = 99;
        out155[129] = 99;
        out155[130] = (uint8_t) detail::ClampInt((int) s.peg_atk_lvl, 0, 99);
        out155[131] = 50;
        out155[132] = 50;
        out155[133] = (uint8_t) detail::ClampInt((int) s.peg_init_lvl, 0, 99);
      }
    }
  }

  /* 3. Algorithm, Feedback, Osc Key Sync, LFO, Transpose */
  out155[134] = (uint8_t) (dxAlg & 31);
  int fb = (int) (src.feedback & 7u);
  if (opt.compensateSpectral && fbOpNonSine && fb < 6)
    fb = detail::ClampInt(fb + 2, 0, 7);
  out155[135] = (uint8_t) fb;
  out155[136] = anyKeyReset ? 1u : 0u;

  int lfoSpeed = (int) src.lfo_speed;
  if (src.lfo_ext_speed > 0u)
    lfoSpeed = detail::ClampInt(60 + ((int) src.lfo_ext_speed * 39) / 415, 0, 99);
  out155[137] = (uint8_t) detail::ClampInt(lfoSpeed, 0, 99);
  out155[138] = (uint8_t) detail::ClampInt((int) src.lfo_delay, 0, 99);
  out155[139] = (uint8_t) detail::ClampInt((int) src.lfo_pmd, 0, 99);
  out155[140] = (uint8_t) detail::ClampInt((int) src.lfo_amd, 0, 99);
  out155[141] = src.lfo_key_sync ? 1u : 0u;
  out155[142] = kFmxWaveToDx7[src.lfo_wave % 6u];
  out155[143] = (src.lfo_pmd > 0u) ? 3u : 0u; /* LPMS default sensible sensitivity */
  out155[144] = (uint8_t) detail::ClampInt((int) src.transpose, 0, 48);

  /* 4. Voice Name (10 printable ASCII bytes, space-padded) */
  for (int i = 0; i < 10; ++i)
    out155[145 + i] = (uint8_t) ' ';
  for (int i = 0; i < 10 && src.name[i] != '\0'; ++i)
  {
    const uint8_t c = (uint8_t) src.name[i];
    out155[145 + i] = (c >= 32u && c <= 126u) ? c : (uint8_t) ' ';
  }

  detail::SanitizeDx7Voice155(out155);
  detail::Pack155To128(out155, outPacked128);
  return true;
}

} // namespace skfmx2dx7
