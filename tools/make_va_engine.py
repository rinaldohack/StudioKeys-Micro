#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) -- the StudioKEYS adapter
# Adapts vendor/infekt/make_engine.py (Copyright (C) 2026 J0KERPACK, GPL-3.0-only) to this tree:
# the vendored engine is copied to build/va_engine and shrunk THERE, so vendor/infekt/ stays
# byte-comparable with upstream. Only segment 2 runs (the LFO waves float -> int16 x 1000, exact:
# the upstream asserts a round-trip error below 1e-9). HYB_ARP_PACK and HYB_LFOW_PACK stay
# undefined: they save a few KB by #ifndef-rewriting sources, and we do not need that yet.
# No sy_rv.c shim: the reverb is linked as sy_cln_rv.c directly.
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
SRC = ROOT / "vendor" / "infekt" / "engine"
DST = ROOT / "build" / "va_engine"

NUM = r"-?\d+\.\d*(?:[eE][-+]?\d+)?"


def floats(text, name):
    i = text.index(name)
    i = text.index("=", i)
    j = text.index("};", i)
    return [float(v) for v in re.findall(NUM, text[i + 1:j])], i, j


def sub(path, old, new):
    s = path.read_text()
    if old not in s:
        sys.exit("make_va_engine: not found in %s: %s" % (path.name, old[:70]))
    path.write_text(s.replace(old, new, 1))


def rows(vals, per=12):
    return ",\n".join("    " + ", ".join(str(v) for v in vals[k:k + per])
                      for k in range(0, len(vals), per))


if not (SRC / "synth.c").is_file():
    sys.exit("make_va_engine: no engine at %s" % SRC)
DST.mkdir(parents=True, exist_ok=True)
for f in DST.iterdir():
    if f.is_file():
        f.unlink()
for f in SRC.iterdir():
    if f.suffix in (".c", ".h", ".inc"):
        shutil.copy(f, DST / f.name)

# segment 2: the LFO waves
p = DST / "sy_hyb_lfow.c"
s = p.read_text()
v, i, j = floats(s, "sy_hyb_lfow[62][64]")
assert len(v) == 62 * 64, len(v)
q = [int(round(x * 1000)) for x in v]
assert all(abs(a / 1000 - b) < 1e-9 for a, b in zip(q, v))
k = s.index("const float sy_hyb_lfow")
s = s[:k] + "const int16_t sy_hyb_lfow[62][64] = {\n" + rows(q, 16) + "\n" + s[j:]
p.write_text(s)
sub(DST / "sy_hyb_lfow.h", "extern const float sy_hyb_lfow[62][64];",
    "#include <stdint.h>\nextern const int16_t sy_hyb_lfow[62][64];   /* (x 1000) */")
sub(DST / "synth.c", "const float *w = sy_hyb_lfow[shape > 67 ? 61 : shape - 6];",
    "const int16_t *w = sy_hyb_lfow[shape > 67 ? 61 : shape - 6];")
sub(DST / "synth.c", "y = w[i & 63] + fr * (w[(i + 1) & 63] - w[i & 63]);",
    "y = ((float)w[i & 63] + fr * (float)(w[(i + 1) & 63] - w[i & 63])) * 0.001f;")

up = (ROOT / "vendor" / "infekt" / "UPSTREAM.txt")
(DST / "MANIFEST").write_text(
    "engine: vendor/infekt/engine, segment 2 only (LFO waves int16 x 1000)\n"
    + (up.read_text() if up.is_file() else "upstream: unknown\n"))
print("make_va_engine: done (%s)" % DST)
