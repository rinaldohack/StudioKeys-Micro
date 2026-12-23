/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

#include "Librarian.h"
#include "../../firmware/src/fmx_types.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

enum class FmPatchKind { None, Dx7Fm, MontageFmx };

struct BayRow
{
  std::string name;
  std::string engine; /* FM, FM-X, ANALOG (legacy FM6 still recognized as DX7 FM) */
  int mono = 0;
  int glide = 0;
  int glmode = 0;
  std::vector<uint8_t> converted;
  std::vector<uint8_t> original;
  /* A Virus TI single dump's whole 256-byte page (page A + B), when the row came from one:
   * `converted` keeps the firmware's 24-byte ANALOG blob, this keeps every byte the desk edits. */
  std::vector<uint8_t> tiPage;
  FmPatchKind fmKind = FmPatchKind::None;
  std::vector<uint8_t> fmxBlob;
  std::string sourcePerf;

  bool IsDx7Exportable() const
  {
    return fmKind == FmPatchKind::Dx7Fm &&
           (converted.size() >= 128u || original.size() >= 128u);
  }

  const char* DisplayBadge() const
  {
    if (fmKind == FmPatchKind::Dx7Fm)
      return "FM";
    if (fmKind == FmPatchKind::MontageFmx)
      return "FM-X";
    return engine.c_str();
  }
};

/*
 * Import bay blobs (plugin format; BayRow::original keeps the source SysEx)
 *
 * FM6 converted — 128 bytes, firmware FM6_PACKED (eng_fm6.c / fm6_pack).
 *   Same wire layout as Yamaha DX7 packed voice. Built from FM6_INIT, then
 *   overlays DX7 name, algorithm, feedback, operators, pitch EG, LFO, transpose.
 *   DX7 voice bulk has no portamento; bay mono/glide default to 0 (optional
 *   format-0x02 function dump in the same buffer can supply bank-wide values).
 *
 * ANALOG converted — 24 bytes: 12× int16 LE
 *   [0] WAVE [1] DTN [2] MIX [3] NOIS [4] CUT [5] RES
 *   [6] DRV  [7] KTR [8] ATK [9] DEC [10] SUS [11] REL
 *   (P_E0..P_E7 + amp ADSR). DTN/KTR are bipolar (0 center = 64 on Virus).
 *
 * Virus TI / Access single-dump map (page A+B = 256 bytes)
 *   Classic B/C: F0 00 20 33 01 dd 10 bb ss [256] cs F7  → pages at +9
 *   TI ~524:     same Access id; page A at abs msg+8 (A5 porta @ 0x0D,
 *                name B112 @ 0xF8 per TI captures / waf80 + redconfetti).
 *
 *   Page-A/B index → ANALOG 12-param window (for legacy 12-param-only fallback on export;
 *   when BayRow::tiPage / LibPatch::tiPage or a full single dump in original is present,
 *   ExportVirus preserves all 256 bytes verbatim instead of calling AnalogToVirusPages):
 *     A5  Portamento Time     → glide
 *     A17 Osc1 Shape          → WAVE hint
 *     A26 Osc2 Detune         → DTN (store as value−64)
 *     A28 Osc2 Sync           → WAVE=6 when set
 *     A33 Osc Balance         → MIX
 *     A37 Noise Volume        → NOIS
 *     A38 Ringmod Volume      → (InfeKt RING_VOL; classic Virus B/C offset, not TI A50)
 *     A40 Cutoff              → CUT
 *     A42 Filter1 Resonance   → RES
 *     A46 Filter1 Keyfollow   → KTR (value−64)
 *     A49 Saturation Curve    → DRV (0..6 scaled)
 *     A59 Amp Attack          → ATK
 *     A60 Amp Decay           → DEC
 *     A61 Amp Sustain         → SUS
 *     A63 Amp Release         → REL  (A62 sustain-time skipped)
 *     A94 Key Mode            → mono (0=poly, 1..4=mono)
 *     A97..A100               → Unison (Mode, Detune, Spread, Phase; classic B/C)
 *     A101..A102              → Input Mode, Input Select (classic B/C)
 *     B1                      → Arp Mode (InfeKt B_ARP; classic B/C offset, not TI B15)
 *     B112..B121              → patch name
 */

/** Plugin ANALOG blob: 12× int16 LE = WAVE DTN MIX NOIS CUT RES DRV KTR ATK DEC SUS REL */
inline void AnalogBlobPack(std::vector<uint8_t>& out, const int16_t p[12])
{
  out.resize(24);
  for (int i = 0; i < 12; ++i)
  {
    out[(size_t) i * 2] = (uint8_t) (p[i] & 0xFF);
    out[(size_t) i * 2 + 1] = (uint8_t) ((p[i] >> 8) & 0xFF);
  }
}

inline bool AnalogBlobUnpack(const std::vector<uint8_t>& in, int16_t p[12])
{
  if (in.size() < 24)
    return false;
  for (int i = 0; i < 12; ++i)
    p[i] = (int16_t) (in[(size_t) i * 2] | (in[(size_t) i * 2 + 1] << 8));
  return true;
}

namespace skimport {
namespace {

constexpr uint8_t kFm6Init[128] = {
  99, 99, 99, 99, 99, 99, 99, 0, 39, 0, 0, 0, 56, 0, 0, 2, 0, 99, 99, 99, 99, 99, 99, 99, 0, 39, 0,
  0, 0, 56, 0, 0, 2, 0, 99, 99, 99, 99, 99, 99, 99, 0, 39, 0, 0, 0, 56, 0, 0, 2, 0, 99, 99, 99, 99,
  99, 99, 99, 0, 39, 0, 0, 0, 56, 0, 0, 2, 0, 99, 99, 99, 99, 99, 99, 99, 0, 39, 0, 0, 0, 56, 0, 0,
  2, 0, 99, 99, 99, 99, 99, 99, 99, 0, 39, 0, 0, 0, 56, 0, 99, 2, 0, 99, 99, 99, 99, 50, 50, 50, 50,
  0, 8, 35, 0, 0, 0, 49, 24, 73, 78, 73, 84, 32, 86, 79, 73, 67, 69};

inline void FillVirusInitPages(uint8_t page[256])
{
  std::memset(page, 0, 256);
  page[10] = 64;
  page[17] = 64;
  page[18] = 127;
  page[21] = 32;
  page[22] = 64;
  page[23] = 127;
  page[31] = 32;
  page[33] = 64;
  page[36] = 127;
  page[40] = 90;
  page[41] = 64;
  page[42] = 30;
  page[46] = 64;
  page[47] = 64;
  page[48] = 64;
  page[55] = 64;
  page[56] = 127;
  page[57] = 64;
  page[58] = 40;
  page[59] = 10;
  page[60] = 70;
  page[61] = 90;
  page[62] = 64;
  page[63] = 60;
  page[91] = 100;
  page[93] = 64;
  static const char kInitName[10] = {'-', 'I', 'N', 'I', 'T', '-', ' ', ' ', ' ', ' '};
  std::memcpy(page + 128 + 112, kInitName, 10);
}

inline uint8_t Clamp7(int v)
{
  if (v < 0)
    return 0;
  if (v > 127)
    return 127;
  return (uint8_t) v;
}

inline int16_t Clamp16(int v, int lo, int hi)
{
  if (v < lo)
    return (int16_t) lo;
  if (v > hi)
    return (int16_t) hi;
  return (int16_t) v;
}

inline std::string TrimName(const char* nm, int n)
{
  std::string s;
  for (int i = 0; i < n; ++i)
  {
    char c = nm[i];
    if (c < 32 || c > 126)
      c = ' ';
    s.push_back(c);
  }
  while (!s.empty() && s.back() == ' ')
    s.pop_back();
  return s;
}

inline void Dx7ToFm6Packed(const uint8_t* dx7, uint8_t* out)
{
  std::memcpy(out, kFm6Init, 128);
  for (int k = 0; k < 6; ++k)
  {
    const uint8_t* s = dx7 + k * 17;
    uint8_t* d = out + k * 17;
    for (int i = 0; i < 17; ++i)
      d[i] = s[i] & 0x7F;
  }
  for (int i = 102; i < 118; ++i)
    out[i] = dx7[i] & 0x7F;
  out[110] &= 31;
  out[111] = (uint8_t) ((dx7[111] & 7) | (dx7[111] & 8));
  for (int i = 0; i < 10; ++i)
  {
    uint8_t c = dx7[118 + i] & 0x7F;
    out[118 + i] = (c < 32 || c > 126) ? (uint8_t) ' ' : c;
  }
}

/* Exact DX7 128-byte packed (VBLK) -> 155-byte unpacked (VCED) matching firmware eng_fm6.c fm6_unpack. */
inline void Dx7Unpack128To155(const uint8_t packed[128], uint8_t out[155])
{
  static const uint8_t kOpMax[21] = {
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 3, 3, 7, 3, 7, 99, 1, 31, 99, 14};
  static const uint8_t kVoiceMax[19] = {
    99, 99, 99, 99, 99, 99, 99, 99, 31, 7, 1, 99, 99, 99, 99, 1, 5, 7, 48};

  for (int k = 0; k < 6; ++k)
  {
    const uint8_t* o = packed + k * 17;
    uint8_t* d = out + k * 21;
    for (int i = 0; i < 11; ++i)
      d[i] = o[i] & 0x7Fu;
    d[11] = o[11] & 3u;               /* LC */
    d[12] = (o[11] >> 2) & 3u;        /* RC */
    d[13] = o[12] & 7u;               /* RS */
    d[14] = o[13] & 3u;               /* AMS */
    d[15] = (o[13] >> 2) & 7u;        /* KVS */
    d[16] = o[14] & 0x7Fu;            /* OL */
    d[17] = o[15] & 1u;               /* MODE */
    d[18] = (o[15] >> 1) & 31u;       /* FC */
    d[19] = o[16] & 0x7Fu;            /* FF */
    d[20] = (o[12] >> 3) & 15u;       /* DET */
    for (int i = 0; i < 21; ++i)
      if (d[i] > kOpMax[i])
        d[i] = kOpMax[i];
  }
  for (int i = 0; i < 9; ++i)
    out[126 + i] = packed[102 + i] & 0x7Fu; /* PR1..4, PL1..4, ALG */
  out[134] &= 31u;
  out[135] = packed[111] & 7u;              /* FB */
  out[136] = (packed[111] >> 3) & 1u;       /* OKS */
  for (int i = 0; i < 4; ++i)
    out[137 + i] = packed[112 + i] & 0x7Fu; /* LFS, LFD, LPMD, LAMD */
  out[141] = packed[116] & 1u;              /* LKS */
  out[142] = (packed[116] >> 1) & 7u;       /* LFW */
  out[143] = (packed[116] >> 4) & 7u;       /* LPMS */
  out[144] = packed[117] & 0x7Fu;           /* TRNSP */
  for (int i = 0; i < 19; ++i)
    if (out[126 + i] > kVoiceMax[i])
      out[126 + i] = kVoiceMax[i];
  for (int i = 0; i < 10; ++i)
  {
    const uint8_t c = packed[118 + i] & 0x7Fu;
    out[145 + i] = (c < 32u || c > 126u) ? (uint8_t) ' ' : c;
  }
}

/* Exact DX7 155-byte unpacked (VCED) -> 128-byte packed (VBLK) matching firmware eng_fm6.c fm6_pack. */
inline void Dx7Pack155To128(const uint8_t voice[155], uint8_t packed[128])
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

inline bool IsFmxBlob(const std::vector<uint8_t>& blob) noexcept
{
  if (blob.size() < 4u)
    return false;
  uint32_t magic = 0;
  std::memcpy(&magic, blob.data(), 4u);
  return magic == FMX_MAGIC;
}

inline bool IsDx7LibPatch(const LibPatch& p) noexcept
{
  if (p.engine == "FM-X" || IsFmxBlob(p.blob) || IsFmxBlob(p.original))
    return false;
  return p.engine == "FM" || p.engine == "FM6";
}

inline bool FindDx7Porta(const uint8_t* data, size_t n, int* mono, int* glide)
{
  *mono = 0;
  *glide = 0;
  for (size_t i = 0; i + 8 < n; ++i)
  {
    if (data[i] != 0xF0 || data[i + 1] != 0x43)
      continue;
    const uint8_t fmt = data[i + 3];
    if (fmt == 0x09 || fmt == 0x00)
      continue;
    if (fmt == 0x02 && i + 10 < n)
    {
      size_t j = i + 4;
      while (j < n && data[j] != 0xF7)
        ++j;
      if (j > i + 6)
      {
        const uint8_t* body = data + i + 6;
        if (body + 1 < data + j)
        {
          *mono = body[0] > 0 ? 1 : 0;
          *glide = body[1] & 0x7F;
          return true;
        }
      }
    }
  }
  return false;
}

inline int VirusWaveFromPage(const uint8_t* a)
{
  if (a[28] & 1)
    return 6;
  const int shape = a[17];
  if (shape < 32)
    return 3;
  if (shape > 96)
    return 1;
  return 0;
}

inline void VirusPagesToAnalog(const uint8_t* page, int16_t an[12], int* mono, int* glide,
                               std::string* name)
{
  const uint8_t* a = page;
  const uint8_t* b = page + 128;
  an[0] = (int16_t) VirusWaveFromPage(a);
  an[1] = Clamp16((int) a[26] - 64, -64, 63);
  an[2] = a[33];
  an[3] = a[37];
  an[4] = a[40];
  an[5] = a[42];
  an[6] = Clamp7((int) a[49] * 21);
  an[7] = Clamp16((int) a[46] - 64, -64, 63);
  an[8] = a[59];
  an[9] = a[60];
  an[10] = a[61];
  an[11] = a[63];
  *mono = a[94] > 0 ? 1 : 0;
  *glide = a[5];
  *name = TrimName(reinterpret_cast<const char*>(b + 112), 10);
  if (name->empty())
    *name = "Virus TI";
}

inline bool ExtractVirusSinglePage(const uint8_t* data, size_t n, uint8_t out[256])
{
  if (!data || !out || n < 9 + 256 + 2)
    return false;
  if (data[0] != 0xF0 || data[1] != 0x00 || data[2] != 0x20 || data[3] != 0x33)
    return false;
  if (data[4] != 0x01 || data[6] != 0x10)
    return false;
  size_t end = 1;
  while (end < n && data[end] != 0xF7)
    ++end;
  if (end >= n)
    return false;
  const size_t msgLen = end + 1;
  const size_t pageOff = msgLen >= 520 ? 8u : 9u;
  if (pageOff + 256u > end)
    return false;
  std::memcpy(out, data + pageOff, 256u);
  return true;
}

inline void WriteVirusName(uint8_t page[256], const std::string& name)
{
  char nm[10];
  std::memset(nm, ' ', 10);
  for (size_t i = 0; i < name.size() && i < 10; ++i)
  {
    const char c = name[i];
    nm[i] = (c < 32 || c > 126) ? ' ' : c;
  }
  std::memcpy(page + 128 + 112, nm, 10);
}

inline void AnalogToVirusPages(const int16_t an[12], const std::string& name, int mono, int glide,
                               uint8_t page[256])
{
  FillVirusInitPages(page);
  page[5] = Clamp7(glide);
  page[17] = an[0] == 1 ? 110 : an[0] == 3 ? 16 : 64;
  page[26] = Clamp7((int) an[1] + 64);
  page[28] = an[0] == 6 ? 1 : 0;
  page[33] = Clamp7(an[2]);
  page[37] = Clamp7(an[3]);
  page[40] = Clamp7(an[4]);
  page[42] = Clamp7(an[5]);
  page[49] = (uint8_t) (Clamp7(an[6]) / 21);
  if (page[49] > 6)
    page[49] = 6;
  page[46] = Clamp7((int) an[7] + 64);
  page[59] = Clamp7(an[8]);
  page[60] = Clamp7(an[9]);
  page[61] = Clamp7(an[10]);
  page[63] = Clamp7(an[11]);
  page[94] = mono ? 1 : 0;
  WriteVirusName(page, name);
}

} // namespace
} // namespace skimport

class ImportBay
{
public:
  const std::vector<BayRow>& Rows() const { return mRows; }

  /** DX7 32-voice bulk (F0 43 0n 09 20 00 [4096] sum F7) AND
   *  DX7 single-voice SysEx (F0 43 0n 00 01 1B [155] sum F7). */
  int LoadDx7Bulk(const uint8_t* data, size_t n)
  {
    if (!data || n < 6 + 128)
      return 0;
    int bankMono = 0, bankGlide = 0;
    skimport::FindDx7Porta(data, n, &bankMono, &bankGlide);

    int count = 0;
    size_t off = 0;
    while (off + 6 < n)
    {
      if (data[off] != 0xF0 || data[off + 1] != 0x43 || (data[off + 2] & 0xF0u) != 0x00u)
      {
        ++off;
        continue;
      }

      const uint8_t fmt = data[off + 3];
      const uint8_t msb = data[off + 4];
      const uint8_t lsb = data[off + 5];

      /* DX7 32-voice bulk: format 0x09, count 0x20 0x00 (4096 bytes). */
      if (fmt == 0x09 && msb == 0x20)
      {
        const uint8_t* body = data + off;
        const size_t remain = n - off;
        size_t voiceOff = 6;
        for (int v = 0; v < 32 && voiceOff + 128 <= remain; ++v)
        {
          BayRow row;
          char nm[11] {};
          std::memcpy(nm, body + voiceOff + 118, 10);
          row.name = skimport::TrimName(nm, 10);
          if (row.name.empty())
            row.name = "DX7 " + std::to_string(v + 1);
          row.engine = "FM";
          row.fmKind = FmPatchKind::Dx7Fm;
          row.mono = bankMono;
          row.glide = bankGlide;
          row.glmode = 0;
          row.converted.resize(128);
          skimport::Dx7ToFm6Packed(body + voiceOff, row.converted.data());
          row.original.assign(body + voiceOff, body + voiceOff + 128);
          mRows.push_back(std::move(row));
          voiceOff += 128;
          ++count;
        }
        size_t end = off + voiceOff;
        while (end < n && data[end] != 0xF7)
          ++end;
        off = (end < n) ? end + 1 : n;
        continue;
      }

      /* DX7 single-voice SysEx: format 0x00, count 0x01 0x1B (155 bytes). */
      if (fmt == 0x00 && msb == 0x01 && lsb == 0x1B && off + 6u + 155u <= n)
      {
        const uint8_t* voice155 = data + off + 6u;
        uint8_t packed[128] {};
        skimport::Dx7Pack155To128(voice155, packed);

        BayRow row;
        char nm[11] {};
        std::memcpy(nm, voice155 + 145, 10);
        row.name = skimport::TrimName(nm, 10);
        if (row.name.empty())
          row.name = "DX7 Voice";
        row.engine = "FM";
        row.fmKind = FmPatchKind::Dx7Fm;
        row.mono = bankMono;
        row.glide = bankGlide;
        row.glmode = 0;
        row.converted.resize(128);
        skimport::Dx7ToFm6Packed(packed, row.converted.data());
        row.original.assign(row.converted.begin(), row.converted.end());
        mRows.push_back(std::move(row));
        ++count;

        size_t end = off + 6u + 155u;
        while (end < n && data[end] != 0xF7)
          ++end;
        off = (end < n) ? end + 1 : n;
        continue;
      }

      ++off;
    }
    return count;
  }

  /** Add a Yamaha Montage M FM-X part into the Import Bay. Returns new row index. */
  int AddFmxPart(const std::string& displayName, const fmx_patch_t& patch,
                 const std::string& sourcePerf = {})
  {
    BayRow row;
    row.name = displayName;
    if (row.name.empty())
      row.name = skimport::TrimName(patch.name, (int) FMX_NAME_LEN);
    if (row.name.empty())
      row.name = "FM-X Part";
    row.engine = "FM-X";
    row.fmKind = FmPatchKind::MontageFmx;
    row.sourcePerf = sourcePerf;
    row.fmxBlob = ExportFmxPatch(patch);
    row.converted = row.fmxBlob;
    mRows.push_back(std::move(row));
    return (int) (mRows.size() - 1u);
  }

  /** Access Virus TI / classic singles (multi-buffer OK) → ANALOG bay rows. */
  int LoadVirusTi(const uint8_t* data, size_t n)
  {
    if (!data || n < 4)
      return 0;
    int count = 0;
    size_t off = 0;
    while (off + 8 < n)
    {
      if (data[off] != 0xF0)
      {
        ++off;
        continue;
      }
      if (off + 7 >= n || data[off + 1] != 0x00 || data[off + 2] != 0x20 || data[off + 3] != 0x33)
      {
        ++off;
        continue;
      }
      size_t end = off + 1;
      while (end < n && data[end] != 0xF7)
        ++end;
      if (end >= n)
        break;
      const size_t msgLen = end - off + 1;
      if (msgLen >= 9 && data[off + 4] == 0x01 && data[off + 6] == 0x10)
      {
        const uint8_t* page = nullptr;
        if (msgLen >= 520)
        {
          if (off + 8 + 256 <= end)
            page = data + off + 8;
        }
        else if (msgLen >= 9 + 256 + 2)
        {
          page = data + off + 9;
        }
        if (page)
        {
          BayRow row;
          int16_t an[12];
          skimport::VirusPagesToAnalog(page, an, &row.mono, &row.glide, &row.name);
          row.engine = "ANALOG";
          row.glmode = 0;
          AnalogBlobPack(row.converted, an);
          row.tiPage.assign(page, page + 256);
          row.original.assign(data + off, data + end + 1);
          mRows.push_back(std::move(row));
          ++count;
        }
      }
      off = end + 1;
    }
    if (count == 0 && data[0] == 0xF0 && data[1] == 0x00 && data[2] == 0x20 && data[3] == 0x33)
    {
      /* Short / partial Access message: one default ANALOG row (demo button). */
      BayRow row;
      row.name = "Virus TI Import";
      row.engine = "ANALOG";
      uint8_t page[256];
      skimport::FillVirusInitPages(page);
      /* If a short demo stuffed a 128-byte page after a classic header, overlay it. */
      if (n >= 9 + 128 && data[6] == 0x10)
      {
        std::memcpy(page, data + 9, 128);
        if (n >= 9 + 256)
          std::memcpy(page + 128, data + 9 + 128, 128);
      }
      int16_t an[12];
      skimport::VirusPagesToAnalog(page, an, &row.mono, &row.glide, &row.name);
      if (row.name == "-INIT-" || row.name.empty())
        row.name = "Virus TI Import";
      AnalogBlobPack(row.converted, an);
      row.tiPage.assign(page, page + 256);
      row.original.assign(data, data + n);
      mRows.push_back(std::move(row));
      return 1;
    }
    return count;
  }

  LibPatch StoreRow(size_t i, LibKind kind) const
  {
    LibPatch p;
    if (i >= mRows.size())
      return p;
    const BayRow& r = mRows[i];
    p.name = r.name;
    p.kind = kind;
    p.engine = r.engine;
    p.mono = r.mono;
    p.glide = r.glide;
    p.glmode = r.glmode;
    p.blob = (r.fmKind == FmPatchKind::MontageFmx && !r.fmxBlob.empty()) ? r.fmxBlob : r.converted;
    p.original = r.original;
    p.tiPage = r.tiPage;
    return p;
  }

  /** Export a 128-byte packed DX7 voice as valid 163-byte DX7 single-voice SysEx:
   *  F0 43 00 00 01 1B [155 unpacked VCED bytes] sum F7. */
  static std::vector<uint8_t> ExportDx7PackedVoice(const uint8_t packed128[128])
  {
    std::vector<uint8_t> out;
    if (!packed128)
      return out;
    uint8_t voice155[155] {};
    skimport::Dx7Unpack128To155(packed128, voice155);
    out.reserve(6u + 155u + 2u);
    out.push_back(0xF0);
    out.push_back(0x43);
    out.push_back(0x00);
    out.push_back(0x00);
    out.push_back(0x01);
    out.push_back(0x1B);
    out.insert(out.end(), voice155, voice155 + 155u);
    unsigned sum = 0;
    for (size_t i = 0; i < 155u; ++i)
      sum += voice155[i];
    out.push_back((uint8_t) ((128u - (sum & 0x7Fu)) & 0x7Fu));
    out.push_back(0xF7);
    return out;
  }

  /** Export an FM-X patch to a binary .fmx blob (exact fmx_patch_t with FMX1 magic/ver). */
  static std::vector<uint8_t> ExportFmxPatch(const fmx_patch_t& patch)
  {
    fmx_patch_t copy = patch;
    copy.magic = FMX_MAGIC;
    copy.ver = FMX_VER;
    std::vector<uint8_t> out(sizeof(fmx_patch_t));
    std::memcpy(out.data(), &copy, sizeof(fmx_patch_t));
    return out;
  }

  std::vector<uint8_t> ExportDx7Voice(const LibPatch& p) const
  {
    if (!skimport::IsDx7LibPatch(p))
      return {};
    uint8_t packed[128];
    if (!p.original.empty() && p.original.size() >= 128)
      std::memcpy(packed, p.original.data(), 128);
    else if (p.blob.size() >= 128)
      std::memcpy(packed, p.blob.data(), 128);
    else
      return {};
    return ExportDx7PackedVoice(packed);
  }

  std::vector<uint8_t> ExportVirus(const LibPatch& p) const
  {
    if (p.engine != "ANALOG")
      return {};
    uint8_t page[256];
    if (p.tiPage.size() == 256u)
    {
      std::memcpy(page, p.tiPage.data(), 256u);
      if (!p.name.empty() && p.name != "Virus TI")
        skimport::WriteVirusName(page, p.name);
    }
    else if (skimport::ExtractVirusSinglePage(p.original.data(), p.original.size(), page))
    {
      if (!p.name.empty() && p.name != "Virus TI")
        skimport::WriteVirusName(page, p.name);
    }
    else
    {
      int16_t an[12] = {0, 0, 64, 0, 90, 30, 0, 0, 10, 70, 90, 60};
      AnalogBlobUnpack(p.blob, an);
      skimport::AnalogToVirusPages(an, p.name, p.mono, p.glide, page);
    }
    uint8_t device = 0x00;
    if (p.original.size() >= 7 && p.original[0] == 0xF0 && p.original[1] == 0x00
        && p.original[2] == 0x20 && p.original[3] == 0x33)
      device = p.original[5];
    std::vector<uint8_t> out;
    out.reserve(9 + 256 + 2);
    out.push_back(0xF0);
    out.push_back(0x00);
    out.push_back(0x20);
    out.push_back(0x33);
    out.push_back(0x01);
    out.push_back(device);
    out.push_back(0x10);
    out.push_back(0x00);
    out.push_back(0x40);
    out.insert(out.end(), page, page + 256);
    unsigned sum = device + 0x10 + 0x00 + 0x40;
    for (int i = 0; i < 256; ++i)
      sum += page[i];
    out.push_back((uint8_t) (sum & 0x7F));
    out.push_back(0xF7);
    return out;
  }

  /** 32-voice DX7 bulk from librarian FM rows (refuses FM-X rows; pads remaining slots with INIT). */
  std::vector<uint8_t> ExportDx7Bulk(const std::vector<LibPatch>& patches) const
  {
    /* Refuse if any input patch is FM-X, or if zero DX7-exportable patches are provided. */
    size_t dx7Count = 0;
    for (const LibPatch& p : patches)
    {
      if (p.engine == "FM-X" || skimport::IsFmxBlob(p.blob) || skimport::IsFmxBlob(p.original))
        return {};
      if (skimport::IsDx7LibPatch(p))
        ++dx7Count;
    }
    if (dx7Count == 0)
      return {};

    std::vector<uint8_t> out(6 + 128 * 32 + 2, 0);
    out[0] = 0xF0;
    out[1] = 0x43;
    out[2] = 0x00;
    out[3] = 0x09;
    out[4] = 0x20;
    out[5] = 0x00;
    uint8_t init[128], zeros[128] = {};
    skimport::Dx7ToFm6Packed(zeros, init);
    for (int v = 0; v < 32; ++v)
    {
      uint8_t* dst = out.data() + 6 + v * 128;
      std::memcpy(dst, init, 128);
      if ((size_t) v < patches.size() && skimport::IsDx7LibPatch(patches[(size_t) v]))
      {
        const LibPatch& p = patches[(size_t) v];
        if (p.original.size() >= 128)
          std::memcpy(dst, p.original.data(), 128);
        else if (p.blob.size() >= 128)
          std::memcpy(dst, p.blob.data(), 128);
        char nm[10];
        std::memset(nm, ' ', 10);
        for (size_t i = 0; i < p.name.size() && i < 10; ++i)
          nm[i] = p.name[i];
        std::memcpy(dst + 118, nm, 10);
      }
    }
    unsigned sum = 0;
    for (size_t i = 6; i < 6 + 128u * 32u; ++i)
      sum += out[i];
    out[6 + 128 * 32] = (uint8_t) ((128 - (sum & 0x7F)) & 0x7F);
    out[6 + 128 * 32 + 1] = 0xF7;
    return out;
  }

  void Clear() { mRows.clear(); }
  size_t Selected() const { return mSel; }
  void Select(size_t i) { if (i < mRows.size()) mSel = i; }
  void SelectNext() { if (!mRows.empty()) mSel = (mSel + 1) % mRows.size(); }
  void SelectPrev()
  {
    if (mRows.empty())
      return;
    mSel = mSel == 0 ? mRows.size() - 1 : mSel - 1;
  }

private:
  std::vector<BayRow> mRows;
  size_t mSel = 0;
};
