// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
// The Virus TI import in plugin/StudioKEYS/ImportBay.h, the real code (tools/check_virus_bay.py
// only mirrors it in Python): a synthetic Access single dump parses to one ANALOG bay row with
// the page's values, its whole SysEx kept, and a page -> ANALOG -> page round trip keeps the name.
#include "ImportBay.h"

#include <cstdio>
#include <cstring>
#include <vector>

static int fails;
static void check(const char* what, bool ok)
{
  std::printf("%-70s %s\n", what, ok ? "ok" : "FAIL");
  fails += !ok;
}

int main()
{
  // a classic single: F0 00 20 33 01 dd 10 bb ss, pages A+B, padding to 520+, checksum, F7
  uint8_t page[256];
  skimport::FillVirusInitPages(page);
  page[17] = 64;      // shape: SAW
  page[26] = 74;      // detune 10 over the centre
  page[40] = 100;     // cutoff
  page[42] = 20;      // resonance
  page[94] = 1;      // key mode: mono
  page[5] = 30;      // portamento
  std::memcpy(page + 128 + 112, "VIRUS TEST", 10);
  std::vector<uint8_t> msg = {0xF0, 0x00, 0x20, 0x33, 0x01, 0x00, 0x10, 0x00};
  msg.insert(msg.end(), page, page + 256);
  while (msg.size() < 519)
    msg.push_back(0);
  msg.push_back(0);  // checksum
  msg.push_back(0xF7);

  ImportBay bay;
  const int n = bay.LoadVirusTi(msg.data(), msg.size());
  check("one Access single loads one bay row", n == 1 && bay.Rows().size() == 1u);
  const BayRow& row = bay.Rows()[0];
  check("  it is an ANALOG row named from page B", row.engine == "ANALOG" && row.name == "VIRUS TEST");
  check("  the whole SysEx is kept", row.original.size() == msg.size() &&
        std::memcmp(row.original.data(), msg.data(), msg.size()) == 0);
  int16_t an[12];
  const bool unpacked = AnalogBlobUnpack(row.converted, an);
  check("  24-byte ANALOG blob: cutoff, reso, mono and glide come through",
        unpacked && row.converted.size() == 24u && an[4] == 100 && an[5] == 20 &&
        row.mono == 1 && row.glide == 30);

  int16_t back[12];
  std::string name2;
  int mono2 = 0, glide2 = 0;
  uint8_t page2[256];
  skimport::AnalogToVirusPages(an, "ROUND TRIP", 1, 12, page2);
  skimport::VirusPagesToAnalog(page2, back, &mono2, &glide2, &name2);
  check("  page -> ANALOG -> page keeps the name, mono, glide and cutoff",
        name2 == "ROUND TRIP" && mono2 == 1 && glide2 == 12 && back[4] == an[4]);

  {   // the export path end to end: ExportVirus -> LoadVirusTi keeps the name and the values
    LibPatch lp;
    lp.name = "EXPORTED";
    lp.engine = "ANALOG";
    lp.mono = 1;
    lp.glide = 9;
    AnalogBlobPack(lp.blob, an);
    lp.original = msg;
    const std::vector<uint8_t> out = bay.ExportVirus(lp);
    ImportBay bay2;
    const int n2 = out.empty() ? 0 : bay2.LoadVirusTi(out.data(), out.size());
    check("  ExportVirus -> LoadVirusTi keeps the name and the ANALOG values",
          n2 == 1 && bay2.Rows()[0].name == "EXPORTED" && bay2.Rows()[0].engine == "ANALOG" &&
          AnalogBlobUnpack(bay2.Rows()[0].converted, back) && back[4] == an[4] && back[5] == an[5]);
  }

  {   // the short / partial Access message (the demo button): one ANALOG row either way
    const std::vector<uint8_t> bare = {0xF0, 0x00, 0x20, 0x33, 0x01, 0x00, 0x10, 0x00, 0xF7};
    ImportBay bay3;
    check("a bare Access header loads one default ANALOG row", bay3.LoadVirusTi(bare.data(), bare.size()) == 1 &&
          bay3.Rows()[0].engine == "ANALOG" && !bay3.Rows()[0].name.empty());
    std::vector<uint8_t> half = {0xF0, 0x00, 0x20, 0x33, 0x01, 0x00, 0x10, 0x00, 0x00};
    // after a 9-byte header: that is where the code reads it (data + 9; the full single reads + 8 -
    // an asymmetry no real demo dump here settles, so the test only pins the branch as coded)
    half.insert(half.end(), page, page + 128);
    half.push_back(0xF7);
    ImportBay bay4;
    check("  a short demo's 128-byte page is overlaid", bay4.LoadVirusTi(half.data(), half.size()) == 1 &&
          bay4.Rows()[0].tiPage[40] == page[40]);
  }

  std::printf("%s\n", fails ? "TI IMPORT TEST FAILED" : "ti import test passed");
  return fails;
}
