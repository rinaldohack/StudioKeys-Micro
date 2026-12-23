#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
"""Convert the 23 ANALOG_PRESETS in firmware/src/eng_analog.c into 256-byte InfeKt/Virus patches.

Matches firmware/src/eng_infekt.c's va_apply_wave() / va_map[] / va_xmap[] byte-for-byte so the
factory preset conversion and the live 8-knob + ADSR window never drift apart.

Usage:
  python3 tools/gen_va_presets.py           # prints summary table
  python3 tools/gen_va_presets.py --json    # emits JSON array of {name, bytes[256]}
  python3 tools/gen_va_presets.py --header  # emits C header snippet
  python3 tools/gen_va_presets.py --check   # validates all 23 presets parse & map cleanly
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ENG_ANALOG = ROOT / "firmware" / "src" / "eng_analog.c"
INIT_PATCH_H = ROOT / "vendor" / "infekt" / "init_patch.h"

VA_PORTA = 5
VA_O1_SHAPE, VA_O1_PW, VA_O1_WAVE = 17, 18, 19
VA_O2_SHAPE, VA_O2_PW, VA_O2_WAVE, VA_O2_DET, VA_O2_SYNC = 22, 23, 24, 26, 28
VA_OSC_BAL, VA_SUB_VOL, VA_OSC_VOL, VA_NOISE_VOL, VA_RING_VOL = 33, 34, 36, 37, 38
VA_CUT1, VA_RESO1, VA_FENV1, VA_FKF1, VA_SAT_TYPE, VA_F1_MODE = 40, 42, 44, 46, 49, 51
VA_FE_A, VA_FE_D, VA_FE_S, VA_FE_R = 54, 55, 56, 58
VA_AE_A, VA_AE_D, VA_AE_S, VA_AE_R = 59, 60, 61, 63
VA_KEY_MODE, VA_UNISON, VA_UNI_DET, VA_UNI_SPREAD = 94, 97, 98, 99


def clamp127(v: int) -> int:
    return 0 if v < 0 else 127 if v > 127 else v


def load_init_patch() -> list[int]:
    txt = INIT_PATCH_H.read_text(encoding="utf-8")
    body = txt[txt.index("{") + 1:txt.index("};")]
    b = [int(x) for x in re.findall(r"\b\d+\b", body)]
    if len(b) != 256:
        raise SystemExit(f"expected 256 bytes in INIT_PATCH, got {len(b)}")
    return b


def parse_analog_presets() -> list[dict]:
    txt = ENG_ANALOG.read_text(encoding="utf-8")
    m = re.search(r"static const preset_t ANALOG_PRESETS\[\]\s*=\s*\{(.*?)\n\};", txt, re.S)
    if not m:
        raise SystemExit("ANALOG_PRESETS not found in eng_analog.c")
    body = re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S)
    pat = re.compile(
        r'\{"([^"]+)",\s*\{([^}]+)\},\s*\{([^}]+)\},\s*(\d+),\s*(\d+),\s*FX\(([^)]+)\),\s*PAT\((\d+)\)'
        r'(?:,\s*GLIDE\((\d+)\))?(?:,\s*GLMODE\((\d+)\))?\}'
    )
    presets = []
    for pm in pat.finditer(body):
        e = [int(x.strip()) for x in pm.group(2).split(",")]
        env = [int(x.strip()) for x in pm.group(3).split(",")]
        if len(e) != 8 or len(env) != 4:
            raise SystemExit(f"bad preset tuple for {pm.group(1)}")
        presets.append({
            "name": pm.group(1),
            "e": e,
            "env": env,
            "fenv": int(pm.group(4)),
            "mono": int(pm.group(5)),
            "glide": int(pm.group(8)) if pm.group(8) else 0,
            "glmode": int(pm.group(9)) if pm.group(9) else 0,
        })
    if len(presets) != 23:
        raise SystemExit(f"expected 23 ANALOG_PRESETS, got {len(presets)}")
    return presets


def analog_to_infekt_patch(preset: dict, init_patch: list[int]) -> list[int]:
    p = list(init_patch)
    wave, det, mix, nois, cut, res, drv, ktr = [clamp127(v) for v in preset["e"]]
    atk, dec, sus, rel = [clamp127(v) for v in preset["env"]]

    o1_shape, o2_shape, o1_wave, o2_wave = 64, 64, 0, 0
    o1_pw, o2_pw, o2_sync, o2_det = 0, 0, 0, det
    bal, sub, nvol, ring = mix, 0, nois, 0
    unison, uni_det, uni_spread = 0, 0, 0
    f1_mode, sat_type, osc_vol = 0, 0, 64

    if wave == 0:    # SAW
        o1_shape = o2_shape = 64
    elif wave == 1:  # SQR
        o1_shape = o2_shape = 127
    elif wave == 2:  # TRI
        o1_wave = o2_wave = 1
        o1_shape = o2_shape = 0
    elif wave == 3:  # SIN
        o1_shape = o2_shape = 0
    elif wave == 4:  # PWM
        o1_shape = o2_shape = 127
        o1_pw, o2_pw = 32, 96
    elif wave == 5:  # SUP
        o1_shape = o2_shape = 64
        unison, uni_det, uni_spread = 6, det, 0
        bal, o2_det, sub, nvol = 0, 0, nois, 0
    elif wave == 6:  # SYNC
        o1_shape = o2_shape = 64
        o2_sync = 1
    elif wave == 7:  # RING
        o1_shape = o2_shape = 0
        bal, ring = 0, mix
    elif wave == 8:  # HYPE
        o1_shape = o2_shape = 64
        unison, uni_det, uni_spread = 6, clamp127((det * 3) // 2), 0
        bal, o2_det, sub, nvol = 0, 0, nois, 0

    if wave >= 5:
        f1_mode = 0 if drv < 32 else 7 if drv < 64 else 2 if drv < 96 else 1
    elif drv > 0:
        sat_type = 1
        osc_vol = 64 + (drv * 63 + 63) // 127

    updates = {
        VA_O1_WAVE: o1_wave, VA_O2_WAVE: o2_wave,
        VA_O1_SHAPE: o1_shape, VA_O2_SHAPE: o2_shape,
        VA_O1_PW: o1_pw, VA_O2_PW: o2_pw,
        VA_O2_SYNC: o2_sync, VA_O2_DET: o2_det,
        VA_OSC_BAL: bal, VA_SUB_VOL: sub, VA_NOISE_VOL: nvol, VA_RING_VOL: ring,
        VA_UNISON: unison, VA_UNI_DET: uni_det, VA_UNI_SPREAD: uni_spread,
        VA_CUT1: cut, VA_RESO1: res, VA_FKF1: ktr,
        VA_F1_MODE: f1_mode, VA_SAT_TYPE: sat_type, VA_OSC_VOL: osc_vol,
        VA_AE_A: atk, VA_AE_D: dec, VA_AE_S: sus, VA_AE_R: rel,
        VA_FENV1: clamp127(preset["fenv"]),
        VA_KEY_MODE: 1 if preset["mono"] else 0,
        VA_PORTA: clamp127(preset["glide"]),
    }
    for idx, val in updates.items():
        p[idx] = clamp127(val)

    # Write ASCII patch name into B112..B121 (bytes 240..249) for metadata clarity.
    nm = preset["name"][:10].encode("ascii", "ignore")
    for i in range(10):
        p[240 + i] = nm[i] if i < len(nm) else 0
    return p


def main() -> int:
    init_patch = load_init_patch()
    presets = parse_analog_presets()
    mapped = [{"name": pr["name"], "bytes": analog_to_infekt_patch(pr, init_patch)} for pr in presets]

    if "--check" in sys.argv:
        # Sanity assertions matching eng_infekt.c
        assert mapped[0]["bytes"][VA_O1_SHAPE] == 64, "SAW LEAD must be saw (64), not sine (0)"
        assert mapped[2]["bytes"][VA_O1_SHAPE] == 127, "SQR BASS must be square (127)"
        assert mapped[14]["bytes"][VA_O1_WAVE] == 1, "R&B BASS must be triangle (O1_WAVE=1)"
        assert mapped[12]["bytes"][VA_UNISON] == 6, "SUPER must use 7-voice unison (UNISON=6)"
        assert mapped[20]["bytes"][VA_O2_SYNC] == 1, "TALK LEAD must enable O2_SYNC"
        for i, m in enumerate(mapped):
            assert len(m["bytes"]) == 256
            assert all(0 <= b <= 127 for b in m["bytes"]), f"preset {i} has non-7-bit byte"
        print(f"gen_va_presets ok ({len(mapped)} presets)")
        return 0

    if "--json" in sys.argv:
        print(json.dumps(mapped))
        return 0

    if "--header" in sys.argv:
        print("/* Generated by tools/gen_va_presets.py — do not edit by hand. */")
        print(f"#define VA_FACTORY_N {len(mapped)}u")
        print("static const uint8_t VA_FACTORY_PATCHES[VA_FACTORY_N][256] = {")
        for m in mapped:
            rows = [",".join(str(x) for x in m["bytes"][k:k + 32]) for k in range(0, 256, 32)]
            print(f"    /* {m['name']} */")
            print("    {" + ",\n     ".join(rows) + "},")
        print("};")
        return 0

    names = ["SAW", "SQR", "TRI", "SIN", "PWM", "SUP", "SYNC", "RING", "HYPE"]
    for i, (pr, m) in enumerate(zip(presets, mapped)):
        b = m["bytes"]
        print(f"{i:2d} {pr['name']:<12s} {names[pr['e'][0]]:<4s} "
              f"o1=({b[VA_O1_SHAPE]:3d},{b[VA_O1_WAVE]}) sync={b[VA_O2_SYNC]} "
              f"uni={b[VA_UNISON]+1} sat={b[VA_SAT_TYPE]} ovol={b[VA_OSC_VOL]:3d} "
              f"f1m={b[VA_F1_MODE]} fenv={b[VA_FENV1]:3d}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
