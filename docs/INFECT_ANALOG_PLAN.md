# ANALOG → InfeKt engine, with an Osirus-style VST editor

## Context

Our ANALOG engine (`firmware/src/eng_analog.c`, 476 lines) is a hand-built VA: 2 band-limited
oscillators, a 7-saw supersaw, sync/ring, one SVF, 8 edit params. It was always meant to stand in
for an Access Virus B/C, and the VST already treats it that way (`plugin/StudioKEYS/VirusDesk.h`
is the Osirus-style 5-tab desk, layout reference only, and `ImportBay.h` maps Virus B/C / TI single
dumps onto its 256-byte patch and 8-knob window).

Two upstream projects now let us do this properly instead of approximating it:

- **InfeKt-FM1** (`github.com/j0kerpack/InfeKt-FM1`, GPL-3.0-only) ships a *clean-room* VA engine
  under `firmware/cleaner/engine/` — measured against a Virus-class reference, no ROM, no borrowed
  code (`PROVENANCE.md`). Its API is exactly what we need: portable C99, single-precision float, no
  allocations, no libm, block-based (`SY_BLOCK 128` — the same block size our audio ISR already
  renders), and it consumes a **256-byte Virus-compatible patch**:
  `sy_init / sy_load_patch / sy_set_param_queued / sy_midi / sy_render / sy_shed`.
- **gearmulator** (`github.com/dsp56300/gearmulator`, GPL-3.0) ships the Osirus Virus B/C parameter model as
  data: `source/axel/osirusJucePlugin/parameterDescriptions_C.json` (133 KB — page/index/name/
  min/max/default/valueLists for every Virus B/C parameter). That is the interface spec, not the ROM.

Target outcome: ANALOG *is* the InfeKt engine (256-byte patch as the source of truth, existing
ANALOG sound and its 23 presets ported across), our `fx.c` gains InfeKt's FX algorithms, and the
VST3 gets a full multi-page Virus-TI-style editor over the same patch. Both streams run in parallel
from one vendored engine.

`refs/fm1-to-smk37-main` (genkigenki) is the hardware/flash reference — it documents the SMK-37
board layer, the protected flash ranges and the FM-1↔SMK-37 differences, but contains **nothing**
about InfeKt (verified by grep). We mine it for facts, not for a port workflow: we are not forking
InfeKt's FM-1 app, only vendoring its engine into our own unity build.

## Decisions locked (owner, 2026-12-17)

1. **Replace ANALOG.** The InfeKt engine takes the ANALOG slot; the existing ANALOG sound and its
   23 presets are ported into the new patch format, not dropped.
2. **Both streams in parallel** (device + plugin), from one vendored engine.
3. **Full 5-tab Osirus Virus B/C editor** in the VST, generated from `parameterDescriptions_C.json`.
4. **InfeKt's FX are ported into our `fx.c`** — the engine renders voices; our FX chain owns
   distortion/chorus/phaser/EQ/delay/reverb, driven by the patch's FX bytes.

## Architecture

### A. Vendoring (new `studiokeys-smk/vendor/infekt/`)

Copy only `firmware/cleaner/engine/*` from InfeKt-FM1 (synth.h/synth.c, sy_voice.c, sy_tables.c,
sy_waves.c, sy_dist_tab.c, sy_arp_tab.c, sy_hyb_lfow.c, sy_cln_rv.[ch], sy_math.h, sy_int.h,
sy_cln_*.h/.inc) plus `make_engine.py` (their float→int16 table shrink, needed for flash) adapted
into `tools/`. **Do not** take `firmware/cleaner/fm1/` (their app/UI/sequencer) or the upstream
platform layer (MPL-2.0; we already have our own HAL).

Attribution: keep every SPDX header, add `vendor/infekt/{LICENSE,LICENSE-ADDITIONAL-PERMISSION.md,
CREDITS.txt,PROVENANCE.md}`, and record both upstreams in `LICENSING.md`. Our tree is already
GPL-3.0-only, so both upstreams are compatible. `parameterDescriptions_C.json` is vendored as
*data* under the same GPL with attribution; no JUCE, no RmlUi, no Trancy skin/PNG/PSD assets, no
Access ROM, no Access branding in our UI.

Build gate: `SKM_INFECT` (default 1). With 0, ANALOG falls back to the current engine so every
existing test keeps a known-good reference while the port lands.

### B. Firmware: ANALOG becomes a *part* engine, not a per-voice engine

InfeKt owns its voice pool, so it cannot be driven through `voice.c`'s per-note `render()` the way
`eng_analog.c` is today. Integration uses the hooks `engine_t` already has
(`firmware/src/core.h:265-303`):

- One `sy_synth` instance per ANALOG track, in a new `.pool` arena.
- `note_on()` → `sy_midi(0x90/0x80, key, vel)`; no per-note voice state of ours.
- `.block(t)` (runs once per block per part, before voices, even with no voice sounding) →
  `sy_render()` into a part buffer; a single "part voice" hands that buffer to the mixer, so
  level/pan/sends and `mix_part` keep working unchanged.
- `.ownenv = 1`, `.cost_of` reports the measured per-block cost so the voice pot
  (`voice_budget_observe`, shipped in `0c5903a`) prices it honestly.
- Overload: wire `audio.c`'s shed path to `sy_shed()` / `sy_bud` / `sy_start_budget` instead of
  our per-voice steal — the engine's own governor is built for exactly this.

`SY_CORES = 1` (our port has no second core; that decision stands). `SY_MAX_VOICES` small on device,
16+ in the plugin.

Engine `.edit[8]` stays as the device's 8-knob view onto selected patch bytes (WAVE/DTN/MIX/NOIS/
CUT/RES/DRV/KTR map to patch indices the way `ImportBay.h` already maps them), so the LCD pages,
knob rows and `gen_desk_params.py --check` keep working. The 256-byte patch is the truth; the
8 params are a window on it.

### C. Firmware: FX port into `fx.c`

Move the algorithms, not the plumbing: InfeKt's distortion curves (`sy_dist_tab.c`), chorus,
phaser, EQ biquads, tempo-synced delay and its reverb (`sy_cln_rv.c`) become modes/curves inside
our existing chain (`fx.c:313 fx_buses`, `:203 rev_room`, `:246 rev_spring`, `:54 track_dist`).
Our sends/routing/master path is untouched; the patch's FX bytes (A105-119 + page-B FX) feed the
same parameters `sy_fx.c` reads, so a Virus dump's FX still sound right.

This is also where the RAM comes from (see D): their delay wants 32768 frames int16 (64 KB) where
our `dly_buf` is 131 KB, so the port *shrinks* our delay line and hands the difference to the engine.

### D. Memory budget — the hard gate

Measured today (`tools/size_report.py`):

| region | used | free |
|---|---|---|
| RAM .data+.bss | 96,392 / 98,304 | **1,912 B** |
| POOL | 335,228 / 344,064 | **8,836 B** |
| RAMTEXT | 21,500 / 24,576 | 3,076 B |
| XIP app slot | image vs `0x97B08` | build.py:287 enforces |

A full `sy_synth` (voices ~1 KB each, wavetables 3×7×257 floats ≈ 21.6 KB, curve tables 12 KB,
work buffers ~5.6 KB, chorus 16 KB, delay 64 KB, reverb ring 64-128 KB) is **100-250 KB** — it does
not fit as-is. The plan therefore requires a *measurement spike before any device code*:

1. Build the engine host-side at the device config (`SY_MAX_VOICES` 6/8/12, FX excluded,
   `SY_WAVE_LEVELS` 7→4, user waves off, `SY_DELAY_FRAMES` per the ported FX) and print
   `sizeof(sy_synth)` + the table/flash footprint from a pi32v2 object if the toolchain is
   available, else a host-clang syntax-check TU with an honest "not a cross-compiled image" note
   (AGENTS.md rule).
2. Reclaim, in order: (a) `dly_buf` shrink from the FX port (~67 KB candidate), (b) drop the old
   ANALOG tables (`SUP_*`, ~2 KB), (c) reverb ring at the int16/"HALF" config, (d) trim
   `SY_WAVE_LEVELS`/`SY_MAX_VOICES`. Only if still short: an explicit overlay union with
   `phys_slot` (51 KB) or `cv_px` (59 KB), which costs a documented either/or between engines.
3. Land the arena behind `_Static_assert`s, the way `upreset.c:80` and `fx.c:48` already do, so a
   future trim cannot silently overflow. `build.py`'s pool-headroom rule (≥8 KiB) stays.

**Gate:** if the trimmed engine still cannot fit alongside our FX, the device build ships
`SKM_INFECT=0` (old ANALOG) and the engine lives in the plugin only — reported plainly, not
papered over.

### E. Patch storage and preset porting

- 256-byte patches do **not** fit `up_rec_t` (192 B, `upreset.c:66`). Reuse the FM6 precedent
  (`up_fm6.c`): a separate flash object family `OBJ_UPVA_*`, A/B pairs, entry = tag (hash of the
  record) + 256 B patch, ~15 entries per 4 KB payload → 6 objects for 90 slots. Sectors come from
  the store window `0x9D000-0xBAFFF` only; never `0x00000-0x03FFF`, `0xC0000-0xC1FFF`,
  `0xF4000-0xFDFFF`, `0xFF000-0xFFFFF`. Extend `storage.c`'s `OBJ_COUNT` assert and the flash-map
  test. Record write first, patch object second (same power-cut rule as `upf_boot`).
- Factory presets: `tools/gen_va_presets.py` converts the 23 `ANALOG_PRESETS`
  (`eng_analog.c:394`) into 256-byte patches using the documented map (SAW/SQR/TRI/SIN/PWM →
  osc1 shape+duty; SUP → unison 7 + detune/spread; SYNC → osc2 sync; RING → ring mod; HYPE →
  osc3/wavetable; CUT/RES/DRV/KTR → filter bytes; ADSR → env bytes).
- **Fidelity is a test, not a claim**: golden-render A/B (`tests/golden.txt`, `tests/regress.c`)
  comparing old vs ported preset renders, with a stated tolerance per preset and an explicit list
  of what could not be reproduced (e.g. our exact supersaw spread curve). Anything not reproducible
  gets reported, not hidden.

### F. Plugin: Osirus-style 5-tab Virus B/C editor

- `tools/gen_ti_params.py` reads the vendored `parameterDescriptions_C.json` → a generated header
  (tabs/sub-sections/index/name/min/max/default/valueLists/format), the same pattern as `tools/gen_desk_params.py`.
- New `plugin/StudioKEYS/VirusDesk.h` (iPlug2, our SkMint/`SkPanelControls.h` idiom, not RmlUi):
  pages OSC1/OSC2/OSC3 + SUB/NOISE/RING, MIXER, FILTER, ENV, LFO, MATRIX, FX, ARP, EQ, PATCH.
  `AnalogDesk.h`'s Easy Edit survives as the one-page view (it is already the "layout reference"
  desk) and both drive the same 256-byte patch.
  (As built: `AnalogDesk.h` was retired in Stage 4d; the Easy Edit is page 0 of `VirusDesk.h`,
  whose page logic and model are host-tested in `VirusDeskLogic.h` / `tests/virus_desk_test.cpp`.)
- Patch transport: the plugin already compiles the firmware natively (`host/sk_host.c`,
  `studiokeys_host.c`), so in-host it calls the engine directly; over USB to real hardware the
  patch moves as a 256-byte blob on the existing editor SysEx path (`editor.c`,
  `editor_backup.c`, `sk_link_lock.c` cable 3), with `ImportBay.h`'s Virus TI single-dump parser
  (`:374`, `F0 00 20 33 …`) as the interchange and export.
- `DeskParams.h`'s `kParams_ANALOG` stays the 8-knob device view; the new desk adds the full param
  set. `host/check_phase1.sh`'s desk-label gate and `check_virus_bay.py` must keep passing.

## Stages

**Stage 0 — vendor + host bring-up (no device risk).**
`vendor/infekt/` + licences; `SKM_INFECT` flag; host build of the engine; a CLI/lab renderer
(their `host/lab_engine.c` as the model) under `tests/`; verify the 256-byte patch index map against
`ImportBay.h`'s Virus TI dump byte-for-byte (a test, not an assumption); run `make_engine.py`'s
table shrink and check it round-trips. Gate: engine renders a known patch on host; `bash
tests/run_tests.sh` still green with `SKM_INFECT=0`.

**Stage 1 (plugin stream) — the instrument in the DAW.**
Generated TI param table; `VirusDesk.h` multi-page editor; engine wired into the host build at
`SY_MAX_VOICES 16`; import/export Virus TI dumps; patch sync over the editor link. Gate: VST3
builds, signs, installs; a Virus TI dump loads and audibly matches; `check_phase1.sh` green.

**Stage 2 (device stream) — memory + CPU.**
The D-section spike, then the part-engine integration (B), the `fx.c` FX port (C), `OBJ_UPVA_*`
storage (E), `tools/gen_va_presets.py` + golden A/B. Gate: `build.sh` inside the app slot, all
`_Static_assert`s pass, `tests/run_tests.sh` + `host/check_phase1.sh` green, CPU regression within
budget, and an honest statement of what was and was not verified without hardware.

**Stage 3 — device UI + sync.**
LCD pages for the patch (8-knob window preserved), menu entries, editor SysEx round-trip
device↔plugin, favourites/perform paths. Gate: the existing UI lint + page-inspector gates, plus a
device loop with the owner (flash only on their explicit go-ahead, per the standing rule).

## Files

- new: `vendor/infekt/**`, `tools/gen_ti_params.py`, `tools/gen_va_presets.py`,
  `plugin/StudioKEYS/VirusDesk.h`, `tests/va_*` (engine render + patch-map + preset A/B)
- firmware: `engines.c` (ANALOG slot), `core.h` (engine hooks/arena decls), `eng_analog.c`
  (replaced by the engine shim), `fx.c` (FX port), `audio.c` (shed → `sy_shed`), `voice.c`
  (part-voice path), `storage.c`/`upreset.c`/`up_fm6.c`-style `up_va.c`, `params.c`, `app.ld`
  (arena section), `tools/build.py` (size asserts)
- plugin: `VirusDesk.h` (with `VirusDeskLogic.h`), `DeskParams.h`, `ImportBay.h`, `HostEngine.h`, `StudioKEYS.cpp/.h`,
  `host/sk_host.c`, `CMakeLists.txt`
- docs: `LICENSING.md`, `ATTRIBUTION.txt`, `VST_IMPLEMENTATION_PLAN.md` (Phase 8 already promises
  Virus TI import/export — update it to the real engine)

## Verification

- `bash tests/run_tests.sh` and `bash host/check_phase1.sh` after every stage (both already run in
  a throwaway HOME).
- New: engine golden renders, patch-index map test vs `ImportBay.h`, preset A/B fidelity report,
  `sizeof(sy_synth)` + pool/RAM assert output, CPU budget (`tests/target_budget.txt` currently
  carries `analog_render 1932` — it will change and must be re-measured, not hand-edited).
- Plugin: VST3 build/sign/install; load a real Virus TI single dump; compare against the device
  render of the same patch (host parity test already exists: `tests/host_parity_test.c`).
- Device: nothing is claimed as working until the owner flashes `build/studiokeys.fwsc` and
  reports; the flash session follows the rig workflow (listener first, verified backup, owner
  powers on) and needs their explicit go-ahead.

## Open risks (call out, don't absorb)

1. **RAM** is the binding constraint; Stage 2's spike decides the real voice count and whether the
   device ships the engine at all.
2. **Multi-track ANALOG**: one engine instance per track multiplies RAM. Default plan is a shared
   pool with at most 2 ANALOG parts on device (their `HYB_MULTI`/`sy_multi_t` model), unlimited in
   the plugin. If the spike says otherwise, ANALOG becomes single-part on device and that is stated
   in the UI, not discovered by the player.
3. **CPU**: single core, float engine, no `SY_CORES=2`. The measured voice pot plus `sy_shed` is the
   safety net; expect a lower polyphony than the FM-1's dual-core 16.
4. **Preset fidelity**: the old supersaw/HYPE characters may not map exactly onto a Virus-style
   patch. The A/B report lists what changed; we do not silently rename a different sound as the old
   preset.
5. **Flash/XIP**: ~600 KB of engine C source. The app slot is enforced by `build.py:287`; the table
   shrink and `-Os` config are what make it fit, and if it does not, the device keeps
   `SKM_INFECT=0`.
6. **Licensing/trademark**: GPL-3.0 throughout (compatible), attribution + additional-permission
   file carried, no ROM, no Access branding or artwork, parameter *names* treated as facts.

## Progress log

- **Stage 0 complete, committed `34060b3`** ("Firmware/host: vendor the InfeKt VA engine and gate
  it"). Vendored engine (InfeKt `91bb895`, gearmulator `6802b61` in `vendor/infekt/UPSTREAM.txt`),
  `SKM_INFECT` default 0, six VA gates in `tests/run_tests.sh`, rename scan skips vendored
  attribution files only. Host suite exit 0; `check_phase1.sh` exit 0.
- **Gate D measured** (`tests/va_size_probe.c`, host): 576 B a voice; 147,496 B at 6 voices /
  153,256 at 16 (delay 32768, 16-bit ring, 7 wave levels). Levers, each proven by a matrix row whose
  header echoes the flags: delay 32768→8192 frees 16,384 B then floors at the `rv_buf[4096]` union
  member; `SY_WAVE_LEVELS` is a header literal (`synth.h:37`, no `#ifndef`); `ch_buf` is fixed
  (`synth.h:329`). With those patched in a build copy: **109,568 B at 6 voices** (110,720 at 8).
  Against 10.7 KB free (1,912 RAM + 8,836 pool) the gap is ~32 KB after the FX-port `dly_buf` shrink
  (~67 KB) → the overlay decision stays open (ANALOG vs SLICE/PHYS exclusive) or `SKM_INFECT=0`.
- **Patch map gate** (`tests/va_patch_map_test.c`): 11/11. A26 is detune 0 vs 127 (envelope
  contrast 1.351 → 2.546, bar 1.5) after a sweep showed saturation by 48; the earlier 64-vs-127 pair
  read x1.10 and was re-based, not re-labelled.
- **Packed-table gate**: `tools/make_va_engine.py` shrinks a `build/va_engine` copy (vendored tree
  sha256-unchanged); max |diff| 1.97e-6 (shape 6) and 4.02e-7 (shape 67) against a 1e-5 bar, with an
  LFO-routing positive control (sine vs wave 61 = 0.22) so the check cannot pass on an idle path.
- **Stage 1, first artifact**: `tools/gen_ti_params.py` → `plugin/StudioKEYS/VirusParams.gen.h`.
  The vendored JSON is not strict JSON (trailing comma at line 673; a bare `"` written as `'"'` in
  the display tables under `regions`); the generator slices out `parameterdescriptions` alone,
  normalizes only trailing commas, and requires the parsed count (654) to equal the raw `"page"`
  keys. Page A is **found by signature** (17 shape, 26 detune, 40 cutoff, 94 key mode) = 112, B = 113
  (matches `ImportBay.h`'s A5/A17/A26/A33/A37/A40/A42/A46/A49/A59-63/A91/A94). 254 of 256 bytes
  named; A38 (ring volume) and B122 have no OsTIrus entry and stay unnamed rather than invented.
  Header compiles (`cc -std=c++20 -fsyntax-only`), `--check` is byte-stable.
- **Stage 1 pages**: the same JSON's `regions` array (43 regions, hierarchical) gives the desk's pages
  from the source, not from taste: 32 page rows over the 254 named bytes, each a region's
  contiguous byte runs (`Oscillator 1` 17..175 in 2 runs, `Filter 1` 8 runs, `Amp Env` 59..63 one).
  A plugin-surface survey found the constraints the desk must respect: the firmware has only 12
  `P_E*` slots, so ~250 parameters ride a patch-blob path (`sy_load_patch`), not host param ids;
  `kNumCtrlTags` is 200; `gen_desk_params.py` requires exactly 8 labels per `EngineDesk`;
  `AnalogToVirusPages` refills unmapped bytes from `FillVirusInitPages` (a bay edit destroys the
  rest of the page).
- **Osirus Virus B/C desk revamp (2026-12-23)**: migrated `vendor/ti-params/` from
  `parameterDescriptions_TI.json` to Osirus `parameterDescriptions_C.json` (gearmulator `6802b61`,
  data only). `A38` (Ring Mod Volume), `A97..A102` (Unison/Input), and `B1` (Arp Mode) are now
  native entries; `VirusParams.gen.h` exports 25 value lists (480 items), `ValueFormat` metadata,
  5 top-level tabs (`EASY`, `OSC / FILTER`, `LFO / MATRIX`, `EFFECTS`, `ARP / VOICE`), and 24
  sub-section pages covering the 186 active InfeKt bytes with zero duplicates. `VirusDesk.h` replaces
  the flat 32-page `< PREV / NEXT >` browser with the 5-tab strip, proportional sub-section pills,
  2x8 / 1xN SkMint knob & toggle grid, bipolar centre arcs, and `FormatDisplayValue()` labels.
- **Stage 1 pages committed `f0d9f08`** (historical; later migrated to `parameterDescriptions_C.json` above): `tools/gen_ti_params.py`, `plugin/StudioKEYS/VirusParams.gen.h`, and the `--check` hook in
  `host/check_phase1.sh`. Host suite exit 0, phase-1 gate exit 0.
- **Firmware survey (read-only agent)**: the part voice has a ready home - `fx.c:308 part_buf[CTL]`
  consumed by `mix_part` (`fx.c:376-430`); CTL is 32 against the engine's 128-frame block, so
  `block()` renders 128 and the part drains 4 x 32. `voice_t` hooks in `track_render`
  (`voice.c:752-851`). Shed path `audio.c:148-185` is where `sy_shed`/`sy_bud` hook in. The patch
  side object: `up_rec_t` is 192 B (the patch cannot go in it); `up_fm6.c`'s tag + payload pattern
  fits 14 patches per 3,840-B payload; `OBJ_UPRESET6` at `0xD5000` is allocated but never addressed
  (90 slots) - the cheapest new home, and `0xDF000` is the one free sector. Protected:
  0..0x3FFF, 0xC0000-0xC1FFF, 0xF4000-0xFDFFF, >=0xFF000. Tests that assert ANALOG and must change
  with the engine: `tests/golden.txt` (23 preset, 4 mode, 6 sends, 1 slicer hashes),
  `cpu_baseline.txt`, `target_budget.txt` (`analog_render 1932`), `regress.c`, `ui_test.c`.
- **The desk, committed `5dc26c8`** ("VST: the OsTIrus-style multi-page desk for ANALOG"):
  `plugin/StudioKEYS/VirusDesk.h` - the 256-byte patch as the desk's state, one page per upstream
  region plus page 0 (the old Easy Edit bytes in their order), a 4x4 grid of patch knobs per page,
  page changes through `mRebuildPending` only. VST3 builds, signs, installs. Then `onEdit` was
  wired: page 0's bytes push to the firmware params the old Easy Edit drove
  (`sk_host_set_param` from a desk handler is the `SkParamKnob` path), so the familiar page sounds
  exactly as before; the other pages' bytes stay in the patch until the editor link carries them.
  Host suite exit 0, phase-1 exit 0. A plan-doc sentence tripped the rename scan (it named the
  upstream platform layer): reworded, not excluded.

- **Stage 1 pages committed `f0d9f08`** (later extended by `ba22fae`): `tools/gen_ti_params.py` +
  `VirusParams.gen.h` (254 named bytes, 32 pages from the upstream regions, runs table), `--check`
  in `host/check_phase1.sh`.
- **Host wrapper `fec4e28`**: `host/sk_va.[ch]` + `tests/sk_va_test.c` (bit-identical to the engine,
  parts isolated, live byte after the 2-block latency), the `sk_va` CMake library.
- **The desk `5dc26c8` + `4d42cfe`**: `plugin/StudioKEYS/VirusDesk.h` (256-byte patch state, page 0 =
  Easy Edit, then the 32 upstream pages, 4x4 patch knobs, page changes through mRebuildPending);
  page 0 pushes to the firmware params the old desk drove. `1c86e19` (v1.0.1): a TI dump's whole
  page reaches the desk (`BayRow::tiPage`).
- **Firmware hooks `fab13f5` (v1.0.2)**: `engine_t` gains optional `.note_off`, `.shed1`, `.panic`
  (NULL everywhere; called from trk_note_off, trk_all_off, engine switch, voices_reset, shed_voice).
- **INFECT `dc756ce` (v1.0.3)**: `firmware/src/eng_infekt.c` behind SKM_INFECT (default 0):
  one sy_synth per track, one part voice (poly 1) draining 128-frame blocks as 4x32, 8-knob window
  + ADSR -> 12 patch bytes via sy_set_param_queued, notes via sy_midi, hooks wired. Included after
  eng_analog.c to reuse its static tables. SKM_INFECT=1 syntax-checks clean.
- **INIT patch `5475e8a` (v1.0.4)**: the first INFECT render was silent - a zero patch has volume
  A91 and the osc levels at 0; it now starts from vendor/infekt/init_patch.h. hostsim with
  SKM_INFECT=1 renders the ANALOG preset: peak 5232, rms 1215.8 (old engine 17482 / 4988.4) - not
  silence, not identical; the level difference is not explained yet.
- **va_fw gate `7b16af0` (v1.0.5)**: `tests/va_fw_test.c`, two processes (fw / ref) because the
  engine keeps process-global state (sy_work, cached tables) - two instances interleaved in one
  process differed by 1 LSB (94 samples), across processes the firmware part-voice render is
  bit-identical (1024/1024, cmp clean). Release check: the part voice ends after the engine's
  release (659 halves), a second note sounds. Wired into tests/run_tests.sh.
- **VST on INFECT `v1.0.6`**: `sk_host` (the VST's native host target) now compiles with
  `SKM_INFECT=1` (`plugin/StudioKEYS/CMakeLists.txt`, verified in flags.make: `-DSKM_INFECT=1
  -DVOICE_POOL=128`); the `sk_va` library is already in the link. VST3 builds, signs, installs;
  host suite and phase-1 exit 0. So the companion now runs the INFECT engine the desk drives.

- **Upstream audit (between plan rounds)**: the upstream main 1.8.5 (f5b8b5d) against our fork
  (base 1.0.5.2). Upstream has **no SMK-37 board layer** (only a README mention); its post-1.7.0 work is
  mostly UI/feature/restructure (engines and HAL became submodules), so most of it is not safely
  portable. Ported the small bug fixes that apply to our code:
  - LOFI tone filter mulq15 split to fit 32 bits (the engines repo 16e436e, via d2e4a6e)
  - TRIO retrigger keeps the filter state (`keep = 0x03`, #321); two TRIO golden hashes updated
  - FX latch on during a hold ends the momentary effect on key-up (#313, perform.c half)
  - Editor SysEx vs OTA dispatch race (#312): ed_service returns 1 only for a held non-editor frame
  - FM6 effective patch expires outside FM6 (#315): 32-bit pgen/gen, RING_PUBLISH, fm6_eff_drop
  - Clock tempo gate (#345): 24-clock window, 0.5 % gate, EMA 7:1 (adapted: no NUDGE/clk_pos here)
  Already present in our tree before this pass: #265, #282, #304, ebdf867, 1a3bc4a (via 3277326 and later
  cherry-picks). Not applicable: #344 (no 16-step phrase format), UC25HQ80 (#320/#346, FM-1 flash),
  LCD ST7789V init (#334/#338/#339, SMK-37 has its own init), USB audio macOS (#322), AFTERTOUCH
  (feature, no key pressure on the SMK-37), five-colour palettes, UI/step-recording changes,
  ADPCM engine, PHASE engine bump.

- **USB round 1 — MIDI-last interface order (#67/#322), v1.0.9**: `usb.c` `D_AUDIO` is now
  AC(a) AS(a+1) [AS_PLAY(a+2)] MIDI(last); `UAC_AS_IF` = AUD_IF+1, `UAC_AS_PLAY_IF` = AUD_IF+2;
  `BCD_LO` +0x08 for the order change; the no-UAC build keeps AC+MIDI order. Tests updated:
  usb_desc_test order/collection assertions, new golden `tests/usb_desc_v109.h` (1.0's v10 header
  retired), uac_test bcd + collection order checks. Host suite exit 0, phase-1 exit 0.
- **USB round 2 — 48 kHz USB audio input (SKM_UAC_48K), v1.0.10**: `usb.c` ports the upstream main's
  48 kHz path: two-rate type-I format descriptor (44100 + 48000), `uac_rate_set(hz)` (the nearer
  rate; a change re-primes), SET_CUR data stage parsing, GET_CUR/MIN/MAX reporting the rate,
  the polyphase 44.1 → 48 kHz resampler (`uac_tap48` on `uac_fir.h`, 160/147, Q30, history 32),
  48k packet pacing and the 48k ring band (`UA_MAXF 49`, `UA_PRIME48`/`UA_HI48`/`UA_LO48`), with
  `tools/gen_uac_fir.py` committed. `SKM_UAC_48K` defaults to 1 in `usb.c` and is passed by
  `tools/build.py`. Tests: `uac_test` gains the SET_CUR table and the resampler (amplitude and
  frequency through the FIR), `usb_desc_test` the two-rate descriptor, new golden
  `tests/usb_desc_v110.h` (v109 retired).
- **Gate D input, DRUM retired (2026-12-21, OPI)**: the DRUM engine's footprint in the last
  firmware build (`nm -S build/studiokeys.elf`, `b19e38b`'s parent) was 7,296 B of RAM (its 8-lane
  state in `.pool`) plus 12,114 B of XIP code/constants - so the retirement returns ~7.3 KB of RAM
  toward the engine's 109,568 B at 6 voices. SLICE's retirement (in progress) adds its share. The
  FX port's `dly_buf` shrink (~67 KB) remains the decisive lever; the overlay decision stays open.
- **Gate D decision (2026-12-21, written before any code, as Stage 4a requires)**: the engine goes
  on device at 6 voices with the trimmed build (109,568 B), paid by (1) the FX port's `dly_buf`
  shrink (~67 KB, from the upstream lineage), (2) the DRUM + SLICE retirements (~7.3 KB and SLICE's share,
  measured from the ELF), (3) the remaining gap from `sy_synth` part state in `.pool` NOLOAD and
  one part. If after (1)+(2) the gap still exceeds the pool headroom, the engine keeps ONE part
  (not four) with a shared pool of at most 2 voices, rather than shrinking the sound further;
  `SKM_INFECT=0` stays the documented fallback and the VST keeps the full engine either way.
  Numbers are re-measured with `tests/va_size_probe.c` at the end of the port and the outcome
  recorded here.
- **Gate D outcome (2026-12-21, measured on the OPI)**: `sizeof(sy_synth)` is **232,648 B** at the
  default 40 voice slots, and still **210,760 B at 2** (the rest is per-part state and the block
  buffers; only ~22 KB is the voice slots). The wrapper (eng_infekt.c) holds four of them. The device
  has ~10 KB free RAM, and the whole pool is 344,064 B - one instance at 2 voices exceeds the free
  RAM alone. The documented fallback (`SKM_INFECT=0` on device, the engine in the VST only) is
  therefore what this build keeps: `SKM_INFECT` stays 0 in `firmware/src/studiokeys.c`. The FX
  port's `dly_buf` shrink does not change this (both the current and the upstream tree use DLY_LEN 65536, 128 KB,
  and shrinking it would cut the maximum delay time); a future attempt needs the engine's per-part
  state cut, not polyphony.
- **Gate D revisited (2026-12-22, host sizeofs via tests/va_size_probe.c)**: the per-part state is
  dominated by the delay/reverb union (`dl_buf` 64 Ki x int16 = 131,072 B; `rv_buf[4096]` floors its
  shrink at 16,384), the chorus (`ch_buf` 16,384) and the 24 x 128 curve tables (12,288). Even with
  every lever pulled - 6 voices, `SY_DELAY_FRAMES` 8192, `HYB_RV_BITS` 16 - `sy_synth` is
  **131,120 B**: the union alone is 65,536, eight times the part's share of free RAM. On-device
  therefore needs an overlay (this part replaces another engine's RAM while it plays), which is the
  owner's call, not a measurement. There is also nowhere to put the state: `firmware/app.ld` has
  only internal RAM (96 KiB + a 336 KiB pool), no PSRAM / SDRAM region, and the flash store is XIP
  (read-only). And the voice pool is shared across all four parts (`voice.c` `vpool[]`), so an
  overlay is a playback-policy change too, not just a buffer swap. The upstream's own two-part
  layout (HYB_MULTI, which shares the delay / reverb ring between parts) does not change this:
  at 6 voices it is 211,956 B (two 31 KB parts + a 149 KB shared block whose ring is still
  131,072), no better than the single engine. One lever the measurements do leave: in that build
  `sy_shared_t` is the caller's memory (`sy_multi_init` takes it), so the firmware could place its
  `sp` union over a buffer another engine already holds (a union keyed on `offsetof`), reclaiming
  the ring's 128 KB - the rest (two 31 KB parts, 12 KB of tables) still needs an overlay.
- **The shed hook now has a working engine side (2026-12-23)**: `sy_shed`, `sy_bud` and the unison
  cap live only under `SY_UNI_CAP` (synth.h:49: HYB_MULTI sets it, "a firmware may: 69 bytes").
  Nothing set it for the single-engine host/firmware builds, so `voice_budget_shed`'s `sy_shed`
  call was a no-op (returns 0) and `sy_bud` did not exist. `studiokeys.c` defines `SY_UNI_CAP` when
  `SKM_INFECT`; `voice_budget_shed/rest` set/clear `sy_bud`; the InfeKt host builds and the VST
  CMake pass `-DSY_UNI_CAP` so the engine TUs and the caller agree on `sy_synth`'s layout. The
  device build still compiles no engine TUs (that is the Gate D overlay work): defining it there
  would need the engine TUs built with the same flag.
- **VA patch bank limit (2026-12-23)**: the InfeKt patch bank (`OBJ_UPVA`, up_va.c) is one sector,
  `VA_SLOTS` 16 of the 90 user slots (16 x 228 + 12 = 3,660 B under one payload). Saving an ANALOG
  preset beyond slot 15 has nowhere to put its 256-byte patch, so `up_store` refuses it ("NO ROOM")
  rather than storing a record without one.
- **The A/B gap fixed (2026-12-23)**: `eng_infekt.c` now maps `WAVE 0..8` (`SAW..HYPE`) onto
  `O1/O2_SHAPE`, `O1/O2_WAVE`, `O1/O2_PW`, `O2_SYNC`, `RING_VOL` (A38), `SUB_VOL` (A34),
  `UNISON`+`UNI_DET`, `DRV` onto `SAT_TYPE=1`+`OSC_VOL 65..127` (or `F1_MODE` for waves 5..8), plus
  `FENV1`, `KEY_MODE`, `PORTA`, and amp/filter ADSR. `infekt_patch_load` now syncs `va_seen`/`va_seen_x`
  to `t->p[]` instead of `-1`, so freshly loaded 256-byte patches survive subsequent audio blocks.
  `tools/gen_va_presets.py` emits/validates all 23 `ANALOG_PRESETS` using the same byte map.
  `tests/analog_ab.c` also initializes `ENGINES[0]->edit[8..11].def` (`FDEC=46, FREL=127`) so filter
  envelopes do not collapse to 8 ms (`PLUCK` RMS `49.1 -> 196.8`, `SUPER` `1357.5 -> 2880.2`,
  `R&B BASS` `787.5 -> 2085.5`, `HYPE` `1062.9 -> 1461.8`). Honest `docs/ANALOG_AB_REPORT.md`
  regenerated (InfeKt keeps Virus-calibrated headroom: `PATCH_VOL=100`, saw `SHAPE_RMS=-25.7 dB`;
  RMS ratio InfeKt/old: median `0.10`, min `0.01`, max `0.37`).
- **Gate D re-measured for `NPART=1` (2026-12-23, `#17` & `#18`)**:
  - `.pool` reclaimed since `NPART=4` Nov 17 `build/studiokeys.elf` (`335,223 / 344,064 B`,
    `8,841 B` free): `phys_slot` `51,552 -> 12,888` (`-38,664`), `gr_p` `28,080 -> 7,020` (`-21,060`),
    `drum_kit` `7,296 -> 0` (`-7,296`) => **`~268,208 / 344,064 B` used (`~75,856 B` free)**;
    `RAM` `.bss`/`.data` freed `~23,112 B`.
  - `sy_synth` host `sizeof` (`tests/va_size_probe.c`, `SY_CORES=1`): `232,648 B` (`40v, dl65536, rv32, wl7`),
    `213,064 B` (`6v, dl65536, rv32, wl7`), `196,680 B` (`6v, dl8192, rv32, wl7`), `131,120 B`
    (`6v, dl8192, rv16, wl7`), `98,352 B` (`6v, dl8192, rv8, wl7`), `39,960 B` (`6v, dl1, rv0, wl4`,
    FX external in `fx.c`). **`.pool` fits** either without overlay (`39,960 B` vs `~75.8 KB` free) or
    via single-patch `.pool` overlay (`dly_buf` `131,072` + `phys_slot` `12,888` + `gr_p` `7,020` +
    `~75.8 KB` free = `~226.8 KB`, leaving `~13.8 KB` headroom even for `6v, dl65536, rv32, wl7`).
  - **XIP flash slot is the blocker**: Nov 17 `build/studiokeys.bin` is `586,600 / 621,320 B`
    (`0x97B08`), leaving only **`34,720 B` free**. Compiling the 9 InfeKt engine TUs at `-Os`
    (host arm64, **NOT** a `pi32v2` cross-compile; `pi32v2-clang` is not installed on host PATH)
    yields **`237,588 B` `__TEXT` + `20,368 B` `__DATA`** (`synth.o` `76,205`, `sy_voice.o` `68,104`,
    `sy_cln_rv.o` `30,400`, `sy_fx.o` `24,452`, `sy_hyb_lfow.o` `15,872`, `sy_tables.o` `8,144`,
    `sy_dist_tab.o` `5,216`, `sy_arp_tab.o` `5,185`, `sy_waves.o` `4,010`).
  - **Decision locked (`#18`)**: keep `SKM_INFECT=0` as the default for device builds until a real
    `pi32v2` cross-compile confirms XIP fits inside `0x97B08`. `eng_infekt.c` places `va_s[NPART]`
    in `.pool` when `SKM_ON_DEVICE` is defined, and `SKM_INFECT=1` remains the host/VST/`va_fw_test`
    engine. Safety verified: `tools/check_pin_rules.sh` PASS; `OBJ_UPVA` (`FL_VA_BASE=0xDE000..0xDFFFF`)
    stays clear of all protected flash ranges (`0x00000-0x03FFF`, `0xC0000-0xC1FFF`, `0xF4000-0xFDFFF`,
    `0xFF000-0xFFFFF`).
- **`up_va.c` / `upreset.c` error-handling fixes (2026-12-23)**:
  - `UP_ERR_NOROOM` (`4` in `core.h`) replaces `2` for slots `>= VA_SLOTS`, and `up_ui_named()` /
    `ui_pads.c` preserve `"NO ROOM"` instead of overwriting it with `"SAVE ERROR"` / `"SAVE FAILED"`;
    `ui_pads.c` also handles `rc == 3` (RAM-only) as success and preserves `"STOP TO SAVE"`.
  - `up_store()` now validates `k < VA_SLOTS` and calls `infekt_patch_get()` **before** `up_put(k, &r)`
    so a failing read never leaves a dangling patch-less record behind.
  - `va_save()` now returns `int` (`0` ok, `2` flash error with `va_dirty` kept, `3` no flash / RAM-only),
    and `va_store_patch()` / `va_store()` propagate it to `up_store()`.
  - `host/sk_host.c` `sk_host_user_save()` now checks `rc == 0 || rc == 3` (matching `sk_host_user_save_sound()`).
