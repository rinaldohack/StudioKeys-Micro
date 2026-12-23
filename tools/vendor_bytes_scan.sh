#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
# Stage 6a clean-room gate: no SHRUB / Xfer vendor material in the tree.
# Our own notes and code may NAME the product (docs/WAVETABLE_REFERENCE.md is the clean-room spec, and the
# code comments cite the guide), so prose is allowed. What must never appear is vendor material:
# a binary, an archive, an image, a font, a wavetable or a preset that carries the vendor's marks.
# So: every file NOT in the text formats below is scanned as bytes for the marks; a text file is
# scanned only if it also carries a vendor binary signature. Exit 1 on any hit.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
echo "== vendor bytes scan (no SHRUB / Xfer material) =="
# A text file: prose and code we wrote. Everything else (wav, fwsc, bin, ttf, syx, fxp, ...) is
# vendor-material territory and is scanned whole.
is_text() {
  case "$1" in
    *.md|*.txt|*.c|*.h|*.cpp|*.cc|*.hpp|*.py|*.sh|*.js|*.mjs|*.ts|*.json|*.yml|*.yaml|*.toml|*.cmake|*.in|*.ld|*.S|*.s|*.inc|*.xml|*.html|*.css|*.gitignore|*.gitmodules) return 0 ;;
    CMakeLists.txt|LICENSE*|Makefile|*.forbuild) return 0 ;;
  esac
  return 1
}
hits=0
while IFS= read -r -d '' f; do
  [ "$f" = "tools/vendor_bytes_scan.sh" ] && continue    # this script holds the marks it looks for
  if is_text "$f"; then
    # prose may name it, but a text file embedding a vendor binary (a base64 blob, a hex dump of
    # the firmware, a wavetable's magic) is still vendor material
    if grep -aqE 'Xfer Records|xferserum|SHRUB\.fwsc|SerumWavetable' "$f" &&
       grep -aqE '\bdata:(audio|font|application/octet-stream)|0x(46 53 57 54|53 48 52 55 42)|RIFF....WA|OTTO' "$f"; then
      echo "VENDOR: $f (text with an embedded vendor payload)"; hits=$((hits + 1))
    fi
  else
    if grep -aqE 'Xfer Records|xferserum|SHRUB\.fwsc|SerumWavetable|SHRUB by Xfer' "$f"; then
      echo "VENDOR: $f"; hits=$((hits + 1))
    fi
  fi
done < <(git ls-files -z)
if [ "$hits" -ne 0 ]; then
  echo "vendor material in the tree: $hits file(s)"
  exit 1
fi
echo "clean: no SHRUB / Xfer vendor material"
