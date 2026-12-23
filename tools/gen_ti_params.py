#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
# Generates plugin/StudioKEYS/VirusParams.gen.h from the vendored OsTIrus parameter table
# (vendor/ti-params/parameterDescriptions_TI.json, gearmulator, GPL-3.0). The upstream file is not
# strict JSON: the parameterdescriptions array ends with a trailing comma, and the display tables
# below it (the "ascii" list under "regions") hold a bare " written as '"'. This generator reads
# the parameterdescriptions array alone (sliced out), normalizes only that trailing comma, and
# requires the parsed entry count to equal the "page" keys in the raw array, so a normalization
# that eats anything else fails instead of shrinking the table.
# --check: compare with the committed header (the gate in host/check_phase1.sh).
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "vendor" / "ti-params" / "parameterDescriptions_TI.json"
OUT = ROOT / "plugin" / "StudioKEYS" / "VirusParams.gen.h"

# The bytes the Stage-0 gates proved by effect (tests/va_patch_map_test.c) and ImportBay.h maps:
# the generator refuses a table that loses one or gives it another name. A42 is the one byte whose
# OsTIrus entry may carry a mode-specific alias (vocoder); every name at a byte is considered.
PROVEN = {
    5: "portamento", 17: "shape", 26: "detune", 33: "balance", 37: "noise",
    40: "cutoff", 42: "resonan", 46: "keyfollow", 49: "saturation",
    59: "attack", 60: "decay", 61: "sustain", 63: "release", 91: "volume", 94: "key mode",
}

# Exact active audio/arp/mod bytes read and synthesized by vendored InfeKt (vendor/infekt/engine:
# synth.c, sy_part_head.inc, sy_voice.c, sy_fx.c, sy_cln_rv.c). InfeKt implements classic Virus B/C
# offsets rather than TI-renamed offsets: A38=RING_VOL (not A50), A97..A102=Unison/Input,
# B1(129)=Arp Mode (not B15/143).
# Non-knob bytes intentionally excluded from kTIParams (still preserved in the 256-byte patch):
#   - A0 (0): patch format version (read only by OLD_FIX[] on load)
#   - A1..A4, A6, A9, A11..A16, A32, A64..A66: MIDI CC controller slots (not audio patch knobs)
#   - B112..B121 (240..249): 10-byte patch name metadata (preserved on round-trip/export)
INFECT_A = (
    {5, 7, 10}
    | set(range(17, 32))   # A17..A31: Osc1 / Osc2
    | set(range(33, 50))   # A33..A49: OscMix, Sub, Noise, A38 RingMod, Filter1/2, Sat
    | set(range(51, 64))   # A51..A63: Filter modes/routing, Filter Env, Amp Env
    | set(range(67, 92))   # A67..A91: LFO1, LFO2, Patch Volume
    | {93, 94}             # A93..A94: Transpose, Key Mode
    | set(range(97, 103))  # A97..A102: Unison (4) + Input Mode/Select (2)
    | set(range(105, 111)) # A105..A110: Chorus
    | set(range(112, 120)) # A112..A119: Delay
)
INFECT_B = (
    set(range(1, 14))      # B1..B13 (129..141): Arp (B1=Mode..B6), LFO3 (B7..B13)
    | set(range(16, 22))   # B16..B21 (144..149): Tempo, Clocks (Arp, LFO1..3, Delay)
    | set(range(25, 28))   # B25..B27 (153..155): Smooth Mode, Bend Up/Down
    | set(range(30, 37))   # B30..B36 (158..164): FPol, Link, FBase, FM Mode, InitPh, Punch
    | set(range(41, 47))   # B41..B46 (169..174): Osc3 (B41..44), Low/High EQ Freq (B45..46)
    | set(range(47, 51))   # B47..B50 (175..178): Osc/PW/FM Velocity
    | set(range(54, 59))   # B54..B58 (182..186): Flt/Reso Velocity, Second Out Bal
    | {60, 61}             # B60..B61 (188..189): Amp/Pan Velocity
    | set(range(64, 79))   # B64..B78 (192..206): Mod Matrix Assign 1..3
    | set(range(79, 83))   # B79..B82 (207..210): LFO1/2 Assign Dest/Amount
    | set(range(84, 91))   # B84..B90 (212..218): Phaser
    | set(range(92, 99))   # B92..B98 (220..226): EQ Mid/Low/High, Bass Boost
    | {99, 100, 101}       # B99..B101 (227..229): Input Ringmod, Distortion Curve/Int
    | set(range(103, 112)) # B103..B111 (231..239): Mod Matrix Assign 4..6
)
INFECT_BYTES = INFECT_A | {128 + b for b in INFECT_B}

# TI-BIOS-only public parameters omitted because InfeKt has 0 runtime references to them:
OMITTED_TI_NOOPS = {
    8: "MIDI Balance CC slot (unused by InfeKt)",
    50: "TI Ringmodulator Volume (InfeKt reads classic Virus B/C A38)",
    103: "deprecated_112_103 / Chorus Type (TI-only)",
    104: "Chorus/Mix2 (TI-only)",
    111: "Chorus/X Over (TI-only)",
    143: "TI Arp Mode B15 (InfeKt reads classic Virus B/C B1 / byte 129)",
    156: "Bender Scale B28 (TI-only)",
    166: "Input Follower Mode B38 (TI-only)",
    167: "Vocoder Mode B39 (TI-only)",
    179: "Soft Knob1 ShortName B51 (TI-only)",
    180: "Soft Knob2 ShortName B52 (TI-only)",
    181: "Soft Knob3 ShortName B53 (TI-only)",
    190: "Soft Knob-1 Single B62 (TI-only)",
    191: "Soft Knob-2 Single B63 (TI-only)",
    250: "Filter Select B122 (TI-only)",
    251: "Category1 B123 (TI-only)",
    252: "Category2 B124 (TI-only)",
    255: "Oscillators/Select B127 (TI-only)",
}

# TI mode pages that alias Filter/Filter Env bytes rather than having their own InfeKt DSP:
DROPPED_REGIONS = {"Vocoder", "Input Follower"}

# Classic Virus B/C overrides where TI JSON is missing the byte, marks it Undefined/non-public,
# picks a TI-mode alias name (HyperSaw/Vocoder/TapeDelay), or carries a wrong default/max for InfeKt.
# Tuple: (min, max, def, name)
INFECT_OVERRIDES = {
    7: (0, 127, 127, "Part Volume"),           # INIT_PATCH[7] = 127 (TI JSON def is 0)
    17: (0, 127, 64, "Osc1 Shape"),            # classic B/C name (avoid HyperSaw/Density)
    18: (0, 127, 0, "Osc1 Pulsewidth"),        # classic B/C name (avoid HyperSaw/DetuneSpread)
    22: (0, 127, 64, "Osc2 Shape"),
    23: (0, 127, 0, "Osc2 Pulsewidth"),
    27: (0, 127, 0, "Osc2 FM Amount"),
    35: (0, 1, 0, "Suboscillator Shape"),      # non-public in TI JSON, read by InfeKt
    38: (0, 127, 0, "Ringmodulator Volume"),   # missing in TI JSON; InfeKt RING_VOL
    46: (0, 127, 64, "Filter1 Keyfollow"),     # avoid Vocoder Carrier Frequency Spread alias
    57: (0, 127, 64, "Filter Env Sustain Time"),  # avoid Vocoder/Spectral Balance alias
    97: (0, 15, 0, "Unison Mode"),             # A_Undefined97; InfeKt UNISON = voices - 1
    98: (0, 127, 48, "Unison Detune"),         # A_Undefined98; InfeKt UNI_DET
    99: (0, 127, 127, "Unison Spread"),        # A_Undefined99; InfeKt UNI_SPREAD
    100: (0, 127, 64, "Unison Phase"),         # A_Undefined100; InfeKt UNI_PHASE
    101: (0, 3, 0, "Input Mode"),              # A_Undefined101; InfeKt IN_MODE (0=Off,1=Dyn,2=Static,3=FX)
    102: (0, 2, 1, "Input Select"),            # A_Undefined102; InfeKt IN_SEL (0=L,1=L+R,2=R)
    107: (0, 127, 16, "Chorus Depth"),         # avoid Chorus/Distance alias
    108: (0, 127, 127, "Chorus Delay"),        # avoid Chorus/Amount alias
    114: (0, 127, 64, "Delay Time"),           # avoid Delay/Tape Delay Time alias
    117: (0, 127, 12, "Delay Depth"),          # trim trailing space in TI JSON
    129: (0, 6, 0, "Arp Mode"),                # B_Undefined1; InfeKt B_ARP (0=Off,1=Up,2=Dn,3=U/D,4=Play,5=Rand,6=Chd)
}

# Active InfeKt bytes that upstream TI regions omit from single-patch pages:
EXTRA_PAGE_BYTES = {
    "Osc Common": [38],
    "Amp": [7, 10],
    "Common": [5, 144],
    "Arpeggiator": [129],
    "Input": [101, 102],
}

# New leaf page inserted immediately after Common for InfeKt's classic Virus B/C Unison block:
UNISON_PAGE = ("Common", "Unison", [97, 98, 99, 100])


def array_slice(text, key):
    """text[start:end] of the array that follows "key": - a scan that ignores brackets in strings."""
    m = re.search(r'"%s"\s*:\s*\[' % key, text)
    if not m:
        sys.exit('gen_ti_params: no "%s" array' % key)
    start = m.end() - 1
    depth, i, n, in_str = 0, start, len(text), False
    while i < n:
        c = text[i]
        if in_str:
            if c == "\\":
                i += 2
                continue
            if c == '"':
                in_str = False
        elif c == '"':
            in_str = True
        elif c == "[":
            depth += 1
        elif c == "]":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
        i += 1
    sys.exit('gen_ti_params: the "%s" array does not close' % key)


def load(path):
    text = path.read_text()
    arr = array_slice(text, "parameterdescriptions")
    n_page = len(re.findall(r'"page"\s*:', arr))
    stripped = re.sub(r",(\s*[\]}])", r"\1", arr)
    try:
        d = json.loads(arr)
        how = "strict"
    except json.JSONDecodeError:
        if stripped == arr:
            sys.exit("gen_ti_params: the array is not JSON and not only trailing commas: %s" % path)
        d = json.loads(stripped)
        how = "trailing commas removed"
    if len(d) != n_page:
        sys.exit("gen_ti_params: %d entries parsed, %d 'page' keys in the array" % (len(d), n_page))
    return d, how


def patch_page(d):
    """Page A: the one page whose entries 17, 26, 40 and 94 name shape, detune, cutoff and key
    mode. OsTIrus numbers the single patch's pages 112 (A) and 113 (B) - found, not assumed, so
    a renumbering upstream fails here instead of shifting every control."""
    def has(p, i, want):
        return any(e["page"] == p and e["index"] == i and want in e["name"].lower() for e in d)
    hits = [p for p in {e["page"] for e in d}
            if has(p, 17, "shape") and has(p, 26, "detune") and has(p, 40, "cutoff") and has(p, 94, "key")]
    if len(hits) != 1:
        sys.exit("gen_ti_params: page A is ambiguous or absent: %r" % hits)
    return hits[0]


def regions(text):
    """The upstream's own grouping of parameter names into modules (the "regions" array). A leaf
    region lists parameter names; a group region lists the ids of its children."""
    arr = array_slice(text, "regions")
    try:
        d = json.loads(arr)
    except json.JSONDecodeError:
        d = json.loads(re.sub(r",(\s*[\]}])", r"\1", arr))
    parent = {}
    for r in d:
        for c in r.get("regions", []):
            parent[c] = r["name"]
    return [r for r in d if r.get("parameters")], parent


def cstr(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def to_runs(bs):
    runs = []
    for b in sorted(set(bs)):
        if runs and b == runs[-1][1] + 1:
            runs[-1][1] = b
        else:
            runs.append([b, b])
    return runs


def render(d, regs, parent):
    pa = patch_page(d)
    by_byte = {}
    for e in d:
        p, i = e["page"], e["index"]
        if p not in (pa, pa + 1) or not 0 <= i <= 127:
            continue
        by_byte.setdefault((p - pa) * 128 + i, []).append(e)
    for b, want in PROVEN.items():
        names = [e["name"] for e in by_byte.get(b, [])]
        if not any(want in n.lower() for n in names):
            sys.exit("gen_ti_params: A%d names %r, expected %r" % (b, names or None, want))

    # Build the InfeKt-aligned parameter table (strictly INFECT_BYTES; no dead TI-BIOS no-ops).
    overlap = INFECT_BYTES & set(OMITTED_TI_NOOPS)
    if overlap:
        sys.exit("gen_ti_params: bytes in both INFECT_BYTES and OMITTED_TI_NOOPS: %r" % sorted(overlap))
    params = {}
    for b in sorted(INFECT_BYTES):
        es = by_byte.get(b, [])
        if b in INFECT_OVERRIDES:
            mn, mx, df, nm = INFECT_OVERRIDES[b]
            alt = [x["name"] for x in es if x["name"] != nm]
            params[b] = (mn, mx, df, True, nm, alt)
        elif es:
            e = es[0]
            alt = [x["name"] for x in es[1:]]
            params[b] = (e["min"], e["max"], e.get("default", 0), True, e["name"], alt)
        else:
            sys.exit("gen_ti_params: byte %d in INFECT_BYTES has no TI entry or override" % b)

    name_byte = {}
    for b in sorted(by_byte):
        if b not in INFECT_BYTES:
            continue
        for e in by_byte[b]:
            name_byte.setdefault(e["name"], b)
    out = ["/* generated by tools/gen_ti_params.py from vendor/ti-params/parameterDescriptions_TI.json",
           " * (gearmulator, GPL-3.0) filtered to the %d active InfeKt parameters (classic Virus B/C" % len(params),
           " * map, %d TI-BIOS-only no-ops omitted). Do not edit: run the generator. Page A = %d, B = %d. */" % (
               len(OMITTED_TI_NOOPS), pa, pa + 1),
           "#pragma once",
           "#include <cstdint>", "",
           "namespace skvirus {", "",
           "struct TIParam { uint8_t byte, min, max, def; bool isPublic; const char *name; };",
           "",
           "static constexpr TIParam kTIParams[] = {"]
    for b in sorted(params):
        mn, mx, df, pub, nm, alts = params[b]
        if not (0 <= mn <= df <= mx <= 127):
            sys.exit("gen_ti_params: byte %d invalid range (%d, %d, %d)" % (b, mn, df, mx))
        alt = "".join(" / " + cstr(x) for x in alts)
        out.append("  {%3d, %3d, %3d, %3d, %s, %s},   /* A%d%s */" % (
            b, mn, mx, df, "true" if pub else "false", cstr(nm), b, alt))
    out += ["};", "static constexpr int kTIParamCount = sizeof kTIParams / sizeof kTIParams[0];", ""]

    # The pages: upstream regions filtered to INFECT_BYTES, dropping TI-only aliased mode pages
    # (Vocoder, Input Follower), adding classic B/C bytes (Unison, Input, A38 RingMod, B1 Arp Mode,
    # A5 Portamento, A7 Part Vol, A10 Pan, B16 Clock Tempo).
    out += ["struct TIPage { const char *group, *title; int16_t first, last, runs0, nruns; };   /* its byte runs are kTIPageRuns[runs0 .. runs0+nruns) */",
            "static constexpr int kTIPageSlots = 16;   /* runs a page row shows at most */",
            "",
            "static constexpr int16_t kTIPageRuns[][2] = {"]
    runs_all = []
    covered = set()
    for r in regs:
        title = r["name"]
        if title in DROPPED_REGIONS:
            continue
        bs = [name_byte[n] for n in r["parameters"] if n in name_byte]
        bs.extend(EXTRA_PAGE_BYTES.get(title, []))
        bs = sorted(set(bs) & INFECT_BYTES)
        if not bs:
            continue                           # nothing InfeKt implements in this region
        if len(bs) > 16:
            sys.exit("gen_ti_params: %s has %d bytes, kTIPageSlots is 16" % (title, len(bs)))
        runs = to_runs(bs)
        g = parent.get(r["id"], title)
        runs_all.append((g, title, runs))
        covered.update(bs)
        if title == "Common":
            ug, ut, ubs = UNISON_PAGE
            runs_all.append((ug, ut, to_runs(ubs)))
            covered.update(ubs)

    # Refuse a table that silently leaves any active InfeKt byte uneditable or leaks a TI no-op.
    uncovered = sorted(INFECT_BYTES - covered)
    if uncovered:
        sys.exit("gen_ti_params: InfeKt bytes missing from all pages: %r" % uncovered)
    leaked = sorted(covered & set(OMITTED_TI_NOOPS))
    if leaked:
        sys.exit("gen_ti_params: omitted TI no-op bytes leaked into pages: %r" % leaked)
    titles = {t for _, t, _ in runs_all}
    if titles & DROPPED_REGIONS:
        sys.exit("gen_ti_params: dropped region leaked: %r" % sorted(titles & DROPPED_REGIONS))

    base = 0
    for g, title, runs in runs_all:
        for a, b in runs:
            out.append("  {%d, %d}," % (a, b))
        out.append("  /* %s: %s, %d runs from %d */" % (g, title, len(runs), base))
        base += len(runs)
    out += ["};", "static constexpr int kTIPageRunCount = sizeof kTIPageRuns / sizeof kTIPageRuns[0];", ""]
    out += ["static constexpr TIPage kTIPages[] = {"]
    base = 0
    for g, title, runs in runs_all:
        out.append("  {%s, %s, %d, %d, %d, %d}," % (cstr(g), cstr(title), runs[0][0], runs[-1][1], base, len(runs)))
        base += len(runs)
    out += ["};", "static constexpr int kTIPageCount = sizeof kTIPages / sizeof kTIPages[0];",
            "",
            "}  // namespace skvirus", ""]
    return "\n".join(out), pa, len(params), len(runs_all)


def main():
    d, how = load(SRC)
    regs, parent = regions(SRC.read_text())
    text, pa, n, np = render(d, regs, parent)
    if "--check" in sys.argv:
        cur = OUT.read_text() if OUT.exists() else ""
        if cur != text:
            sys.exit("gen_ti_params: %s is stale (rerun tools/gen_ti_params.py)" % OUT.name)
        print("gen_ti_params: %s matches the InfeKt-aligned table ok (%d active, %d TI no-ops omitted; %s; page A %d)"
              % (OUT.name, n, len(OMITTED_TI_NOOPS), how, pa))
        return
    OUT.write_text(text)
    print("gen_ti_params: %d TI entries; %d InfeKt-active bytes (%d TI no-ops omitted; pages %d-%d); %d desk pages; %s"
          % (len(d), n, len(OMITTED_TI_NOOPS), pa, pa + 1, np, how))


if __name__ == "__main__":
    main()
