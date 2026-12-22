// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
// The Virus desk's page logic (plugin/StudioKEYS/VirusDeskLogic.h) on the generated TI model:
// every parameter byte is in 0..255 and min <= default <= max, every page run is in bounds, the
// Easy Edit is the old 8-knob window's bytes, and PageBytes gathers a page within the cap.
#include "VirusDeskLogic.h"

#include <cstdio>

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
    bytesOk &= p.min <= p.max && p.def >= p.min && p.def <= p.max;
  }
  for (int pg = 0; pg < kTIPageCount; pg++) {
    const TIPage& p = kTIPages[pg];
    pagesOk &= p.nruns > 0 && p.runs0 >= 0 && p.runs0 + p.nruns <= kTIPageRunCount;
    for (int r = 0; r < p.nruns; r++) {
      const int16_t* run = kTIPageRuns[p.runs0 + r];
      pagesOk &= run[0] >= 0 && run[0] <= run[1] && run[1] <= 255;
    }
  }
  check("the TI model: every range holds its default, every page run is in bounds", bytesOk && pagesOk);

  int n = 0;
  const int* easy = EasyBytes(&n);
  bool easyOk = n == 12 && easy[0] == 17 && easy[4] == 40 && easy[7] == 46 && easy[11] == 63;
  for (int i = 0; i < n; i++) {
    const TIParam* p = FindTIParam(easy[i]);
    easyOk &= p != nullptr;
  }
  check("the Easy Edit is the old 8-knob window's bytes, each with a TI entry", easyOk);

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
    check("FindTIParam: every listed byte finds its entry, every gap is null", ok && have < 256 && have > 0);
  }

  DeskState st;
  int b[16];
  st.page = 0;
  check("page 0 gathers the 12 Easy Edit bytes", PageBytes(st, b, 16) == 12 && b[0] == 17);
  st.page = kTIPageCount + 5;
  const int past = PageBytes(st, b, 16);
  check("a page past the end is clamped to 0", st.page == 0 && past == 12);
  st.page = 1;
  int r16 = PageBytes(st, b, 16), r4 = PageBytes(st, b, 4);
  check("page 1 gathers its runs, and the cap holds (4 asked for, at most 4 given)",
        r16 > 0 && r16 <= 16 && r4 <= 4 && r16 >= r4);

  {   // a byte reset: to INIT's value, reported once, and onEdit runs
    DeskState rs;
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

  std::printf("%s\n", fails ? "VIRUS DESK TEST FAILED" : "virus desk test passed");
  return fails;
}
