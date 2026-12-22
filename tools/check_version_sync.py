#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
"""Verify SKM_VERSION, PLUG_VERSION_STR, PLUG_VERSION_HEX and CMake project VERSION agree."""
from __future__ import annotations

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]


def must(pattern: str, path: pathlib.Path, label: str) -> re.Match[str]:
    text = path.read_text(encoding="utf-8")
    m = re.search(pattern, text, re.M)
    if not m:
        raise SystemExit(f"version sync: missing {label} in {path.relative_to(ROOT)}")
    return m


def main() -> int:
    fw_ver = must(r'^\s*#define\s+SKM_VERSION\s+"v(\d+\.\d+\.\d+)"', ROOT / "firmware/src/studiokeys.c", "SKM_VERSION").group(1)
    host_ver = must(r'^\s*#define\s+SKM_VERSION\s+"v(\d+\.\d+\.\d+)"', ROOT / "host/sk_host.c", "SKM_VERSION").group(1)
    plug_str = must(r'^\s*#define\s+PLUG_VERSION_STR\s+"(\d+\.\d+\.\d+)"', ROOT / "plugin/StudioKEYS/config.h", "PLUG_VERSION_STR").group(1)
    plug_hex_s = must(r'^\s*#define\s+PLUG_VERSION_HEX\s+(0x[0-9A-Fa-f]+)', ROOT / "plugin/StudioKEYS/config.h", "PLUG_VERSION_HEX").group(1)
    cmake_ver = must(r'^\s*project\s*\(\s*StudioKEYS\s+VERSION\s+(\d+\.\d+\.\d+)\s*\)', ROOT / "plugin/StudioKEYS/CMakeLists.txt", "project(StudioKEYS VERSION ...)").group(1)

    maj, mn, pat = (int(x) for x in fw_ver.split("."))
    want_hex = (maj << 16) | (mn << 8) | pat
    got_hex = int(plug_hex_s, 16)

    bad = []
    if host_ver != fw_ver:
        bad.append(f"host/sk_host.c SKM_VERSION={host_ver} != {fw_ver}")
    if plug_str != fw_ver:
        bad.append(f"plugin/StudioKEYS/config.h PLUG_VERSION_STR={plug_str} != {fw_ver}")
    if got_hex != want_hex:
        bad.append(f"plugin/StudioKEYS/config.h PLUG_VERSION_HEX=0x{got_hex:08X} != 0x{want_hex:08X}")
    if cmake_ver != fw_ver:
        bad.append(f"plugin/StudioKEYS/CMakeLists.txt VERSION={cmake_ver} != {fw_ver}")

    if bad:
        for line in bad:
            print(f"version sync FAIL: {line}", file=sys.stderr)
        return 1
    print(f"version sync ok (v{fw_ver}, hex 0x{want_hex:08X})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
