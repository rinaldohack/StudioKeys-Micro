#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion
# Host tests of the StudioKEYS sources (no hardware). Run from the repo root after ./build.sh:
#   tests/run_tests.sh
#
# Regression suite (tests/regress.c, tests/target_budget.py; details at the top of regress.c):
#   golden renders  every engine x preset, the GM map on DRUM, voice modes, FX sends, a 4-track mix: one hash
#                   each in tests/golden.txt. A change of the sound fails with the list of renders.
#   health          clipping, DC, peak level, voices free after the release, silence at the end.
#   CPU             instructions / sample per preset and mix (tests/cpu_baseline.txt, +25 %), ns printed;
#                   target: loop instructions of the render functions in the pi32v2 disassembly
#                   (tests/target_budget.txt, +10 %; exact, static).
#   voices          the shared budget (NVOICE), steal fades, MONO / LEGATO / UNISON keep their note, the VOICE cap,
#                   no hanging notes on any MIDI / key routing.
# P17 (tests/pages_test.c): the SCL / CHORD / ARP pages' tailored pad maps (P5b): the cycles on pads 1..4,
#                   the direct picks (key lock, chord type / voicing, arp mode), the LED colours and the capture.
# UI renders (tests/ui_render.c): every screen in every palette from the real drawing code: the layout lint (no text
#                   off the screen, cut, hidden, overlapping or spilling out of its cell / card; only free text
#                   ellipsised), GREY gray, MONO neutral, the draw cost, the text audit (build/ui_new/text_audit.tsv);
#                   PNGs of GREY MONO GREEN PAPER NIGHT in build/ui_new (tests/ui_render.py), the findings in build/ui_new/report.txt;
#                   FM6's 32 algorithm charts as drawn (no box overlapping, no route through a box or crossing another);
#                   DIGITAL's screens (its algorithm charts, OP ENV) with SKM_FM4=1 too (build/ui_fm4: lint, GREY, MONO);
#                   every frame of the rolling digits (lint, GREY, MONO), their filmstrips in build/ui_slot;
#                   the alignment: every text / icon / keycap meant to be centred, or on its neighbours' line, by its
#                   ink against its box (cells, chips, buttons, rows, knobs, the roll's strip, the keycaps' pills), every
#                   screen in FLAT and LINE and every palette, over every value it can show; 1 px off or more fails
#                   (build/ui_new/align.txt). MENU > LARGE: every screen again (FLAT, LINE, every palette) and the page / value
#                   sweep with the tall cards, the same lint and alignment; sheet_LARGE_GREY.png, sheet_LARGE_MONO.png.
# UI (tests/ui_test.c): the UI sources against stub display / buttons / knobs: a loaded sound keeps the
#                   patch's ARP / SCL / SLICER, the one-step undo of it (SAVE held), MIDI IN ROUT, saves
#                   refused while playing and the OVERWRITE? dialog, MUTE.
# BLE-MIDI (tests/midi_ble_test.c): the Apple BLE-MIDI 1.0 codec and the radio adapter with
#                   SKM_BLE_MIDI=1: packet framing (7- and 13-bit timestamps), running status inside and
#                   across packets, realtime, SysEx, the malformed packets, the 64-byte ring and its
#                   resync, the outbound packets, a disconnect.
# Audio / persistence / editor: the real C paths against simulated DMA and NOR flash: bounded overload
#                   fades, shared-voice limits, deferred settings and retries, failed-save rollback,
#                   malformed transfers, transport-stop timeouts, MIDI and UART recovery; the MENU settings over the
#                   editor (MENU_DESC / MENU_SET: every item, clamping, unknown ids, saving, USB SERIAL applied later).
# CHORD (tests/chord_test.c): the chord keys (src/chord.c): diatonic triads / sevenths of several scales and roots,
#                   the fixed shapes and voicings (at most 4 notes), names, MONO plays the root, a release ends
#                   exactly what its key / MIDI note started, recording, the ARP, MIDI IN, kits ignore CHRD.
# RATCH (tests/ratchet_test.c): a step's ratchet (x1..x4) in STORED projects: the FUN8 round trip and its byte
#                   layout, FUN7 / FUN6 migration, an old slot that loads and re-saves intact. The sequencer that
#                   played a ratchet is gone, so nothing here is about playback.
# MOD (tests/mod_test.c): the modulation matrix: slots that do nothing are bit-identical, every source on each
#                   kind of destination, clamping, MIDI CC1 / CC11 / aftertouch routing, the cost of 4 active
#                   slots (at most +5 %), demos in build/mod_demo/.
# PERFORM (tests/perform_test.c): the FX hold layer (src/perform.c): 1/16 starts, stereo buffer effects, the
#                   too-long REPEAT, the SLICER interplay, silent layer keys, idle bit-identical, cost; build/perform_demo/;
#                   OCT UP / DN (the harmonizer): pitch, stereo, clicks, the shimmer bounded, cost; build/fx_demo/.
# REVERB (tests/reverb_test.c): REVERB TYPE (src/fx.c): ROOM bit for bit as before, SPRING's decay against SIZE,
#                   its chirp (group delay rising with frequency), stability at the corners, level, a model change
#                   without a click, its cost against ROOM (+30 % at most); demos in build/fx_demo/.
# WHEEL (tests/wheel_test.c): the rotary in stereo (src/eng_wheel.c, fx.c mix_part): ROTR OFF is the same
#                   sample in both channels, SLOW / FAST give a side image 14 dB under the mid with L/R within
#                   1.5 dB, the side's power peaks at the rotors' own rate (1.5 Hz SLOW, 12.5 Hz FAST), the
#                   mono mid keeps its level, no clipping; demos in build/fx_demo/.
# PADLED (tests/padled_parity_test.c): the Leslie pad's blink, the CFW against the companion (host/sk_host.c):
#                   one script (ROTR SLOW -> FAST -> STOP) hashed over the 16 pads' RGB after every audio
#                   block, byte for byte the same in both builds.
# INPUT (tests/input_test.c): the key / button debounce of hal/fm1_input.h against the TIMER5 scan and bouncing
#                   contacts: a press within 2 scans (<= 2.3 ms), one note per bouncy press, no early or hanging
#                   release, stray samples ignored, fast repeats, the encoders' detents; the LED scan: lit LEDs every
#                   frame, dim ones a short pulse (the second line write) every frame, each only on its own column;
#                   the breath (#119): dark .. ~60 % of lit (DIM LO ~30 %), smooth, no dark run over ~10 ms near its peak.
# USB audio (tests/uac_test.c): the UAC1 descriptors as a host parses them (with and without CDC), the
#                   ring and packetiser: 44.1 frames per packet, every frame in order, underrun / overrun, restart.
#                   With -DT_PLAY=1 (SKM_UAC_PLAY, a bench build): the playback interface and EP 0x04 OUT in
#                   the same descriptor walk, and the input mix (src/audio_in.c): -6 dB, order, drift trim,
#                   a stopped stream.
# PHYS (tests/phys_test.c): stability over the whole parameter and pitch range, the worst-case cost against
#                   the heaviest factory preset, demos in build/phys_demo/; tests/phys_ref.cpp compares the
#                   fixed-point models with DaisySP's float originals when DaisySP is there (DAISYSP=path).
# NOISE (tests/noise_test.c): the engine (src/eng_noise.c): COLR's slope (white, pink, brown), the filter and the
#                   register clock following the key, META periodic at the key, no DC, no clipping at the
#                   corners, a note from silence the same twice, the cost per voice; demos in build/noise_demo/.
# DIGITAL -> FM6 (tests/fm4_test.c, built with SKM_FM4=1): the retired four-operator engine against its conversion
#                   (src/fm4_convert.c): routes and carriers per algorithm, the presets' PTCH, and the sound (pitch,
#                   centroid, RMS envelope) of its presets and algorithms; demos in build/fm4_demo/. tests/digital_test.c
#                   (SKM_FM4=1 too): DIGITAL's operator envelopes. Default builds have no DIGITAL (engine 1 reserved).
#                   tests/fm4_div0_test.c (UBSan, #61): the conversion without a divide that can be 0 gives the values the
#                   guarded form gave (every INDEX x FLT ENV, random sounds); a 0.9 project with DIGITAL ORGAN converts.
# P15 (tests/sample_slot_test.cpp): a dropped WAV -> USR1..USR3 (SkWav.h, host sample slots): every PCM / float
#                   format, 22.05 kHz mono IMA ADPCM, the slot header + CRC, the capacity / silence limits, and the
#                   SAMPLE engine playing the slot just written.
# P16 (tests/motion_host_test.cpp): the companion's automation API (sk_host_motion_*): per-track flags, events,
#                   the shared 64-event pool, removal and the parameter label / range.
# P18 (tests/undo_test.cpp): the companion's undo/redo (sk_host_undo_*), the CFW's SAVE-held swap: a program
#                   load is one step, a knob sweep is one, the mix stays out of it, the FM6 patch and the motion
#                   pool travel with the sound, the step remembers its track, the stack is bounded.
# FM6 (tests/fm6_test.c): the 6-operator FM engine (src/eng_fm6.c, src/fm6_core.c): the 32 algorithms' carriers, the
#                   operator envelopes (stages, rates, the voice ending), bit-stable notes, a click-free retrigger, no DC /
#                   clipping over the factory patches, the macros' directions, PTCH, pack / unpack and the SysEx
#                   layouts, the 6-voice cap, the cost per voice; the numeric range over every factory voice (operator
#                   level / frequency / gain and the bus on a 3x3x3 LFO x delay x macro grid, AM only attenuating,
#                   and the cartridge's LAMD 0..1 within 6 dB — the guard for the AMS level wrap); demos in build/fm6_demo/.
# Change baseline entries only for reviewed, intentional differences in sound or cost;
# retain every unaffected golden / CPU / target entry. VERBOSE=1: every render.
set -e
if [ -z "${AC79_SDK:-}" ]; then
    AC79_SDK="$HOME/fw-AC79_AIoT_SDK"
    for d in "$HOME/fw-AC79_AIoT_SDK" "$HOME/jl-ref/fw-AC79_AIoT_SDK" "$HOME/src/fw-AC79_AIoT_SDK"; do
        if [ -f "$d/cpu/wl82/tools/uboot.boot" ]; then AC79_SDK="$d"; break; fi
    done
fi
export AC79_SDK
cd "$(dirname "$0")/.."
OUT=build/host
mkdir -p "$OUT"
CC="${CC:-cc} -O1 -Wall -Wno-unused-function"
fail=0
# The companion's host shim keeps its NOR image in $HOME (host/sk_host.c sk_state_save) and overlays
# it at init. A test that reads it would depend on whatever the player saved last, and write back what
# it changed, so give the suite a throwaway HOME: the same tests on the same sources must boot the
# same way on every machine.
SK_HOME="$(mktemp -d)"
[ -n "$SK_HOME" ] && export HOME="$SK_HOME"
trap 'rm -rf "$SK_HOME"' EXIT INT TERM
run() { echo "== $1"; shift; "$@" || { s=$?; echo "   (failed, exit $s)"; fail=1; }; }

$CC -o "$OUT/storage_test" tests/storage_test.c
run "flash storage (A/B, torn writes)" "$OUT/storage_test"

$CC -o "$OUT/flash_map_test" tests/flash_map_test.c
run "flash map (sector budget, BTIF / USRTRIM clear, record fit)" "$OUT/flash_map_test"

$CC -o "$OUT/upreset_test" tests/upreset_test.c
run "user presets (UP_PUT parser, bank round trip, versions, PHYS DRUM and SAMPLE PERC -> SAMPLE, grid records, DIGITAL kept)" "$OUT/upreset_test"

$CC -o "$OUT/input_test" tests/input_test.c
run "keys and buttons: fast press, long release, bouncy contacts (one note each), glitches, encoders" "$OUT/input_test"

$CC -o "$OUT/ws2812_test" tests/ws2812_test.c
run "drumpad RGB chain: the serpentine pad->pixel map applied once, GRB order, the reset length" "$OUT/ws2812_test"

$CC -o "$OUT/midi_uart_test" tests/midi_uart_test.c
run "TRS MIDI parser" "$OUT/midi_uart_test"

$CC -o "$OUT/midi_ble_test" tests/midi_ble_test.c
run "BLE-MIDI codec (packets, running status, ring, notify)" "$OUT/midi_ble_test"

$CC -Ibuild/gen -Ifirmware/src -o "$OUT/sk_live_test" tests/sk_live_test.c
run "Ableton Live surface (faces, pad / fader maps, SysEx state, link)" "$OUT/sk_live_test"

$CC -Ibuild/gen -Ifirmware/src -o "$OUT/sk_hui_test" tests/sk_hui_test.c
run "Mackie MCU surface (strips, bank, transport, v-pots, LCD SysEx, handshake)" "$OUT/sk_hui_test"

$CC -Ibuild/gen -Ifirmware/src -o "$OUT/sk_surf_test" tests/sk_surf_test.c
run "surface dispatcher (cable 1 -> Live, cable 2 -> MCU, plugin link outbound)" "$OUT/sk_surf_test"

$CC -Ibuild/gen -Ifirmware/src -o "$OUT/smk_panel_test" tests/smk_panel_test.c
run "panel routing (synth / Live / MCU / ctrl: keys vs pads, cable, CC queue)" "$OUT/smk_panel_test"

$CC -Ibuild/gen -Ifirmware/src -o "$OUT/usb_midi_test" tests/usb_midi_test.c
run "USB-MIDI cable routing (4 cables, SysEx assembly, EP1 back-pressure)" "$OUT/usb_midi_test"

HALF=$(sed -n 's/^#define HALF_FRAMES \([0-9]*\).*/\1/p' firmware/src/core.h)
$CC -DT_CDC=1 -DHALF_FRAMES=$HALF -o "$OUT/uac_test" tests/uac_test.c -lm
run "USB audio input: descriptors (with CDC), ring and packets" "$OUT/uac_test"
$CC -DT_CDC=0 -DHALF_FRAMES=$HALF -o "$OUT/uac_test_nocdc" tests/uac_test.c -lm
run "USB audio input: descriptors (without CDC), ring and packets" "$OUT/uac_test_nocdc"
$CC -DT_CDC=1 -DT_PLAY=1 -DHALF_FRAMES=$HALF -o "$OUT/uac_test_play" tests/uac_test.c -lm
run "USB audio playback (SKM_UAC_PLAY): descriptors, the input mix (-6 dB, drift, underrun)" "$OUT/uac_test_play"
# USB descriptor layouts (#67): CDC UAC LAYOUT CDC-presented; layout 0 and the console left out = 1.0's bytes
for v in 1.1.0.1 1.1.1.1 1.1.2.1 1.1.3.1 1.1.0.0 1.1.2.0 1.0.0.1 1.0.1.1 1.0.0.0 0.1.0.1 0.0.0.1; do
    IFS=. read -r t_cdc t_uac t_lay t_on <<EOF
$v
EOF
    $CC -DT_CDC="$t_cdc" -DT_UAC="$t_uac" -DT_LAYOUT="$t_lay" -DT_ON="$t_on" -o "$OUT/usb_desc_test" \
        tests/usb_desc_test.c
    run "USB descriptors: CDC $t_cdc (presented $t_on), UAC $t_uac, layout $t_lay" "$OUT/usb_desc_test"
done
$CC -DT_CDC=1 -DT_UAC=1 -DT_LAYOUT=0 -DT_ON=1 -DT_PLAY=1 -DT_PORTS=4 -DT_PRODUCT=1 -o "$OUT/usb_desc_test_play4" \
    tests/usb_desc_test.c
run "USB descriptors: 4 MIDI ports + playback + StudioKEYS strings" "$OUT/usb_desc_test_play4"

[ -f build/studiokeys.fwsc ] || { echo "run ./build.sh first"; exit 1; }

$CC -DOWN_PKG=1 -o "$OUT/ota_test" tests/ota_test.c
run "M-UPGRADE entry (own loader)" "$OUT/ota_test" build/studiokeys.fwsc

head -c 200000 build/studiokeys.bin > "$OUT/old_app.bin"
python3 tools/fm1pkg_make.py "$OUT/old_app.bin" build/loader/ota.bin "$OUT/old.fwsc" >/dev/null
$CC -o "$OUT/ldr_test" tests/ldr_test.c
run "update loader: other app -> this build" "$OUT/ldr_test" "$OUT/old.fwsc" build/studiokeys.fwsc

if [ -f build/gen/skm_tables.h ]; then
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/hostsim" tests/hostsim.c -lm
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/scale_test" tests/scale_test.c -lm
    run "scales: white-key mapping and note lifecycle" "$OUT/scale_test"
    $CC -w -Ibuild/gen -Ifirmware/src -o "$OUT/chord_test" tests/chord_test.c -lm
    run "chord keys: diatonic and fixed chords, voicings, MONO root, releases, recording, ARP, MIDI IN, kits" "$OUT/chord_test"
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/speaker_test" tests/speaker_test.c -lm
    run "SPEAKER EQ: FLAT / LOWCUT / BASS+ responses, BASS+ harmonics of the bass, the sub cut, no offset after" "$OUT/speaker_test"
    run "DSP render (ANALOG preset 0)" "$OUT/hostsim" 0 0 1 "$OUT/render.wav"
    mkdir -p build/patch_probes
    run "PATCH: voice stealing inside the one patch, instant engine switch, TRS MIDI IN routing, cost per engine" env PATCH=build/patch_probes "$OUT/hostsim" 0 0 1 "$OUT/patch.wav"
    $CC -w -Ibuild/gen -Ifirmware/src -o "$OUT/project_test" tests/project_test.c -lm
    run "project formats (FUN1..FUN5 -> FUN6, the grid and song chain; DIGITAL tracks -> FM6; DRUM -> SAMPLE set 0)" "$OUT/project_test"
    $CC -O1 -w -Ibuild/gen -Ifirmware/src -o "$OUT/motion_test" tests/motion_test.c -lm
    run "motion/chance in stored projects (FUN8 round trip, validation, FUN6/FUN7 migration) and ARP repeat" "$OUT/motion_test"
    $CC -O1 -w -Ibuild/gen -Ifirmware/src -o "$OUT/ratchet_test" tests/ratchet_test.c -lm
    run "RATCH in stored projects: x1..x4 round trip and byte layout, FUN7/FUN6 migration, old slots load intact" "$OUT/ratchet_test"
    $CC -O1 -w -Ibuild/gen -Ifirmware/src -o "$OUT/midi_control_test" tests/midi_control_test.c -lm
    run "USB/TRS clock, bend, sustain, ownership and panic recovery" "$OUT/midi_control_test"
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -Itests -o "$OUT/midi_drift_test" tests/midi_drift_test.c -lm
    run "MIDI clock: 20-minute phase drift under jitter, rational carries, polymeter" "$OUT/midi_drift_test"
    $CC -w -Ibuild/gen -Ifirmware/src -o "$OUT/uart_dma_test" tests/uart_dma_test.c
    run "TRS UART DMA: event-driven batches, no stale count replays, continuous stream" "$OUT/uart_dma_test"
    $CC -O1 -w -DSKM_FM4=1 -Ibuild/gen -Ifirmware/src -o "$OUT/digital_test" tests/digital_test.c -lm
    run "DIGITAL (retired, built here with SKM_FM4=1): operator envelopes/levels" "$OUT/digital_test"
    $CC -O2 -w -DSKM_FM4=1 -Ibuild/gen -Ifirmware/src -o "$OUT/fm4_test" tests/fm4_test.c -lm
    mkdir -p build/fm4_demo
    run "DIGITAL -> FM6: the conversion against DIGITAL (SKM_FM4=1): pitch, centroid, RMS envelope; demos" \
        "$OUT/fm4_test" build/fm4_demo
    $CC -O2 -w -fsanitize=integer-divide-by-zero -fno-sanitize-recover=all -Ibuild/gen -Ifirmware/src \
        -o "$OUT/fm4_div0_test" tests/fm4_div0_test.c -lm
    run "DIGITAL -> FM6 without a divide by zero (#61): the same values as before, a 0.9 ORGAN project (UBSan)" \
        "$OUT/fm4_div0_test"
    $CC -O1 -w -Ibuild/gen -Ifirmware/src -o "$OUT/theme_test" tests/theme_test.c -lm
    run "themes: contrast, text blending and font metrics" "$OUT/theme_test"
    $CC -O1 -w -Ibuild/gen -Ifirmware/src -o "$OUT/text_ref_test" tests/text_ref_test.c -lm
    run "text: pens, kerning and pixels equal the reference renderer" "$OUT/text_ref_test"
    # The reference renderer is FreeType + Raqm (HarfBuzz). Without Raqm Pillow falls back to basic
    # layout, which carries no kerning at all, and every pair then reads as a spacing error — an
    # artefact of the interpreter, not of the firmware. Prefer a Raqm-capable python3 (PYTHON=...)
    # and say so instead of failing when this machine has none.
    RQ='from PIL import features; raise SystemExit(0 if features.check("raqm") else 1)'
    TP="${PYTHON:-python3}"
    if ! "$TP" -c "$RQ" 2>/dev/null; then
        for c in /opt/homebrew/bin/python3 /usr/local/bin/python3 python3.13 python3.12; do
            if command -v "$c" >/dev/null 2>&1 && "$c" -c "$RQ" 2>/dev/null; then TP="$c"; break; fi
        done
    fi
    if "$TP" -c "$RQ" 2>/dev/null; then
        run "text spacing: glyph gaps against the font's own (16x supersampled), S M <= 0.25 px, L <= 0.5 px" \
            "$TP" tests/text_spacing_test.py build/gen/ui_fonts.h
    else
        echo "== skip text spacing: no python3 with Pillow + Raqm (PYTHON=/path/to/python3 to pick one)"
    fi
    $CC -O1 -w -Ibuild/gen -o "$OUT/settings_test" tests/settings_test.c
    run "settings: PER1..PER4 migration, palette ids and preference preservation" "$OUT/settings_test"
    $CC -w -Ibuild/gen -Ifirmware/src -o "$OUT/ui_test" tests/ui_test.c -lm
    run "UI: loaded sounds keep ARP / SCL, undo, MIDI overflow, pending saves, panel recovery, GREY gray, MONO neutral" "$OUT/ui_test"
    $CC -O1 -w -Ibuild/gen -Ifirmware/src -Itests -o "$OUT/pages_test" tests/pages_test.c -lm
    run "P17: SCL / CHORD / ARP pages - tailored pad maps, direct picks, LED colours, pad capture" "$OUT/pages_test"
    $CC -O1 -w -Ibuild/gen -Ifirmware/src -Itests -o "$OUT/ui_render" tests/ui_render.c -lm
    mkdir -p build/ui_new/ppm build/ui_slot
    run "UI renders: layout lint (every screen and palette, every page, engine and column value), GREY gray, MONO neutral, alignment by ink (1 px fails), draw cost" \
        "$OUT/ui_render" build/ui_new build/ui_slot
    if python3 -c "import PIL" 2>/dev/null; then python3 tests/ui_render.py build/ui_new build/ui_slot; fi
    $CC -w -DSKM_FM4=1 -Ibuild/gen -Ifirmware/src -o "$OUT/ui_test_fm4" tests/ui_test.c -lm
    run "UI built with SKM_FM4=1 (DIGITAL, kept in the tree): its OP pages, EDIT cycle, algorithm charts" "$OUT/ui_test_fm4"
    $CC -O1 -w -DSKM_FM4=1 -Ibuild/gen -Ifirmware/src -Itests -o "$OUT/ui_render_fm4" tests/ui_render.c -lm
    mkdir -p build/ui_fm4/ppm build/ui_fm4_slot
    run "UI renders with SKM_FM4=1: DIGITAL's screens (EDIT, OP ENV, the 8 algorithm charts), lint, GREY gray, MONO neutral" \
        "$OUT/ui_render_fm4" build/ui_fm4 build/ui_fm4_slot
    $CC -w -Ibuild/gen -Ifirmware/src -o "$OUT/audio_test" tests/audio_test.c -lm
    run "audio: overload protection, bounded fades and DMA diagnostics" "$OUT/audio_test"
    $CC -w -Ibuild/gen -Ifirmware/src -o "$OUT/rate_test" tests/rate_test.c
    run "output rate: milli-Hz against TIMER4, the 40..48 kHz band, the pitch lock (44,117.6 -> 65,509)" "$OUT/rate_test"
    $CC -w -Ibuild/gen -Ifirmware/src -o "$OUT/persistence_test" tests/persistence_test.c -lm
    run "persistence: deferred settings, retry and failed-save rollback" "$OUT/persistence_test"
    $CC -w -Ibuild/gen -Ifirmware/src -o "$OUT/backup_test" tests/backup_test.c -lm
    run "full backup: CRC before writes, stale runtime, USB reset / timeout, malformed objects, older projects" "$OUT/backup_test"
    $CC -w -Ibuild/gen -Ifirmware/src -o "$OUT/editor_test" tests/editor_test.c -lm
    run "editor: real C protocol, malformed transfers, queue recovery, MENU settings (writes build/host/menu.json)" \
        env MENU_JSON="$OUT/menu.json" "$OUT/editor_test"
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/mod_test" tests/mod_test.c -lm
    mkdir -p build/mod_demo
    run "modulation matrix: off = bit-identical, the math, MIDI CC1 / CC11 / aftertouch, cost, demos" "$OUT/mod_test" build/mod_demo
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/slicer_test" tests/slicer_test.c -lm
    mkdir -p build/slicer_demo
    run "SLICER: no clicks, timing, sync with the sequencer, STUT, cost, demos" "$OUT/slicer_test" build/slicer_demo
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/swing_test" tests/swing_test.c -lm
    run "SWING: track + global at most 100, sequencer and SLICER step lengths, the SWG display" "$OUT/swing_test"
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/perform_test" tests/perform_test.c -lm
    mkdir -p build/perform_demo build/fx_demo
    run "FX layer effects: on the 1/16, stereo, too-long REPEAT, SLICER, silent keys, idle bit-identical, clicks, OCT UP / DN, cost, demos" "$OUT/perform_test" build/perform_demo build/fx_demo
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/reverb_test" tests/reverb_test.c -lm
    run "REVERB TYPE: ROOM bit-identical, SPRING decay / chirp / stability / level, model change, cost, demos" "$OUT/reverb_test" build/fx_demo
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/wheel_test" tests/wheel_test.c -lm
    run "WHEEL rotary: OFF mono, SLOW / FAST stereo and their rate, the fold-down's level, no clipping, demos" \
        "$OUT/wheel_test" build/fx_demo
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/regress" tests/regress.c -lm
    run "regression: golden renders, health, voices, CPU budget" "$OUT/regress" tests/golden.txt tests/cpu_baseline.txt
    $CC -w -Ibuild/gen -Ifirmware/src -o "$OUT/descdump" tests/descdump.c -lm
    echo "== parameter and engine tables as JSON (for the editor mock test)"
    "$OUT/descdump" > "$OUT/desc.json" || fail=1
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/phys_test" tests/phys_test.c -lm
    mkdir -p build/phys_demo
    run "PHYS: stability C-1..G9 over the parameter corners, worst-case cost against PHASE WIRE, demos" "$OUT/phys_test" build/phys_demo
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/phys_signed_test" tests/phys_signed_test.c -lm
    run "PHYS: negative output and audio scaling hash" "$OUT/phys_signed_test"
    D=${DAISYSP:-vendor/DaisySP}/Source
    if [ -d "$D/PhysicalModeling" ] && command -v c++ >/dev/null 2>&1; then
        $CC -O2 -w -Ibuild/gen -Ifirmware/src -Itests -c -o "$OUT/phys_fixed.o" tests/phys_fixed.c
        c++ -O2 -std=c++14 -w -I"$D" -I"$D/Utility" -o "$OUT/phys_ref" tests/phys_ref.cpp \
            "$D/PhysicalModeling/modalvoice.cpp" "$D/PhysicalModeling/resonator.cpp" "$D/PhysicalModeling/stringvoice.cpp" \
            "$D/PhysicalModeling/KarplusString.cpp" "$D/Filters/svf.cpp" "$D/Utility/dcblock.cpp" \
            "$D/Dynamics/crossfade.cpp" "$OUT/phys_fixed.o"
        run "PHYS: the fixed-point models against DaisySP's float originals (mode frequencies, decays, Svf)" "$OUT/phys_ref"
    else
        echo "== skip PHYS reference test (no DaisySP: set DAISYSP to a checkout)"
    fi
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/noise_test" tests/noise_test.c -lm
    mkdir -p build/noise_demo
    run "NOISE: colour slopes, key-tracked filter and clock, META period, DC, clipping, retrigger, cost, demos" "$OUT/noise_test" build/noise_demo
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/fm6_test" tests/fm6_test.c -lm
    mkdir -p build/fm6_demo
    run "FM6: algorithms, envelopes, retrigger, DC, clipping, macros, patch formats, voices, cost, demos" "$OUT/fm6_test" build/fm6_demo
    $CC -O2 -w -Ibuild/gen -Ifirmware/src -o "$OUT/signed_audio_scaling_test" tests/signed_audio_scaling_test.c -lm
    run "signed audio scaling: DC blocker, lowcut and FM6 velocity/phase" "$OUT/signed_audio_scaling_test"
else
    echo "== skip hostsim (run ./build.sh once)"
fi

run "regression: target cost of the render loops (pi32v2 disassembly)" python3 tests/target_budget.py \
    build/studiokeys.dis tests/target_budget.txt

# SAMPLE: the loop seams, decoded from the ADPCM the firmware plays (a wrap that steps further than
# the waveform's own slope is a click once per pass: the "ticking" of the baked takes)
if [ -f build/gen/skm_samples.h ]; then
    run "SAMPLE: loop seams in the generated ADPCM (wrap and first pass)" \
        python3 tests/loop_seam_test.py build/gen/skm_samples.h
fi

run "installer CLI (fm1_install.py) against a simulated FM-1" python3 tests/install_test.py

# The flash image must differ from the image that boots only inside the app slot: its head (SPL +
# isd_config) and the app_area table are copied verbatim, and the table's per-descriptor CRCs are not
# payload hashes, so re-deriving one is a boot regression (the loader answers -6 and the unit lands in
# the mask-ROM u-boot). Guarded here because nothing on the host otherwise exercises the packer.
if [ -f build/studiokeys.bin ] && [ -f build/studiokeys.fwsc ]; then
    run "flash image: head and app_area table verbatim, only the app slot differs" \
        python3 tools/fm1pkg_check.py build/studiokeys.bin build/studiokeys.fwsc
fi

# P8b drift guard: the companion's page inspector is generated from the firmware's own PAGES[].
run "companion page inspector matches params.c (P8b)" python3 tools/gen_page_inspector.py --check

# P14/P19 drift guard: the companion's SETTINGS card addresses MENU rows by index. When the
# firmware grew METRO / COUNT-IN / FLAPPY / TETRIS the enum fell behind and those cards became
# dead buttons (no crash, so nothing else noticed).
run "companion SETTINGS rows match the firmware MENU (P14/P19)" python3 tests/menu_sync_test.py
run "Ableton Live script: MIDI constants vs the firmware map, mapping table vs its elements" python3 tests/ableton_script_test.py
run "Ableton Live script headless: surfaces built, toggles, state/name SysEx" python3 tests/ableton_surface_test.py
if c++ --version >/dev/null 2>&1; then
    c++ -O1 -std=c++17 -w -Iplugin/StudioKEYS -Ihost -o "$OUT/surface_card_test" tests/surface_card_test.cpp
    run "SurfaceCard: SKS frames, refusal, face/keys/bank, PulseHold, MIDI cable router" "$OUT/surface_card_test"
    c++ -O1 -std=c++17 -w -Iplugin/StudioKEYS -o "$OUT/wavetable_reader_test" tests/wavetable_reader_test.cpp
    run "WAVETABLE reader: Serum-style WAV frames, the 64 cap, clm size" "$OUT/wavetable_reader_test"
    $CC -O1 -ffp-contract=off -w -DVOICE_POOL=128 -Ibuild/gen -Ifirmware/src -Ihost -c host/sk_host.c -o "$OUT/sk_host_wt.o"
    c++ -O1 -std=c++17 -w -Iplugin/StudioKEYS -Ihost -o "$OUT/wt_fswt_bridge_test" tests/wt_fswt_bridge_test.cpp "$OUT/sk_host_wt.o" -lm
    run "WT FSWT bridge: skwt::Load -> FSWT v2 -> sk_host_load_wt_fswt -> eng_wt" "$OUT/wt_fswt_bridge_test"
fi

# P11: the companion's .skp program file (export -> import) round-trips every engine.
if command -v c++ >/dev/null 2>&1; then
    c++ -O2 -std=c++17 -w -Iplugin/StudioKEYS -o "$OUT/program_file_test" tests/program_file_test.cpp
    run "P11: .skp program file round-trip (values, names, damaged input)" "$OUT/program_file_test"
    c++ -O2 -std=c++17 -w -o "$OUT/resampler_test" tests/resampler_test.cpp -lm
    run "bridge resampler: flat to 18 kHz, images and aliases, pitch, block-size independence, bypass, cost" "$OUT/resampler_test"
else
    echo "== skip .skp program file test (no c++ compiler)"
fi

# P15: drag & drop a WAV onto USR1..USR3 -> the slot flash record the firmware scans (host sample slots)
$CC -O2 -ffp-contract=off -w -Ibuild/gen -Ifirmware/src -Ihost -DVOICE_POOL=128 -c -o "$OUT/sk_host_slots.o" host/sk_host.c
if command -v c++ >/dev/null 2>&1; then
    c++ -O2 -std=c++17 -w -Ihost -Ibuild/gen -Ifirmware/src -Iplugin/StudioKEYS \
        -o "$OUT/sample_slot_test" tests/sample_slot_test.cpp "$OUT/sk_host_slots.o" -lm -lpthread
    run "P15: WAV drag & drop -> USR1..3 slots (formats, ADPCM, CRC, limits, SAMPLE playback)" "$OUT/sample_slot_test"
    c++ -O2 -std=c++17 -w -Ihost -Ibuild/gen -Ifirmware/src -Iplugin/StudioKEYS \
        -o "$OUT/motion_host_test" tests/motion_host_test.cpp "$OUT/sk_host_slots.o" -lm -lpthread
    run "P16: companion automation API is inert (empty pool, refused writes, no label/range)" "$OUT/motion_host_test"
    c++ -O2 -std=c++17 -w -Ihost -Ibuild/gen -Ifirmware/src -Iplugin/StudioKEYS \
        -o "$OUT/undo_test" tests/undo_test.cpp "$OUT/sk_host_slots.o" -lm -lpthread
    run "P18: companion undo/redo (loads, sweeps, mix kept, FM6, no motion to carry, one patch, bounded)" "$OUT/undo_test"
    # P8b: the companion's repaint signature. The desk used to follow a hand-written list of
    # parameter ids; anything else the keyboard changed stayed stale until an unrelated redraw.
    # The signature covers every track param, global, FM6 byte, page, menu row and the split, and
    # it must move for an encoder detent applied by ui_input() inside the render — the path the
    # virtual panel's knobs use.
    c++ -O2 -std=c++17 -w -Ihost -Ibuild/gen -Ifirmware/src -Iplugin/StudioKEYS \
        -o "$OUT/host_state_test" tests/host_state_test.cpp "$OUT/sk_host_slots.o" -lm -lpthread
    run "P8b: companion repaint signature (every firmware edit moves it, silence does not)" "$OUT/host_state_test"
    # H3: a DAW project the host hands back reaches the running firmware, both orderings (its own
    # throwaway HOME; the test re-execs itself to build the pre-init blob).
    c++ -O2 -std=c++17 -w -Ihost -Ibuild/gen -Ifirmware/src \
        -o "$OUT/host_state_restore_test" tests/host_state_restore_test.cpp "$OUT/sk_host_slots.o" -lm -lpthread
    H3DIR="$(mktemp -d)"
    run "H3: DAW state restore reaches the running firmware (pre-init + post-init, concurrent render)" \
        "$OUT/host_state_restore_test" run "$H3DIR"
    rm -rf "$H3DIR"
    c++ -O2 -std=c++17 -w -Ihost -Ibuild/gen -Ifirmware/src -Iplugin/StudioKEYS \
        -o "$OUT/game_host_test" tests/game_host_test.cpp "$OUT/sk_host_slots.o" -lm -lpthread
    run "P19/P20: companion game API (open/close, mute gate, FLAPPY physics, TETRIS inputs)" "$OUT/game_host_test"
else
    echo "== skip P15/P16/P18/P8b host tests (no c++ compiler)"
fi

# P21: the text the companion prints for a page slot. SkPanelControls.h now asks the firmware
# (sk_host_format_param / _gparam) instead of indexing an enum's names by raw value: the LOFI
# desc hooks hand out 16-name / 32-name lists over 0..127, and names[32] took Live 12 down in
# strlen (2026-10-19). Build it with ASan once too: the overrun is a global-buffer-overflow.
$CC -O2 -ffp-contract=off -w -Ibuild/gen -Ifirmware/src -Ihost -o "$OUT/format_test" tests/format_test.c "$OUT/sk_host_slots.o" -lm -lpthread
run "P21: page/knob text for every engine, preset and value (LOFI WAV# / DCY, names lists)" "$OUT/format_test"
if $CC -O1 -w -fsanitize=address -Ibuild/gen -Ifirmware/src -Ihost -o "$OUT/format_test_asan" tests/format_test.c host/sk_host.c -lm -lpthread 2>/dev/null; then
    run "P21: the same sweep under AddressSanitizer (no names[] overrun)" "$OUT/format_test_asan"
else
    echo "== skip P21 ASan pass (no -fsanitize=address)"
fi

# heavy-song sample match: the native build (host/native_check.c) writes the reference .f32
cc -O2 -ffp-contract=off -w -Ibuild/gen -Ifirmware/src -o "$OUT/native_check" host/native_check.c -lm
run "host: heavy song native render (host/native_check.c)" "$OUT/native_check" "$OUT/native_check.f32"

# companion == device: the same gestures, rendered with the device's arena (48) and the host's (128)
cc -O2 -ffp-contract=off -w -Ibuild/gen -Ifirmware/src -Ihost -o "$OUT/parity_dev" tests/host_parity_test.c -lm
cc -O2 -ffp-contract=off -w -Ibuild/gen -Ifirmware/src -Ihost -DVOICE_POOL=128 -o "$OUT/parity_host" tests/host_parity_test.c -lm
"$OUT/parity_dev" > "$OUT/parity_dev.txt" 2>&1
"$OUT/parity_host" > "$OUT/parity_host.txt" 2>&1
if cmp -s "$OUT/parity_dev.txt" "$OUT/parity_host.txt"; then
    echo "companion: UNISON / MONO / LEGATO / POLY render the same as the device (arena 48 vs 128) ok"
else
    echo "companion: renders differ from the device (arena 48 vs 128) FAIL"
    diff "$OUT/parity_dev.txt" "$OUT/parity_host.txt" | sed 's/^/    /'
    fail=$((fail + 1))
fi

# P5g: the Leslie pad's blink. One script (ROTR SLOW -> FAST -> STOP, the same block count) hashed
# from the device's own sources and from host/sk_host.c, the TU the VST3 links: the 16 pads' RGB
# after every audio block must be the same numbers. The blink follows the rotor, so this covers the
# phase, the eased speed, the ramp across a flip and the coast, not just the pad's colour.
cc -O2 -ffp-contract=off -w -Ibuild/gen -Ifirmware/src -Itests -o "$OUT/padled_dev" tests/padled_parity_test.c -lm
$CC -O2 -ffp-contract=off -w -Ibuild/gen -Ifirmware/src -Ihost -DSK_PADLED_HOST -o "$OUT/padled_host" \
    tests/padled_parity_test.c "$OUT/sk_host_slots.o" -lm -lpthread
"$OUT/padled_dev" > "$OUT/padled_dev.txt" 2>&1
"$OUT/padled_host" > "$OUT/padled_host.txt" 2>&1
if cmp -s "$OUT/padled_dev.txt" "$OUT/padled_host.txt"; then
    echo "P5g: the Leslie pad's blink is the same block for block in the CFW and the companion ok"
    sed 's/^/    /' "$OUT/padled_dev.txt"
else
    echo "P5g: the Leslie pad's blink differs between the CFW and the companion FAIL"
    diff "$OUT/padled_dev.txt" "$OUT/padled_host.txt" | sed 's/^/    /'
    fail=$((fail + 1))
fi

# VA: the vendored InfeKt engine (vendor/infekt, upstream commit in UPSTREAM.txt). Its own TUs, not the
# unity build; the float flags pin evaluation so the determinism and packed-table checks measure the
# engine, not the optimizer. The engine is not in the firmware yet (SKM_INFECT 0): these are the gates
# that must stay green for the day it is.
# va_cc keeps the file list as quoted arguments: a space-joined source list reaches cc as one path
# in a shell that does not split unquoted expansions (zsh, a developer's ad-hoc run). The first draft
# of this stage did exactly that and "failed" on a file with nine names in it.
va_cc() {   # va_cc OUT DIR [test/extra args...]: the nine TUs from DIR, pinned float evaluation
    va_out=$1; va_dir=$2; shift 2
    cc -O2 -fno-fast-math -ffp-contract=off -DSY_I24_ONLY -DSY_NO_SOFTCLIP -I"$va_dir" -Ivendor/infekt \
       "$@" -o "$va_out" "$va_dir"/synth.c "$va_dir"/sy_voice.c "$va_dir"/sy_tables.c \
       "$va_dir"/sy_waves.c "$va_dir"/sy_dist_tab.c "$va_dir"/sy_arp_tab.c "$va_dir"/sy_hyb_lfow.c \
       "$va_dir"/sy_fx.c "$va_dir"/sy_cln_rv.c -lm
}
VA=vendor/infekt/engine

va_cc "$OUT/va_engine" "$VA" -w tests/va_engine_test.c
run "VA: the engine renders INIT (silence, NaN, DC, clip, determinism)" "$OUT/va_engine"

va_cc "$OUT/va_map" "$VA" -w tests/va_patch_map_test.c
run "VA: the patch bytes against the TI single-dump layout (ImportBay.h)" "$OUT/va_map"

# the size probe's guards fail closed: a -D that never lands must stop the build, not print a number.
# Both directions: a matching EXPECT must build (a broken probe would otherwise "pass" the refusal
# test by failing for the wrong reason).
if cc -O2 -I"$VA" -Ivendor/infekt -DSY_MAX_VOICES=6 -DEXPECT_VOICES=6 -o "$OUT/va_probe_ok" tests/va_size_probe.c 2>/dev/null; then
    echo "== VA: the size probe builds with a matching EXPECT ok"
else
    echo "== VA: the size probe does not build at all FAIL"
    fail=$((fail + 1))
fi
if cc -O2 -I"$VA" -Ivendor/infekt -DSY_MAX_VOICES=6 -DEXPECT_VOICES=7 \
      -o "$OUT/va_probe_bad" tests/va_size_probe.c 2>/dev/null; then
    echo "== VA: the size probe accepted EXPECT_VOICES=7 at SY_MAX_VOICES=6 FAIL"
    fail=$((fail + 1))
else
    echo "== VA: the size probe refuses a -D that did not land ok"
fi

# packed tables: build/va_engine (tools/make_va_engine.py) against the float originals, with the LFO
# waves routed to the filter (shape 6 and 67, B 207 = dest CUT1). Bar 1e-5; worst measured 1.97e-6.
python3 tools/make_va_engine.py >/dev/null || { echo "== VA: tools/make_va_engine.py FAIL"; fail=$((fail + 1)); }
va_cc "$OUT/va_dump_float" "$VA" -w tests/va_render_dump.c
va_cc "$OUT/va_dump_packed" build/va_engine -w tests/va_render_dump.c
ok=1
for shp in 6 67; do
    "$OUT/va_dump_float"  320 67=100 68=$shp 207=24 208=127 > "$OUT/va_a.f32"
    "$OUT/va_dump_packed" 320 67=100 68=$shp 207=24 208=127 > "$OUT/va_b.f32"
    python3 - "$OUT/va_a.f32" "$OUT/va_b.f32" "$shp" <<'EOF' || ok=0
import struct, sys
a, b = open(sys.argv[1], 'rb').read(), open(sys.argv[2], 'rb').read()
n = min(len(a), len(b)) // 4
x = struct.unpack('<%df' % n, a[:n * 4])
y = struct.unpack('<%df' % n, b[:n * 4])
d = max(abs(p - q) for p, q in zip(x, y))
print("   LFO wave shape %s: max |diff| %.3g" % (sys.argv[3], d))
sys.exit(0 if n > 0 and d <= 1e-5 else 1)
EOF
done
if [ $ok -eq 1 ]; then echo "== VA: the packed LFO tables match the float originals ok"
else echo "== VA: packed LFO tables drift FAIL"; fail=$((fail + 1)); fi

# the host VA wrapper (host/sk_va.c): the desk's engine. It must add nothing to the engine -
# its render is bit-identical to a direct sy_synth render (tests/sk_va_test.c).
cc -O2 -fno-fast-math -ffp-contract=off -DSY_I24_ONLY -DSY_NO_SOFTCLIP -Ihost -I"$VA" -Ivendor/infekt -w \
   -o "$OUT/sk_va_test" tests/sk_va_test.c host/sk_va.c "$VA"/synth.c "$VA"/sy_voice.c "$VA"/sy_tables.c \
   "$VA"/sy_waves.c "$VA"/sy_dist_tab.c "$VA"/sy_arp_tab.c "$VA"/sy_hyb_lfow.c "$VA"/sy_fx.c "$VA"/sy_cln_rv.c -lm
run "VA: the host wrapper is bit-identical to the engine (parts, patch, live byte)" "$OUT/sk_va_test"

run "VA: 23 ANALOG presets convert cleanly to InfeKt patches" python3 tools/gen_va_presets.py --check

# INFECT inside the firmware stack: the part voice (trk_note_on / track_render) against a direct
# engine render. Two processes, one per side: the engine keeps process-global state, so two
# instances in one process are not bit-comparable (this test proved exactly that).
cc -O2 -w -ffp-contract=off -DSKM_INFECT=1 -DSY_UNI_CAP -Ibuild/gen -Ifirmware/src -I"$VA" -o "$OUT/va_fw_test" \
   tests/va_fw_test.c "$VA"/synth.c "$VA"/sy_voice.c "$VA"/sy_tables.c "$VA"/sy_waves.c \
   "$VA"/sy_dist_tab.c "$VA"/sy_arp_tab.c "$VA"/sy_hyb_lfow.c "$VA"/sy_fx.c "$VA"/sy_cln_rv.c -lm
"$OUT/va_fw_test" fw > "$OUT/va_fw.txt" 2> "$OUT/va_fw.err"
"$OUT/va_fw_test" ref > "$OUT/va_ref.txt"
if cmp -s "$OUT/va_fw.txt" "$OUT/va_ref.txt"; then
    echo "== VA: the firmware part voice is bit-identical to the engine ok"
    sed 's/^/    /' "$OUT/va_fw.err"
else
    echo "== VA: the firmware part voice differs from the engine FAIL"
    diff "$OUT/va_fw.txt" "$OUT/va_ref.txt" | head -6 | sed 's/^/    /'
    fail=$((fail + 1))
fi

# the Virus desk's page logic (VirusDeskLogic.h) on the generated TI model: ranges, page runs,
# the Easy Edit, the sparse byte lookup and the page gathering.
# the Virus TI import itself (ImportBay.h LoadVirusTi), not the Python mirror: a synthetic
# single dump parses, keeps its SysEx, and the page round trip holds.
c++ -O1 -std=c++17 -w -Iplugin/StudioKEYS -Ihost -o "$OUT/ti_import_test" tests/ti_import_test.cpp
run "VA import: a Virus TI single dump loads, keeps its SysEx, round-trips" "$OUT/ti_import_test"
c++ -O1 -std=c++17 -w -Iplugin/StudioKEYS -Ivendor/infekt/engine -Ivendor/infekt -o "$OUT/virus_desk_test" tests/virus_desk_test.cpp
run "VA desk: the TI model's ranges and pages, the Easy Edit, PageBytes" "$OUT/virus_desk_test"

# editor_va.c: the ANALOG (InfeKt) patch over the editor link, both builds - the 512-byte 7-bit
# packing round-trips (and the high byte survives) with the engine in, and rc 3 without it.
# the engine's two-part path (SY_M_*): a note reaches both parts in LAYER, only A in SINGLE.
va_cc "$OUT/va_multi" "$VA" -DHYB_MULTI -w tests/va_multi_test.c
run "VA: the two-part setup (SINGLE is A alone, LAYER reaches both)" "$OUT/va_multi"

cc -O1 -w -DSKM_INFECT=1 -Ifirmware/src -o "$OUT/editor_va_1" tests/editor_va_test.c
run "VA editor: the patch round-trips over the link (GET / PUT, 7-bit)" "$OUT/editor_va_1"
cc -O1 -w -DSKM_INFECT=0 -Ifirmware/src -o "$OUT/editor_va_0" tests/editor_va_test.c
run "VA editor: no engine in the build answers rc 3" "$OUT/editor_va_0"
cc -O1 -w -Ifirmware/src -o "$OUT/editor_wt" tests/editor_wt_test.c
run "WT editor: 64-byte patch round-trips over the link (GET / PUT, 7-bit)" "$OUT/editor_wt"
# the desk's path into the engine (host/sk_host.c with SKM_INFECT=1, as the VST builds it): the whole
# 256-byte patch loads and reads back through sk_host_infekt_load_patch / _read_patch.
cc -O1 -w -ffp-contract=off -DSKM_INFECT=1 -DSY_UNI_CAP -DVOICE_POOL=128 -Ibuild/gen -Ifirmware/src -Ihost -I"$VA" -Ivendor/infekt \
   -o "$OUT/host_infekt_test" tests/host_infekt_test.c host/sk_host.c "$VA"/synth.c "$VA"/sy_voice.c "$VA"/sy_tables.c \
   "$VA"/sy_waves.c "$VA"/sy_dist_tab.c "$VA"/sy_arp_tab.c "$VA"/sy_hyb_lfow.c "$VA"/sy_fx.c "$VA"/sy_cln_rv.c -lm -lpthread
run "VA desk: the whole patch loads and reads back through the host (SKM_INFECT=1)" "$OUT/host_infekt_test"


cc -O1 -w -Ibuild/gen -Ifirmware/src -Itests -o "$OUT/patch_kill_test" tests/patch_kill_test.c -lm
run "patch switch: instant kill (same-engine and cross-engine exact silence)" "$OUT/patch_kill_test"

cc -O1 -w -Ibuild/gen -Ifirmware/src -Itests -o "$OUT/fader_takeover_test" tests/fader_takeover_test.c -lm
run "4-fader system: PICKUP/RAMP/JUMP takeover, routing, F3 space, F4 global master, SVF bypass/LP" "$OUT/fader_takeover_test"

# positive control: the routed LFO must be audible, or the comparison above proves nothing
"$OUT/va_dump_float" 320 67=100 68=6 207=24 208=127 > "$OUT/va_wave.f32"
"$OUT/va_dump_float" 320 67=100 68=0 207=24 208=127 > "$OUT/va_sine.f32"
if cmp -s "$OUT/va_wave.f32" "$OUT/va_sine.f32"; then
    echo "== VA: the routed LFO is silent, the table gate is void FAIL"
    fail=$((fail + 1))
else
    echo "== VA: the routed wavetable LFO is audible against the sine ok"
fi

[ $fail -eq 0 ] && echo "ALL HOST TESTS PASSED" || { echo "HOST TESTS FAILED"; exit 1; }
