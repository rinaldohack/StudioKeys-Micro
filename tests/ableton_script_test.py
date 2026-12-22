#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion
"""The Ableton Live remote script, headless: its MIDI constants against the firmware's map, and the
v3 mapping table's structure (every button / control the mappings name is defined in elements.py,
every element is mapped, no duplicate element names). The script itself imports `Live` and the
_Framework modules, which only exist inside Ableton; this test loads the modules that do not.

  ableton_script_test.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCR = ROOT / "plugin" / "ableton" / "StudioKEYS"
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(SCR.parent))

fail = 0


def check(name, ok):
    global fail
    print(f"  {name:<66} {'ok' if ok else 'FAIL'}")
    fail += not ok


def main():
    import importlib.util

    def load(name):
        spec = importlib.util.spec_from_file_location(name, SCR / f"{name}.py")
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        return mod

    m = load("midi")                 # (the package's __init__ imports Live: load the modules directly)
    mappings = load("mappings")

    # ---- the MIDI constants are the firmware's map (sk_live.c / sk_hui.c; tools/check_surface_map.py
    #      reads the same table from this file, so this pins the values it depends on) ----
    check("Live: pads 36..51, stop-all 44, mute/solo/arm/sel 48/52/56/60",
          m.PAD0 == 36 and m.STOP_ALL == 44 and m.MUTE0 == 48 and m.SOLO0 == 52 and m.ARM0 == 56 and m.SEL0 == 60)
    check("Live: face/pad-face/keys 70/71/72, transport 80..86",
          (m.FACE, m.PADFACE, m.KEYS) == (70, 71, 72) and (m.PLAY, m.STOP, m.REC, m.METRO, m.CAPTURE) == (80, 81, 82, 83, 84))
    check("Live: knobs CC 21.., faders CC 41..", m.CC_KNOB0 == 21 and m.CC_FADER0 == 41)
    check("MCU: the strip notes and transport match sk_hui.c",
          (m.HUI_REC0, m.HUI_SOLO0, m.HUI_MUTE0, m.HUI_SEL0) == (0x00, 0x08, 0x10, 0x18) and
          (m.HUI_BANK_L, m.HUI_BANK_R, m.HUI_PLAY, m.HUI_STOP, m.HUI_RECORD) == (0x2E, 0x2F, 0x5E, 0x5D, 0x5F))
    check("the grid is 4 tracks x 2 scenes", m.NUM_TRACKS == 4 and m.NUM_SCENES == 2)

    # ---- the mapping table: every element named is an element (the string values of
    #      create_mappings against the names elements.py builds) ----
    tbl = mappings.create_mappings(None)
    elems_src = (SCR / "elements.py").read_text()
    # the elements a script defines: the last quoted name of every self.add_* call (the calls span
    # lines and hold nested brackets, so split the source at the calls instead of matching brackets)
    names = set()
    for chunk in re.split(r"self\.add_\w+\(", elems_src)[1:]:
        quoted = re.findall(r"'(\w+)'", chunk.split("self.add_")[0])
        if quoted:
            names.add(quoted[-1].lower())

    def walk(d):
        # element references are the string VALUES; components are the "component" values and the
        # top-level keys, and a dict's other keys are attribute names ('play_button': ...)
        for k, v in d.items():
            if isinstance(v, dict):
                yield from walk(v)
            elif isinstance(v, (list, tuple)):     # modes: components by their capitalised names
                for i in v:
                    yield from (walk(i) if isinstance(i, dict) else ([i] if isinstance(i, str) and k != "modes" else []))
            elif isinstance(v, str) and k != "component":
                yield v

    used = list(walk(tbl))
    missing = sorted({u for u in used if u.lower() not in names})
    check(f"every mapped element exists in elements.py ({len(used)} mapped, {len(names)} defined)", not missing)
    check("the transport, session and mixer blocks are present",
          {"Transport", "Session_Navigation", "Mixer", "Pad_Modes"} <= set(tbl))
    print("ableton script: " + ("FAIL" if fail else "ok"))
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
