// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
// Unit tests for plugin/StudioKEYS/FmxToDx7Converter.h (namespace skfmx2dx7):
//   - Best 2-of-8 operator drop suggestion + custom 2-bit dropMask override
//   - Exact 32/32 DX7 algorithm isomorphism recovery (FM-X promoted from DX7 -> back to DX7)
//   - Top-4 DX7 algorithm candidate ranking & custom dx7Alg override
//   - Actionable Suggestions for every FM-X-only feature (spectral forms, filter, AEG Hold,
//     per-op PEG, FM Depth/Harmonics/Texture, extended LFO, range scaling)
//   - Compensation toggles (Spectral, Filter, Op PEG fold, AEG Hold fold)
//   - Valid 155-byte VCED + 128-byte VBLK output and 163-byte DX7 SysEx export via ImportBay

#include "FmxToDx7Converter.h"
#include "ImportBay.h"
#include "MontageFmxReader.h"

#include <cstdio>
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

static fmx_patch_t MakeBaseFmxPatch(uint8_t alg, const char* name)
{
  fmx_patch_t p {};
  skmontage::detail::InitDefaultPatch(p);
  p.alg = alg;
  const size_t n = std::min<size_t>(std::strlen(name), sizeof(p.name) - 1u);
  std::memcpy(p.name, name, n);
  p.name[n] = '\0';
  return p;
}

static bool HasSuggestionCategory(const skfmx2dx7::Analysis& an, const char* cat)
{
  for (const auto& s : an.suggestions)
    if (s.category == cat)
      return true;
  return false;
}

static void TestAll32Dx7AlgorithmsRoundTrip()
{
  // For every DX7 algorithm a=0..31, build a 6-op FM-X patch via FMX_DX7_MAP[a] with
  // 2 unused ops at level=0 (disabled) and 6 active sine ops, and verify Analyze+Convert
  // recovers a 100% topology match (exact alg or isomorphic alg with 100% score) and drops
  // the exact 2 inactive ops!
  int exactDrop = 0;
  int perfectTopo = 0;
  int exactAlg = 0;

  for (int a = 0; a < 32; ++a)
  {
    const fmx_dx7_map_t& m = FMX_DX7_MAP[a];
    fmx_patch_t p = MakeBaseFmxPatch(m.fmx_alg, "DX7 ROUND");
    p.feedback = 5;
    p.transpose = 24;
    uint8_t usedMask = 0;
    for (int k = 0; k < 8; ++k)
    {
      p.op[k].enabled = 0;
      p.op[k].level = 0;
    }
    for (int d = 0; d < 6; ++d)
    {
      const int fk = m.op_map[d];
      usedMask |= (uint8_t) (1u << fk);
      p.op[fk].enabled = 1;
      p.op[fk].level = (uint8_t) (70 + d * 4);
      p.op[fk].coarse = (uint8_t) (1 + (d % 4));
      p.op[fk].aeg_al = 99;
      p.op[fk].aeg_d1l = 80;
      p.op[fk].aeg_d2l = 60;
      p.op[fk].aeg_rl = 0;
      p.op[fk].aeg_at = 5;
      p.op[fk].aeg_d1t = 25;
      p.op[fk].aeg_d2t = 40;
      p.op[fk].aeg_rt = 30;
    }
    const uint8_t expectDrop = (uint8_t) (~usedMask & 0xFFu);

    uint8_t out155[155] {};
    uint8_t out128[128] {};
    skfmx2dx7::Analysis an;
    const bool ok = skfmx2dx7::Convert(p, {}, out155, out128, &an);
    if (!ok)
      continue;
    if (an.suggestedDropMask == expectDrop)
      ++exactDrop;
    if (!an.topAlgs.empty() && an.topAlgs[0].scorePct == 100 && an.fidelityScorePct == 100)
      ++perfectTopo;
    if (an.suggestedDx7Alg == a)
      ++exactAlg;
  }

  check("32/32 DX7->FM-X patches: exact 2 unused ops suggested for drop", exactDrop == 32);
  check("32/32 DX7->FM-X patches: 100% topology + 100% fidelity recovered", perfectTopo == 32);
  check("32/32 DX7->FM-X patches: exact original DX7 algorithm chosen", exactAlg == 32);
}

static void TestActive8OpDropAndOverride()
{
  // All 8 ops active on FM-X Alg 68 (two 4-op stacks: 0>1>2>3 and 4>5>6>7, carriers 3 & 7, fb=0).
  fmx_patch_t p = MakeBaseFmxPatch(68, "8OP STACKS");
  p.feedback = 6;
  const uint8_t lvls[8] = {80, 12, 75, 95, 70, 15, 72, 92};
  for (int k = 0; k < 8; ++k)
  {
    p.op[k].enabled = 1;
    p.op[k].level = lvls[k];
  }

  const skfmx2dx7::Analysis an = skfmx2dx7::Analyze(p);
  check("8-op active: suggestedDropMask drops 2 quietest non-FB mods (OP2 & OP6)",
        an.suggestedDropMask == (uint8_t) ((1u << 1) | (1u << 5)));
  check("8-op active: topAlgs returns 4 sorted DX7 candidates",
        an.topAlgs.size() == 4u &&
        an.topAlgs[0].scorePct >= an.topAlgs[1].scorePct &&
        an.topAlgs[1].scorePct >= an.topAlgs[2].scorePct &&
        an.topAlgs[2].scorePct >= an.topAlgs[3].scorePct);
  check("8-op active: fidelity < 100% and Lossy suggestions emitted for dropped active ops",
        an.fidelityScorePct < 100 && HasSuggestionCategory(an, "Operators"));

  // Custom dropMask override (drop OP1 & OP5) + custom dx7Alg override (DX7 Alg #5 = index 4)
  skfmx2dx7::ConvertOptions opt;
  opt.dropMask = (uint8_t) ((1u << 0) | (1u << 4));
  opt.dx7Alg = 4;
  uint8_t out155[155] {};
  uint8_t out128[128] {};
  skfmx2dx7::Analysis anCustom;
  const bool ok = skfmx2dx7::Convert(p, opt, out155, out128, &anCustom);
  bool droppedExcluded = true;
  for (int d = 0; d < 6; ++d)
    if (anCustom.mappedOpForDx7[d] == 0 || anCustom.mappedOpForDx7[d] == 4)
      droppedExcluded = false;
  check("8-op override: custom dropMask & dx7Alg=4 honored in output",
        ok && droppedExcluded && out155[134] == 4u);
}

static void TestSuggestionsAndCompensations()
{
  // Build an FM-X patch using EVERY FM-X-only feature on alg 16 (6 active ops 2..7):
  //   - Non-sine spectral forms (Odd2 + Res1), Skirt, Resonance
  //   - Active Part Filter (LPF, Cutoff 350, Reso 80) + HPF
  //   - AEG Hold time > 0
  //   - Per-operator PEG (init=70, atk=30) with flat Part PEG
  //   - FM Depth / Harmonics / Texture
  //   - Extended LFO + Filter LFO depth
  //   - Out-of-DX7-range Fine/Detune/VelSens
  fmx_patch_t p = MakeBaseFmxPatch(16, "FULL FM-X!");
  p.feedback = 3;
  p.fm_depth = 18;
  p.fm_harmonics = -15;
  p.fm_texture = 40;
  p.flt_type = 2;     // LPF
  p.flt_cutoff = 350; // dark filter
  p.flt_reso = 80;
  p.flt_hpf = 100;
  p.lfo_wave = 0;     // Sine -> DX7 wave 4
  p.lfo_speed = 35;
  p.lfo_ext_speed = 250;
  p.lfo_fmd = 45;
  p.lfo_pmd = 20;

  for (int k = 0; k < 2; ++k)
  {
    p.op[k].enabled = 0;
    p.op[k].level = 0;
  }
  for (int k = 2; k < 8; ++k)
  {
    p.op[k].enabled = 1;
    p.op[k].level = 70;
    p.op[k].aeg_al = 99;
    p.op[k].aeg_d1l = 75;
    p.op[k].aeg_d2l = 50;
    p.op[k].aeg_rl = 0;
    p.op[k].aeg_d1t = 20; // DX7 base R2 = 79
  }
  p.op[2].spectral_form = FMX_SPEC_ODD2;
  p.op[2].spectral_skirt = 6;
  p.op[2].spectral_res = 75;
  p.op[6].spectral_form = FMX_SPEC_RES1; // feedback op in alg 16!
  p.op[6].spectral_skirt = 4;
  p.op[6].spectral_res = 50;
  p.op[3].aeg_ht = 40;                   // AEG Hold
  p.op[4].peg_init_lvl = 75;             // per-op PEG
  p.op[4].peg_atk_lvl = 35;
  p.op[4].peg_atk_time = 15;
  p.op[4].peg_dec_time = 30;
  p.op[5].fine = 120;                    // > 99
  p.op[5].detune = 28;                   // > 22
  p.op[5].level_vel_sens = 3;            // < 7

  // Convert WITH compensations ON vs OFF
  skfmx2dx7::ConvertOptions optOn;
  optOn.compensateSpectral = true;
  optOn.compensateFilter = true;
  optOn.foldOpPegToGlobal = true;
  optOn.foldHoldToDecay = true;

  skfmx2dx7::ConvertOptions optOff;
  optOff.compensateSpectral = false;
  optOff.compensateFilter = false;
  optOff.foldOpPegToGlobal = false;
  optOff.foldHoldToDecay = false;

  uint8_t vOn[155] {}, pkOn[128] {};
  uint8_t vOff[155] {}, pkOff[128] {};
  skfmx2dx7::Analysis anOn, anOff;
  check("Full FM-X: Convert succeeds with compensations ON and OFF",
        skfmx2dx7::Convert(p, optOn, vOn, pkOn, &anOn) &&
        skfmx2dx7::Convert(p, optOff, vOff, pkOff, &anOff));

  check("Full FM-X: emits suggestions for Spectral, Filter, Hold, Op PEG, FM Common, LFO, Scaling",
        HasSuggestionCategory(anOn, "Spectral") &&
        HasSuggestionCategory(anOn, "Filter") &&
        HasSuggestionCategory(anOn, "AEG Hold") &&
        HasSuggestionCategory(anOn, "Op PEG") &&
        HasSuggestionCategory(anOn, "FM Common") &&
        HasSuggestionCategory(anOn, "LFO") &&
        HasSuggestionCategory(anOn, "Scaling"));

  check("Full FM-X: compensation ON boosts fidelity score vs OFF",
        anOn.fidelityScorePct > anOff.fidelityScorePct);

  // Verify spectral compensation bumped feedback (op6 is fbOp and Res1)
  check("Full FM-X: compensateSpectral bumps feedback for non-sine FB op",
        vOn[135] > vOff[135]);

  // Verify Op PEG fold populated global PEG (PL1/PL4 != 50 when ON, flat 50 when OFF)
  check("Full FM-X: foldOpPegToGlobal folds active op PEG into global DX7 PEG",
        (vOn[130] == 35 && vOn[133] == 75) && (vOff[130] == 50 && vOff[133] == 50));

  // Verify Hold fold slowed R2 on the DX7 op mapped from FM-X op3 (aeg_ht=40)
  int dxOp3 = -1;
  for (int d = 0; d < 6; ++d)
    if (anOn.mappedOpForDx7[d] == 3)
      dxOp3 = d;
  check("Full FM-X: foldHoldToDecay slows DX7 R2 rate for op with AEG Hold > 0",
        dxOp3 >= 0 && vOn[dxOp3 * 21 + 1] < vOff[dxOp3 * 21 + 1]);

  // Verify ImportBay exports valid 163-byte DX7 SysEx and re-imports bit-exact!
  const std::vector<uint8_t> syx = ImportBay::ExportDx7PackedVoice(pkOn);
  ImportBay bay;
  const int loaded = bay.LoadDx7Bulk(syx.data(), syx.size());
  check("Full FM-X: converted voice exports as valid 163-byte DX7 .syx and re-imports",
        syx.size() == 163u && loaded == 1 &&
        bay.Rows()[0].fmKind == FmPatchKind::Dx7Fm &&
        bay.Rows()[0].IsDx7Exportable() &&
        bay.Rows()[0].converted.size() == 128u &&
        std::memcmp(bay.Rows()[0].converted.data(), pkOn, 128u) == 0);
}

static void TestRealMontageFmGrandPianoConversion()
{
  std::string path;
#ifdef _MSC_VER
  char* val = nullptr;
  size_t len = 0;
  if (_dupenv_s(&val, &len, "SKM_MONTAGE_PFM_DIR") == 0 && val)
  {
    path = val;
    std::free(val);
  }
#else
  if (const char* envDir = std::getenv("SKM_MONTAGE_PFM_DIR"))
    path = envDir;
#endif
  if (path.empty())
    return;
  if (path.back() != '/' && path.back() != '\\')
    path.push_back('/');
  path += "3F0035-Performance.pfm";
  std::ifstream probe(path, std::ios::binary);
  if (!probe)
    return;
  probe.close();

  const skmontage::ScanResult sr = skmontage::ScanFile(path);
  if (!sr.ok || sr.performances.empty() || sr.performances[0].fmxParts.empty())
    return;

  const fmx_patch_t& grand = sr.performances[0].fmxParts[0].patch;
  uint8_t v155[155] {}, pk128[128] {};
  skfmx2dx7::Analysis an;
  const bool ok = skfmx2dx7::Convert(grand, {}, v155, pk128, &an);
  // FM Grand Piano uses alg 16 with ops 0,1 = level 0 and ops 2..7 active -> exact DX7 Alg #9 (index 8)!
  check("Real FM Grand Piano: drops inactive OP1+OP2, matches DX7 Alg #9 @ 100%",
        ok && an.suggestedDropMask == 0x03u && an.suggestedDx7Alg == 8 &&
        !an.topAlgs.empty() && an.topAlgs[0].scorePct == 100);
}

int main()
{
  TestAll32Dx7AlgorithmsRoundTrip();
  TestActive8OpDropAndOverride();
  TestSuggestionsAndCompensations();
  TestRealMontageFmGrandPianoConversion();

  std::printf("%s\n", gFails ? "FMX TO DX7 CONVERTER TEST FAILED" : "fmx to dx7 converter test passed");
  return gFails ? 1 : 0;
}
