/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* The desk's path into the InfeKt engine: sk_host_infekt_load_patch / sk_host_infekt_read_patch in
 * host/sk_host.c with SKM_INFECT=1 (the VST's build). The desk's multi-page editor pushes the whole
 * 256-byte Virus patch through these; nothing host-side exercised them before. */
#include "sk_host.h"
#include <stdio.h>
#include <string.h>

int main(void)
{
  uint8_t patch[256], back[256];
  int i, fail = 0;

  sk_host_init();
  sk_host_boot();
  for (i = 0; i < 256; i++) patch[i] = (uint8_t)(10 + i);
  patch[40] = 90;   /* cutoff */
  patch[59] = 20;   /* amp attack */
  patch[5] = 30;    /* portamento */

  /* load onto the selected track, then read it back */
  if (!sk_host_infekt_load_patch(patch, 256u)) { printf("FAIL: load refused\n"); fail = 1; }
  memset(back, 0, sizeof back);
  if (!sk_host_infekt_read_patch(back, 256u)) { printf("FAIL: read refused\n"); fail = 1; }
  if (memcmp(back, patch, 256) != 0) { printf("FAIL: read-back differs from the load\n"); fail = 1; }

  /* a short or null argument is refused, not read past */
  if (sk_host_infekt_load_patch(patch, 255u) || sk_host_infekt_load_patch(0, 256u) ||
      sk_host_infekt_read_patch(0, 256u)) {
    printf("FAIL: a short or null argument was accepted\n");
    fail = 1;
  }
  printf(fail ? "FAILED\n" : "PASS\n");
  return fail;
}
