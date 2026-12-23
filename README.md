# StudioKEYS Micro

[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg)](LICENSE)

**StudioKEYS Micro** — multi-engine synthesizer firmware for the SMK-37 (Elite), with a
native VST3 companion under `plugin/StudioKEYS/`. Based on
[Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita (@kurogedelic), Hügelton Instruments
(GPL-3.0). Behavior and on-disk formats from that lineage stay; product naming is StudioKEYS / StudioKEYS Micro.

**TL;DR:** Build with [BUILDING.md](BUILDING.md). The companion plugin is VST3-only for now.

Copyright in this tree is held jointly: **Rinaldo Jonathan (LangitCinta! StageLabs)** for the
StudioKEYS Micro work — the VST3 companion, the native host bridge, the SMK-37 surface work and
the UI revamp — and **Hügelton Instruments (Leo Kuroshita)** for the Felucca lineage this tree
derives from. Every source file carries both notices; the bundled fonts, samples and ported DSP
keep their own licences ([LICENSES/](LICENSES/)).

## Features

- **Twelve engines** (below), each with its own factory presets
- **Single-patch mode** (`NPART=1` / `NTRK=1`): one active synth patch at a time with instant
  `patch_kill_now` voice and FX-tail silencing before every same-engine or cross-engine switch;
  48 voices in one pool, each charged what its engine costs. There is no on-device 4-track mixer,
  layering, step sequencer, song chain, piano roll, drum grid, or motion automation
- **Chord keys:** one finger plays an in-key chord (triads or sevenths of the scale, or fixed chord
  shapes), with voicings; on the keys, MIDI in and the arpeggiator
- **Arpeggiator** with REPEAT and a beat LED, 16 scales with a white-key mode, glide,
  MONO / LEGATO / UNISON
- **Modulation matrix:** 4 slots on the active patch, MIDI controllers as sources (WTABLE adds its
  own internal 10×10 matrix)
- **Effects:** distortion and the SLICER insert per patch; chorus, delay and reverb sends (the reverb
  as ROOM or SPRING); master limiter
- **FX layer:** hold FX for repeat, reverse, filter sweeps, tape stop, freeze and a harmonizer
  (OCT UP / OCT DN with shimmer), and mutes on the black keys; MENU > FX LATCH makes them toggle, so
  nothing has to stay held
- **Quick layers:** hold FX, GLO, SCL or EDIT for shortcuts on the keys and knobs, or double-tap it to
  keep the layer open; one-step undo (SAVE held); OCT+ confirms, OCT− goes back;
  what can be pressed breathes softly instead of blinking
- **Presets:** factory presets, 100 user preset slots (U01..U100) and 4 projects, named on the device
  (FM6, WTABLE and InfeKt ANALOG sounds keep their own patch payloads alongside the preset record);
  projects from earlier versions load. PATCH opens the browser and its first knob loads the next sound;
  on every other page knob *n* is card *n*, left to right; GLO cycles GLOBAL ↔ SYSTEM
- **Screen:** flat UI with Plus Jakarta Sans and Fukiai icons, FLAT or LINE style, chassis palettes,
  25 UI pages (incl. a 3D wavetable graph on WTABLE); MENU > LARGE for tall knob cards with larger
  labels and values; the menu in four tabs
- **USB:** class-compliant MIDI in and out ("StudioKEYS Micro"), 44.1 / 48 kHz stereo audio input
  that records the master output on the computer (no driver needed; fixed level with MENU > USB LEVEL
  FIXED; on macOS 13–15, set MENU > USB SERIAL to OFF so the audio input appears), and USB audio
  playback (`SKM_UAC_PLAY=1`). Four USB MIDI cables: Performance, Ableton Live, Mackie MCU, and Link
- **MIDI:** USB and TRS MIDI IN; pitch bend, sustain, panic; clock from internal, USB or TRS
- **Plugin:** native VST3 companion (`plugin/StudioKEYS/`) with single-patch `PATCH OUTPUT` panel,
  25-page inspector, dedicated `Fm6Desk`, InfeKt-aligned Osirus-style `VirusDesk`, and 3-tab
  `WavetableDesk`; the device bring-up host lives under `host/`

## Controls

- Tap a page button for its page, again for the next; HOME returns home
- Hold FX, GLO, SCL or EDIT for its quick layer; hold SAVE to undo, HOME for the menu
- Double-tap FX, GLO, SCL or EDIT to keep its layer open without holding; tap it again to close
- Hold `>` 0.5 s for Ableton Live mode; hold Fader Bank 0.5 s for Mackie MCU mode
- On action pages and in dialogs, OCT+ does it and OCT− goes back; in the menu, OCT+ / OCT− change the value and HOME closes it
- Save a sound: stop, tap SAVE, pick a slot with KNOB 1, then OCT+ and OCT+ again (name it with the keys)

## Menu

Hold **HOME** for the menu. It is in four tabs: **DISPLAY** (COLOR to LEDS), **CONTROL** (HOLD to
BPM LOCK), **AUDIO** (SPEAKER EQ, USB LEVEL) and **SYSTEM** (USB SERIAL, HARDWARE CALIBRATION,
CALIBRATE PITCH BEND, CALIBRATE MOD WHEEL, FLAPPY, TETRIS, UPDATE, TEST MODE, ABOUT — ABOUT is the tab's
last row). ALGORITHM moves between the tabs and PRESETS through the rows of one; any of KNOB 1–4, or
OCT+ / OCT−, changes the value (OCT+ opens HARDWARE CALIBRATION, the two wheel calibrations, TEST MODE,
UPDATE and ABOUT); press HOME to close the menu.

- **CALIBRATE PITCH BEND / CALIBRATE MOD WHEEL** (SYSTEM, after HARDWARE CALIBRATION): measure this
  unit's own wheels, in place of the factory numbers. Pitch bend: let the wheel return (its resting count
  is the bend's centre), then push it to the top and pull it to the bottom, each recorded with `>`; the
  screen shows the raw pot count live and what the earlier steps took. The mod wheel has no spring, so
  only its bottom (CC1 0) and top (CC1 127) are recorded. Take each end to where the wiper stops, gently:
  the wizard refuses a travel under 16 counts, and counts past a learned end (a pot that drifts further
  later) are clamped, not extrapolated. The record goes in its own flash object (two sectors at
  0xFE000, `OBJ_WHEELCAL`), so importing settings, restoring a backup or an update never overwrites it;
  a write is deferred while transport/playback is active. `OCT−` / `<` cancels.
  On the VST the two rows answer with a modal instead: a plug-in has no pot and no spring to measure.

- **TEST MODE** (SYSTEM, the row above ABOUT): the panel's QA screen. It shows all 37 keys,
  the 8 knobs, the 4 faders, pitch / mod / sustain, the 18 buttons and the 16 pads, each lighting while it
  moves and once touched staying marked, with a count per section; every key and pad still plays. OCT+ asks
  START TEST MODE? first. There is no way out but a power cycle (restart the keyboard); nothing is stored.
  On the VST the row answers with a modal instead: the companion has no panel to test.

- **COLOR:** the palette (chassis themes and screen roles)
- **STYLE:** FLAT (filled cards) or LINE (areas divided by thin lines)
- **LARGE:** OFF or ON: on HOME and the value pages the four knob cards grow tall, marked K1–K4, with
  larger labels and values about twice the size; the graph below becomes a strip. Lists and the quick
  layers keep their layout with larger labels
- **ANIM:** ON or OFF; OFF shows every change at once, without rolling digits
- **LEDS:** OFF (no glow), DIM LO, DIM HI (default) or INV (the idle LEDs lit, the active ones dark).
  What can be pressed breathes up to about 60 % of a lit LED, about 30 % with DIM LO
- **HOLD:** how long FX, GLO, SCL or EDIT is held before its map shows
- **KNOB ACCEL:** OFF (one step per click) or ON: a fast, steady turn of a wide value moves 2 to 4 steps
  per click; lists never jump
- **FX LATCH:** ON, FX + an effect key turns the effect on until pressed again, the knob macros stay
  where you leave them, and FX + OCT− turns everything off
- **BPM LOCK:** ON, SELECT no longer changes the tempo; hold GLO and turn SELECT, tap F4 in the GLO
  layer or use GLO > GLOBAL instead
- **SPEAKER EQ:** FLAT, LOWCUT or BASS+, a tone setting for the built-in speaker (not a switch). It also
  shapes the headphone out and USB audio, so keep it on FLAT when recording. The firmware cannot turn
  the speaker off, but headphones in the jack do
- **USB LEVEL:** MASTER (the MASTER knob sets the USB audio level too) or FIXED (USB always at full
  level, MASTER sets only the speaker and headphones)
- **USB SERIAL:** ON or OFF, applied when the menu closes (the device reconnects). OFF leaves out the
  serial console, a developer tool, so the device is a plain audio + MIDI device; this lets macOS 13–15
  see its USB audio input. MIDI and the reference editor work either way
- **HARDWARE CALIBRATION** and **ABOUT**
- **DIAGNOSTICS** (SYSTEM page, the CPU column, OCT+): read-only health of the instrument: the measured
  I2S rate and its ppm against 44,100, the accepted measurement windows, the render's CPU and worst
  interrupt time, late DMA buffers, the boot count with the failed ones and where the previous boot's
  main loop was, and why it restarted. OCT− goes back; nothing on the page can be changed.

## Engines

In the order the device lists them:

- **ANALOG**: virtual analog. In the VST3 companion and host builds (`SKM_INFECT=1`), runs the
  clean-room [InfeKt-FM1](https://github.com/j0kerpack/InfeKt-FM1) Virus-class engine (256-byte patch,
  `ED_VA_GET`/`ED_VA_PUT`, 16-slot `OBJ_UPVA` bank, Virus B/C single-dump SysEx import/export) with an
  Osirus-style 5-tab `VirusDesk` aligned strictly to the 186 active InfeKt bytes (`EASY`, `OSC / FILTER`,
  `LFO / MATRIX`, `EFFECTS`, `ARP / VOICE` — 24 sub-sections + 16-slot Easy Edit, with real Virus B/C
  value-list/bipolar labels; `Vocoder`/`Input Follower` and TI-BIOS-only no-ops omitted). On device, `SKM_INFECT` stays `0`
  (original two-oscillator `eng_analog.c`) until a `pi32v2` cross-compile verifies the XIP flash slot;
  see [docs/INFECT_ANALOG_PLAN.md](docs/INFECT_ANALOG_PLAN.md) and
  [docs/ANALOG_AB_REPORT.md](docs/ANALOG_AB_REPORT.md)
- **FM6**: classic 6-operator FM (Dexed `msfa`-based): 32 algorithms, a full patch per preset, macros
  on the device, an algorithm chart on screen; SLOT picks a factory patch (F1–F8) or OWN; DX7 Bulk32
  `.syx` import/export and `Fm6Desk` in the VST3 companion
- **PHASE**: phase distortion (ported from CrispyZebra)
- **LOFI**: chiptune; pulse, triangle, saw, noise and a 4-bit wave RAM, stepped envelope, sweep, arpeggio
- **SAMPLE**: multisampled instruments and 3 user sample slots
- **VOICE**: formant oscillator, sung vowels
- **TRIO**: 3 oscillators with ring modulation and sync, multimode filter
- **WHEEL**: tonewheel-style organ; drawbar registrations, percussion, key click, drive, rotary speaker
- **GRAIN**: granular textures from the built-in samples or a user slot
- **PHYS**: physical models: modal resonators, strings, struck membranes, sympathetic strings
- **NOISE**: noise from analog to digital: colours, crackle, shift-register and metallic tones
- **WTABLE**: clean-room wavetable synth inspired by Serum/SHRUB: 16 built-in wavetables, 32 warps
  (incl. 6 REMAPs), 12 filter modes, 10×10 modulation matrix, 32 factory presets, 3D LCD wavetable
  graph, 64-byte persistence in projects and user presets, `ED_WT_GET`/`ED_WT_PUT` SysEx, and a 3-tab
  `WavetableDesk` with 16-harmonic additive drawbars and `.skwt` save/load
  (see [docs/SHRUB_SPEC.md](docs/SHRUB_SPEC.md))

The DIGITAL engine of 0.9 has been replaced by FM6: projects and presets with DIGITAL sounds load
as FM6 sounds converted from them. The SAMPLE engine's PERC kit was removed in 1.0.2: sounds and
projects that used it load as SAMPLE set 0. FM6's patch bank (the B slots) was removed in 1.0.3: user
presets keep their own FM6 patch. Since 1.0.4 a missing sample plays a plain sine at the note's pitch
on SAMPLE and GRAIN, and the screen says NO SAMPLE once. The DRUM and SLICE engines were retired in
Stage 3: legacy sounds and projects that used them safely load as SAMPLE (SLICE keeps its sample
source). The on-device step sequencer, song mode, motion automation, and 4-track mixer have been
removed (see [docs/SEQUENCER_REMOVAL.md](docs/SEQUENCER_REMOVAL.md)).

**SLICER** (FX page): a tempo-synced 16-step gate or stutter insert effect, with 16 patterns (not the
retired SLICE engine).

## Scale keyboard

On the **SCL** page, set **QNT** to WHITE to play the selected scale using only the
white keys (SNAP keeps every key and rounds it down to the scale). C4 plays **ROOT**; consecutive white keys play consecutive scale notes
above and below it. Black keys are silent. **TRN** transposes the resulting notes; the octave buttons shift them
by full octaves. Set QNT to OFF for the normal chromatic keyboard.

Available scales: chromatic (CHR), major (MAJ), natural minor (MIN), Dorian (DOR),
Mixolydian (MIX), major pentatonic (PEN), minor pentatonic (MPEN), harmonic minor
(HARM), Phrygian (PHRY), Lydian (LYD), Locrian (LOC), ascending melodic minor (MEL),
minor blues (BLUES), whole tone (WHOLE), half-whole diminished (DIMHW), and
whole-half diminished (DIMWH). Scales with other than seven notes continue across
the white keys without repeating notes; their roots need not fall on every C key.
Incoming MIDI keeps its own note mapping.

Press **SCL** again for the **CHORD** page: CHRD picks the chord keys (OFF, the scale's triads or
sevenths, or a fixed shape) and VOIC the voicing.

## Layout

| Path | What |
| --- | --- |
| `firmware/` | firmware sources: `src/` app, `hal/` hardware layer, `loader/` update loader |
| `plugin/StudioKEYS/` | VST3 companion shell |
| `tools/` | build script, generators, package maker, installer and sample uploader |
| `assets/` | UI font, icon names, CC0 instrument samples |
| `vendor/` | vendored clean-room InfeKt-FM1 engine (`vendor/infekt/`) and gearmulator Osirus Virus B/C parameter data (`vendor/ti-params/`) |
| `docs/` | implementation notes and parity reports (`INFECT_ANALOG_PLAN.md`, `ANALOG_AB_REPORT.md`, `SEQUENCER_REMOVAL.md`, `SHRUB_SPEC.md`) |
| `host/` | native host library the companion links: device bring-up, 44.1 kHz render, 240×240 framebuffer, NOR image |
| `tests/` | tests that run on the build machine |
| `LICENSES/` | licence texts of the bundled fonts, icons, ported DSP and SDK files |

## Credits

- **LangitCinta! StageLabs / Rinaldo Jonathan** — StudioKEYS Micro product work: the VST3 companion
  (`plugin/StudioKEYS/`), the native host bridge (`host/`), the SMK-37 surface, the UI revamp
  (P1–P20) and this repository's naming / packaging
- **AI Co-Authors & Collaboration** — Developed with Cursor Agent, Qoder Agent, and Antigravity
  (each commit trailer carries explicit `Co-authored-by:` attribution naming the agent and model)
- **[Hügelton Instruments](https://hugelton.com)** (Leo Kuroshita, [@kurogedelic](https://github.com/kurogedelic)):
  Felucca (the firmware lineage this tree is based on); the PHASE engine's waveforms (a C port of the oscillator of
  [CrispyZebra](https://github.com/hugelton/CrispyZebra), GPL-3.0); the retired DRUM voices and kits; the Hügelton Sample
  Pack (the drum samples, GPL-3.0-only, not CC0); the [Fukiai](https://github.com/hugelton/Fukiai) icon
  font ([MIT](LICENSES/MIT-Fukiai.txt))
- **InfeKt-FM1** ([`j0kerpack/InfeKt-FM1`](https://github.com/j0kerpack/InfeKt-FM1), `91bb895`, GPL-3.0-only + additional permission):
  clean-room Virus-class VA engine vendored under `vendor/infekt/` (no ROM, no proprietary assets)
- **gearmulator** ([`dsp56300/gearmulator`](https://github.com/dsp56300/gearmulator), `6802b61`, GPL-3.0):
  `parameterDescriptions_C.json` (Osirus Virus B/C) parameter metadata vendored under `vendor/ti-params/` (data only, no ROM or UI skin)
- Fonts: [Plus Jakarta Sans](https://github.com/tokotype/PlusJakartaSans) by The Plus Jakarta Sans Project Authors, [SIL OFL 1.1](assets/fonts/OFL-PlusJakartaSans.txt);
  the browser emulator's labels: [DotGothic16](https://github.com/fontworks-fonts/DotGothic16) by The DotGothic16 Project Authors, [SIL OFL 1.1](LICENSES/OFL-DotGothic16.txt)
- Samples: FLUTE and SAX from [Versilian Studios](https://versilian-studios.com/) [VSCO-2 Community Edition](https://github.com/sgossner/VSCO-2-CE) and [VCSL](https://github.com/sgossner/VCSL), CC0 1.0 ([attribution](assets/samples-cc0/ATTRIBUTION.txt)); STRINGS, HORN and other SAMPLE sets are original recordings by Rinaldo Jonathan
- VOICE engine: after [klattsch](https://github.com/tgies/klattsch) by Tony Gies (MIT); formant data from Klatt (1980) and Hillenbrand et al. (1995)
- PHYS engine: models ported from [DaisySP](https://github.com/electro-smith/DaisySP) by Electrosmith and Emilie Gillet ([MIT](LICENSES/MIT-DaisySP.txt)) and from Emilie Gillet's [eurorack](https://github.com/pichenettes/eurorack) code ([MIT](LICENSES/MIT-Rings.txt))
- FM6 engine: msfa from [Dexed](https://github.com/asb2m10/dexed) by Google Inc. and Pascal Gauthier ([Apache-2.0](LICENSES/Apache-2.0-msfa.txt))
- Browser emulator: after [X0X](https://github.com/charlesvestal/fm1-x0x) by [charlesvestal](https://github.com/charlesvestal) (GPL-3.0), a Felucca fork whose browser build showed the way
- Package format and boot files: [JieLi AC79 SDK](https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK) ([Apache-2.0](LICENSES/Apache-2.0.txt); three of its files are in every package, none in this tree)

## Licence

Free software: [GPL-3.0-only](LICENSE), the Hügelton Sample Pack included. The bundled fonts and the
ported DSP keep their own licences ([LICENSES/](LICENSES/)); details in [LICENSING.md](LICENSING.md).

M-VAVE and FM-1 are trademarks of their respective owners. StudioKEYS Micro is not affiliated with or
endorsed by them. StudioKEYS and StudioKEYS Micro are product names of LangitCinta! StageLabs;
Felucca is the GPL-3.0 firmware lineage by Hügelton Instruments this tree derives from.

Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS Micro, the VST3
companion and the surface / UI work.
Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments — Felucca, the firmware
lineage this tree is based on.
Both notices sit in every source file; neither is dropped by redistribution.
