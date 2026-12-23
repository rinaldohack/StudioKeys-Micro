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
  /* every byte is 7-bit (0..127): the Virus patch format, and the VA bank packs 7 bits to the byte */
  for (i = 0; i < 256; i++) patch[i] = (uint8_t)((10 + i) & 0x7F);
  patch[40] = 90;   /* cutoff */
  patch[59] = 20;   /* amp attack */
  patch[5] = 30;    /* portamento */

  /* load onto the selected track, render several audio blocks, and verify all 256 bytes survive
   * (regression: infekt_patch_load used to set va_seen=-1, clobbering 16 bytes on the next block) */
  if (!sk_host_infekt_load_patch(patch, 256u)) { printf("FAIL: load refused\n"); fail = 1; }
  {
    float lbuf[128], rbuf[128];
    sk_host_render_f32(lbuf, rbuf, 128u);
    sk_host_render_f32(lbuf, rbuf, 128u);
  }
  memset(back, 0, sizeof back);
  if (!sk_host_infekt_read_patch(back, 256u)) { printf("FAIL: read refused\n"); fail = 1; }
  if (memcmp(back, patch, 256) != 0) {
    int j, shown = 0;
    printf("FAIL: read-back differs from the load after render:");
    for (j = 0; j < 256 && shown < 8; j++)
      if (back[j] != patch[j]) { printf(" byte %d got %d want %d;", j, back[j], patch[j]); shown++; }
    printf("\n");
    fail = 1;
  }

  /* a short or null argument is refused, not read past */
  if (sk_host_infekt_load_patch(patch, 255u) || sk_host_infekt_load_patch(0, 256u) ||
      sk_host_infekt_read_patch(0, 256u)) {
    printf("FAIL: a short or null argument was accepted\n");
    fail = 1;
  }

  /* the end-to-end user preset path: save the loaded patch (up_store -> va_store), replace it on
   * the track, apply the slot (up_load -> va_track_load) and get the saved patch back */
  {
    uint8_t other[256];
    const uint32_t slot = 3u;
    if (!sk_host_user_save(slot)) { printf("FAIL: the save was refused\n"); fail = 1; }
    for (i = 0; i < 256; i++) other[i] = (uint8_t)((100 - i) & 0x7F);
    if (!sk_host_infekt_load_patch(other, 256u)) { printf("FAIL: the overwrite load was refused\n"); fail = 1; }
    memset(back, 0, sizeof back);
    sk_host_infekt_read_patch(back, 256u);
    if (memcmp(back, other, 256) != 0) { printf("FAIL: the overwrite did not take\n"); fail = 1; }
    if (!sk_host_user_apply(slot)) { printf("FAIL: applying the slot was refused\n"); fail = 1; }
    memset(back, 0, sizeof back);
    sk_host_infekt_read_patch(back, 256u);
    if (memcmp(back, patch, 256) != 0) {
      int j, shown = 0;
      printf("FAIL: the saved patch did not come back:");
      for (j = 0; j < 256 && shown < 8; j++)
        if (back[j] != patch[j]) { printf(" byte %d got %d want %d;", j, back[j], patch[j]); shown++; }
      printf("\n");
      fail = 1;
    }
    /* the tag skips the name: a rename keeps the patch, a changed record drops it */
    if (!sk_host_user_rename(slot, "RENAMED")) { printf("FAIL: the rename was refused\n"); fail = 1; }
    if (!sk_host_user_apply(slot)) { printf("FAIL: applying the renamed slot was refused\n"); fail = 1; }
    memset(back, 0, sizeof back);
    sk_host_infekt_read_patch(back, 256u);
    if (memcmp(back, patch, 256) != 0) { printf("FAIL: a rename lost the patch\n"); fail = 1; }

    /* erase, then save another patch into the same slot: the entry is reused, never stale */
    {
      uint8_t third[256];
      for (i = 0; i < 256; i++) third[i] = (uint8_t)((i * 3 + 7) & 0x7F);
      if (!sk_host_user_erase(slot)) { printf("FAIL: the erase was refused\n"); fail = 1; }
      if (sk_host_user_used(slot)) { printf("FAIL: the erased slot still reads used\n"); fail = 1; }
      if (!sk_host_infekt_load_patch(third, 256u)) { printf("FAIL: the third load was refused\n"); fail = 1; }
      if (!sk_host_user_save(slot)) { printf("FAIL: the save after erase was refused\n"); fail = 1; }
      if (!sk_host_infekt_load_patch(other, 256u)) { printf("FAIL: the scrub load was refused\n"); fail = 1; }
      if (!sk_host_user_apply(slot)) { printf("FAIL: applying the re-saved slot was refused\n"); fail = 1; }
      memset(back, 0, sizeof back);
      sk_host_infekt_read_patch(back, 256u);
      if (memcmp(back, third, 256) != 0) { printf("FAIL: the re-saved patch is not the third one\n"); fail = 1; }
    }
  }

  /* past the 16-entry VA patch bank the save is refused, not stored patch-less */
  {
    const uint32_t past = 20u;
    if (sk_host_user_used(past)) { printf("FAIL: slot 20 is used before the save\n"); fail = 1; }
    if (sk_host_user_save(past)) { printf("FAIL: a save past the VA bank reported success\n"); fail = 1; }
    if (sk_host_user_used(past)) { printf("FAIL: a refused save left a record behind\n"); fail = 1; }
  }

  /* the engine switch: loading a patch onto a track that is on another engine puts it on ANALOG */
  {
    uint32_t r, moved = 0;
    for (r = 1; r < 12u; r++)
      if (sk_host_engine_factory_apply(r, 0u) && sk_host_trk_engine_rank(0) != 0u) {
        moved = r;
        break;
      }
    if (!moved) {
      printf("FAIL: could not move the track off ANALOG\n");
      fail = 1;
    } else {
      if (!sk_host_infekt_load_patch(patch, 256u)) { printf("FAIL: the load after the switch was refused\n"); fail = 1; }
      if (sk_host_trk_engine_rank(0) != 0u) { printf("FAIL: the track is not on ANALOG after the load\n"); fail = 1; }
      memset(back, 0, sizeof back);
      sk_host_infekt_read_patch(back, 256u);
      if (memcmp(back, patch, 256) != 0) { printf("FAIL: the patch after the engine switch is wrong\n"); fail = 1; }
    }
  }
  printf(fail ? "FAILED\n" : "PASS\n");
  return fail;
}
