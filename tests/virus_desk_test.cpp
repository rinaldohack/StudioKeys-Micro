// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
// The Virus desk's page logic (plugin/StudioKEYS/VirusDeskLogic.h) on the InfeKt-aligned TI model:
// every parameter byte is in 0..255 and min <= default <= max, dead TI-BIOS-only no-ops are omitted,
// classic Virus B/C InfeKt bytes (A38, A97..102, B1) are present on pages, every page fits in 16
// slots, Easy Edit is all 16 bytes matching eng_infekt.c va_map, live edits stay isolated per byte,
// and the 256-byte ED_VA_GET/ED_VA_PUT 512-byte 7-bit SysEx packing preserves every byte.
#include "VirusDeskLogic.h"

#include <array>
#include <cstdio>
#include <cstring>

static int fails;

static void check(const char* what, bool ok)
{
  std::printf("%-70s %s\n", what, ok ? "ok" : "FAIL");
  fails += !ok;
}

int main()
{
  using namespace skvirus;
  bool bytesOk = true, pagesOk = true;
  for (int i = 0; i < kTIParamCount; i++) {
    const TIParam& p = kTIParams[i];
    bytesOk &= p.isPublic && p.min <= p.max && p.def >= p.min && p.def <= p.max && p.max <= 127;
  }
  std::array<bool, 256> onPage {};
  bool noFakePages = true, hasUnison = false;
  for (int pg = 0; pg < kTIPageCount; pg++) {
    const TIPage& p = kTIPages[pg];
    pagesOk &= p.nruns > 0 && p.runs0 >= 0 && p.runs0 + p.nruns <= kTIPageRunCount;
    int count = 0;
    for (int r = 0; r < p.nruns; r++) {
      const int16_t* run = kTIPageRuns[p.runs0 + r];
      pagesOk &= run[0] >= 0 && run[0] <= run[1] && run[1] <= 255;
      for (int by = run[0]; by <= run[1]; by++) {
        onPage[(size_t) by] = true;
        count++;
      }
    }
    pagesOk &= count > 0 && count <= kTIPageSlots;
    if (std::strcmp(p.title, "Vocoder") == 0 || std::strcmp(p.title, "Input Follower") == 0)
      noFakePages = false;
    if (std::strcmp(p.title, "Unison") == 0)
      hasUnison = true;
  }
  check("TI model: every range holds default, every page has 1..16 bytes", bytesOk && pagesOk);
  check("TI model: Vocoder/Input Follower dropped, Unison page added", noFakePages && hasUnison);

  { // InfeKt-aligned classic Virus B/C bytes present and all 18 TI-BIOS-only no-ops omitted
    static const int kClassicPresent[] = {5, 7, 10, 35, 38, 97, 98, 99, 100, 101, 102, 129, 144};
    static const int kTiNoopsOmitted[] = {
      8, 50, 103, 104, 111, 143, 156, 166, 167, 179, 180, 181, 190, 191, 250, 251, 252, 255
    };
    bool ok = kTIParamCount == 186;
    for (int by : kClassicPresent)
      ok &= FindTIParam(by) != nullptr && onPage[(size_t) by];
    for (int by : kTiNoopsOmitted)
      ok &= FindTIParam(by) == nullptr && !onPage[(size_t) by];
    for (int i = 0; i < kTIParamCount; i++)
      ok &= onPage[(size_t) kTIParams[i].byte];
    check("InfeKt matrix: 186 active, A38/A97..102/B1 paged, 18 no-ops omitted", ok);
  }

  int n = 0;
  const int* easy = EasyBytes(&n);
  bool easyOk = n == 16 && easy[0] == 17 && easy[4] == 40 && easy[7] == 46 &&
                easy[11] == 63 && easy[12] == 54 && easy[15] == 58;
  for (int i = 0; i < n; i++) {
    easyOk &= FindTIParam(easy[i]) != nullptr;
  }
  check("Easy Edit: 16 slots matching eng_infekt.c va_map, all in TI table", easyOk);

  {   // the model is sparse: a byte with an entry finds it, one without is null
    bool ok = true;
    int have = 0;
    for (int by = 0; by < 256; by++) {
      const TIParam* p = FindTIParam(by);
      bool listed = false;
      for (int i = 0; i < kTIParamCount; i++) listed |= kTIParams[i].byte == by;
      ok &= (p != nullptr) == listed && (!p || p->byte == by);
      have += listed;
    }
    check("FindTIParam: every listed byte finds its entry, every gap is null", ok && have == 186);
  }

  DeskState st;
  int b[16];
  st.page = 0;
  check("page 0 gathers all 16 Easy Edit bytes", PageBytes(st, b, 16) == 16 && b[0] == 17 && b[15] == 58);
  st.page = kTIPageCount + 5;
  const int past = PageBytes(st, b, 16);
  check("a page past the end is clamped to 0", st.page == 0 && past == 16);
  st.page = 1;
  int r16 = PageBytes(st, b, 16), r4 = PageBytes(st, b, 4);
  check("page 1 gathers its runs, and the cap holds (4 asked for, at most 4 given)",
        r16 > 0 && r16 <= 16 && r4 <= 4 && r16 >= r4);

  {   // live edits across pages clamp cleanly and never clobber other bytes or B112..B121 name
    DeskState es;
    ApplyPatch(es, InitPatch());
    std::array<uint8_t, 256> orig = es.patch;
    int edits = 0;
    es.onEdit = [&edits]() { edits++; };
    bool ok = es.loaded;
    ok &= SetByte(es, 38, 77);       // A38 Ringmod (Osc Common)
    ok &= SetByte(es, 97, 99);       // A97 Unison Mode (clamps to max 15)
    ok &= es.patch[97] == 15;
    ok &= SetByte(es, 129, 12);      // B1 Arp Mode (clamps to max 6)
    ok &= es.patch[129] == 6;
    ok &= SetByte(es, 114, 42);      // A114 Delay Time
    ok &= !SetByte(es, 114, 42);     // same value: no spurious edit
    ok &= !SetByte(es, 300, 1);      // out of bounds refused
    ok &= edits == 4;
    for (int by = 0; by < 256; by++) {
      if (by == 38 || by == 97 || by == 129 || by == 114) continue;
      ok &= es.patch[(size_t) by] == orig[(size_t) by];
    }
    check("SetByte: clamps to TIParam range and leaves other bytes untouched", ok);
  }

  {   // a byte reset: to INIT's value, reported once, and onEdit runs
    DeskState rs;
    ApplyPatch(rs, InitPatch());
    int edits = 0;
    rs.onEdit = [&edits]() { edits++; };
    rs.patch[40] = 3;
    const bool moved = ResetByte(rs, 40), again = ResetByte(rs, 40);
    check("ResetByte: back to INIT's value, reported once, and the edit fires",
          moved && !again && rs.patch[40] == InitPatch()[40] && edits == 1 &&
          !ResetByte(rs, 300));
  }

  {   // a centred parameter shows its offset from the default, an off-centre one the raw byte
    TIParam centre {20, 16, 112, 64, true, "Osc1 Semitone"};
    TIParam oneSided {40, 0, 127, 0, true, "Cutoff"};
    check("DisplayValue: the middle of a centred range reads 0, others the raw byte",
          DisplayValue(centre, 64) == 0 && DisplayValue(centre, 76) == 12 && DisplayValue(centre, 52) == -12 &&
          DisplayValue(oneSided, 64) == 64);
  }

  {   // ED_VA_GET / ED_VA_PUT 512-byte 7-bit SysEx packing preserves every byte including bit 7
    uint8_t src[256], wire[512], dst[256];
    for (int i = 0; i < 256; i++) src[i] = (uint8_t) i;
    PackVaPatch512(src, wire);
    bool wire7bit = true;
    for (int i = 0; i < 512; i++) wire7bit &= (wire[i] & 0x80u) == 0;
    UnpackVaPatch512(wire, dst);
    check("ED_VA 512-byte 7-bit packing preserves all 256 values (0x00..0xFF)",
          kEdVaGet == 74 && kEdVaPut == 75 && wire7bit && std::memcmp(src, dst, 256) == 0);
  }

  std::printf("%s\n", fails ? "VIRUS DESK TEST FAILED" : "virus desk test passed");
  return fails;
}
