#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
# Generates plugin/StudioKEYS/VirusParams.gen.h from the vendored Osirus (Virus B/C) parameter
# table (vendor/ti-params/parameterDescriptions_C.json, gearmulator, GPL-3.0) and InfeKt's
# INIT_PATCH defaults (vendor/infekt/init_patch.h).
# The upstream file is JSONC (// line comments and trailing commas); we slice each top-level
# block, strip // comments only outside strings, normalize trailing commas before ]/}, and verify
# that the parsed entry count equals the number of "page" keys in the raw parameterdescriptions
# array so a normalization bug fails loudly instead of shrinking the table.
# --check: compare with the committed header (the gate in host/check_phase1.sh).
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "vendor" / "ti-params" / "parameterDescriptions_C.json"
INIT_H = ROOT / "vendor" / "infekt" / "init_patch.h"
OUT = ROOT / "plugin" / "StudioKEYS" / "VirusParams.gen.h"

# The bytes the Stage-0 gates proved by effect (tests/va_patch_map_test.c) and ImportBay.h maps:
# the generator refuses a table that loses one or gives it another name.
PROVEN = {
    5: "portamento", 17: "shape", 26: "detune", 33: "balance", 37: "noise",
    40: "cutoff", 42: "resonan", 46: "keyfollow", 49: "saturation",
    59: "attack", 60: "decay", 61: "sustain", 63: "release", 91: "volume", 94: "key mode",
}

# Exact 186 active audio/arp/mod bytes read and synthesized by vendored InfeKt (vendor/infekt/engine:
# synth.c, sy_part_head.inc, sy_voice.c, sy_fx.c, sy_cln_rv.c). InfeKt implements the classic Virus
# B/C map natively represented by Osirus parameterDescriptions_C.json:
#   - A38 = Ringmodulator Volume
#   - A97..A102 = Unison (4) + Input Mode/Select (2)
#   - B1 (129) = Arp Mode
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
    | set(range(112, 120)) # A112..A119: Delay / Reverb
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

# Non-InfeKt parameters omitted because InfeKt has 0 runtime references to them:
OMITTED_NOOPS = {
    8: "MIDI Balance CC slot (unused by InfeKt)",
    50: "reserved gap (InfeKt reads A38 Ringmodulator Volume)",
    103: "reserved / unused by InfeKt",
    104: "reserved / unused by InfeKt",
    111: "reserved / unused by InfeKt",
    143: "reserved gap (InfeKt reads B1 Arp Mode / byte 129)",
    156: "Bender Scale B28 (unused by InfeKt)",
    166: "Input Follower Mode B38 (unused by InfeKt)",
    167: "Vocoder Mode B39 (unused by InfeKt)",
    179: "Soft Knob1 ShortName B51 (unused by InfeKt)",
    180: "Soft Knob2 ShortName B52 (unused by InfeKt)",
    181: "Soft Knob3 ShortName B53 (unused by InfeKt)",
    190: "Soft Knob-1 Single B62 (unused by InfeKt)",
    191: "Soft Knob-2 Single B63 (unused by InfeKt)",
    250: "Filter Select B122 (unused by InfeKt)",
    251: "Category1 B123 (unused by InfeKt)",
    252: "Category2 B124 (unused by InfeKt)",
    255: "Oscillators/Select B127 (unused by InfeKt)",
}

# Small, explicit InfeKt DSP / label overrides on top of parameterDescriptions_C.json:
# Tuple keys optional: min, max, name, toText, isBipolar.
INFECT_OVERRIDES = {
    7:   {"name": "Part Volume"},
    110: {"max": 5, "toText": "delayLfoShape"},   # sy_fx.c:308 wraps patch[110] > 5 to 0 (Sine)
    117: {"name": "Delay Depth"},                 # trim trailing space in upstream "Dly Depth "
    130: {"name": "Arp Pattern Select"},          # fix upstream typo "Arp Pattern Selct"
}

# Algorithmic toText format keys mapped to compact C++ ValueFormat enum values (verified 0-mismatch
# against parameterDescriptions_C.json valuelists, except bpm[127] which adds missing " BPM").
ALGO_FORMATS = {
    None:                 "Unsigned",
    "unsignedZero":       "Unsigned",
    "unsignedOne":        "UnsignedOne",
    "signed":             "Signed",
    "pan":                "Pan",
    "oscShape":           "OscShape",
    "envSustainTime":     "EnvSustainTime",
    "oscWave":            "OscWave",
    "bpm":                "Bpm",
    "arpSwing":           "ArpSwing",
    "filterKeytrackBase": "NoteName",
}

# Osirus-style 5 top-level tabs: tab 0 is EASY (rendered from VirusDeskLogic.h EasyBytes()),
# tabs 1..4 group all 24 sub-section pages (each page <= 16 slots, covering all 186 active bytes).
# Tuple: (tab_title, [(page_title, [bytes...]), ...])
TAB_LAYOUT = [
    ("EASY", []),
    ("OSC / FILTER", [
        ("Osc 1",              [17, 18, 19, 20, 21, 175]),
        ("Osc 2",              [22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 162, 176, 178]),
        ("Osc 3",              [169, 170, 171, 172]),
        ("Sub / Noise / Ring", [33, 34, 35, 36, 37, 38, 39, 163, 177]),
        ("Filter 1",           [40, 42, 44, 46, 51, 158, 182, 184]),
        ("Filter 2",           [41, 43, 45, 47, 52, 159, 160, 183, 185]),
        ("Filter Common",      [48, 53, 161]),
        ("Filter Env",         [54, 55, 56, 57, 58]),
        ("Amp Env",            [59, 60, 61, 62, 63]),
    ]),
    ("LFO / MATRIX", [
        ("LFO 1",          [67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 146, 207, 208]),
        ("LFO 2",          [79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 147, 209, 210]),
        ("LFO 3",          [135, 136, 137, 138, 139, 140, 141, 149]),
        ("Mod Matrix 1-3", list(range(192, 207))),
        ("Mod Matrix 4-6", list(range(231, 240))),
        ("Unison",         [97, 98, 99, 100]),
    ]),
    ("EFFECTS", [
        ("Distortion / Sat", [49, 228, 229]),
        ("Phaser",           [212, 213, 214, 215, 216, 217, 218]),
        ("Chorus",           [105, 106, 107, 108, 109, 110]),
        ("EQ / Boost",       [173, 174, 220, 221, 222, 223, 224, 225, 226]),
        ("Delay / Reverb",   [112, 113, 114, 115, 116, 117, 118, 119, 148]),
    ]),
    ("ARP / VOICE", [
        ("Arpeggiator",   [129, 130, 131, 132, 133, 134, 145]),
        ("Voice / Pitch", [5, 93, 94, 144, 153, 154, 155, 164]),
        ("Amp / Output",  [7, 10, 91, 186, 188, 189]),
        ("Input",         [101, 102, 227]),
    ]),
]


def strip_jsonc(text):
    """Remove // line comments outside string literals, then trailing commas before ] or }."""
    out = []
    i, n, in_str = 0, len(text), False
    while i < n:
        c = text[i]
        if in_str:
            out.append(c)
            if c == "\\" and i + 1 < n:
                out.append(text[i + 1])
                i += 2
                continue
            if c == '"':
                in_str = False
            i += 1
        elif c == '"':
            in_str = True
            out.append(c)
            i += 1
        elif c == "/" and i + 1 < n and text[i + 1] == "/":
            while i < n and text[i] != "\n":
                i += 1
        else:
            out.append(c)
            i += 1
    return re.sub(r",(\s*[\]}])", r"\1", "".join(out))


def block_slice(text, key):
    """text[start:end] of the JSON array or object following "key": (comment- and string-safe)."""
    m = re.search(r'"%s"\s*:\s*([\[\{])' % key, text)
    if not m:
        sys.exit('gen_ti_params: no "%s" block' % key)
    opener = m.group(1)
    closer = "]" if opener == "[" else "}"
    start = m.start(1)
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
        elif c == "/" and i + 1 < n and text[i + 1] == "/":
            while i < n and text[i] != "\n":
                i += 1
            continue
        elif c == opener:
            depth += 1
        elif c == closer:
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
        i += 1
    sys.exit('gen_ti_params: the "%s" block does not close' % key)


def load_init_patch(path):
    text = path.read_text()
    m = re.search(r"INIT_PATCH\[256\]\s*=\s*\{([^}]+)\}", text, re.S)
    if not m:
        sys.exit("gen_ti_params: INIT_PATCH[256] not found in %s" % path)
    vals = [int(x, 0) for x in re.findall(r"0x[0-9a-fA-F]+|\d+", m.group(1))]
    if len(vals) != 256:
        sys.exit("gen_ti_params: INIT_PATCH has %d bytes, expected 256" % len(vals))
    return vals


def load_source(path):
    raw_text = path.read_text()
    pd_raw = block_slice(raw_text, "parameterdescriptions")
    n_page = len(re.findall(r'"page"\s*:', pd_raw))
    pd_clean = strip_jsonc(pd_raw)
    try:
        params = json.loads(pd_raw)
        how = "strict"
    except json.JSONDecodeError:
        params = json.loads(pd_clean)
        how = "JSONC comments/trailing commas stripped"
    if len(params) != n_page:
        sys.exit("gen_ti_params: %d entries parsed, %d 'page' keys in raw array" % (len(params), n_page))

    vl_raw = block_slice(raw_text, "valuelists")
    valuelists = json.loads(strip_jsonc(vl_raw))
    return params, valuelists, how


def patch_page(entries):
    """Page A: the one page whose entries 17, 26, 40 and 94 name shape, detune, cutoff and key
    mode. Osirus numbers the single patch's pages 112 (A) and 113 (B) - found, not assumed."""
    def has(p, i, want):
        return any(e["page"] == p and e["index"] == i and want in e["name"].lower() for e in entries)
    hits = [p for p in {e["page"] for e in entries}
            if has(p, 17, "shape") and has(p, 26, "detune") and has(p, 40, "cutoff") and has(p, 94, "key")]
    if len(hits) != 1:
        sys.exit("gen_ti_params: page A is ambiguous or absent: %r" % hits)
    return hits[0]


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


def render(entries, valuelists, init_patch):
    pa = patch_page(entries)
    by_byte = {}
    for e in entries:
        p, i = e["page"], e["index"]
        if p not in (pa, pa + 1) or not 0 <= i <= 127:
            continue
        by_byte.setdefault((p - pa) * 128 + i, []).append(e)

    for b, want in PROVEN.items():
        names = [e["name"] for e in by_byte.get(b, [])]
        if not any(want in n.lower() for n in names):
            sys.exit("gen_ti_params: A%d names %r, expected %r" % (b, names or None, want))

    overlap = INFECT_BYTES & set(OMITTED_NOOPS)
    if overlap:
        sys.exit("gen_ti_params: bytes in both INFECT_BYTES and OMITTED_NOOPS: %r" % sorted(overlap))

    # Build the 186 active Virus B/C parameter entries and collect discrete value lists used.
    params = {}
    used_lists = set()
    for b in sorted(INFECT_BYTES):
        es = by_byte.get(b, [])
        if not es:
            sys.exit("gen_ti_params: byte %d in INFECT_BYTES missing from %s" % (b, SRC.name))
        e = es[0]
        ov = INFECT_OVERRIDES.get(b, {})
        mn = ov.get("min", e.get("min", 0))
        mx = ov.get("max", e.get("max", 127))
        df = e.get("default", init_patch[b])
        if df != init_patch[b]:
            sys.exit("gen_ti_params: byte %d default %d != INIT_PATCH %d" % (b, df, init_patch[b]))
        nm = ov.get("name", e["name"])
        tt = ov.get("toText", e.get("toText"))
        bp = ov.get("isBipolar", bool(e.get("isBipolar", False)))
        alt = [x["name"] for x in es[1:]]
        if e["name"] != nm:
            alt.insert(0, e["name"])
        if tt in ALGO_FORMATS:
            fmt = ALGO_FORMATS[tt]
            vl_key = None
        elif tt in valuelists:
            fmt = "List"
            vl_key = tt
            used_lists.add(tt)
            if mx >= len(valuelists[tt]):
                sys.exit("gen_ti_params: byte %d max %d exceeds valuelist %r len %d"
                         % (b, mx, tt, len(valuelists[tt])))
        else:
            sys.exit("gen_ti_params: byte %d unknown toText %r" % (b, tt))
        if not (0 <= mn <= df <= mx <= 127):
            sys.exit("gen_ti_params: byte %d invalid range (%d, %d, %d)" % (b, mn, df, mx))
        params[b] = (mn, mx, df, True, nm, bp, fmt, vl_key, alt)

    vl_keys = sorted(used_lists)
    vl_index = {k: idx for idx, k in enumerate(vl_keys)}

    # Validate the 5-tab Osirus layout covers every active byte exactly once with 1..16 slots/page.
    covered = set()
    dupes = set()
    tabs_meta = []
    pages_meta = []
    for tab_idx, (tab_title, page_defs) in enumerate(TAB_LAYOUT):
        p0 = len(pages_meta) if page_defs else -1
        for page_title, bs in page_defs:
            if not (1 <= len(bs) <= 16):
                sys.exit("gen_ti_params: %s/%s has %d bytes, kTIPageSlots is 16" % (tab_title, page_title, len(bs)))
            for b in bs:
                if b not in INFECT_BYTES:
                    sys.exit("gen_ti_params: %s/%s includes non-InfeKt byte %d" % (tab_title, page_title, b))
                if b in covered:
                    dupes.add(b)
                covered.add(b)
            pages_meta.append((tab_idx, tab_title, page_title, to_runs(bs)))
        tabs_meta.append((tab_title, p0, len(page_defs)))

    if dupes:
        sys.exit("gen_ti_params: bytes duplicated across pages: %r" % sorted(dupes))
    uncovered = sorted(INFECT_BYTES - covered)
    if uncovered:
        sys.exit("gen_ti_params: InfeKt bytes missing from all pages: %r" % uncovered)
    leaked = sorted(covered & set(OMITTED_NOOPS))
    if leaked:
        sys.exit("gen_ti_params: omitted non-InfeKt bytes leaked into pages: %r" % leaked)

    out = [
        "/* generated by tools/gen_ti_params.py from vendor/ti-params/parameterDescriptions_C.json",
        " * (Osirus Virus B/C, gearmulator, GPL-3.0) and vendor/infekt/init_patch.h, filtered to the",
        " * %d active InfeKt parameters (%d non-InfeKt bytes omitted) across %d Osirus tabs / %d pages." % (
            len(params), len(OMITTED_NOOPS), len(tabs_meta), len(pages_meta)),
        " * Do not edit: run the generator. Page A = %d, B = %d. */" % (pa, pa + 1),
        "#pragma once",
        "#include <cstdint>",
        "",
        "namespace skvirus {",
        "",
        "enum class ValueFormat : uint8_t {",
        "  Unsigned = 0,   /* 0..127 raw integer */",
        "  UnsignedOne,    /* v + 1 (1..128) */",
        "  Signed,         /* v - 64 (-64..0..+63) */",
        "  Pan,            /* 0=\"Left\", 64=\"Center\", 127=\"Right\", else v - 64 */",
        "  OscShape,       /* 0=\"Wave\", 64=\"Saw\", 127=\"Pulse\", else v - 64 */",
        "  EnvSustainTime, /* 0=\"Infinite\", 64=\"Fall\", 127=\"Rise\", else v - 64 */",
        "  OscWave,        /* 0=\"Sine\", 1=\"Triangle\", else \"Wave (v + 1)\" */",
        "  Bpm,            /* (63 + v) \" BPM\" */",
        "  ArpSwing,       /* (50 + (v * 25 + 63) / 127) \"%\" */",
        "  NoteName,       /* MIDI note name (C-2..G8) */",
        "  List,           /* discrete lookup in kValueLists[valueList] */",
        "};",
        "",
        "struct ValueList { const char *key; uint16_t offset; uint16_t count; };",
        "",
        "static constexpr const char *kValueListItems[] = {",
    ]
    vl_entries = []
    offset = 0
    for k in vl_keys:
        items = valuelists[k]
        out.append("  /* %s (%d items from %d) */" % (k, len(items), offset))
        for start in range(0, len(items), 8):
            chunk = ", ".join(cstr(x) for x in items[start:start + 8])
            out.append("  %s," % chunk)
        vl_entries.append((k, offset, len(items)))
        offset += len(items)
    out += [
        "};",
        "static constexpr int kValueListItemCount = sizeof kValueListItems / sizeof kValueListItems[0];",
        "",
        "static constexpr ValueList kValueLists[] = {",
    ]
    for k, off, cnt in vl_entries:
        out.append("  {%s, %d, %d}," % (cstr(k), off, cnt))
    out += [
        "};",
        "static constexpr int kValueListCount = sizeof kValueLists / sizeof kValueLists[0];",
        "",
        "inline const char *ValueListItem(int listIdx, int value) {",
        "  if (listIdx < 0 || listIdx >= kValueListCount) return nullptr;",
        "  const ValueList &vl = kValueLists[listIdx];",
        "  if (value < 0 || value >= (int) vl.count) return nullptr;",
        "  return kValueListItems[vl.offset + value];",
        "}",
        "",
        "struct TIParam {",
        "  uint8_t byte, min, max, def;",
        "  bool isPublic;",
        "  const char *name;",
        "  bool isBipolar = false;",
        "  ValueFormat format = ValueFormat::Unsigned;",
        "  int16_t valueList = -1;",
        "};",
        "",
        "static constexpr TIParam kTIParams[] = {",
    ]
    for b in sorted(params):
        mn, mx, df, pub, nm, bp, fmt, vl_key, alts = params[b]
        vl_idx = vl_index[vl_key] if vl_key is not None else -1
        alt = "".join(" / " + cstr(x) for x in alts)
        tag = ("A%d" % b) if b < 128 else ("B%d (%d)" % (b - 128, b))
        out.append(
            "  {%3d, %3d, %3d, %3d, %s, %s, %s, ValueFormat::%s, %2d},   /* %s%s */"
            % (b, mn, mx, df, "true" if pub else "false", cstr(nm),
               "true" if bp else "false", fmt, vl_idx, tag, alt)
        )
    out += [
        "};",
        "static constexpr int kTIParamCount = sizeof kTIParams / sizeof kTIParams[0];",
        "",
        "struct TITab { const char *title; int16_t pages0, npages; };   /* pages kTIPages[pages0 .. pages0+npages) */",
        "static constexpr TITab kTITabs[] = {",
    ]
    for tab_title, p0, npg in tabs_meta:
        out.append("  {%s, %d, %d}," % (cstr(tab_title), p0, npg))
    out += [
        "};",
        "static constexpr int kTITabCount = sizeof kTITabs / sizeof kTITabs[0];",
        "",
        "struct TIPage {",
        "  const char *group, *title;",
        "  int16_t first, last, runs0, nruns;",
        "  uint8_t tab = 0;",
        "};   /* its byte runs are kTIPageRuns[runs0 .. runs0+nruns) */",
        "static constexpr int kTIPageSlots = 16;   /* runs a page row shows at most */",
        "",
        "static constexpr int16_t kTIPageRuns[][2] = {",
    ]
    base = 0
    for tab_idx, tab_title, page_title, runs in pages_meta:
        for a, b in runs:
            out.append("  {%d, %d}," % (a, b))
        out.append("  /* %s: %s, %d runs from %d */" % (tab_title, page_title, len(runs), base))
        base += len(runs)
    out += [
        "};",
        "static constexpr int kTIPageRunCount = sizeof kTIPageRuns / sizeof kTIPageRuns[0];",
        "",
        "static constexpr TIPage kTIPages[] = {",
    ]
    base = 0
    for tab_idx, tab_title, page_title, runs in pages_meta:
        out.append("  {%s, %s, %d, %d, %d, %d, %d}," % (
            cstr(tab_title), cstr(page_title), runs[0][0], runs[-1][1], base, len(runs), tab_idx))
        base += len(runs)
    out += [
        "};",
        "static constexpr int kTIPageCount = sizeof kTIPages / sizeof kTIPages[0];",
        "",
        "}  // namespace skvirus",
        "",
    ]
    return "\n".join(out), pa, len(params), len(tabs_meta), len(pages_meta), len(vl_entries), offset


def main():
    entries, valuelists, how = load_source(SRC)
    init_patch = load_init_patch(INIT_H)
    text, pa, n, nt, npg, nvl, nitems = render(entries, valuelists, init_patch)
    if "--check" in sys.argv:
        cur = OUT.read_text() if OUT.exists() else ""
        if cur != text:
            sys.exit("gen_ti_params: %s is stale (rerun tools/gen_ti_params.py)" % OUT.name)
        print("gen_ti_params: %s matches the Osirus InfeKt-aligned table ok "
              "(%d active, %d non-InfeKt omitted; %d tabs, %d pages; %d value lists / %d items; %s; page A %d)"
              % (OUT.name, n, len(OMITTED_NOOPS), nt, npg, nvl, nitems, how, pa))
        return
    OUT.write_text(text)
    print("gen_ti_params: %d Osirus entries; %d InfeKt-active bytes (%d non-InfeKt omitted; pages %d-%d); "
          "%d tabs, %d pages; %d value lists / %d items; %s"
          % (len(entries), n, len(OMITTED_NOOPS), pa, pa + 1, nt, npg, nvl, nitems, how))


if __name__ == "__main__":
    main()
