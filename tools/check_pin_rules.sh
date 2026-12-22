#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
# Hard gate for SMK-37 pin rules (fm1-to-smk37):
#   - Never drive PB1;
#   - Never use PH8 as UART RX (SKM_UART must stay 0 on device, compile-time #error kept);
#   - Never drive PA9 / PH6 / PH8 / PH9 as outputs;
#   - Keep PC9 analog protection (DIEH cleared in fm1_adc.h and fm1_input.h).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

bad=0
fail() {
  echo "pin rules FAIL: $1" >&2
  bad=1
}

# 1. SKM_UART must default to 0 and fm1_uart.h must enforce #error on device.
grep -qE '^\s*#define\s+SKM_UART\s+0\b' firmware/src/studiokeys.c \
  || fail "firmware/src/studiokeys.c must keep #define SKM_UART 0"
grep -qE '^\s*#if\s+SKM_UART\s*&&\s*defined\(SKM_ON_DEVICE\)' firmware/hal/fm1_uart.h \
  || fail "firmware/hal/fm1_uart.h lost its #if SKM_UART && defined(SKM_ON_DEVICE) guard"
grep -q 'PH8 must never be UART RX' firmware/hal/fm1_uart.h \
  || fail "firmware/hal/fm1_uart.h lost its PH8 #error guard"

# 2. Never drive PB1, PA9, PH6, PH8, PH9 as outputs (DIR &= ~... or OUT |= / &=).
#    Strip comments before matching so documentation notes do not false-positive.
for pat_desc in \
  'PB_DIR[^;]*&=\s*~[^;]*\b(1u?\s*<<\s*1|BIT\(1\)|PB1)\b|PB_OUT[^;]*\b(1u?\s*<<\s*1|BIT\(1\)|PB1)\b::PB1 driven' \
  'PA_DIR[^;]*&=\s*~[^;]*\b(1u?\s*<<\s*9|BIT\(9\)|PA9)\b|PA_OUT[^;]*\b(1u?\s*<<\s*9|BIT\(9\)|PA9)\b::PA9 driven' \
  'PH_DIR[^;]*&=\s*~[^;]*\b(1u?\s*<<\s*[689]|BIT\([689]\)|PH[689])\b|PH_OUT[^;]*\b(1u?\s*<<\s*[689]|BIT\([689]\)|PH[689])\b::PH6/PH8/PH9 driven' \
  'FM1_PR\(FM1_PB,\s*FM1_(DIR|OUT)\)[^;]*(1u?\s*<<\s*1|BIT\(1\))::PB1 driven via FM1_PR' \
  'FM1_PR\(FM1_PA,\s*FM1_(DIR|OUT)\)[^;]*(1u?\s*<<\s*9|BIT\(9\))::PA9 driven via FM1_PR' \
  'FM1_PR\(FM1_PH,\s*FM1_(DIR|OUT)\)[^;]*(1u?\s*<<\s*[689]|BIT\([689]\))::PH6/PH8/PH9 driven via FM1_PR'
do
  pat="${pat_desc%%::*}"
  desc="${pat_desc##*::}"
  hits="$(python3 - "$pat" <<'PY'
import pathlib, re, sys
pat = re.compile(sys.argv[1])
for p in sorted(pathlib.Path("firmware/hal").glob("*.h")):
    src = p.read_text(encoding="utf-8")
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    src = re.sub(r"//.*", "", src)
    for m in pat.finditer(src):
        print(f"{p}: {m.group(0).strip()}")
PY
)"
  if [ -n "$hits" ]; then
    fail "$desc:"
    echo "$hits" >&2
  fi
done

# 3. PC9 stays analog (DIEH cleared for PC9 in both fm1_adc.h and fm1_input.h).
grep -qE '0x20\)[[:space:]]*&=[[:space:]]*~pc9' firmware/hal/fm1_adc.h \
  || fail "firmware/hal/fm1_adc.h must clear PC9 DIEH"
grep -qE '0x20u\)[[:space:]]*&=[[:space:]]*~SMK_ADC_PC9' firmware/hal/fm1_input.h \
  || fail "firmware/hal/fm1_input.h must clear SMK_ADC_PC9 DIEH"
grep -qE 'FM1_DIE\)[[:space:]]*&=[[:space:]]*~SMK_ADC_PC9' firmware/hal/fm1_input.h \
  || fail "firmware/hal/fm1_input.h must clear SMK_ADC_PC9 DIE"

if [ "$bad" -ne 0 ]; then
  exit 1
fi
echo "pin rules ok (PB1/PA9/PH6/PH8/PH9/PC9 guards intact)"
