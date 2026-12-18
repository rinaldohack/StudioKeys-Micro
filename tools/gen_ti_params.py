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
    name_byte = {}
    for b in sorted(by_byte):
        for e in by_byte[b]:
            name_byte.setdefault(e["name"], b)
    out = ["/* generated by tools/gen_ti_params.py from vendor/ti-params/parameterDescriptions_TI.json",
           " * (gearmulator, GPL-3.0). Do not edit: run the generator. Page A = %d, B = %d. */" % (pa, pa + 1),
           "#pragma once",
           "#include <cstdint>", "",
           "namespace skvirus {", "",
           "struct TIParam { uint8_t byte, min, max, def; bool isPublic; const char *name; };",
           "",
           "static constexpr TIParam kTIParams[] = {"]
    for b in sorted(by_byte):
        es = by_byte[b]
        e = es[0]
        alt = "".join(" / " + cstr(x["name"]) for x in es[1:])
        out.append("  {%3d, %3d, %3d, %3d, %s, %s},   /* A%d%s */" % (
            b, e["min"], e["max"], e.get("default", 0), "true" if e.get("isPublic") else "false",
            cstr(e["name"]), b, alt))
    out += ["};", "static constexpr int kTIParamCount = sizeof kTIParams / sizeof kTIParams[0];", ""]
    # the pages: the upstream's regions, each name resolved to its patch byte (skipped when it has none)
    out += ["struct TIPage { const char *group, *title; int16_t first, last, runs0, nruns; };   /* its byte runs are kTIPageRuns[runs0 .. runs0+nruns) */",
            "static constexpr int kTIPageSlots = 16;   /* runs a page row shows at most */",
            "",
            "static constexpr int16_t kTIPageRuns[][2] = {"]
    np = 0
    runs_all = []
    for r in regs:
        bs = [name_byte[n] for n in r["parameters"] if n in name_byte]
        if not bs:
            continue                           # nothing of it in the single patch (multi, arp extras)
        # A region gathers parameters from all over the patch (Chorus LFO shape is next to the LFOs),
        # so consecutive byte runs are the unit: a page is a region, and its runs are kept.
        runs = []
        for b in sorted(set(bs)):
            if runs and b == runs[-1][1] + 1:
                runs[-1][1] = b
            else:
                runs.append([b, b])
        if len(runs) > 16:
            sys.exit("gen_ti_params: %s has %d runs, kTIPageSlots is 16" % (r["id"], len(runs)))
        g = parent.get(r["id"], r["name"])
        runs_all.append((g, r["name"], runs))
        np += 1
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
    return "\n".join(out), pa, len(by_byte), np


def main():
    d, how = load(SRC)
    regs, parent = regions(SRC.read_text())
    text, pa, n, np = render(d, regs, parent)
    if "--check" in sys.argv:
        cur = OUT.read_text() if OUT.exists() else ""
        if cur != text:
            sys.exit("gen_ti_params: %s is stale (rerun tools/gen_ti_params.py)" % OUT.name)
        print("gen_ti_params: %s matches the table ok (%s; page A %d)" % (OUT.name, how, pa))
        return
    OUT.write_text(text)
    print("gen_ti_params: %d entries; %d bytes in the patch (pages %d-%d); %d desk pages; %s"
          % (len(d), n, pa, pa + 1, np, how))


if __name__ == "__main__":
    main()
