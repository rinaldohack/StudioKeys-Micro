// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
// Osirus-style Virus B/C desk logic (plugin/StudioKEYS/VirusDeskLogic.h) on the InfeKt-aligned
// parameterDescriptions_C.json table: 5 top-level tabs, 24 sub-section pages, all 186 active
// Virus B/C bytes reachable with zero duplicates and zero TI-BIOS-only no-ops, tab/sub-page
// memory, FormatDisplayValue() across every ValueFormat & value list, 16-slot Easy Edit parity,
// isolated clamped SetByte edits, PatchName reading, and 512-byte 7-bit ED_VA round-trip.
#include "VirusDeskLogic.h"

#include <array>
#include <cstdio>
#include <cstring>

static int fails;

static void check(const char* what, bool ok)
{
  std::printf("%-72s %s\n", what, ok ? "ok" : "FAIL");
  fails += !ok;
}

int main()
{
  using namespace skvirus;

  // 1. Validate Osirus 5-tab hierarchy and 24 sub-section pages
  {
    bool tabsOk = kTITabCount == 5 &&
                  std::strcmp(kTITabs[0].title, "EASY") == 0 &&
                  std::strcmp(kTITabs[1].title, "OSC / FILTER") == 0 &&
                  std::strcmp(kTITabs[2].title, "LFO / MATRIX") == 0 &&
                  std::strcmp(kTITabs[3].title, "EFFECTS") == 0 &&
                  std::strcmp(kTITabs[4].title, "ARP / VOICE") == 0 &&
                  kTITabs[0].pages0 == -1 && kTITabs[0].npages == 0;
    int coveredPages = 0;
    for (int t = 1; t < kTITabCount; ++t) {
      const TITab& tb = kTITabs[t];
      tabsOk &= tb.npages > 0 && tb.pages0 == coveredPages && tb.pages0 + tb.npages <= kTIPageCount;
      for (int p = tb.pages0; p < tb.pages0 + tb.npages; ++p) {
        tabsOk &= kTIPages[p].tab == t &&
                  std::strcmp(kTIPages[p].group, tb.title) == 0 &&
                  TabForPage(1 + p) == t &&
                  PageInTab(1 + p, t);
      }
      coveredPages += tb.npages;
    }
    tabsOk &= coveredPages == kTIPageCount && kTIPageCount == 24;
    check("Osirus 5-tab hierarchy: EASY + 4 tabs covering all 24 sub-sections", tabsOk);
  }

  // 2. Validate every parameter range, default, valueList link, and page coverage (zero dupes)
  bool bytesOk = true, pagesOk = true;
  for (int i = 0; i < kTIParamCount; ++i) {
    const TIParam& p = kTIParams[i];
    bytesOk &= p.isPublic && p.min <= p.max && p.def >= p.min && p.def <= p.max && p.max <= 127;
    if (p.format == ValueFormat::List) {
      bytesOk &= p.valueList >= 0 && p.valueList < kValueListCount;
      bytesOk &= ValueListItem(p.valueList, p.min) != nullptr;
      bytesOk &= ValueListItem(p.valueList, p.max) != nullptr;
    }
  }
  std::array<int, 256> seenCount {};
  bool noFakePages = true, hasUnison = false;
  for (int pg = 0; pg < kTIPageCount; ++pg) {
    const TIPage& p = kTIPages[pg];
    pagesOk &= p.nruns > 0 && p.runs0 >= 0 && p.runs0 + p.nruns <= kTIPageRunCount;
    int count = 0;
    for (int r = 0; r < p.nruns; ++r) {
      const int16_t* run = kTIPageRuns[p.runs0 + r];
      pagesOk &= run[0] >= 0 && run[0] <= run[1] && run[1] <= 255;
      for (int by = run[0]; by <= run[1]; ++by) {
        seenCount[(size_t) by]++;
        count++;
      }
    }
    pagesOk &= count > 0 && count <= kTIPageSlots;
    if (std::strcmp(p.title, "Vocoder") == 0 || std::strcmp(p.title, "Input Follower") == 0)
      noFakePages = false;
    if (std::strcmp(p.title, "Unison") == 0)
      hasUnison = true;
  }
  check("Osirus model: valid ranges/defaults/valueLists, 1..16 slots/sub-section", bytesOk && pagesOk);
  check("Osirus model: Vocoder/Input Follower dropped, Unison pill present", noFakePages && hasUnison);

  // 3. InfeKt-aligned classic Virus B/C matrix: 186 active, zero duplicates, 18 non-InfeKt omitted
  {
    static const int kClassicPresent[] = {5, 7, 10, 35, 38, 97, 98, 99, 100, 101, 102, 129, 144};
    static const int kTiNoopsOmitted[] = {
      8, 50, 103, 104, 111, 143, 156, 166, 167, 179, 180, 181, 190, 191, 250, 251, 252, 255
    };
    bool ok = kTIParamCount == 186;
    for (int by : kClassicPresent)
      ok &= FindTIParam(by) != nullptr && seenCount[(size_t) by] == 1;
    for (int by : kTiNoopsOmitted)
      ok &= FindTIParam(by) == nullptr && seenCount[(size_t) by] == 0;
    for (int i = 0; i < kTIParamCount; ++i)
      ok &= seenCount[(size_t) kTIParams[i].byte] == 1;
    check("InfeKt matrix: 186 active unique, A38/A97..102/B1 paged, 18 omitted", ok);
  }

  // 4. Easy Edit 16-slot parity
  int n = 0;
  const int* easy = EasyBytes(&n);
  bool easyOk = n == 16 && easy[0] == 17 && easy[4] == 40 && easy[7] == 46 &&
                easy[11] == 63 && easy[12] == 54 && easy[15] == 58;
  for (int i = 0; i < n; ++i)
    easyOk &= FindTIParam(easy[i]) != nullptr;
  check("Easy Edit: 16 slots matching eng_infekt.c va_map, all in table", easyOk);

  // 5. Tab switching & remembered sub-section per tab
  {
    DeskState nav;
    int b[16];
    nav.page = 0;
    bool ok = PageBytes(nav, b, 16) == 16 && b[0] == 17 && b[15] == 58;
    const int oscFirst = SelectTab(nav, 1);
    ok &= oscFirst == 1 && TabForPage(nav.page) == 1;
    SelectPage(nav, 5); // Filter 1 in tab 1
    const int fxFirst = SelectTab(nav, 3);
    ok &= fxFirst == FirstPageOfTab(3) && TabForPage(nav.page) == 3;
    const int backToOsc = SelectTab(nav, 1);
    ok &= backToOsc == 5; // remembers Filter 1
    const int backToEasy = SelectTab(nav, 0);
    ok &= backToEasy == 0;
    nav.page = PageCount() + 5;
    const int past = PageBytes(nav, b, 16);
    ok &= nav.page == 0 && past == 16;
    nav.page = 1;
    const int r16 = PageBytes(nav, b, 16), r4 = PageBytes(nav, b, 4);
    ok &= r16 > 0 && r16 <= 16 && r4 <= 4 && r16 >= r4;
    check("Tab/pill navigation: SelectTab remembers sub-page, clamps bounds", ok);
  }

  // 6. FormatDisplayValue() across real Virus B/C valueLists & formats
  {
    char buf[64];
    auto fmt = [&](int byte, int v) -> const char* {
      const TIParam* p = FindTIParam(byte);
      return p ? FormatDisplayValue(*p, v, buf, sizeof buf) : "";
    };
    bool ok = true;
    ok &= std::strcmp(fmt(10, 0), "Left") == 0;
    ok &= std::strcmp(fmt(10, 64), "Center") == 0;
    ok &= std::strcmp(fmt(10, 127), "Right") == 0;
    ok &= std::strcmp(fmt(10, 52), "-12") == 0;
    ok &= std::strcmp(fmt(17, 0), "Wave") == 0;
    ok &= std::strcmp(fmt(17, 64), "Saw") == 0;
    ok &= std::strcmp(fmt(17, 127), "Pulse") == 0;
    ok &= std::strcmp(fmt(19, 0), "Sine") == 0;
    ok &= std::strcmp(fmt(19, 1), "Triangle") == 0;
    ok &= std::strcmp(fmt(19, 2), "Wave 3") == 0;
    ok &= std::strcmp(fmt(20, 52), "-12") == 0;
    ok &= std::strcmp(fmt(20, 64), "0") == 0;
    ok &= std::strcmp(fmt(20, 76), "+12") == 0;
    ok &= std::strcmp(fmt(49, 2), "Soft") == 0;
    ok &= std::strcmp(fmt(51, 0), "LowPass") == 0;
    ok &= std::strcmp(fmt(51, 1), "HighPass") == 0;
    ok &= std::strcmp(fmt(51, 7), "Analog 4P") == 0;
    ok &= std::strcmp(fmt(53, 0), "Serial 4") == 0;
    ok &= std::strcmp(fmt(57, 0), "Infinite") == 0;
    ok &= std::strcmp(fmt(57, 64), "Fall") == 0;
    ok &= std::strcmp(fmt(57, 127), "Rise") == 0;
    ok &= std::strcmp(fmt(97, 1), "Twin") == 0;
    ok &= std::strcmp(fmt(112, 1), "Delay") == 0;
    ok &= std::strcmp(fmt(129, 3), "Up&Down") == 0;
    ok &= std::strcmp(fmt(129, 6), "Chord") == 0;
    ok &= std::strcmp(fmt(130, 0), "1") == 0;
    ok &= std::strcmp(fmt(134, 0), "50%") == 0;
    ok &= std::strcmp(fmt(134, 127), "75%") == 0;
    ok &= std::strcmp(fmt(144, 57), "120 BPM") == 0;
    ok &= std::strcmp(fmt(145, 0), "Off") == 0;
    ok &= std::strcmp(fmt(145, 4), "1/16") == 0;
    ok &= std::strcmp(fmt(161, 36), "C1") == 0;
    ok &= std::strcmp(fmt(192, 3), "ModWheel") == 0;
    ok &= std::strcmp(fmt(193, 24), "Cutoff") == 0;
    check("FormatDisplayValue: Osirus valueLists, bipolar, Pan/Shape/BPM/Note", ok);
  }

  // 7. FindTIParam sparse lookup
  {
    bool ok = true;
    int have = 0;
    for (int by = 0; by < 256; ++by) {
      const TIParam* p = FindTIParam(by);
      bool listed = false;
      for (int i = 0; i < kTIParamCount; ++i) listed |= kTIParams[i].byte == by;
      ok &= (p != nullptr) == listed && (!p || p->byte == by);
      have += listed;
    }
    check("FindTIParam: every listed byte finds its entry, every gap is null", ok && have == 186);
  }

  // 8. Isolated clamped SetByte edits + PatchName reading
  {
    DeskState es;
    ApplyPatch(es, InitPatch());
    std::array<uint8_t, 256> orig = es.patch;
    int edits = 0;
    es.onEdit = [&edits]() { edits++; };
    bool ok = es.loaded;
    ok &= SetByte(es, 38, 77);       // A38 Ringmod
    ok &= SetByte(es, 97, 99);       // A97 Unison Mode (clamps to max 15)
    ok &= es.patch[97] == 15;
    ok &= SetByte(es, 129, 12);      // B1 Arp Mode (clamps to max 6)
    ok &= es.patch[129] == 6;
    ok &= SetByte(es, 114, 42);      // A114 Delay Time
    ok &= !SetByte(es, 114, 42);     // same value: no spurious edit
    ok &= !SetByte(es, 300, 1);      // out of bounds refused
    ok &= edits == 4;
    for (int by = 0; by < 256; ++by) {
      if (by == 38 || by == 97 || by == 129 || by == 114) continue;
      ok &= es.patch[(size_t) by] == orig[(size_t) by];
    }
    char nm[11];
    std::memcpy(es.patch.data() + 128 + 112, "AcidLead  ", 10);
    ok &= std::strcmp(PatchName(es, nm), "AcidLead") == 0;
    check("SetByte & PatchName: isolated clamped edits, reads B112..B121 name", ok);
  }

  // 9. ResetByte
  {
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

  // 10. DisplayValue integer offset (kept for compatibility)
  {
    TIParam centre {20, 16, 112, 64, true, "Osc1 Semitone"};
    TIParam oneSided {40, 0, 127, 0, true, "Cutoff"};
    check("DisplayValue: midpoint reads 0, off-centre reads raw byte",
          DisplayValue(centre, 64) == 0 && DisplayValue(centre, 76) == 12 &&
          DisplayValue(centre, 52) == -12 && DisplayValue(oneSided, 64) == 64);
  }

  // 11. ED_VA_GET / ED_VA_PUT 512-byte 7-bit SysEx packing
  {
    uint8_t src[256], wire[512], dst[256];
    for (int i = 0; i < 256; ++i) src[i] = (uint8_t) i;
    PackVaPatch512(src, wire);
    bool wire7bit = true;
    for (int i = 0; i < 512; ++i) wire7bit &= (wire[i] & 0x80u) == 0;
    UnpackVaPatch512(wire, dst);
    check("ED_VA 512-byte 7-bit packing preserves all 256 values (0x00..0xFF)",
          kEdVaGet == 74 && kEdVaPut == 75 && wire7bit && std::memcmp(src, dst, 256) == 0);
  }

  std::printf("%s\n", fails ? "VIRUS DESK TEST FAILED" : "virus desk test passed");
  return fails;
}
