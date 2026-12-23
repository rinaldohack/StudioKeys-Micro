// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
// Unit & integration tests for plugin/StudioKEYS/MontageFmxReader.h and ImportBay.h:
//   - Standalone .pfm (single-part, multi-part FM-X, mixed AWM2/AN-X/Drum skipping, DX CP shift)
//   - PChd/Entr (.X7U/.X8L/.X7P) with payload+0, payload+0x13, and header-sniff-first
//   - YSFC ("YAMAHA-YSFC", .Y2L/.Y2U/.Y2A) streaming EPFM/DPFM while ignoring DWIM audio
//   - Verification of 0-based w30 alg, w30 op level_vel_sens (0..14), unsigned w26/w27 ls depths (0..99)
//   - ImportBay DX7 32-voice bulk + single-voice 155-byte SysEx import/export round-trip
//   - ImportBay AddFmxPart, DisplayBadge(), IsDx7Exportable(), ExportFmxPatch, FM-X DX7 refusal

#include "MontageFmxReader.h"
#include "ImportBay.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

static int gFails = 0;

static void check(const char* what, bool ok)
{
  std::printf("%-72s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok)
    ++gFails;
}

// ---------------------------------------------------------------------------
// Synthetic Montage .pfm / PChd / YSFC builders
// ---------------------------------------------------------------------------

static void PutU32BE(std::vector<uint8_t>& v, uint32_t x)
{
  v.push_back((uint8_t) (x >> 24));
  v.push_back((uint8_t) (x >> 16));
  v.push_back((uint8_t) (x >> 8));
  v.push_back((uint8_t) x);
}

static void PutU32BEAt(std::vector<uint8_t>& v, size_t at, uint32_t x)
{
  v[at + 0] = (uint8_t) (x >> 24);
  v[at + 1] = (uint8_t) (x >> 16);
  v[at + 2] = (uint8_t) (x >> 8);
  v[at + 3] = (uint8_t) x;
}

static void PutU16LE(std::vector<uint8_t>& v, uint16_t x)
{
  v.push_back((uint8_t) (x & 0xFFu));
  v.push_back((uint8_t) (x >> 8));
}

static void PutU16LEAt(std::vector<uint8_t>& v, size_t at, uint16_t x)
{
  v[at + 0] = (uint8_t) (x & 0xFFu);
  v[at + 1] = (uint8_t) (x >> 8);
}

struct SynthFmxSpec
{
  uint16_t common[41] {};
  uint16_t filter[35] {};
  uint16_t ops[8][38] {};

  SynthFmxSpec()
  {
    common[8] = 96;   // pitch_kf_sens
    common[9] = 60;   // pitch_kf_center
    for (int i = 10; i <= 14; ++i)
      common[i] = 50; // PEG levels center
    common[20] = 1;   // PEG range
    common[30] = 68;  // alg 0-based (Init Normal FM-X)
    common[31] = 0;   // feedback
    for (int i = 34; i <= 40; ++i)
      common[i] = 128; // FM Depth/Harmonics/EG/Texture bipolar 0
    filter[0] = 21;   // Thru
    filter[1] = 1023;
    filter[18] = 64;  // FEG depth 0
    for (int i = 13; i <= 17; ++i)
      filter[i] = 128;
    for (int k = 0; k < 8; ++k)
    {
      ops[k][2] = 1;   // coarse
      ops[k][4] = 15;  // detune center
      ops[k][6] = 7;   // pitch vel sens center
      ops[k][10] = 50; // op PEG init
      ops[k][11] = 50; // op PEG atk
      ops[k][30] = 7;  // level vel sens center (0..14)
      ops[k][32] = 3;  // ams
      ops[k][35] = 127;
      ops[k][36] = 127;
      ops[k][37] = 127;
    }
  }
};

struct SynthPartSpec
{
  uint8_t engineTag = 0; // 0=AWM2, 1=Drum, 2=FM-X, 3=AN-X
  std::string name;
  bool enabled = true;
  uint16_t velLow = 1;
  uint16_t velHigh = 127;
  uint16_t noteLow = 0;
  uint16_t noteHigh = 127;
  SynthFmxSpec fmx;
};

static std::vector<uint8_t> BuildSyntheticPfm(const std::string& perfName,
                                              const std::vector<SynthPartSpec>& parts,
                                              size_t extraTailPrelude = 0)
{
  std::vector<uint8_t> buf;
  buf.reserve(6700u + parts.size() * 5765u + 4096u);

  // 0..244: five fixed header records {21, 29, 86, 86, 2}
  static const uint32_t kHLens[5] = {21, 29, 86, 86, 2};
  for (int i = 0; i < 5; ++i)
  {
    PutU32BE(buf, kHLens[i]);
    const size_t start = buf.size();
    buf.resize(start + kHLens[i], 0);
    if (i == 0)
    {
      const size_t n = std::min<size_t>(perfName.size(), 21);
      std::memcpy(buf.data() + start, perfName.data(), n);
    }
    else if (i == 1)
    {
      for (size_t p = 0; p < parts.size() && p < 16u; ++p)
        buf[start + p] = parts[p].enabled ? 1u : 0u;
    }
  }

  // 244..6692: common window (zeros)
  buf.resize(6692u, 0);

  // 6692..6700: part count + aux(1)
  PutU32BE(buf, (uint32_t) parts.size());
  PutU32BE(buf, 1u);

  // Part slots: 5765 bytes each
  static const uint32_t kPLens[5] = {21, 81, 94, 62, 2};
  for (const SynthPartSpec& ps : parts)
  {
    const size_t slotBase = buf.size();
    buf.resize(slotBase + 5765u, 0);
    buf[slotBase] = ps.engineTag;

    size_t cur = slotBase + 1u;
    for (int i = 0; i < 5; ++i)
    {
      PutU32BEAt(buf, cur, kPLens[i]);
      cur += 4u;
      if (i == 0)
      {
        const size_t n = std::min<size_t>(ps.name.size(), 21);
        std::memcpy(buf.data() + cur, ps.name.data(), n);
      }
      else if (i == 1)
      {
        // Part.switches at slot + 30 (byte 0 = Part Switch On/Off)
        buf[cur] = ps.enabled ? 1u : 0u;
      }
      else if (i == 2)
      {
        // PART_WORDS at slot + 115
        PutU16LEAt(buf, cur + 2u * 2u, ps.velLow);
        PutU16LEAt(buf, cur + 3u * 2u, ps.velHigh);
        PutU16LEAt(buf, cur + 4u * 2u, ps.noteLow);
        PutU16LEAt(buf, cur + 5u * 2u, ps.noteHigh);
        PutU16LEAt(buf, cur + 8u * 2u, ps.enabled ? 100u : 0u); // volume
      }
      cur += kPLens[i];
    }
    // Mark first group's u16be 82 length prefix at part+5763 (optional mirror of real .pfm)
    buf[slotBase + 5763u] = 0x00;
    buf[slotBase + 5764u] = 0x52;
  }

  // Optional prelude bytes (simulates "DX CP" detail shift before FM-common)
  for (size_t i = 0; i < extraTailPrelude; ++i)
    buf.push_back(0xAA);

  // Tail: emit one FM-X group per FM-X part in order
  int fmxOrdinal = 0;
  for (const SynthPartSpec& ps : parts)
  {
    if (ps.engineTag != 2u)
      continue;
    if (fmxOrdinal > 0)
      PutU32BE(buf, 82u);
    for (int w = 0; w < 41; ++w)
      PutU16LE(buf, ps.fmx.common[w]);
    PutU32BE(buf, 70u);
    for (int w = 0; w < 35; ++w)
      PutU16LE(buf, ps.fmx.filter[w]);
    PutU32BE(buf, 8u); // separator
    for (int k = 0; k < 8; ++k)
    {
      PutU32BE(buf, 39u);
      for (int z = 0; z < 39; ++z)
        buf.push_back(0);
      PutU32BE(buf, 76u);
      for (int w = 0; w < 38; ++w)
        PutU16LE(buf, ps.fmx.ops[k][w]);
    }
    ++fmxOrdinal;
  }
  return buf;
}

static std::vector<uint8_t> BuildPChd(const std::vector<std::vector<uint8_t>>& payloads)
{
  std::vector<uint8_t> out;
  out.insert(out.end(), {'P', 'C', 'h', 'd'});
  PutU32BE(out, 4u);
  PutU32BE(out, (uint32_t) payloads.size());
  for (const auto& p : payloads)
  {
    out.insert(out.end(), {'E', 'n', 't', 'r'});
    PutU32BE(out, (uint32_t) p.size());
    out.insert(out.end(), p.begin(), p.end());
  }
  return out;
}

static std::vector<uint8_t> BuildYsfc(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& perfs,
                                      size_t dummyDwimBytes)
{
  // Build EPFM chunk
  std::vector<uint8_t> epfm;
  epfm.insert(epfm.end(), {'E', 'P', 'F', 'M'});
  PutU32BE(epfm, 0);
  PutU32BE(epfm, (uint32_t) perfs.size());
  for (size_t i = 0; i < perfs.size(); ++i)
  {
    std::vector<uint8_t> pay(0x1Au, 0);
    PutU32BEAt(pay, 0x0Bu, 0x00400300u);
    PutU32BEAt(pay, 0x14u, (uint32_t) (i + 1u));
    std::string tagged = "P0:" + perfs[i].first + ":" + perfs[i].first;
    pay.insert(pay.end(), tagged.begin(), tagged.end());
    pay.push_back(0);
    epfm.insert(epfm.end(), {'E', 'n', 't', 'r'});
    PutU32BE(epfm, (uint32_t) pay.size());
    epfm.insert(epfm.end(), pay.begin(), pay.end());
  }
  PutU32BEAt(epfm, 4u, (uint32_t) (epfm.size() - 8u));

  // Build DPFM chunk
  std::vector<uint8_t> dpfm;
  dpfm.insert(dpfm.end(), {'D', 'P', 'F', 'M'});
  PutU32BE(dpfm, 0);
  PutU32BE(dpfm, (uint32_t) perfs.size());
  for (const auto& pr : perfs)
  {
    dpfm.insert(dpfm.end(), {'D', 'a', 't', 'a'});
    PutU32BE(dpfm, (uint32_t) pr.second.size());
    dpfm.insert(dpfm.end(), pr.second.begin(), pr.second.end());
  }
  PutU32BEAt(dpfm, 4u, (uint32_t) (dpfm.size() - 8u));

  // Build DWIM dummy waveform chunk (to verify streaming reader ignores DWIM)
  std::vector<uint8_t> dwim;
  if (dummyDwimBytes > 0)
  {
    dwim.insert(dwim.end(), {'D', 'W', 'I', 'M'});
    PutU32BE(dwim, (uint32_t) (4u + 8u + dummyDwimBytes));
    PutU32BE(dwim, 1u);
    dwim.insert(dwim.end(), {'D', 'a', 't', 'a'});
    PutU32BE(dwim, (uint32_t) dummyDwimBytes);
    dwim.resize(dwim.size() + dummyDwimBytes, 0x5Au);
  }

  std::vector<uint8_t> out;
  const char magic[11] = {'Y','A','M','A','H','A','-','Y','S','F','C'};
  out.insert(out.end(), magic, magic + 11);
  out.resize(0x10u, 0);
  const char ver[] = "4.1.2";
  out.insert(out.end(), ver, ver + sizeof(ver));
  out.resize(0x20u, 0);
  PutU32BE(out, 0x60u);
  PutU32BE(out, 0xFFFFFFFFu);
  PutU32BE(out, 0xFFFFFFFFu);
  PutU32BE(out, 0xFFFFFFFFu);
  PutU32BE(out, 0xF1u);
  PutU32BE(out, 0xFFFFFFFFu);
  PutU32BE(out, 0xFFFFFFFFu);
  PutU32BE(out, (uint32_t) epfm.size());

  const uint32_t baseOff = 0x40u + 32u * 8u;
  const uint32_t epfmOff = baseOff;
  const uint32_t dpfmOff = epfmOff + (uint32_t) epfm.size();
  const uint32_t dwimOff = dpfmOff + (uint32_t) dpfm.size();

  auto pushDir = [&](const char tag[4], uint32_t off) {
    out.insert(out.end(), tag, tag + 4);
    PutU32BE(out, off);
  };
  pushDir("EPFM", epfmOff);
  pushDir("DPFM", dpfmOff);
  if (!dwim.empty())
    pushDir("DWIM", dwimOff);
  while (out.size() < baseOff)
    out.push_back(0xFFu);

  out.insert(out.end(), epfm.begin(), epfm.end());
  out.insert(out.end(), dpfm.begin(), dpfm.end());
  out.insert(out.end(), dwim.begin(), dwim.end());
  return out;
}

static bool WriteFileBytes(const std::string& path, const std::vector<uint8_t>& bytes)
{
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f)
    return false;
  f.write(reinterpret_cast<const char*>(bytes.data()), (std::streamsize) bytes.size());
  return f.good();
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void TestStandalonePfm()
{
  // 1. Init Normal (FM-X) anchor + FM Grand Piano anchor
  {
    SynthPartSpec initPart;
    initPart.engineTag = 2;
    initPart.name = "Init Normal (FM-X)";
    initPart.enabled = true;
    initPart.fmx.common[30] = 68; // 0-based!
    initPart.fmx.common[31] = 0;
    initPart.fmx.ops[7][24] = 85;
    const auto pfm = BuildSyntheticPfm("Init Normal (FM-X)", {initPart});

    const skmontage::ScanResult r = skmontage::ScanBuffer(pfm.data(), pfm.size(), "init.pfm");
    check("pfm: Init Normal parses cleanly", r.ok && r.totalPerformances == 1 &&
          r.skippedNonFmxPerformances == 0 && r.totalFmxParts == 1 && r.performances.size() == 1u);
    const auto& pt = r.performances[0].fmxParts[0];
    check("pfm: Init Normal w30 alg=68 (0-based, NOT 67), fb=0, activeOps=1",
          pt.partIndex == 1 && pt.alg == 68 && pt.patch.alg == 68 && pt.patch.feedback == 0 &&
          pt.activeOps == 1 && pt.nonSineMask == 0 && pt.patch.op[7].level == 85 &&
          pt.patch.op[0].level == 0 && pt.patch.magic == FMX_MAGIC);
  }

  // 2. Multi-part mixed performance: AWM2, FM-X (non-sine + bug-regression values), AN-X,
  //    muted FM-X, Drum, FM-X (alg=0 & alg=87 boundaries), plus DX CP tail shift!
  {
    SynthPartSpec p1; p1.engineTag = 0; p1.name = "CFX Piano";
    SynthPartSpec p2; p2.engineTag = 2; p2.name = "FM Bell Pad"; p2.enabled = true;
    p2.noteLow = 36; p2.noteHigh = 96; p2.velLow = 10; p2.velHigh = 120;
    p2.fmx.common[30] = 16; // FM Grand Piano alg (0-based)
    p2.fmx.common[31] = 7;  // feedback
    p2.fmx.common[34] = 128 + 35; // fm_depth = +35
    p2.fmx.common[35] = 128 - 20; // fm_harmonics = -20
    p2.fmx.common[40] = 128 + 99; // fm_texture = +99
    p2.fmx.common[22] = 3;  // LFO wave
    p2.fmx.common[23] = 44; // LFO speed
    p2.fmx.common[32] = 1;  // LFO ext speed range on
    p2.fmx.common[33] = 300;
    p2.fmx.filter[0] = 4;   // LPF
    p2.fmx.filter[1] = 640; // cutoff
    p2.fmx.filter[3] = 77;  // reso
    p2.fmx.filter[5] = 120; // hpf
    p2.fmx.filter[18] = 94; // FEG depth = +30
    const uint16_t grandLvls[8] = {0, 0, 76, 85, 88, 90, 79, 88};
    for (int k = 0; k < 8; ++k)
      p2.fmx.ops[k][24] = grandLvls[k];
    // Operator scaling and velocity sensitivity edge cases:
    p2.fmx.ops[2][7] = FMX_SPEC_ODD2; // spectral form 4
    p2.fmx.ops[2][8] = 5;             // skirt
    p2.fmx.ops[2][9] = 63;            // resonance
    p2.fmx.ops[2][25] = 48;           // ls_bp
    p2.fmx.ops[2][26] = 99;           // unsigned ls_lo_depth = 99
    p2.fmx.ops[2][27] = 73;           // unsigned ls_hi_depth = 73
    p2.fmx.ops[2][28] = 2;            // ls_lo_curve
    p2.fmx.ops[2][29] = 3;            // ls_hi_curve
    p2.fmx.ops[2][30] = 14;           // level_vel_sens max (0..14 center 7)
    p2.fmx.ops[5][7] = FMX_SPEC_RES1; // spectral form 5
    p2.fmx.ops[5][30] = 0;            // level_vel_sens min (0..14)
    p2.fmx.ops[7][30] = 7;            // level_vel_sens center

    SynthPartSpec p3; p3.engineTag = 3; p3.name = "AN-X Lead";
    SynthPartSpec p4; p4.engineTag = 2; p4.name = "Muted FM-X Bass"; p4.enabled = false;
    p4.noteLow = 24; p4.noteHigh = 59; p4.velLow = 1; p4.velHigh = 99;
    p4.fmx.common[30] = 0;  // alg 0 boundary
    p4.fmx.ops[0][24] = 99;

    SynthPartSpec p5; p5.engineTag = 1; p5.name = "Rock Kit";
    SynthPartSpec p6; p6.engineTag = 2; p6.name = "Poly LFO Synth"; p6.enabled = true;
    p6.fmx.common[30] = 87; // alg 87 boundary
    p6.fmx.ops[0][24] = 67;
    p6.fmx.ops[1][24] = 67;
    p6.fmx.ops[2][24] = 64;
    p6.fmx.ops[3][24] = 97;

    const auto pfm = BuildSyntheticPfm("Multi FM-X Split", {p1, p2, p3, p4, p5, p6}, 583u);
    const skmontage::ScanResult r = skmontage::ScanBuffer(pfm.data(), pfm.size(), "multi.pfm");
    check("pfm: multi-part mixed perf keeps all 3 FM-X parts, skips AWM2/AN-X/Drum",
          r.ok && r.totalPerformances == 1 && r.skippedNonFmxPerformances == 0 &&
          r.totalFmxParts == 3 && r.performances.size() == 1u &&
          r.performances[0].perfName == "Multi FM-X Split" &&
          r.performances[0].fmxParts.size() == 3u);

    const auto& fp0 = r.performances[0].fmxParts[0];
    const auto& fp1 = r.performances[0].fmxParts[1];
    const auto& fp2 = r.performances[0].fmxParts[2];
    check("pfm: exact partIndex (2, 4, 6), names, enabled, and key/vel ranges",
          fp0.partIndex == 2 && fp0.partName == "FM Bell Pad" && fp0.enabled &&
          fp0.noteLow == 36 && fp0.noteHigh == 96 && fp0.velLow == 10 && fp0.velHigh == 120 &&
          fp1.partIndex == 4 && fp1.partName == "Muted FM-X Bass" && !fp1.enabled &&
          fp1.noteLow == 24 && fp1.noteHigh == 59 && fp1.velLow == 1 && fp1.velHigh == 99 &&
          fp2.partIndex == 6 && fp2.partName == "Poly LFO Synth" && fp2.enabled);

    const uint8_t expectNonSine = (uint8_t) ((1u << 2) | (1u << 5));
    check("pfm: FM-X alg boundaries (16, 0, 87), activeOps (6, 1, 4), nonSineMask",
          fp0.alg == 16 && fp0.activeOps == 6 && fp0.nonSineMask == expectNonSine &&
          fp1.alg == 0 && fp1.activeOps == 1 && fp1.nonSineMask == 0 &&
          fp2.alg == 87 && fp2.activeOps == 4 && fp2.nonSineMask == 0);

    check("pfm: w30 vel_sens 0..14, unsigned w26/w27 0..99, spectral form/res",
          fp0.patch.op[2].level_vel_sens == 14 && fp0.patch.op[5].level_vel_sens == 0 &&
          fp0.patch.op[7].level_vel_sens == 7 &&
          fp0.patch.op[2].ls_bp == 48 && fp0.patch.op[2].ls_lo_depth == 99 &&
          fp0.patch.op[2].ls_hi_depth == 73 && fp0.patch.op[2].ls_lo_curve == 2 &&
          fp0.patch.op[2].ls_hi_curve == 3 &&
          fp0.patch.op[2].spectral_form == FMX_SPEC_ODD2 &&
          fp0.patch.op[2].spectral_skirt == 5 && fp0.patch.op[2].spectral_res == 63);

    check("pfm: bipolar FM common + extended LFO + filter decoded accurately",
          fp0.patch.fm_depth == 35 && fp0.patch.fm_harmonics == -20 &&
          fp0.patch.fm_texture == 99 && fp0.patch.lfo_wave == 3 &&
          fp0.patch.lfo_speed == 44 && fp0.patch.lfo_ext_speed == 300 &&
          fp0.patch.flt_type == 4 && fp0.patch.flt_cutoff == 640 &&
          fp0.patch.flt_reso == 77 && fp0.patch.flt_hpf == 120 &&
          fp0.patch.flt_feg_depth == 30);
  }

  // 3. Pure AWM2 + AN-X performance is retained in performances[] with hasFmx=false & nonFmxSummary
  {
    SynthPartSpec a1; a1.engineTag = 0; a1.name = "Strings";
    SynthPartSpec a2; a2.engineTag = 3; a2.name = "Saw Pad";
    const auto pfm = BuildSyntheticPfm("AWM2 Only", {a1, a2});
    const skmontage::ScanResult r = skmontage::ScanBuffer(pfm.data(), pfm.size(), "awm2.pfm");
    check("pfm: 0-FM-X perf retained with hasFmx=false, engineMask, nonFmxSummary",
          r.ok && r.totalPerformances == 1 && r.skippedNonFmxPerformances == 1 &&
          r.totalFmxParts == 0 && r.performances.size() == 1u &&
          !r.performances[0].hasFmx && r.performances[0].fmxParts.empty() &&
          r.performances[0].engineMask == 0x09u &&
          r.performances[0].nonFmxSummary == "AWM2 + AN-X");
  }
}

static void TestPChdAndYsfc()
{
  SynthPartSpec awm; awm.engineTag = 0; awm.name = "Acoustic Piano";
  const auto pfmAwmOnly = BuildSyntheticPfm("Grand AWM2", {awm});

  SynthPartSpec fmA; fmA.engineTag = 2; fmA.name = "DX Tine 1"; fmA.fmx.common[30] = 12; fmA.fmx.ops[7][24] = 95;
  SynthPartSpec fmB; fmB.engineTag = 2; fmB.name = "DX Tine 2"; fmB.fmx.common[30] = 25; fmB.fmx.ops[6][24] = 80; fmB.fmx.ops[6][7] = FMX_SPEC_ALL1;
  const auto pfmDual = BuildSyntheticPfm("Dual FM-X EP", {fmA, fmB});

  SynthPartSpec fmC; fmC.engineTag = 2; fmC.name = "FM Brass"; fmC.fmx.common[30] = 5; fmC.fmx.ops[3][24] = 90;
  const auto pfmSingle = BuildSyntheticPfm("Brass FM-X", {fmC});

  // --- PChd/Entr test (payload+0, payload+0x13, non-pfm record) ---
  std::vector<uint8_t> nonPerf(64, 0x11);
  std::vector<uint8_t> recWithHdr(0x13u, 0);
  PutU32BEAt(recWithHdr, 0, 0x00400000u);
  recWithHdr.insert(recWithHdr.end(), pfmDual.begin(), pfmDual.end());

  std::vector<uint8_t> recWithHdrAndName(0x13u, 0);
  PutU32BEAt(recWithHdrAndName, 0, 0x00400000u);
  const char nm[] = "BrassTag";
  recWithHdrAndName.insert(recWithHdrAndName.end(), nm, nm + sizeof(nm)); // includes NUL
  recWithHdrAndName.insert(recWithHdrAndName.end(), pfmSingle.begin(), pfmSingle.end());

  const auto pchd = BuildPChd({nonPerf, pfmAwmOnly, recWithHdr, recWithHdrAndName});
  const std::string pchdPath = "montage_test_tmp.X7U";
  check("PChd: write temp .X7U fixture", WriteFileBytes(pchdPath, pchd));

  const skmontage::ScanResult rPchdFile = skmontage::ScanFile(pchdPath);
  check("PChd: ScanFile(.X7U) retains ALL 3 perfs in order, marks AWM2 hasFmx=false",
        rPchdFile.ok && rPchdFile.totalPerformances == 3 &&
        rPchdFile.skippedNonFmxPerformances == 1 && rPchdFile.totalFmxParts == 3 &&
        rPchdFile.performances.size() == 3u &&
        rPchdFile.performances[0].perfName == "Grand AWM2" &&
        !rPchdFile.performances[0].hasFmx &&
        rPchdFile.performances[0].nonFmxSummary == "AWM2" &&
        rPchdFile.performances[1].perfName == "Dual FM-X EP" &&
        rPchdFile.performances[1].hasFmx &&
        rPchdFile.performances[1].fmxParts.size() == 2u &&
        rPchdFile.performances[2].perfName == "Brass FM-X" &&
        rPchdFile.performances[2].hasFmx &&
        rPchdFile.performances[2].fmxParts.size() == 1u);

  // Header sniff beats wrong extension (.bin)
  const skmontage::ScanResult rPchdSniff = skmontage::ScanBuffer(pchd.data(), pchd.size(), "wrong.bin");
  check("PChd: header sniff beats mismatched extension",
        rPchdSniff.ok && rPchdSniff.totalFmxParts == 3 && rPchdSniff.performances.size() == 3u);

  check("IsMontageFile/Path: detects PChd .X7U by path and header, rejects SysEx",
        skmontage::IsMontageFilePath(pchdPath) &&
        skmontage::IsMontageFile(pchd.data(), pchd.size(), "wrong.bin") &&
        !skmontage::IsMontageFile(std::vector<uint8_t>{0xF0, 0x43, 0x00, 0x09}.data(), 4, "fake.pfm"));

  std::remove(pchdPath.c_str());

  // --- YSFC test (.Y2L with 2 MB dummy DWIM audio chunk) ---
  const auto ysfc = BuildYsfc({{"Grand AWM2", pfmAwmOnly},
                               {"Dual FM-X EP", pfmDual},
                               {"Brass FM-X", pfmSingle}},
                              2u * 1024u * 1024u);
  const std::string ysfcPath = "montage_test_tmp.Y2L";
  check("YSFC: write temp .Y2L fixture with 2 MB DWIM audio chunk", WriteFileBytes(ysfcPath, ysfc));

  const skmontage::ScanResult rYsfcFile = skmontage::ScanFile(ysfcPath);
  check("YSFC: ScanFile(.Y2L) streams EPFM/DPFM, retains ALL 3 perfs, skips DWIM",
        rYsfcFile.ok && rYsfcFile.totalPerformances == 3 &&
        rYsfcFile.skippedNonFmxPerformances == 1 && rYsfcFile.totalFmxParts == 3 &&
        rYsfcFile.performances.size() == 3u &&
        !rYsfcFile.performances[0].hasFmx &&
        rYsfcFile.performances[0].nonFmxSummary == "AWM2" &&
        rYsfcFile.performances[1].hasFmx &&
        rYsfcFile.performances[1].fmxParts.size() == 2u &&
        rYsfcFile.performances[1].fmxParts[1].nonSineMask == (1u << 6) &&
        rYsfcFile.performances[2].hasFmx &&
        rYsfcFile.performances[2].fmxParts[0].alg == 5);

  const skmontage::ScanResult rYsfcBuf = skmontage::ScanBuffer(ysfc.data(), ysfc.size(), "backup.y2a");
  check("YSFC: ScanBuffer matches ScanFile results identically",
        rYsfcBuf.ok && rYsfcBuf.totalPerformances == rYsfcFile.totalPerformances &&
        rYsfcBuf.skippedNonFmxPerformances == rYsfcFile.skippedNonFmxPerformances &&
        rYsfcBuf.totalFmxParts == rYsfcFile.totalFmxParts &&
        rYsfcBuf.performances.size() == rYsfcFile.performances.size());

  check("IsMontageFilePath: detects YSFC .Y2L and Montage extensions cleanly",
        skmontage::IsMontageFilePath(ysfcPath) &&
        skmontage::IsMontageFile(nullptr, 0, "bank.X8A") &&
        !skmontage::IsMontageFile(nullptr, 0, "dx7_rom1a.syx"));

  std::remove(ysfcPath.c_str());

  // Error handling on garbage / missing file
  const uint8_t junk[16] = {1, 2, 3, 4, 5, 6, 7, 8};
  const skmontage::ScanResult rBad = skmontage::ScanBuffer(junk, sizeof(junk), "bad.Y2L");
  check("ScanBuffer: rejects corrupt .Y2L with diagnostic error", !rBad.ok && !rBad.error.empty());
  const skmontage::ScanResult rMissing = skmontage::ScanFile("no_such_montage_file_12345.Y2L");
  check("ScanFile: reports error on missing file", !rMissing.ok && !rMissing.error.empty());
}

static void TestImportBayDx7AndFmx()
{
  // Build a non-trivial 128-byte packed DX7 voice
  uint8_t packed[128];
  std::memcpy(packed, skimport::kFm6Init, 128);
  packed[110] = 17;                       // algorithm 18 (0-based 17)
  packed[111] = (uint8_t) (5u | (1u << 3)); // fb=5, oks=1
  packed[112] = 42;                       // lfs
  packed[116] = (uint8_t) (1u | (3u << 1) | (4u << 4)); // lks=1, lfw=3, lpms=4
  packed[117] = 24;                       // transpose
  // Operator 0 (OP6): custom LC/RC, RS/DET, AMS/KVS, OL, MODE/FC, FF
  packed[0] = 77; packed[4] = 88;
  packed[11] = (uint8_t) (2u | (3u << 2));
  packed[12] = (uint8_t) (6u | (11u << 3));
  packed[13] = (uint8_t) (2u | (5u << 2));
  packed[14] = 91;
  packed[15] = (uint8_t) (1u | (19u << 1));
  packed[16] = 63;
  std::memcpy(packed + 118, "E.PIANO 1 ", 10);

  // 1. ExportDx7PackedVoice must emit 163 bytes: F0 43 00 00 01 1B [155] sum F7
  const std::vector<uint8_t> singleSyx = ImportBay::ExportDx7PackedVoice(packed);
  unsigned sum155 = 0;
  for (size_t i = 6; i < 6u + 155u && i < singleSyx.size(); ++i)
    sum155 += singleSyx[i];
  const bool sumOk = (singleSyx.size() == 163u) &&
                     (((sum155 + singleSyx[161]) & 0x7Fu) == 0u);
  check("ImportBay: ExportDx7PackedVoice emits valid 163-byte (155 VCED) SysEx",
        singleSyx.size() == 163u && singleSyx[0] == 0xF0 && singleSyx[1] == 0x43 &&
        singleSyx[2] == 0x00 && singleSyx[3] == 0x00 && singleSyx[4] == 0x01 &&
        singleSyx[5] == 0x1B && singleSyx[162] == 0xF7 && sumOk);

  // 2. LoadDx7Bulk loads single-voice SysEx and round-trips all 128 packed bytes bit-exact!
  ImportBay bay;
  const int nSingle = bay.LoadDx7Bulk(singleSyx.data(), singleSyx.size());
  check("ImportBay: LoadDx7Bulk imports DX7 single-voice SysEx as FM / Dx7Fm",
        nSingle == 1 && bay.Rows().size() == 1u &&
        bay.Rows()[0].name == "E.PIANO 1" &&
        bay.Rows()[0].engine == "FM" &&
        bay.Rows()[0].fmKind == FmPatchKind::Dx7Fm &&
        std::strcmp(bay.Rows()[0].DisplayBadge(), "FM") == 0 &&
        bay.Rows()[0].IsDx7Exportable());
  check("ImportBay: DX7 128 -> 155 -> 128 packed voice round-trip is bit-exact",
        bay.Rows()[0].converted.size() == 128u &&
        std::memcmp(bay.Rows()[0].converted.data(), packed, 128u) == 0);

  // 3. ExportDx7Voice on stored DX7 row produces exact 163-byte SysEx
  const LibPatch dxLib = bay.StoreRow(0, LibKind::HardwareReady);
  const std::vector<uint8_t> reExport = bay.ExportDx7Voice(dxLib);
  check("ImportBay: ExportDx7Voice(LibPatch FM) produces identical 163-byte SysEx",
        reExport == singleSyx);

  // 4. ExportDx7Bulk on DX7 row produces valid 4104-byte 32-voice bulk and re-imports
  const std::vector<uint8_t> bulkSyx = bay.ExportDx7Bulk({dxLib});
  ImportBay bayBulk;
  const int nBulk = bayBulk.LoadDx7Bulk(bulkSyx.data(), bulkSyx.size());
  check("ImportBay: ExportDx7Bulk -> LoadDx7Bulk loads 32 FM rows cleanly",
        bulkSyx.size() == 6u + 128u * 32u + 2u && nBulk == 32 &&
        bayBulk.Rows()[0].name == "E.PIANO 1" &&
        bayBulk.Rows()[0].fmKind == FmPatchKind::Dx7Fm &&
        bayBulk.Rows()[0].engine == "FM" &&
        bayBulk.Rows()[0].IsDx7Exportable());

  // 5. AddFmxPart + ExportFmxPatch + DX7 export refusal for MontageFmx
  fmx_patch_t fmx {};
  skmontage::detail::InitDefaultPatch(fmx);
  std::memcpy(fmx.name, "FM Bell Pad", 11);
  fmx.alg = 16;
  fmx.feedback = 7;
  fmx.op[2].spectral_form = FMX_SPEC_ODD2;
  fmx.op[2].level = 88;

  const int fmxIdx = bay.AddFmxPart("FM Bell Pad [P2]", fmx, "Multi FM-X Split");
  check("ImportBay: AddFmxPart creates FM-X / MontageFmx row, NOT DX7-exportable",
        fmxIdx == 1 && bay.Rows().size() == 2u &&
        bay.Rows()[1].name == "FM Bell Pad [P2]" &&
        bay.Rows()[1].engine == "FM-X" &&
        bay.Rows()[1].fmKind == FmPatchKind::MontageFmx &&
        bay.Rows()[1].sourcePerf == "Multi FM-X Split" &&
        std::strcmp(bay.Rows()[1].DisplayBadge(), "FM-X") == 0 &&
        !bay.Rows()[1].IsDx7Exportable() &&
        bay.Rows()[1].fmxBlob.size() == sizeof(fmx_patch_t));

  const std::vector<uint8_t> fmxExport = ImportBay::ExportFmxPatch(fmx);
  fmx_patch_t roundTrip {};
  if (fmxExport.size() == sizeof(fmx_patch_t))
    std::memcpy(&roundTrip, fmxExport.data(), sizeof(fmx_patch_t));
  check("ImportBay: ExportFmxPatch round-trips fmx_patch_t with FMX1 magic",
        fmxExport.size() == sizeof(fmx_patch_t) && roundTrip.magic == FMX_MAGIC &&
        roundTrip.ver == FMX_VER && roundTrip.alg == 16 && roundTrip.feedback == 7 &&
        roundTrip.op[2].spectral_form == FMX_SPEC_ODD2 && roundTrip.op[2].level == 88);

  const LibPatch fmxLib = bay.StoreRow(1, LibKind::VstOnly);
  check("ImportBay: ExportDx7Voice refuses MontageFmx row",
        bay.ExportDx7Voice(fmxLib).empty());
  check("ImportBay: ExportDx7Bulk refuses MontageFmx row (alone or mixed)",
        bay.ExportDx7Bulk({fmxLib}).empty() &&
        bay.ExportDx7Bulk({dxLib, fmxLib}).empty());
}

static std::string GetEnvOpt(const char* name)
{
#ifdef _MSC_VER
  char* val = nullptr;
  size_t len = 0;
  std::string out;
  if (_dupenv_s(&val, &len, name) == 0 && val)
  {
    out = val;
    std::free(val);
  }
  return out;
#else
  const char* val = std::getenv(name);
  return val ? std::string(val) : std::string();
#endif
}

static void TestRealMontageFilesIfPresent()
{
  std::string kDir = GetEnvOpt("SKM_MONTAGE_PFM_DIR");
  if (kDir.empty())
    return;
  if (kDir.back() != '/' && kDir.back() != '\\')
    kDir.push_back('/');

  const std::string pInit = kDir + "3F277D-Performance.pfm";
  const std::string pGrand = kDir + "3F0035-Performance.pfm";
  const std::string pAwm = kDir + "000000-Performance.pfm";

  std::ifstream probe(pInit, std::ios::binary);
  if (!probe)
    return;
  probe.close();

  // 1. Real Init Normal (FM-X)
  {
    const skmontage::ScanResult r = skmontage::ScanFile(pInit);
    check("real .pfm: Init Normal (FM-X) scans with 1 FM-X part",
          r.ok && r.totalPerformances == 1 && r.totalFmxParts == 1 &&
          r.performances.size() == 1u && r.performances[0].perfName == "Init Normal (FM-X)");
    if (!r.performances.empty() && !r.performances[0].fmxParts.empty())
    {
      const auto& pt = r.performances[0].fmxParts[0];
      check("real .pfm: Init Normal alg=68 (0-based), fb=0, op8=85, activeOps=1, enabled",
            pt.partIndex == 1 && pt.alg == 68 && pt.patch.alg == 68 &&
            pt.patch.feedback == 0 && pt.activeOps == 1 && pt.nonSineMask == 0 &&
            pt.patch.op[7].level == 85 && pt.patch.op[0].level == 0 &&
            pt.patch.op[7].coarse == 1 && pt.enabled);
    }
  }

  // 2. Real FM Grand Piano (multi-part FM-X!)
  {
    const skmontage::ScanResult r = skmontage::ScanFile(pGrand);
    check("real .pfm: FM Grand Piano scans with >= 2 FM-X parts",
          r.ok && r.totalPerformances == 1 && r.totalFmxParts >= 2 &&
          r.performances.size() == 1u && r.performances[0].perfName == "FM Grand Piano");
    if (!r.performances.empty() && !r.performances[0].fmxParts.empty())
    {
      bool foundAnchor = false;
      const uint8_t want[8] = {0, 0, 76, 85, 88, 90, 79, 88};
      for (const auto& pt : r.performances[0].fmxParts)
      {
        bool match = (pt.alg == 16 && pt.patch.feedback == 7 && pt.activeOps == 6);
        for (int k = 0; k < 8 && match; ++k)
          if (pt.patch.op[k].level != want[k])
            match = false;
        if (match)
          foundAnchor = true;
      }
      check("real .pfm: FM Grand Piano anchor part alg=16, fb=7, levels=[0,0,76,85,88,90,79,88]",
            foundAnchor);
    }
  }

  // 3. Real AWM2-only performance (retained with hasFmx=false, skippedNonFmxPerformances == 1)
  {
    const skmontage::ScanResult r = skmontage::ScanFile(pAwm);
    check("real .pfm: 000000-Performance.pfm (AWM2) retained with hasFmx=false & summary",
          r.ok && r.totalPerformances == 1 && r.skippedNonFmxPerformances == 1 &&
          r.totalFmxParts == 0 && r.performances.size() == 1u &&
          !r.performances[0].hasFmx && r.performances[0].nonFmxSummary == "AWM2" &&
          skmontage::IsMontageFilePath(pAwm));
  }
}

int main()
{
  TestStandalonePfm();
  TestPChdAndYsfc();
  TestImportBayDx7AndFmx();
  TestRealMontageFilesIfPresent();

  std::printf("%s\n", gFails ? "MONTAGE FMX READER TEST FAILED" : "montage fmx reader test passed");
  return gFails ? 1 : 0;
}
