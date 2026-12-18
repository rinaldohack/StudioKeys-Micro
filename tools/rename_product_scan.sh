#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
# Product-surface rename gate: no "felucca" returns to the tree post-rename.
# Upstream lineage / attribution lines (hugelton/Felucca URLs, "a Felucca fork",
# the on-disk "[FELUCCA]" package marker) are intentional and filtered out.
# Exit 1 if any hits remain after filters; 0 if clean. Counts every hit (no head truncate).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
echo "== product-surface rename scan (no felucca outside attribution) =="
tmp="$(mktemp)"
trap 'rm -f "$tmp"' EXIT
# Vendored attribution: the licences require these notices verbatim, so a hit there is not a
# product-surface leak. Sources (*.c/*.h/*.inc/*.json) stay in scope: only attribution files skip,
# so a stock dump copied into vendor/ cannot hide behind the filter.
va_attr() {
  grep -vE -e '^vendor/[^/]+/LICENSES/' \
          -e '^vendor/[^/]+/(LICENSE[^/]*|CREDITS\.[^/]+|README-SOURCE\.[^/]+|PROVENANCE\.[^/]+|[^/]*NOTICE[^/]*)' \
          || true
}
# M7: this gate used to pipe `rg | rg -v` under `set +e`. On a machine with no rg both sides failed,
# the temp file stayed empty and the gate printed "ok" — it failed open, so the phase-1 "no old names"
# criterion was never actually checked. Require the tool, and give a grep fallback so the gate still
# means something without rg installed.
if command -v rg >/dev/null 2>&1; then
  set +e
  # Any case-insensitive "felucca" hit anywhere in the tree, minus build output, git, licenses
  # and the known intentional attribution / on-disk-marker lines.
  # The provenance documents (README.md, LICENSING.md, LICENSE) name the upstream lineage on
  # purpose: the plan keeps attribution ("copyright lines are restated, not dropped"), so a hit
  # there is not a product-surface leak. They are required to carry the notice instead - see the
  # positive check below.
  rg -n -i 'felucca' \
    --glob '!tools/rename_product_scan.sh' \
    --glob '!**/third_party/**' \
    --glob '!**/build/**' \
    --glob '!LICENSES/**' \
    --glob '!README.md' --glob '!LICENSING.md' --glob '!LICENSE' \
    --glob '!**/*.png' --glob '!**/*.jpg' --glob '!**/*.ttf' --glob '!**/*.woff' \
    2>/dev/null \
    | rg -v -e 'hugelton/Felucca' \
           -e 'Felucca-WebApp' \
           -e 'a Felucca fork' \
           -e 'charlesvestal' \
           -e '\[FELUCCA\]' \
           -e 'hugelton\.itch\.io/felucca' \
    | va_attr >"$tmp"
  set -e
else
  echo "(rg not found: scanning with grep -Ei)"
  grep -rIniE 'felucca' . \
    --exclude-dir=third_party --exclude-dir=build --exclude-dir=LICENSES \
    --exclude-dir=.git \
    --exclude=README.md --exclude=LICENSING.md --exclude=LICENSE \
    --exclude='*.png' --exclude='*.jpg' --exclude='*.ttf' --exclude='*.woff' \
    --exclude='*.wav' --exclude='*.mid' --exclude=rename_product_scan.sh \
    2>/dev/null \
    | grep -viE 'hugelton/Felucca|Felucca-WebApp|a Felucca fork|charlesvestal|\[FELUCCA\]|hugelton\.itch\.io/felucca' \
    | sed 's|^\./||' | va_attr \
    >"$tmp" || true
fi

n=0
if [ -s "$tmp" ]; then
  n="$(wc -l <"$tmp" | tr -d ' ')"
fi

if [ "$n" -gt 0 ]; then
  cat "$tmp"
  echo "rename scan FAIL: $n product-surface hit(s) remain (attribution / on-disk marker excluded)"
  exit 1
fi

# The other half of the gate: the lineage notice must still be there (a rename pass that deletes
# attribution would otherwise pass silently).
for doc in README.md LICENSING.md; do
  if ! grep -qiE 'H(ü|u)gelton Instruments' "$doc"; then
    echo "rename scan FAIL: $doc lost the Hügelton Instruments lineage notice"
    exit 1
  fi
done
echo "rename scan ok (0 product-surface hits)"
exit 0
