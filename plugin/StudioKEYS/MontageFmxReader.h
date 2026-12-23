/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

/* Yamaha Montage / Montage M FM-X file scanner (header-only C++17, zero external deps).
 *
 * Detects by header sniff first, extension second:
 *   - YSFC ("YAMAHA-YSFC": .Y2L/.Y2U/.Y2A) — streams EPFM/DPFM directly from disk
 *     without ever allocating or reading giant DWIM waveform audio chunks.
 *   - PChd/Entr ("PChd": .X7L/.X7U/.X7A/.X8L/.X8U/.X8A/.X7P/.X8P/.Y2*) — scans
 *     Entr records and probes payload & payload+0x13 through the strict .pfm parser.
 *   - Standalone .pfm — validates fixed header records, part table (offset 6700,
 *     stride 5765, up to 16 parts), and post-part-slot FM-X tail ([39, 76] 123-byte
 *     operator blocks back-verified with Filter 70 and Separator 8).
 *
 * Skips non-FM-X parts (EngineTag != 2) and performances containing zero FM-X parts,
 * while preserving ALL multiple FM-X parts inside multi-part performances.
 */

#include "../../firmware/src/fmx_types.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace skmontage {

struct FmxPartEntry
{
  int partIndex = 0;         /* 1..16 */
  std::string partName;
  bool enabled = true;
  uint8_t noteLow = 0;
  uint8_t noteHigh = 127;
  uint8_t velLow = 1;
  uint8_t velHigh = 127;
  uint8_t alg = 0;           /* 0..87 (0-based into FMX_ALGORITHMS; UI displays alg + 1) */
  uint8_t activeOps = 0;     /* 0..8 count of active ops with level > 0 */
  uint8_t nonSineMask = 0;   /* bit k set if active op k uses spectral_form != Sine */
  fmx_patch_t patch {};
};

struct FmxPerfEntry
{
  std::string perfName;
  int sourceIndex = 0;
  bool hasFmx = false;       /* true iff !fmxParts.empty() */
  uint8_t engineMask = 0;    /* bit0=AWM2, bit1=Drum, bit2=FM-X, bit3=AN-X */
  std::string nonFmxSummary; /* e.g. "AWM2", "AN-X", "AWM2 + AN-X", "DRUM", "Empty" */
  std::vector<FmxPartEntry> fmxParts;
};

struct ScanResult
{
  bool ok = false;
  std::string formatLabel;
  std::string error;
  int totalPerformances = 0;
  int skippedNonFmxPerformances = 0;
  int totalFmxParts = 0;
  std::vector<FmxPerfEntry> performances;
};

namespace detail {

static constexpr size_t kPfmHeaderSize = 244u;
static constexpr size_t kPfmCommonEnd = 6692u;
static constexpr size_t kPfmPartTableOff = 6700u;
static constexpr size_t kPfmPartStride = 5765u;
static constexpr int kPfmMaxParts = 16;
static constexpr uint8_t kEngineFmx = 2u;

static constexpr uint32_t kPfmHeaderLens[5] = {21u, 29u, 86u, 86u, 2u};
static constexpr uint32_t kPfmPartPrefixLens[5] = {21u, 81u, 94u, 62u, 2u};

static constexpr size_t kYsfcMagicLen = 11u;
static constexpr uint64_t kYsfcDirOffset = 0x40u;
static constexpr size_t kYsfcDirEntries = 32u;
static constexpr size_t kYsfcDirEntrySize = 8u;
static constexpr size_t kYsfcChunkPrefix = 12u;
static constexpr size_t kMaxSinglePerfBytes = 16u * 1024u * 1024u;
static constexpr uint64_t kMaxNonYsfcFileBytes = 128ull * 1024ull * 1024ull;

inline uint32_t RdU32BE(const uint8_t* p) noexcept
{
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
         (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline uint16_t RdU16LE(const uint8_t* p) noexcept
{
  return uint16_t(uint16_t(p[0]) | (uint16_t(p[1]) << 8));
}

inline uint8_t ClampU8(int v, int lo, int hi) noexcept
{
  if (v < lo) return (uint8_t) lo;
  if (v > hi) return (uint8_t) hi;
  return (uint8_t) v;
}

inline uint16_t ClampU16(int v, int lo, int hi) noexcept
{
  if (v < lo) return (uint16_t) lo;
  if (v > hi) return (uint16_t) hi;
  return (uint16_t) v;
}

inline int8_t ClampI8(int v, int lo, int hi) noexcept
{
  if (v < lo) return (int8_t) lo;
  if (v > hi) return (int8_t) hi;
  return (int8_t) v;
}

inline std::string TrimAscii(const uint8_t* data, size_t len)
{
  std::string s;
  s.reserve(len);
  for (size_t i = 0; i < len; ++i)
  {
    const uint8_t c = data[i];
    if (c == 0)
      break;
    s.push_back((c >= 32u && c <= 126u) ? (char) c : ' ');
  }
  while (!s.empty() && s.back() == ' ')
    s.pop_back();
  return s;
}

inline std::string LowerExt(const std::string& path)
{
  const size_t dot = path.find_last_of('.');
  if (dot == std::string::npos || dot + 1 >= path.size())
    return {};
  std::string e = path.substr(dot + 1);
  for (char& c : e)
    c = (char) std::tolower((unsigned char) c);
  return e;
}

inline std::string UpperExtWithDot(const std::string& path)
{
  const std::string e = LowerExt(path);
  if (e.empty())
    return {};
  std::string out = ".";
  for (char c : e)
    out.push_back((char) std::toupper((unsigned char) c));
  return out;
}

inline void InitDefaultPatch(fmx_patch_t& p) noexcept
{
  std::memset(&p, 0, sizeof(p));
  p.magic = FMX_MAGIC;
  p.ver = FMX_VER;
  p.flags = 0;
  p.alg = 68; /* Init Normal (FM-X) 0-based default */
  p.feedback = 0;
  p.transpose = 24;
  p.pitch_kf_sens = 96;
  p.pitch_kf_center = 60;
  for (int i = 0; i < 5; ++i)
    p.peg_lvl[i] = 50;
  p.flt_type = 21; /* Thru */
  for (int i = 0; i < 5; ++i)
    p.flt_feg_lvl[i] = 64;
  for (int k = 0; k < 8; ++k)
  {
    fmx_op_t& o = p.op[k];
    o.enabled = 1;
    o.coarse = 1;
    o.detune = 15;
    o.pitch_vel_sens = 7;
    o.peg_init_lvl = 50;
    o.peg_atk_lvl = 50;
    o.level_vel_sens = 7;
    o.ams = 3;
    o.lfo_dst1 = 127;
    o.lfo_dst2 = 127;
    o.lfo_dst3 = 127;
  }
}

inline bool HasMontageExtension(const std::string& path)
{
  const std::string ext = LowerExt(path);
  return ext == "pfm" ||
         ext == "y2l" || ext == "y2u" || ext == "y2a" ||
         ext == "x7l" || ext == "x7u" || ext == "x7a" || ext == "x7p" ||
         ext == "x8l" || ext == "x8u" || ext == "x8a" || ext == "x8p";
}

inline bool LooksLikePfmPrefix(const uint8_t* data, size_t len) noexcept
{
  if (!data || len < kPfmHeaderSize)
    return false;
  size_t off = 0;
  for (int i = 0; i < 5; ++i)
  {
    if (off + 4u > len)
      return false;
    const uint32_t recLen = RdU32BE(data + off);
    if (recLen != kPfmHeaderLens[i])
      return false;
    off += 4u + recLen;
  }
  return off == kPfmHeaderSize;
}

inline std::string BuildNonFmxSummary(uint8_t engineMask, bool hadFmxSlot)
{
  std::string s;
  auto add = [&](const char* label) {
    if (!s.empty())
      s += " + ";
    s += label;
  };
  if (engineMask & 0x01u)
    add("AWM2");
  if (engineMask & 0x08u)
    add("AN-X");
  if (engineMask & 0x02u)
    add("DRUM");
  if (s.empty())
    s = hadFmxSlot ? "FM-X (No Data)" : "Empty";
  return s;
}

inline bool LooksLikePfmHeader(const uint8_t* data, size_t len) noexcept
{
  if (!data || len < kPfmPartTableOff + kPfmPartStride)
    return false;
  if (!LooksLikePfmPrefix(data, len))
    return false;
  const uint32_t partCount = RdU32BE(data + kPfmCommonEnd);
  if (partCount < 1u || partCount > (uint32_t) kPfmMaxParts)
    return false;
  const size_t need = kPfmPartTableOff + (size_t) partCount * kPfmPartStride;
  return need <= len;
}

inline bool ValidatePartPrefix(const uint8_t* slot) noexcept
{
  size_t cur = 1u;
  for (int i = 0; i < 5; ++i)
  {
    if (RdU32BE(slot + cur) != kPfmPartPrefixLens[i])
      return false;
    cur += 4u + kPfmPartPrefixLens[i];
  }
  return cur == 281u;
}

inline void PopulatePatchFromFmxWords(const uint16_t common[41], const uint16_t filter[35],
                                      const uint16_t ops[8][38], const std::string& patchName,
                                      fmx_patch_t& p, uint8_t& activeOpsOut,
                                      uint8_t& nonSineMaskOut) noexcept
{
  InitDefaultPatch(p);

  const size_t nlen = std::min<size_t>(patchName.size(), FMX_NAME_LEN);
  if (nlen > 0)
    std::memcpy(p.name, patchName.data(), nlen);
  p.name[nlen] = '\0';

  /* FM-common (params.json table 26, 41 x u16le):
   * w30 = Algorithm Number (0..87, 0-based directly into FMX_ALGORITHMS.tsv; DO NOT subtract 1!). */
  p.alg = ClampU8((int) common[30], 0, 87);
  p.feedback = ClampU8((int) common[31], 0, 7);
  p.transpose = 24;
  p.pitch_kf_sens = ClampU8((int) common[8], 0, 127);
  p.pitch_kf_center = ClampU8((int) common[9], 0, 127);

  /* w34..w40: FM Depth, Harmonics, Attack, Decay, Sustain, Release, Texture
   * raw 29..227, origin 128 => bipolar -99..+99. */
  p.fm_depth = ClampI8((int) common[34] - 128, -99, 99);
  p.fm_harmonics = ClampI8((int) common[35] - 128, -99, 99);
  p.fm_atk = ClampI8((int) common[36] - 128, -99, 99);
  p.fm_dec = ClampI8((int) common[37] - 128, -99, 99);
  p.fm_sus = ClampI8((int) common[38] - 128, -99, 99);
  p.fm_rel = ClampI8((int) common[39] - 128, -99, 99);
  p.fm_texture = ClampI8((int) common[40] - 128, -99, 99);

  /* Part PEG: w10..w14 levels (0..100, center 50), w15..w18 times (0..99), w20 range (0..3). */
  for (int i = 0; i < 5; ++i)
    p.peg_lvl[i] = ClampU8((int) common[10 + i], 0, 100);
  for (int i = 0; i < 4; ++i)
    p.peg_time[i] = ClampU8((int) common[15 + i], 0, 99);
  static const uint8_t kPegDepthTable[4] = {12u, 24u, 48u, 99u};
  p.peg_depth = (common[20] < 4u) ? kPegDepthTable[common[20]]
                                  : ClampU8((int) common[20], 0, 99);

  /* Part 2nd LFO: w22..w29, w32 (speed range 0=Normal/1=Extended), w33 (ext speed 0..415). */
  p.lfo_wave = ClampU8((int) common[22], 0, 5);
  p.lfo_speed = ClampU8((int) common[23], 0, 99);
  p.lfo_delay = ClampU8((int) common[25], 0, 99);
  p.lfo_key_sync = ClampU8((int) common[26], 0, 1);
  p.lfo_pmd = ClampU8((int) common[27], 0, 99);
  p.lfo_amd = ClampU8((int) common[28], 0, 99);
  p.lfo_fmd = ClampU8((int) common[29], 0, 99);
  p.lfo_ext_speed = common[32] ? ClampU16((int) common[33], 0, 415) : 0u;

  /* Filter (params.json table 27, 35 x u16le):
   * w0 Type (0..21), w1 Cutoff (0..1023), w3 Resonance (0..127), w5 HPF (0..1023),
   * w9..w12 FEG times (0..127 -> 0..99), w13..w17 FEG levels (0..255 -> 0..127), w18 FEG depth (0..127 ctr 64). */
  p.flt_type = ClampU8((int) filter[0], 0, 21);
  p.flt_cutoff = ClampU16((int) filter[1], 0, 1023);
  p.flt_reso = ClampU8((int) filter[3], 0, 127);
  p.flt_hpf = ClampU16((int) filter[5], 0, 1023);
  p.flt_feg_depth = ClampI8((int) filter[18] - 64, -64, 63);
  for (int i = 0; i < 5; ++i)
    p.flt_feg_lvl[i] = ClampU8((int) (filter[13 + i] >> 1), 0, 127);
  for (int i = 0; i < 4; ++i)
    p.flt_feg_time[i] = ClampU8((int) ((uint32_t) filter[9 + i] * 99u / 127u), 0, 99);

  /* Operators 0..7 (printed Op 1..8, 38 x u16le each):
   *   - w30 level_vel_sens is 0..14 center 7 (NOT 0..127 center 64).
   *   - w26/w27 level_scale lo/hi depth are unsigned 0..99 (NOT signed int16_t). */
  uint8_t activeOps = 0;
  uint8_t nonSineMask = 0;
  for (int k = 0; k < 8; ++k)
  {
    const uint16_t* ow = ops[k];
    fmx_op_t& o = p.op[k];
    o.enabled = 1u;
    o.key_on_reset = ClampU8((int) ow[0], 0, 1);
    o.freq_mode = ClampU8((int) ow[1], 0, 1);
    o.coarse = ClampU8((int) ow[2], 0, 31);
    o.fine = ClampU8((int) ow[3], 0, 127);
    o.detune = ClampU8((int) ow[4], 0, 30);
    o.pitch_kf_sens = ClampU8((int) ow[5], 0, 99);
    o.pitch_vel_sens = ClampU8((int) ow[6], 0, 14);
    o.spectral_form = ClampU8((int) ow[7], 0, 6);
    o.spectral_skirt = ClampU8((int) ow[8], 0, 7);
    o.spectral_res = ClampU8((int) ow[9], 0, 99);
    o.peg_init_lvl = ClampU8((int) ow[10], 0, 100);
    o.peg_atk_lvl = ClampU8((int) ow[11], 0, 100);
    o.peg_atk_time = ClampU8((int) ow[12], 0, 99);
    o.peg_dec_time = ClampU8((int) ow[13], 0, 99);
    o.aeg_al = ClampU8((int) ow[14], 0, 99);
    o.aeg_d1l = ClampU8((int) ow[15], 0, 99);
    o.aeg_d2l = ClampU8((int) ow[16], 0, 99);
    o.aeg_rl = ClampU8((int) ow[17], 0, 99);
    o.aeg_at = ClampU8((int) ow[18], 0, 99);
    o.aeg_d1t = ClampU8((int) ow[19], 0, 99);
    o.aeg_d2t = ClampU8((int) ow[20], 0, 99);
    o.aeg_rt = ClampU8((int) ow[21], 0, 99);
    o.aeg_ht = ClampU8((int) ow[22], 0, 99);
    o.aeg_time_kf = ClampU8((int) ow[23], 0, 7);
    o.level = ClampU8((int) ow[24], 0, 99);
    o.ls_bp = ClampU8((int) ow[25], 0, 99);
    o.ls_lo_depth = ClampU8((int) ow[26], 0, 99);
    o.ls_hi_depth = ClampU8((int) ow[27], 0, 99);
    o.ls_lo_curve = ClampU8((int) ow[28], 0, 3);
    o.ls_hi_curve = ClampU8((int) ow[29], 0, 3);
    o.level_vel_sens = ClampU8((int) ow[30], 0, 14);
    o.ams = ClampU8((int) ow[32], 0, 7);
    o.lfo_dst1 = ClampU8((int) ow[35], 0, 127);
    o.lfo_dst2 = ClampU8((int) ow[36], 0, 127);
    o.lfo_dst3 = ClampU8((int) ow[37], 0, 127);

    if (o.enabled && o.level > 0)
    {
      ++activeOps;
      if (o.spectral_form != FMX_SPEC_SINE)
        nonSineMask |= (uint8_t) (1u << k);
    }
  }
  activeOpsOut = activeOps;
  nonSineMaskOut = nonSineMask;
}

/* Parse one .pfm performance blob. Sets validPfm=true whenever the structural framing
 * passes; returns true iff >= 1 FM-X part was decoded into perfOut. */
inline bool ParsePfmBlob(const uint8_t* data, size_t len, int sourceIndex,
                         const std::string& fallbackPerfName, FmxPerfEntry& perfOut,
                         bool& validPfm)
{
  validPfm = false;
  perfOut = FmxPerfEntry {};
  if (!LooksLikePfmHeader(data, len))
    return false;

  const uint32_t partCount = RdU32BE(data + kPfmCommonEnd);
  for (uint32_t i = 0; i < partCount; ++i)
  {
    const uint8_t* slot = data + kPfmPartTableOff + (size_t) i * kPfmPartStride;
    if (!ValidatePartPrefix(slot))
      return false;
  }

  validPfm = true;
  perfOut.sourceIndex = sourceIndex;
  perfOut.perfName = TrimAscii(data + 4u, 21u);
  if (perfOut.perfName.empty())
    perfOut.perfName = fallbackPerfName;
  if (perfOut.perfName.empty())
    perfOut.perfName = "Performance " + std::to_string(sourceIndex + 1);

  /* Part record 1 payload (81-byte Part.switches) begins at slot + 30 (byte 0 = Part Switch);
   * Part record 2 payload (47 x u16le PART_WORDS) begins at slot + 115:
   *   word 2/3 = Velocity Limit Low/High, word 4/5 = Note Limit Low/High, word 8 = Volume. */
  struct PendingPart
  {
    int partIndex = 0;
    std::string partName;
    bool enabled = true;
    uint8_t velLow = 1;
    uint8_t velHigh = 127;
    uint8_t noteLow = 0;
    uint8_t noteHigh = 127;
  };
  std::vector<PendingPart> fmxSlots;
  uint8_t engineMask = 0;
  for (uint32_t i = 0; i < partCount; ++i)
  {
    const uint8_t* slot = data + kPfmPartTableOff + (size_t) i * kPfmPartStride;
    const uint8_t tag = slot[0];
    if (tag == 0u)
      engineMask |= 0x01u; /* AWM2 */
    else if (tag == 1u)
      engineMask |= 0x02u; /* Drum */
    else if (tag == kEngineFmx)
      engineMask |= 0x04u; /* FM-X */
    else if (tag == 3u)
      engineMask |= 0x08u; /* AN-X */

    if (tag != kEngineFmx)
      continue;

    PendingPart pp;
    pp.partIndex = (int) i + 1;
    pp.partName = TrimAscii(slot + 5u, 21u);
    if (pp.partName.empty())
      pp.partName = perfOut.perfName;

    const uint8_t* pw = slot + 115u;
    pp.velLow = ClampU8((int) RdU16LE(pw + 2u * 2u), 0, 127);
    pp.velHigh = ClampU8((int) RdU16LE(pw + 3u * 2u), 0, 127);
    pp.noteLow = ClampU8((int) RdU16LE(pw + 4u * 2u), 0, 127);
    pp.noteHigh = ClampU8((int) RdU16LE(pw + 5u * 2u), 0, 127);
    const uint16_t partVol = RdU16LE(pw + 8u * 2u);
    pp.enabled = (slot[30u] != 0u) && (partVol > 0u);
    fmxSlots.push_back(std::move(pp));
  }

  perfOut.engineMask = engineMask;
  perfOut.nonFmxSummary = BuildNonFmxSummary(engineMask, !fmxSlots.empty());
  perfOut.hasFmx = false;

  if (fmxSlots.empty())
    return false;

  const size_t tailStart = kPfmPartTableOff + (size_t) partCount * kPfmPartStride;
  if (tailStart + 160u > len)
    return false;

  /* Scan post-part-slot tail for 123-byte FM-X operator blocks framed by
   * u32be(off) == 39 && u32be(off + 43) == 76. */
  std::vector<size_t> opStarts;
  for (size_t off = tailStart; off + 123u <= len; ++off)
  {
    if (RdU32BE(data + off) == 39u && RdU32BE(data + off + 43u) == 76u)
    {
      opStarts.push_back(off);
      off += 122u; /* loop ++off advances to +123 */
    }
  }

  /* Match contiguous groups of 8 operator blocks back-verified with Filter (70)
   * and Separator (8), binding them in order to the performance's FM-X parts. */
  size_t group = 0;
  size_t g = 0;
  while (g + 8u <= opStarts.size() && group < fmxSlots.size())
  {
    const size_t firstOp = opStarts[g];
    if (firstOp < 160u)
    {
      ++g;
      continue;
    }
    bool contiguous = true;
    for (size_t k = 1; k < 8u; ++k)
    {
      if (opStarts[g + k] != firstOp + k * 123u)
      {
        contiguous = false;
        break;
      }
    }
    if (!contiguous)
    {
      ++g;
      continue;
    }
    if (RdU32BE(data + firstOp - 78u) != 70u || RdU32BE(data + firstOp - 4u) != 8u)
    {
      ++g;
      continue;
    }

    const size_t fmcOff = firstOp - 160u;
    const size_t fltOff = firstOp - 74u;
    if (fmcOff + 82u > len || fltOff + 70u > len)
    {
      ++g;
      continue;
    }

    uint16_t common[41] {};
    uint16_t filter[35] {};
    uint16_t ops[8][38] {};
    for (int w = 0; w < 41; ++w)
      common[w] = RdU16LE(data + fmcOff + (size_t) w * 2u);
    for (int w = 0; w < 35; ++w)
      filter[w] = RdU16LE(data + fltOff + (size_t) w * 2u);
    bool opsOk = true;
    for (int k = 0; k < 8; ++k)
    {
      const size_t pay = opStarts[g + (size_t) k] + 47u; /* 4 + 39 + 4 */
      if (pay + 76u > len)
      {
        opsOk = false;
        break;
      }
      for (int w = 0; w < 38; ++w)
        ops[k][w] = RdU16LE(data + pay + (size_t) w * 2u);
    }
    if (!opsOk)
    {
      ++g;
      continue;
    }

    const PendingPart& pp = fmxSlots[group];
    FmxPartEntry entry;
    entry.partIndex = pp.partIndex;
    entry.partName = pp.partName;
    entry.enabled = pp.enabled;
    entry.noteLow = pp.noteLow;
    entry.noteHigh = pp.noteHigh;
    entry.velLow = pp.velLow;
    entry.velHigh = pp.velHigh;
    PopulatePatchFromFmxWords(common, filter, ops, pp.partName, entry.patch,
                              entry.activeOps, entry.nonSineMask);
    entry.alg = entry.patch.alg;

    perfOut.fmxParts.push_back(std::move(entry));
    g += 8u;
    ++group;
  }

  perfOut.hasFmx = !perfOut.fmxParts.empty();
  if (perfOut.hasFmx && (perfOut.engineMask & ~0x04u) == 0u)
    perfOut.nonFmxSummary.clear();
  return perfOut.hasFmx;
}

inline void RecordPerformanceResult(ScanResult& out, FmxPerfEntry& perf, bool hasFmx, bool validPfm)
{
  if (!validPfm)
    return;
  perf.hasFmx = hasFmx && !perf.fmxParts.empty();
  ++out.totalPerformances;
  if (perf.hasFmx)
    out.totalFmxParts += (int) perf.fmxParts.size();
  else
    ++out.skippedNonFmxPerformances;
  /* Retain ALL performances in original file order; UI greys out !perf.hasFmx rows. */
  out.performances.push_back(std::move(perf));
}

inline bool ReadStreamAt(std::ifstream& f, uint64_t off, void* dst, size_t n)
{
  f.clear();
  f.seekg((std::streamoff) off, std::ios::beg);
  if (!f)
    return false;
  f.read(reinterpret_cast<char*>(dst), (std::streamsize) n);
  return f.gcount() == (std::streamsize) n;
}

inline std::string CleanEpfmName(const std::string& raw)
{
  std::string s = raw;
  if (!s.empty() && (unsigned char) s[0] < 128u && !std::isalnum((unsigned char) s[0]))
    s.erase(s.begin());
  /* EPFM names often look like "P0:Name:Name" or "0:Name:Name"; strip leading tag if present. */
  if (s.size() >= 2 && (s[0] == 'P' || s[0] == 'R') && std::isdigit((unsigned char) s[1]))
    s.erase(s.begin());
  const size_t c1 = s.find(':');
  if (c1 != std::string::npos)
  {
    const size_t c2 = s.find(':', c1 + 1);
    if (c2 != std::string::npos)
      s = s.substr(c1 + 1, c2 - (c1 + 1));
    else
      s = s.substr(c1 + 1);
  }
  while (!s.empty() && s.back() == ' ')
    s.pop_back();
  return s;
}

inline ScanResult ScanYsfcStream(std::ifstream& f, uint64_t fileSize, const std::string& hint)
{
  ScanResult out;
  const std::string ext = UpperExtWithDot(hint);
  out.formatLabel = ext.empty() ? "Yamaha YSFC" : ("Yamaha YSFC (" + ext + ")");

  if (fileSize < kYsfcDirOffset + kYsfcDirEntries * kYsfcDirEntrySize)
  {
    out.error = "YSFC file too small for header and directory";
    return out;
  }

  uint8_t head[kYsfcDirOffset + kYsfcDirEntries * kYsfcDirEntrySize] {};
  if (!ReadStreamAt(f, 0, head, sizeof(head)))
  {
    out.error = "Failed to read YSFC header/directory";
    return out;
  }
  if (std::memcmp(head, "YAMAHA-YSFC", kYsfcMagicLen) != 0)
  {
    out.error = "Not a YAMAHA-YSFC container";
    return out;
  }

  struct DirEntry
  {
    char tag[5] {};
    uint64_t offset = 0;
  };
  std::vector<DirEntry> entries;
  std::vector<uint64_t> allOffsets;
  for (size_t i = 0; i < kYsfcDirEntries; ++i)
  {
    const uint8_t* e = head + kYsfcDirOffset + i * kYsfcDirEntrySize;
    if (e[0] == 0xFF && e[1] == 0xFF && e[2] == 0xFF && e[3] == 0xFF)
      continue;
    const uint32_t off32 = RdU32BE(e + 4);
    if (off32 == 0xFFFFFFFFu || (uint64_t) off32 >= fileSize)
      continue;
    DirEntry de;
    std::memcpy(de.tag, e, 4);
    de.tag[4] = '\0';
    de.offset = (uint64_t) off32;
    entries.push_back(de);
    allOffsets.push_back(de.offset);
  }
  if (entries.empty())
  {
    out.error = "YSFC directory has no chunk entries";
    return out;
  }
  std::sort(allOffsets.begin(), allOffsets.end());

  auto chunkEndFor = [&](uint64_t off) -> uint64_t {
    auto it = std::upper_bound(allOffsets.begin(), allOffsets.end(), off);
    return (it != allOffsets.end()) ? *it : fileSize;
  };

  /* 1. Optional EPFM index pass for fallback performance names (small chunk). */
  std::vector<std::string> epfmNames;
  for (const DirEntry& de : entries)
  {
    if (std::memcmp(de.tag, "EPFM", 4) != 0)
      continue;
    const uint64_t end = chunkEndFor(de.offset);
    uint8_t pre[kYsfcChunkPrefix] {};
    if (!ReadStreamAt(f, de.offset, pre, sizeof(pre)))
      break;
    if (std::memcmp(pre, "EPFM", 4) != 0)
      break;
    const uint32_t total = RdU32BE(pre + 4);
    const uint32_t count = RdU32BE(pre + 8);
    const uint64_t recEnd = std::min<uint64_t>(de.offset + 8ull + total, end);
    uint64_t p = de.offset + kYsfcChunkPrefix;
    for (uint32_t r = 0; r < count && p + 8 <= recEnd; ++r)
    {
      uint8_t hdr[8] {};
      if (!ReadStreamAt(f, p, hdr, sizeof(hdr)))
        break;
      const uint32_t plen = RdU32BE(hdr + 4);
      const uint64_t payAt = p + 8;
      if (std::memcmp(hdr, "Entr", 4) != 0 || payAt + plen > recEnd)
        break;
      std::string nm;
      if (plen > 0x1Au)
      {
        const size_t cap = std::min<size_t>((size_t) (plen - 0x1Au), 128u);
        std::vector<uint8_t> nb(cap, 0);
        if (ReadStreamAt(f, payAt + 0x1Au, nb.data(), cap))
          nm = CleanEpfmName(TrimAscii(nb.data(), cap));
      }
      epfmNames.push_back(std::move(nm));
      p = payAt + plen;
    }
    break;
  }

  /* 2. Stream DPFM records ONLY — never touch DWIM/DWFM/DLST audio! */
  bool foundDpfm = false;
  std::vector<uint8_t> recBuf;
  for (const DirEntry& de : entries)
  {
    if (std::memcmp(de.tag, "DPFM", 4) != 0)
      continue;
    foundDpfm = true;
    const uint64_t end = chunkEndFor(de.offset);
    uint8_t pre[kYsfcChunkPrefix] {};
    if (!ReadStreamAt(f, de.offset, pre, sizeof(pre)))
    {
      out.error = "Failed to read YSFC DPFM chunk header";
      return out;
    }
    if (std::memcmp(pre, "DPFM", 4) != 0)
    {
      out.error = "YSFC DPFM chunk tag mismatch";
      return out;
    }
    const uint32_t total = RdU32BE(pre + 4);
    const uint32_t count = RdU32BE(pre + 8);
    const uint64_t recEnd = std::min<uint64_t>(de.offset + 8ull + total, end);
    uint64_t p = de.offset + kYsfcChunkPrefix;

    for (uint32_t r = 0; r < count && p + 8 <= recEnd; ++r)
    {
      uint8_t hdr[8] {};
      if (!ReadStreamAt(f, p, hdr, sizeof(hdr)))
        break;
      const uint32_t dataLen = RdU32BE(hdr + 4);
      const uint64_t bodyAt = p + 8;
      if (std::memcmp(hdr, "Data", 4) != 0 || bodyAt + dataLen > recEnd)
        break;

      /* DPFM body starts with Record 0's u32be prefix (21) + 21-byte name, i.e., a full .pfm blob. */
      if (dataLen >= kPfmPartTableOff + kPfmPartStride && dataLen <= kMaxSinglePerfBytes)
      {
        recBuf.resize(dataLen);
        if (ReadStreamAt(f, bodyAt, recBuf.data(), dataLen))
        {
          const std::string fallback = (r < epfmNames.size()) ? epfmNames[r] : std::string {};
          FmxPerfEntry perf;
          bool validPfm = false;
          const bool hasFmx = ParsePfmBlob(recBuf.data(), recBuf.size(), (int) r, fallback, perf, validPfm);
          RecordPerformanceResult(out, perf, hasFmx, validPfm);
        }
      }
      p = bodyAt + dataLen;
    }
    break;
  }

  if (!foundDpfm)
  {
    out.error = "YSFC container has no DPFM performance chunk";
    return out;
  }

  out.ok = true;
  return out;
}

inline ScanResult ScanYsfcBuffer(const uint8_t* data, size_t len, const std::string& hint)
{
  ScanResult out;
  const std::string ext = UpperExtWithDot(hint);
  out.formatLabel = ext.empty() ? "Yamaha YSFC" : ("Yamaha YSFC (" + ext + ")");

  if (len < kYsfcDirOffset + kYsfcDirEntries * kYsfcDirEntrySize)
  {
    out.error = "YSFC buffer too small for header and directory";
    return out;
  }

  struct DirEntry
  {
    char tag[5] {};
    size_t offset = 0;
  };
  std::vector<DirEntry> entries;
  std::vector<size_t> allOffsets;
  for (size_t i = 0; i < kYsfcDirEntries; ++i)
  {
    const uint8_t* e = data + kYsfcDirOffset + i * kYsfcDirEntrySize;
    if (e[0] == 0xFF && e[1] == 0xFF && e[2] == 0xFF && e[3] == 0xFF)
      continue;
    const uint32_t off32 = RdU32BE(e + 4);
    if (off32 == 0xFFFFFFFFu || (size_t) off32 >= len)
      continue;
    DirEntry de;
    std::memcpy(de.tag, e, 4);
    de.tag[4] = '\0';
    de.offset = (size_t) off32;
    entries.push_back(de);
    allOffsets.push_back(de.offset);
  }
  if (entries.empty())
  {
    out.error = "YSFC directory has no chunk entries";
    return out;
  }
  std::sort(allOffsets.begin(), allOffsets.end());

  auto chunkEndFor = [&](size_t off) -> size_t {
    auto it = std::upper_bound(allOffsets.begin(), allOffsets.end(), off);
    return (it != allOffsets.end()) ? *it : len;
  };

  std::vector<std::string> epfmNames;
  for (const DirEntry& de : entries)
  {
    if (std::memcmp(de.tag, "EPFM", 4) != 0)
      continue;
    const size_t end = chunkEndFor(de.offset);
    if (de.offset + kYsfcChunkPrefix > end || std::memcmp(data + de.offset, "EPFM", 4) != 0)
      break;
    const uint32_t total = RdU32BE(data + de.offset + 4);
    const uint32_t count = RdU32BE(data + de.offset + 8);
    const size_t recEnd = std::min<size_t>(de.offset + 8u + (size_t) total, end);
    size_t p = de.offset + kYsfcChunkPrefix;
    for (uint32_t r = 0; r < count && p + 8u <= recEnd; ++r)
    {
      if (std::memcmp(data + p, "Entr", 4) != 0)
        break;
      const uint32_t plen = RdU32BE(data + p + 4);
      const size_t payAt = p + 8u;
      if (payAt + plen > recEnd)
        break;
      std::string nm;
      if (plen > 0x1Au)
        nm = CleanEpfmName(TrimAscii(data + payAt + 0x1Au, std::min<size_t>(plen - 0x1Au, 128u)));
      epfmNames.push_back(std::move(nm));
      p = payAt + plen;
    }
    break;
  }

  bool foundDpfm = false;
  for (const DirEntry& de : entries)
  {
    if (std::memcmp(de.tag, "DPFM", 4) != 0)
      continue;
    foundDpfm = true;
    const size_t end = chunkEndFor(de.offset);
    if (de.offset + kYsfcChunkPrefix > end || std::memcmp(data + de.offset, "DPFM", 4) != 0)
    {
      out.error = "YSFC DPFM chunk header invalid";
      return out;
    }
    const uint32_t total = RdU32BE(data + de.offset + 4);
    const uint32_t count = RdU32BE(data + de.offset + 8);
    const size_t recEnd = std::min<size_t>(de.offset + 8u + (size_t) total, end);
    size_t p = de.offset + kYsfcChunkPrefix;
    for (uint32_t r = 0; r < count && p + 8u <= recEnd; ++r)
    {
      if (std::memcmp(data + p, "Data", 4) != 0)
        break;
      const uint32_t dataLen = RdU32BE(data + p + 4);
      const size_t bodyAt = p + 8u;
      if (bodyAt + dataLen > recEnd)
        break;
      if (dataLen >= kPfmPartTableOff + kPfmPartStride)
      {
        const std::string fallback = (r < epfmNames.size()) ? epfmNames[r] : std::string {};
        FmxPerfEntry perf;
        bool validPfm = false;
        const bool hasFmx = ParsePfmBlob(data + bodyAt, dataLen, (int) r, fallback, perf, validPfm);
        RecordPerformanceResult(out, perf, hasFmx, validPfm);
      }
      p = bodyAt + dataLen;
    }
    break;
  }

  if (!foundDpfm)
  {
    out.error = "YSFC container has no DPFM performance chunk";
    return out;
  }

  out.ok = true;
  return out;
}

inline ScanResult ScanPChdBuffer(const uint8_t* data, size_t len, const std::string& hint)
{
  ScanResult out;
  const std::string ext = UpperExtWithDot(hint);
  out.formatLabel = ext.empty() ? "Montage PChd Container" : ("Montage PChd (" + ext + ")");

  if (len < 12u || std::memcmp(data, "PChd", 4) != 0)
  {
    out.error = "Not a PChd/Entr container";
    return out;
  }
  if (RdU32BE(data + 4) != 4u)
  {
    out.error = "Unexpected PChd element size";
    return out;
  }
  const uint32_t count = RdU32BE(data + 8);
  size_t p = 12u;

  for (uint32_t i = 0; i < count && p + 8u <= len; ++i)
  {
    if (std::memcmp(data + p, "Entr", 4) != 0)
    {
      out.error = "Missing Entr marker at record " + std::to_string(i);
      return out;
    }
    const uint32_t plen = RdU32BE(data + p + 4);
    p += 8u;
    if (p + plen > len)
    {
      out.error = "Truncated Entr payload at record " + std::to_string(i);
      return out;
    }

    const uint8_t* pay = data + p;
    std::string fallbackName;
    if (plen > 0x13u)
    {
      size_t nend = 0x13u;
      while (nend < plen && pay[nend] != 0u)
        ++nend;
      fallbackName = TrimAscii(pay + 0x13u, nend - 0x13u);
    }

    FmxPerfEntry perf;
    bool validPfm = false;
    bool hasFmx = false;

    /* Candidate A: whole Entr payload is a .pfm blob. */
    hasFmx = ParsePfmBlob(pay, plen, (int) i, fallbackName, perf, validPfm);

    /* Candidate B: .pfm blob begins right after the fixed 0x13-byte Entr header. */
    if (!validPfm && plen > 0x13u)
      hasFmx = ParsePfmBlob(pay + 0x13u, plen - 0x13u, (int) i, fallbackName, perf, validPfm);

    /* Candidate C: .pfm blob begins right after the NUL-terminated name at +0x13. */
    if (!validPfm && plen > 0x14u)
    {
      size_t afterName = 0x13u;
      while (afterName < plen && pay[afterName] != 0u)
        ++afterName;
      if (afterName + 1u < plen)
      {
        ++afterName;
        hasFmx = ParsePfmBlob(pay + afterName, plen - afterName, (int) i, fallbackName, perf, validPfm);
      }
    }

    RecordPerformanceResult(out, perf, hasFmx, validPfm);
    p += plen;
  }

  out.ok = true;
  return out;
}

} // namespace detail

/* Auto-detect Yamaha Montage / Montage M files (header sniff first, extension second).
 * Rejects MIDI SysEx (0xF0) so DX7/Virus .syx files stay on the SysEx librarian path. */
inline bool IsMontageFile(const uint8_t* data, size_t len, const std::string& filenameHint = {})
{
  if (data && len > 0)
  {
    if (data[0] == 0xF0u)
      return false;
    if (len >= detail::kYsfcMagicLen &&
        std::memcmp(data, "YAMAHA-YSFC", detail::kYsfcMagicLen) == 0)
      return true;
    if (len >= 12u && std::memcmp(data, "PChd", 4) == 0)
      return true;
    if (detail::LooksLikePfmHeader(data, len))
      return true;
    if (len >= detail::kPfmHeaderSize && len < detail::kPfmPartTableOff + detail::kPfmPartStride &&
        detail::LooksLikePfmPrefix(data, len))
      return true;
  }
  return detail::HasMontageExtension(filenameHint);
}

inline bool IsMontageFilePath(const std::string& path)
{
  if (path.empty())
    return false;
  std::ifstream f(path, std::ios::binary);
  if (f)
  {
    f.seekg(0, std::ios::end);
    const std::streamoff sz = f.tellg();
    if (sz > 0)
    {
      uint8_t head[512] {};
      const size_t n = (size_t) std::min<std::streamoff>(sz, (std::streamoff) sizeof(head));
      if (detail::ReadStreamAt(f, 0, head, n))
      {
        if (head[0] == 0xF0u)
          return false;
        if (n >= detail::kYsfcMagicLen &&
            std::memcmp(head, "YAMAHA-YSFC", detail::kYsfcMagicLen) == 0)
          return true;
        if (n >= 12u && std::memcmp(head, "PChd", 4) == 0)
          return true;
        if ((uint64_t) sz >= (uint64_t) (detail::kPfmPartTableOff + detail::kPfmPartStride) &&
            n >= detail::kPfmHeaderSize && detail::LooksLikePfmPrefix(head, n))
          return true;
      }
    }
  }
  return detail::HasMontageExtension(path);
}

inline ScanResult ScanBuffer(const uint8_t* data, size_t len, const std::string& filenameHint = {})
{
  ScanResult out;
  if (!data || len == 0)
  {
    out.error = "Empty input buffer";
    return out;
  }

  /* 1. Header sniff first (beats filename extension). */
  if (len >= detail::kYsfcMagicLen && std::memcmp(data, "YAMAHA-YSFC", detail::kYsfcMagicLen) == 0)
    return detail::ScanYsfcBuffer(data, len, filenameHint);

  if (len >= 12u && std::memcmp(data, "PChd", 4) == 0)
    return detail::ScanPChdBuffer(data, len, filenameHint);

  if (detail::LooksLikePfmHeader(data, len))
  {
    out.formatLabel = "Montage M Performance (.pfm)";
    FmxPerfEntry perf;
    bool validPfm = false;
    const bool hasFmx = detail::ParsePfmBlob(data, len, 0, {}, perf, validPfm);
    if (!validPfm)
    {
      out.error = "Invalid .pfm part framing";
      return out;
    }
    detail::RecordPerformanceResult(out, perf, hasFmx, validPfm);
    out.ok = true;
    return out;
  }

  /* 2. Extension second (diagnostic reporting when header sniff did not match). */
  const std::string ext = detail::LowerExt(filenameHint);
  if (ext == "pfm")
  {
    out.formatLabel = "Montage M Performance (.pfm)";
    out.error = "File does not match Montage .pfm structure";
  }
  else if (ext == "y2l" || ext == "y2u" || ext == "y2a")
  {
    out.formatLabel = "Montage M Archive (" + detail::UpperExtWithDot(filenameHint) + ")";
    out.error = "Expected YAMAHA-YSFC or PChd header in " + detail::UpperExtWithDot(filenameHint) + " file";
  }
  else if (ext == "x7l" || ext == "x7u" || ext == "x7a" ||
           ext == "x8l" || ext == "x8u" || ext == "x8a" ||
           ext == "x7p" || ext == "x8p")
  {
    out.formatLabel = "Montage/MODX Container (" + detail::UpperExtWithDot(filenameHint) + ")";
    out.error = "Expected PChd or YAMAHA-YSFC header in " + detail::UpperExtWithDot(filenameHint) + " file";
  }
  else
  {
    out.error = "Unrecognized Yamaha Montage/MODX file format";
  }
  return out;
}

inline ScanResult ScanFile(const std::string& path)
{
  ScanResult out;
  if (path.empty())
  {
    out.error = "Empty file path";
    return out;
  }

  std::ifstream f(path, std::ios::binary);
  if (!f)
  {
    out.error = "Cannot open file: " + path;
    return out;
  }
  f.seekg(0, std::ios::end);
  const std::streamoff endPos = f.tellg();
  if (endPos <= 0)
  {
    out.error = "File is empty: " + path;
    return out;
  }
  const uint64_t fileSize = (uint64_t) endPos;

  /* Sniff header before deciding whether to stream (YSFC) or buffer (PChd / .pfm). */
  uint8_t sniff[16] {};
  const size_t sniffLen = (size_t) std::min<uint64_t>(fileSize, sizeof(sniff));
  if (!detail::ReadStreamAt(f, 0, sniff, sniffLen))
  {
    out.error = "Failed to read header: " + path;
    return out;
  }

  if (sniffLen >= detail::kYsfcMagicLen &&
      std::memcmp(sniff, "YAMAHA-YSFC", detail::kYsfcMagicLen) == 0)
  {
    return detail::ScanYsfcStream(f, fileSize, path);
  }

  if (fileSize > detail::kMaxNonYsfcFileBytes)
  {
    out.error = "Non-YSFC file exceeds maximum supported size (128 MB)";
    return out;
  }

  std::vector<uint8_t> buf((size_t) fileSize);
  if (!detail::ReadStreamAt(f, 0, buf.data(), buf.size()))
  {
    out.error = "Failed to read file: " + path;
    return out;
  }
  return ScanBuffer(buf.data(), buf.size(), path);
}

} // namespace skmontage
