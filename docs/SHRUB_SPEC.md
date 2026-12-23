# SHRUB spec (clean-room notes, Stage 6a)

Facts gathered from the **public** SHRUB guide (shrub.audio/guide, guide version 1.2, firmware V2.62,
December 2026) and public Serum documentation, in our own words. SHRUB is proprietary (c) Xfer Inc:
this file holds no vendor code, binaries or assets - only the behaviour and formats a clean-room
implementation needs. Our WAVETABLE engine is our own code (Stage 6c).

## What SHRUB is

A Serum-derived wavetable synth for the FM-1 and the SMK-37 family (it installs on our hardware as a
third-party firmware), plus a sequencer, a 303-style bass voice, a 12-voice drum machine, an arp and
a motion sequencer. The editor is a web app that also runs the synth in the browser.

## Voice architecture

- Two wavetable oscillators (OSC A, OSC B) + a sub oscillator + noise, per voice.
- Up to 8 notes at once, each with up to 8 unison voices per oscillator, from a 16-voice pool.
  MONO / LEGATO modes; glide (portamento) with an "always" option.
- Per-note random offsets on cutoff, tuning, pan and volume.
- Voice-control steps (up to 8): per-step PAN, TUNE and a MOD value exposed to the matrix as
  "VOICE MOD" (-64..+64).
- One shared (paraphonic) filter for all voices; ENV 2 is wired to its ENV amount.
- The DSP runs at the device's rate; CPU is managed by smooth voice stealing when the budget is full.

## Wavetable format

- A table is a stack of single-cycle frames; WT POS crossfades between frames.
- Import: WAV files in Serum's layout (the file states its frame size) or anything with **2048
  samples per frame**; up to **64 frames** per table (longer tables are thinned to 64 evenly spaced
  frames). Fewer frames are kept as they are (8 or 16-frame tables sound the same when the sweep
  needs no more).
- Tables also come from: 72 built-ins, a set of Serum 1 tables, the tables the factory presets use,
  8 tables read off the mascot picture, an ADDITIVE table (24 harmonics set by hand), and RULE tables
  (cellular automata, e.g. RULE 30 / 90) whose frames are generated.
- The engine reads the tables with a mip strategy (band-limited per pitch region) so high notes do
  not alias. (Our inference from standard Serum practise: the guide documents the 2048-sample
  frame and the 64-frame cap, not the mip layout.)
- Device storage: **three banks of 16 tables** on the hardware; a preset that uses a user
  table needs that table on the device, so they travel together. The editor dialog shows the room
  left, and a "tidy" action clears tables nothing uses.

## Oscillator warps (Serum's set)

OFF, SYNC, SYNC WIN, SYNC 1/2 WIN, BEND+, BEND-, BEND+/-, PWM, ASYM+, ASYM-, ASYM+/-, FLIP, MIRROR,
the REMAPs, QUANTIZE, PD (B), FM (B), FM (NOISE), FM (SUB), AM (B), AM (NOISE), AM (SUB), RM (B),
RM (NOISE), RM (SUB). "(B)" modes read "(A)" on OSC B. A REMAP warp reads the wave along a curve
(AMOUNT pulls toward the curve); SHRUB ships 26 built-in curves (8SQR, 16SQR, FLAT, BLACK, 2SAW,
3SAW, 4SAW, 8SAW, 12SAW, 16SAW, 4TRI, 8TRI, 12TRI, 16TRI, KNEE, PEAK, PEAK2, PEAK4, PEAK8, 1SIN, 2SIN,
3SIN, 4DOWN, HOLD, CHIRP, RAND).

## Oscillator pages (per OSC)

1. WT POS, WARP, AMOUNT, LEVEL
2. VOICES (1-8 unison), DETUNE, BLEND, WIDTH
3. OCT, SEMI, FINE, RANGE (unison detune range)
4. PAN, PHASE (MEM option), RAND (random start phase)

## Sub / noise / bass

- SUB page 1: SHAPE (SINE, TRIANGLE, SQUARE, SAW, ROUND RECT, PULSE), OCT (-4..+4), SUB BUS
  (FX A <- DRY -> AUX), SUB level. Page 2: COLOR, PITCH, NOISE level.
- Noise colours: WHITE, PINK, BROWN, BLUE, CRUSH, RADIO, SID.
- BASS (pages 3-4): a monophonic 303-style saw voice into its own 4-pole ladder with a decaying
  envelope and glide; CUT, RES, ENV depth, DCY, LVL, GLD, BUS, ACC (velocity > 100 accents).

## Filter

Serum's filter set - 76 types: the SVFs (LP, HP, BP, PEAK, NOTCH at 6/12/24 dB), MG LOWs, the ladders
(MG LADDER, MG DIRTY, ACID LADDER), FRENCH LP, BANDREJECT, ALLPASSES, REVERB, 32 combs, flangers,
phasers and dual-filter combos. Page 1: CUTOFF, RES, DRIVE, MIX; page 2: FAT (type-specific),
KEY TRK, ENV 2 amount, STEREO spread; page 3: routing switches A / B / N / S.

## Envelopes and LFOs

- ENV 1 = amp (per note); ENV 2 and ENV 3 shared, restarting from their current level, releasing
  with the last key. Page 1: A D S R; page 2: HOLD, A/D/R curves.
- LFO 1-4: RATE (Hz or 43 note lengths with BPM), SKEW, DEST, AMOUNT, BPM, MODE (FREE / RETRIG /
  ENVELOPE), PHASE, BIPOLAR, START / PEAK / END levels, RANDOM (OFF / S&H / SMOOTH), an extra point
  (X, Y), SMOOTH, DEPTH, and a DRAW page (up to 17 points, each with X, Y and a curve to the next).
- CHAOS 1 (Lorenz) and CHAOS 2 (Rossler): two continuous sources (X, Y) each.

## Modulation matrix

16 slots, each SOURCE -> DEST by AMOUNT; per slot BIPOLAR, CURVE, AUX source, MODE and AUX curve.
Sources: LFO 1-4, ENV 1-3, CHAOS 1X/Y, 2X/Y, NOTE, RAND, VELOCITY, MOD WHEEL, AFTERTOUCH, BEND,
MACRO 1-4, CC2 BREATH, CC5 GLIDE, FIXED, VOICE MOD.

## FX rack

Seven slots; each slot: MODULE, MOVE, ON. Modules: HYPER/DIM, DISTORTION, FLANGER, PHASER, CHORUS,
DELAY, COMPRESSOR (with OTT multiband), REVERB, EQ, FX FILTER, PUMP, AUX INPUT, BUS MERGE. A stem
routing scheme (SYN, SUB, DRUMS, BASS) with bipolar bus blends (FX A <- DRY -> AUX), per-drum TRK OUT
overrides, and a Master Glue bus after BUS MERGE.

## Presets and storage

- 128 preset slots: 1-100 factory in seven categories (BASS, LEAD, MISC, PAD, PLUCK, SEQ, SYNTH),
  101-128 INIT. A preset is about 1 KB and holds the sound and its sequence lanes.
- Program change selects a slot; favourites are marked by holding HOME.
- Autosave of the working sound and lanes a couple of seconds after editing stops.
- Serum 1 presets import; export to Serum 2 is supported; the editor library holds `.shrub` files.

## Global settings

PLAY (TEMPO, LEVEL, CLICK OFF/ON/REC, ARP+SCALE PRESET/GLOBAL, SEQ KEEP), MIDI IN (CHANNEL, BASS CH,
DRUM CH, NOTES, CC, PROGRAM, MIDI OCT), MIDI OUT, KEYS (BEND RANGE, OCTs, OCT BEND, OCT MW, KEY LIGHT),
PORTS (USB MODE, USB LEVEL, BLUETOOTH, LINK), SYSTEM (A4 TUNING 415-466, QUALITY NORMAL/DRAFT, CPU MHZ),
INIT, INFO.

## Open points for our own implementation

- Which subset we build first on the SMK-37: the 2 oscillators + warps + shared filter + ENV/LFO +
  matrix are the core; the drum machine, bass voice, arp and motion sequencer are SHRUB extras we
  do not have to mirror (Stage 6c leaves them out).
- Wavetable storage on device (Gate W, decided 2026-12-21): the **samples area**, not the store.
  The store is exactly full (50 sectors; OTA staging is fixed by the SPL); the samples area
  (0xE5000..0xEDFFF: one usable 36 KiB slot, XIP-read) is where tables live, sharing the slot with
  user samples. As built (firmware/src/eng_wt.c): an "FSWT" header in user sample slot 0 and
  frames of 2048 samples at offset 512 (the editor upload's write window), read straight from
  flash - no RAM copy - with the mip strategy replaced by a read-time box average whose width
  follows the pitch (capped for cost). The header's version byte picks the width: **1 = 8-bit
  signed, up to 16 frames**; **2 = 16-bit little-endian, up to 8 frames** (both read on the int8
  scale, a 16-bit sample as int16 >> 8). Still open: more frames, a RAM mip chain (the DSP sees
  only ~8 KiB of pooled headroom), and an allocation record if a table ever outgrows one slot.

## As Built (WTABLE Engine & WavetableDesk)

Our clean-room `WTABLE` implementation (no Xfer/SHRUB code, binaries, tables, or presets;
`tools/vendor_bytes_scan.sh` enforces this):

- **Engine (`firmware/src/eng_wt.c`):** 16 built-in wavetables, 32 warps (incl. 6 REMAPs), 12 filter
  modes (incl. `LP 6`, `ALLPASS`, `FLANGE`), 10×10 modulation matrix (incl. `CHAOS`, `BEND`,
  `WARP B`, `PAN`), and 32 factory presets (19 original 64-byte `WT_FACTORY_PATCH[]`).
- **LCD & UI (`firmware/src/ui_graph.c`):** 3D wavetable graph on the device display.
- **Persistence & SysEx (`firmware/src/project.c`, `upreset.c`, `editor_wt.c`):** zero-sector
  64-byte patch persistence in projects and user presets (`UPW_MAGIC` `"WTP1"`), plus
  `ED_WT_GET`/`ED_WT_PUT` SysEx (cmds 76/77, 128 7-bit bytes) calling `patch_kill_now()` before
  live loads.
- **VST3 companion (`plugin/StudioKEYS/WavetableDesk.h`):** 3-tab desk with 16-harmonic additive
  drawbars, `.skwt` save/load, and `"SKW1"` DAW state persistence.
- **Tests:** `tests/editor_wt_test.c`, `tests/wt_fswt_bridge_test.cpp`, and `tests/patch_kill_test.c`.
