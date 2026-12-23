/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion */
/* P16: the host surface the companion's AUTOMATION window drives (sk_host_motion_*), in the state the
 * single-patch firmware left it in: every query says empty / off and every mutation is refused, because
 * the step grid that played an event back is gone. The API is kept so the plug-in links until the
 * window itself is removed (Commit 3C); this guards the contract it can still promise —
 *   - the pool reads as empty, unarmed and off for every track index the header mentions
 *   - a write, an overwrite, a removal and a clear report refusal and change nothing about the patch
 *   - a knob move still reaches the patch, so the stubs are inert rather than broken
 * The recording itself was firmware-side and went with the sequencer (tests/motion_test.c keeps the
 * stored-project half). Built by tests/run_tests.sh. */
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "sk_host.h"

static int fails;

static void check(const char* what, int ok, const std::string& note = {})
{
  std::printf("motion host: %-58s %s", what, ok ? "ok" : "FAIL");
  if (!note.empty())
    std::printf("  (%s)", note.c_str());
  std::printf("\n");
  fails += !ok;
}

int main()
{
  sk_host_init();
  sk_host_boot();

  const uint32_t pe0 = sk_host_pe0_id();
  for (uint32_t tr = 0; tr < 4u; ++tr)
    sk_host_motion_clear(tr);

  check("the pool reads empty, off and unarmed",
        sk_host_motion_count(0) == 0u && !sk_host_motion_on(0) && !sk_host_motion_armed(0));
  check("  for every track index the header still mentions",
        sk_host_motion_count(1) == 0u && !sk_host_motion_on(2) && !sk_host_motion_armed(3));

  sk_host_motion_set_armed(0, 1);
  check("arming does nothing", !sk_host_motion_armed(0) && !sk_host_motion_armed(1));
  sk_host_motion_set_on(1, 1);
  check("playback switch does nothing", !sk_host_motion_on(0) && !sk_host_motion_on(1));

  int lo = 0, hi = 0;
  check("the range of a parameter is not offered", !sk_host_motion_range(0, pe0, &lo, &hi));
  char label[16] = {};
  check("nor its label", !sk_host_motion_label(0, pe0, label, sizeof label) && !label[0]);

  struct sk_host_param_info inf = {};
  if (!sk_host_get_param_info(pe0, &inf) || inf.min >= inf.max) {
    std::printf("motion host: SKIP the knob move (no in-range value for P_E0)\n");
    ++fails;
  }
  const int32_t before = sk_host_get_param(pe0);
  const int32_t target = before > inf.min ? before - 1 : inf.min + (inf.max - inf.min) / 2;
  sk_host_set_param(pe0, target);
  check("an ordinary knob move still reaches the patch", sk_host_get_param(pe0) == target);
  check("  and records nothing", sk_host_motion_count(0) == 0u);

  check("a write is refused", sk_host_motion_set_event(0, 3, pe0, target) == 1 &&
        sk_host_motion_count(0) == 0u);
  uint32_t step = 0, param = 0;
  int32_t value = 0;
  check("nothing to read back", !sk_host_motion_event(0, 0, &step, &param, &value));
  check("so neither is an overwrite of the same cell",
        sk_host_motion_set_event(0, 3, pe0, target + 1) == 1 && sk_host_motion_count(0) == 0u);
  check("nor one on another track", sk_host_motion_set_event(3, 0, pe0, target) == 1 &&
        sk_host_motion_count(3) == 0u);

  check("a removal reports none", sk_host_motion_remove_event(0, 9, pe0) == 1);
  sk_host_motion_clear(0);
  check("clearing is inert and leaves the patch alone",
        sk_host_motion_count(0) == 0u &&
        sk_host_get_param(pe0) == target);

  check("no event survives any of that", sk_host_motion_count(0) == 0u && !sk_host_motion_event(0, 0, &step, &param, &value));

  std::printf("%s\n", fails ? "MOTION HOST TEST FAILED" : "motion host API tests passed");
  return fails != 0;
}
