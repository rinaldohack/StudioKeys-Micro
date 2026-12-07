#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS companion
"""Drift guard: the companion's MENU rows must be the firmware's MENU rows.

The SETTINGS card addresses MENU rows by index through sk_host_menu_get/put (row == the CFW's
MI_ value). When firmware/src/menu_items.c grew METRO / COUNT-IN (P14) and FLAPPY / TETRIS
(P19/P20), plugin/StudioKEYS/SettingsDesk.h kept the old numbering, so
  - the ABOUT card, FLAPPY and TETRIS rows called sk_host_menu_put() with the wrong row (or a
    row past the end), and clicking them did nothing at all, and
  - the standalone "row >= MI_VALUES -> onAction()" mapping pointed at a value row.
Nothing crashed, so no test noticed. This one does: it parses both enums and fails on any
mismatch, and it also checks that every action row the plugin marks has a handler in
StudioKEYS.cpp (an unhandled action row is a dead button).

  tests/menu_sync_test.py [--quiet]
"""

import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
MENU_C = SRC / "firmware" / "src" / "menu_items.c"
SETTINGS_H = SRC / "plugin" / "StudioKEYS" / "SettingsDesk.h"
STUDIOKEYS_CPP = SRC / "plugin" / "StudioKEYS" / "StudioKEYS.cpp"
LANG_H = SRC / "plugin" / "StudioKEYS" / "LangStrings.h"

fails = 0


def fail(msg):
    global fails
    fails += 1
    print("menu sync: FAIL  " + msg)


def ok(msg):
    print("menu sync: %-58s ok" % msg)


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    return text


def enum_body(text, name_regex=r"enum"):
    """Return the body of the first `enum [Name] { ... }` in text."""
    m = re.search(name_regex + r"\s*(?:[A-Za-z_]\w*)?\s*\{([^}]*)\}", text, flags=re.S)
    return m.group(1) if m else None


def parse_c_names(body):
    """Ordered list of (name, explicit_value_or_None) from a C enum body."""
    out = []
    for item in body.split(","):
        item = item.strip()
        if not item:
            continue
        m = re.match(r"([A-Za-z_]\w*)\s*(?:=\s*(-?\d+))?$", item)
        if not m:
            continue
        out.append((m.group(1), int(m.group(2)) if m.group(2) else None))
    return out


def values(names):
    """Resolve running values: (name -> value) and the order."""
    val, cur = {}, 0
    order = []
    for name, explicit in names:
        if explicit is not None:
            cur = explicit
        val[name] = cur
        order.append(name)
        cur += 1
    return val, order


def main():
    quiet = "--quiet" in sys.argv
    menu = strip_comments(MENU_C.read_text())
    settings = strip_comments(SETTINGS_H.read_text())
    plugin = strip_comments(STUDIOKEYS_CPP.read_text())

    body = enum_body(menu)
    if body is None:
        fail("no anonymous enum in firmware/src/menu_items.c")
        return 1
    fw_val, fw_order = values(parse_c_names(body))
    mi_rows = [n for n in fw_order if n.startswith("MI_") and n not in ("MI_COUNT", "MI_VALUES")]
    if not mi_rows:
        fail("MI_ rows not found in the firmware enum")
        return 1
    # the firmware's own guard: the action rows start at MI_VALUES (#define MI_VALUES MI_PANEL)
    m = re.search(r"#define\s+MI_VALUES\s+([A-Za-z_]\w*)", menu)
    if not m or m.group(1) not in fw_val:
        fail("MI_VALUES missing from the firmware")
        return 1
    n_values = fw_val[m.group(1)]

    body = enum_body(settings)
    if body is None:
        fail("no enum in plugin/StudioKEYS/SettingsDesk.h")
        return 1
    sk_val, sk_order = values(parse_c_names(body))
    k_rows = [n for n in sk_order if n.startswith("kMi")]
    if not k_rows:
        fail("kMi rows not found in SettingsDesk.h")
        return 1

    # 1. every firmware MENU row has the same index in the plugin
    for name in mi_rows:
        expect = fw_val[name]
        cand = "kMi" + name[3:].lower().capitalize()
        # kMiBpmsync, kMiRmaud, kMiExtClock ... the plugin spells each row kMi<Camel>
        matches = [k for k in k_rows if k.lower() == cand.lower()]
        if not matches:
            fail("%s (row %d) has no kMi counterpart in SettingsDesk.h" % (name, expect))
            continue
        got = sk_val[matches[0]]
        if got != expect:
            fail("%s is kMi row %d but the firmware's %s is row %d" % (matches[0], got, name, expect))
    if not quiet and not fails:
        ok("every firmware MENU row matches its kMi index (%d rows)" % len(mi_rows))

    # 2. nothing in the plugin points past the firmware's rows
    for k in k_rows:
        if k in ("kMiExtClock", "kMiUnleashed"):
            continue
        if sk_val[k] >= n_values and ("MI_" + k[3:].upper()) not in fw_val:
            fail("%s = %d is past MI_VALUES=%d and is not a firmware action row"
                 % (k, sk_val[k], n_values))

    # 3. the values are 0..N-1 in firmware order (the panel compares `row >= MI_VALUES`)
    if [sk_val[k] for k in k_rows if k not in ("kMiExtClock", "kMiUnleashed")] != list(range(len(mi_rows))):
        fail("the kMi rows are not 0..%d in firmware order" % (len(mi_rows) - 1))
    elif not quiet and not fails:
        ok("the kMi rows are contiguous 0..%d" % (len(mi_rows) - 1))

    # 4. every action row (row >= MI_VALUES) has a handler: a dead card row is the bug this
    #    file exists for. ExtClock / Unleashed are the plugin's own rows. kMiPanel is handled by
    #    SettingsDesk.h itself (OnMouseDown opens the CALIBRATION popup, which dispatches one of
    #    the plugin-only kCal* ids to the card's action handler), so check those instead.
    handled = set(re.findall(r"row\s*==\s*sksettings::(kMi\w+)", plugin))
    cal_handled = set(re.findall(r"row\s*==\s*sksettings::(kCal\w+)", plugin))
    popup_rows = {"kMiPanel"}
    for k in ("kCalHardware", "kCalPitch", "kCalMod"):
        if k not in sk_val:
            fail("%s missing from SettingsDesk.h's CALIBRATION popup ids" % k)
        elif k not in cal_handled:
            fail("%s is dispatched by the CALIBRATION popup but nothing handles it" % k)
    action_rows = [k for k in k_rows
                   if sk_val[k] >= n_values and k not in ("kMiExtClock", "kMiUnleashed")
                   and k not in popup_rows]
    for k in action_rows:
        if k not in handled:
            fail("%s (row %d) is an action row but nothing handles it: a dead button"
                 % (k, sk_val[k]))
    if not quiet and action_rows and not fails:
        ok("every action row has a handler (%d rows)" % len(action_rows))

    # 5. and the plugin does not handle a row the firmware treats as a value row
    for k in sorted(handled):
        if k in sk_val and sk_val[k] < n_values:
            fail("%s is a value row (%d < MI_VALUES %d) but is handled as an action"
                 % (k, sk_val[k], n_values))

    # 6. the two language maps (firmware menu_items.c lang_str, plugin LangStrings.h sklang::T) are
    #    hand-written copies: a key they share must translate the same, and every tab's name must have
    #    an Indonesian string (the tabs are the menu's navigation)
    def pairs(text):
        return dict(re.findall(r'\{\s*"([^"]*)"\s*,\s*"([^"]*)"\s*\}', text))

    fw_lang = pairs(menu)
    sk_lang = pairs(strip_comments(LANG_H.read_text()))
    if not fw_lang or not sk_lang:
        fail("could not read one of the language maps (menu_items.c MAP / LangStrings.h kMap)")
    for key in sorted(set(fw_lang) & set(sk_lang)):
        if fw_lang[key] != sk_lang[key]:
            fail('ID drift on "%s": firmware "%s", plugin "%s"' % (key, fw_lang[key], sk_lang[key]))
    # Every firmware string has to be translated: comparing only the intersection let any number of
    # firmware keys ("EN", "FLAT", "MASTER", "ON", "OFF", the CALIBRATION lines, …) go missing from
    # the plugin and still pass. The MAP is the menu's whole Indonesian surface, so a key the plugin
    # never translates is a real gap, not a coincidence.
    # The wheel-calibration probe strings are device-only: the wizard measures the unit's own pot,
    # which the companion has none of (StudioKEYS.cpp ShowWcalModal roasts instead). None of them is
    # ever drawn by the plugin, so they are deliberately absent from LangStrings.h.
    device_only = {
        "LET THE WHEEL GO", "HANDS OFF", "DON'T FORCE IT",
        "PUSH IT TO THE TOP", "PULL IT TO THE BOTTOM",
        "WHEEL ALL THE WAY DOWN", "WHEEL ALL THE WAY UP",
        "NOT ENOUGH TRAVEL", "PITCH BEND CALIBRATED", "MOD WHEEL CALIBRATED",
        "CALIBRATION NOT SAVED", "SAVED WHEN STOPPED", "CALIBRATION CANCELLED",
        "> SET    < CANCEL",
    }
    for key in sorted(set(fw_lang) - set(sk_lang)):
        if key in device_only:
            continue
        fail('firmware string "%s" -> "%s" has no plugin translation' % (key, fw_lang[key]))
    m = re.search(r"MTAB_NAME\[MTAB_COUNT\]\s*=\s*\{([^}]*)\}", strip_comments(MENU_C.read_text()))
    tab_names = re.findall(r'"([^"]*)"', m.group(1)) if m else []
    if len(tab_names) != 4:
        fail("MTAB_NAME not read (want 4 tabs, got %d)" % len(tab_names))
    for name in tab_names:
        if name not in fw_lang:
            fail('the MENU tab "%s" has no Indonesian string' % name)
    if not quiet and not fails:
        ok("the language maps agree (%d firmware strings all translated, %d tabs)"
           % (len(fw_lang), len(tab_names)))

    if fails:
        print("MENU SYNC: %d failure(s)" % fails)
        return 1
    print("menu sync: the companion's MENU rows match the firmware")
    return 0


if __name__ == "__main__":
    sys.exit(main())
