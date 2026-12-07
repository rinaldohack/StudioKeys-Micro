/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
 *
 * H3 — a DAW project the host hands back must reach the running firmware.
 *
 * UnserializeState used to memcpy the blob straight into the host NOR buffer and stop there. Two
 * ways that loses the project:
 *   (a) setState before the first boot — sk_host_init() then erases the NOR, overlays the disk
 *       image (nor.bin) and reboots, so the blob never survives to be parsed;
 *   (b) setState after boot — the bytes change but persist_boot()/settings_init() have already
 *       run, so the firmware RAM keeps the old project and nothing visibly restores.
 * sk_host_restore() closes both: it defers when the device is not booted yet (overlaid after the
 * disk image in sk_host_init), and reboots the device onto the blob when it is.
 *
 * Ordering (a) only exists in a process that has never booted the device, and sk_host_inited never
 * resets, so it is exercised by re-execing this binary in "blob" mode: the child boots, sets a
 * marker, writes the NOR image to a file; the parent (which has not booted) restores that file and
 * checks the marker survives its own init. Ordering (b), the args and the concurrent render run
 * in-process. Built by tests/run_tests.sh against host/sk_host.c; runs in a throwaway HOME.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "sk_host.h"

namespace {

int g_checks = 0, g_fails = 0;

void chk(const char* what, int ok)
{
  ++g_checks;
  if (!ok) {
    ++g_fails;
    std::printf("FAIL  %s\n", what);
  }
}

const uint32_t kLevel = 0; /* P_LEVEL, core.h's first track param: always in the project blob */

void render_ms(uint32_t ms)
{
  static std::vector<float> L(512), R(512);
  uint32_t frames = (uint32_t) ((uint64_t) ms * SK_HOST_FS / 1000u);
  while (frames) {
    uint32_t n = frames < 512u ? frames : 512u;
    sk_host_render_f32(L.data(), R.data(), n);
    frames -= n;
  }
}

int marker_value() { return sk_host_get_param(kLevel) == 100 ? 40 : 100; }

/* Build the blob the way the plugin's SerializeState does: set a marker, save, then copy the NOR
 * image once the snapshot has landed (snap_save is deferred to the next transport stop, so it is
 * flushed by the render before the copy). */
void make_blob(const char* path)
{
  sk_host_init();
  sk_host_boot();
  render_ms(30);
  const int want = marker_value();
  sk_host_set_param(kLevel, want);
  sk_host_snap_save();
  render_ms(30);
  if (sk_host_get_param(kLevel) != want) {
    std::fprintf(stderr, "blob child: marker did not stick\n");
    std::exit(3);
  }
  FILE* f = std::fopen(path, "wb");
  if (!f) {
    std::fprintf(stderr, "blob child: cannot write %s\n", path);
    std::exit(3);
  }
  std::fwrite(sk_host_nor(), 1, sk_host_nor_size(), f);
  std::fclose(f);
  f = std::fopen((std::string(path) + ".want").c_str(), "w");
  if (!f)
    std::exit(3);
  std::fprintf(f, "%d\n", want);
  std::fclose(f);
}

/* Ordering (a): the parent has never booted, so the restore must defer and then win over the disk
 * image when init finally runs. Returns non-zero to signal "not run" to the caller. */
int run_ordering_a(const std::string& blobPath)
{
  FILE* f = std::fopen(blobPath.c_str(), "rb");
  if (!f)
    return 1;
  std::vector<uint8_t> blob(sk_host_nor_size());
  const size_t got = std::fread(blob.data(), 1, blob.size(), f);
  std::fclose(f);
  if (got != blob.size())
    return 1;

  /* the marker the child baked into the blob, so the parent can assert the parsed project carries
   * it rather than restating a literal here */
  int want = -1;
  f = std::fopen((blobPath + ".want").c_str(), "r");
  if (!f || std::fscanf(f, "%d", &want) != 1) {
    if (f)
      std::fclose(f);
    return 1;
  }
  std::fclose(f);

  const int rc = sk_host_restore(blob.data(), (uint32_t) blob.size());
  chk("a: a restore before init is deferred", rc == 1);
  chk("a: nothing applied yet", sk_host_restore_consumed() == 0);

  sk_host_init();   /* erases + overlays the disk image, then sees the stashed blob after it */
  sk_host_boot();
  render_ms(30);
  chk("a: the blob won over the disk image", sk_host_get_param(kLevel) == want);
  chk("a: restore_consumed fired once", sk_host_restore_consumed() == 1);
  chk("a: restore_consumed is a single shot", sk_host_restore_consumed() == 0);
  return 0;
}

} // namespace

int main(int argc, char** argv)
{
  std::string tmp;
  /* child mode: produce a blob file and exit */
  if (argc == 3 && std::strcmp(argv[1], "blob") == 0) {
    make_blob(argv[2]);
    return 0;
  }
  if (argc == 4 && std::strcmp(argv[1], "a") == 0) {
    if (run_ordering_a(argv[3]) != 0)
      return 2;
    if (g_fails == 0)
      std::printf("  ordering (a) ok: the pre-init blob won over the disk image\n");
    return g_fails == 0 ? 0 : 1;
  }
  if (argc == 3 && std::strcmp(argv[1], "run") == 0) {
    tmp = argv[2];                       /* the suite passes its own scratch dir */
  } else {
    std::fprintf(stderr, "usage: %s run <tmpdir>\n", argv[0]);
    return 2;
  }
  std::string blobPath = tmp + "/nor_blob.bin";
  std::string markerPath = tmp + "/nor_marker.bin";

  /* Ordering (a) in a fresh subprocess (a blob-making child, then a fresh parent that defers). */
  {
    std::string cmd = std::string("\"") + argv[0] + "\" blob \"" + blobPath + "\"";
    if (std::system(cmd.c_str()) != 0) {
      std::printf("FAIL  could not build the blob (subprocess)\n");
      return 1;
    }
    cmd = std::string("\"") + argv[0] + "\" a \"" + markerPath + "\" \"" + blobPath + "\"";
    if (std::system(cmd.c_str()) != 0) {
      std::printf("FAIL  ordering (a) subprocess reported failures\n");
      ++g_fails;
    } else {
      ++g_checks;
      std::printf("state restore: ordering (a) deferred-then-applied ok\n");
    }
  }

  /* ---- ordering (b): the blob arrives after the device is already running ---- */
  {
    sk_host_init();
    sk_host_boot();
    render_ms(50);
    sk_host_select_track(0);

    const int want = marker_value();
    sk_host_set_param(kLevel, want);
    sk_host_snap_save();
    render_ms(30);
    chk("b: set the marker before snapshotting", sk_host_get_param(kLevel) == want);
    const uint32_t sig = sk_host_state_sig();
    std::vector<uint8_t> blob(sk_host_nor_size());
    std::memcpy(blob.data(), sk_host_nor(), blob.size());

    sk_host_set_param(kLevel, want == 100 ? 20 : 40); /* move the running project away */
    render_ms(10);
    chk("b: the running project moved away",
        sk_host_get_param(kLevel) != want && sk_host_state_sig() != sig);

    const uint32_t flashBefore = sk_host_flash_writes();
    const int rc = sk_host_restore(blob.data(), (uint32_t) blob.size());
    chk("b: a restore on a booted device applies now", rc == 0);
    render_ms(30);
    chk("b: the firmware adopted the blob", sk_host_get_param(kLevel) == want);
    chk("b: the signature is back to the blob's", sk_host_state_sig() == sig);
    chk("b: restore_consumed fired once", sk_host_restore_consumed() == 1);
    chk("b: a restore is not a flash write", sk_host_flash_writes() == flashBefore);
  }

  /* ---- arg guards + a render thread racing the restore ---- */
  {
    sk_host_init();
    sk_host_boot();
    render_ms(30);
    chk("bad args refused: null", sk_host_restore(nullptr, 16) == 2);
    chk("bad args refused: empty", sk_host_restore(sk_host_nor(), 0) == 2);
    chk("bad args refused: too big",
        sk_host_restore(sk_host_nor(), sk_host_nor_size() + 1) == 2);

    std::vector<uint8_t> img(sk_host_nor_size());
    std::memcpy(img.data(), sk_host_nor(), img.size());
    int race = 0;
    std::thread renderThread([&race] {
      for (int i = 0; i < 400 && race == 0; ++i) {
        float L[128], R[128];
        sk_host_render_f32(L, R, 128);
      }
    });
    for (int i = 0; i < 10; ++i) {
      const int rc = sk_host_restore(img.data(), (uint32_t) img.size());
      if (rc != 0 && rc != 1)
        race = rc; /* anything but applied / deferred is a failure */
    }
    renderThread.join();
    chk("restore survives a concurrent render", race == 0);
    render_ms(30);
  }

  if (g_fails == 0)
    std::printf("state restore ok (%d checks: both orderings, args, concurrent render)\n", g_checks);
  else
    std::printf("state restore: %d/%d FAILED\n", g_fails, g_checks);
  return g_fails == 0 ? 0 : 1;
}
