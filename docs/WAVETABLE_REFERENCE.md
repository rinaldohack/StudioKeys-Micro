# WAVETABLE reference spec (clean-room notes)

Behaviour and format notes for the WAVETABLE engine, gathered in our own words from the public
web wavetable editor it derives from and from public Serum documentation. The engine
(`firmware/src/eng_wt.c`, `plugin/StudioKEYS/WavetableDesk.h`) is our own code. This file records
only behaviour and formats - no third-party code, binaries or assets.

The tree also carries that editor's factory data, ported at the owner's request by
`tools/wt_ref_extract.mjs` into `assets/wt_ref/` (the 66 built-in waveforms and the 100 factory
presets, plus 11 optional banks' 1347 presets and 132 tables), and the 100 factory presets mapped
into the engine's factory list (`firmware/src/wt_port_presets.inc`, `wt_port_patch.inc`). See
"The ported presets and waveforms" at the end.

**Notes on the reference editor/firmware the data was read from** (kept here so the next round
knows):
- That editor and its firmware were built for the **FM-1, not the SMK-37**. Both boards share the
  JieLi AC791N/WL82 CPU (and bootloader/chip key); the panel wiring differs (SMK-37: key matrix,
  16 pads, LCD, faders), so the SMK-37 build needs its own board/GUI work before it runs here.
- The editor's JS files carry a proprietary notice. The owner asked for the presets and waveforms
  to be brought over; the extraction reads only the editor's own exported JS API (preset
  list/encode, table build + `tableFrame`, `decode`). Nothing in the editor is modified.
- Known GUI/feature work still owed for the SMK-37: the reference editor layout assumes FM-1 knobs
  (K1..K4) and its 16 pads/4 faders; our VST `WavetableDesk.h` is the place that UI lands.

## What the reference synth is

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
(AMOUNT pulls toward the curve); it ships 26 built-in curves (8SQR, 16SQR, FLAT, BLACK, 2SAW,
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
- Serum 1 presets import; export to Serum 2 is supported; the editor library holds its own patch-file format.

## Global settings

PLAY (TEMPO, LEVEL, CLICK OFF/ON/REC, ARP+SCALE PRESET/GLOBAL, SEQ KEEP), MIDI IN (CHANNEL, BASS CH,
DRUM CH, NOTES, CC, PROGRAM, MIDI OCT), MIDI OUT, KEYS (BEND RANGE, OCTs, OCT BEND, OCT MW, KEY LIGHT),
PORTS (USB MODE, USB LEVEL, BLUETOOTH, LINK), SYSTEM (A4 TUNING 415-466, QUALITY NORMAL/DRAFT, CPU MHZ),
INIT, INFO.

## Open points for our own implementation

- Which subset we build first on the SMK-37: the 2 oscillators + warps + shared filter + ENV/LFO +
  matrix are the core; the drum machine, bass voice, arp and motion sequencer are reference extras we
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

Our clean-room `WTABLE` implementation (no third-party code, binaries, tables, or presets;
`tools/vendor_bytes_scan.sh` enforces this):

- **Engine (`firmware/src/eng_wt.c`):** 16 built-in wavetables, 32 warps (incl. 6 REMAPs), 12 filter
  modes (incl. `LP 6`, `ALLPASS`, `FLANGE`), 10×10 modulation matrix (incl. `CHAOS`, `BEND`,
  `WARP B`, `PAN`), and 132 factory presets (19 original 64-byte `WT_FACTORY_PATCH[]` + the 100
  ported + the engine's own 13).
- **LCD & UI (`firmware/src/ui_graph.c`):** 3D wavetable graph on the device display.
- **Persistence & SysEx (`firmware/src/project.c`, `upreset.c`, `editor_wt.c`):** zero-sector
  64-byte patch persistence in projects and user presets (`UPW_MAGIC` `"WTP1"`), plus
  `ED_WT_GET`/`ED_WT_PUT` SysEx (cmds 76/77, 128 7-bit bytes) calling `patch_kill_now()` before
  live loads.
- **VST3 companion (`plugin/StudioKEYS/WavetableDesk.h`):** 3-tab desk with 16-harmonic additive
  drawbars, `.skwt` save/load, and `"SKW1"` DAW state persistence; plus table-bank and preset-bank
  pickers (`LOAD .BIN` / `TBL < >`, `LOAD PRE .BIN` / `PRE < >`).
- **Tests:** `tests/editor_wt_test.c`, `tests/wt_fswt_bridge_test.cpp`, and `tests/patch_kill_test.c`.

## The ported presets and waveforms

Brought over from the reference editor's wasm (`tools/wt_ref_extract.mjs`, Node, no dependencies; it
downloads the editor files or takes `--editor <dir>` / `--banks <dir>`):

- `assets/wt_ref/tables.bin` - "SHTB": u16 version 1, u16 count (66), count x 24-byte entries
  (`char name[20]`, u8 frames, u8 rsv, u16 scale Q12 = the editor's `tableScale`), then every
  table's 256-sample frames (int8, level 0 as `tableFrame` returns it), 488 KiB. The 66 are the
  58 factory tables (DEFAULT, BASIC SHAPES, ... S1 PRESETS 2), the 6 RULE tables (RULE 90, ...,
  RULE 30), BRUSHY and ADDITIVE; 1497 of the frames are factory ones (58 tables), 1946 in all.
- `assets/wt_ref/presets.json` - the 100 factory presets: name, category, the raw patch records
  (`synth_patch_encode`, hex) and the values of the ~90 parameters the WTABLE patch maps (plus the
  16 matrix slots), with Hz / seconds in `plain` for the rate and cutoff curves.
- `assets/wt_ref/banks.json` (7.1 MB) and `assets/wt_ref/bank_tables.bin` ("SHSB", 627 KB): the
  editor's 11 optional factory banks - 1347 occupied slots and their 132 wavetables (SHWT entries,
  already 544 B 6-level frames = the FSWT v3 payload).
- `assets/wt_ref/bank_patches.bin` ("SHPB", 140 KB): all 1347 bank presets mapped with the same
  best-effort 64-byte mapper (`tools/gen_wt_ref_presets.py`): `name[20]`, `bank[16]`, category,
  64-byte patch.

Engine side:

- **FSWT version 3** (firmware/src/eng_wt.c `wt_v3_q15`, WavetableReader.h `PackRefTableFrames`): the
  reference table layout itself - 256-sample frames in 6 band-limited levels (256, 128, 64, 32, 32,
  32 samples with at most 127, 63, 31, 15, 8, 4 harmonics), level-major, 544 B a frame, up to 64
  frames = 34,816 B, which fits the 36 KiB sample slot (header 512 B + frames). Level 0 is the
  frame as given; the lower levels are synthesised from its harmonics with the Catmull-Rom
  emphasis lift (`RefEmph`). The reader picks the deepest level whose harmonic cap stays under
  half the rate (`inc*wcap <= floor(2^31/cap)`), and interpolates linearly with the frame
  crossfade. `editor.c` (the upload's END check) and `sk_host_load_wt_fswt` accept version 3
  (`nf <= 64`, `nf * 544 <= SMP_USER_SIZE - 512`). FSWT v1/v2 are unchanged.
- **The 100 factory presets** are presets 32..131 of WTABLE (`WT_PRESETS[]` in eng_wt.c includes
  the generated `wt_port_presets.inc`; `WT_FACTORY_PATCH[]` includes `wt_port_patch.inc`; both
  written by `tools/gen_wt_ref_presets.py` from `assets/wt_ref/presets.json`). Each keeps the
  reference name ("BASS 808 HAWK MO", "ACID WT", ...) and gets a 64-byte `wt_patch_t` filled by a
  best-effort map: the table/warp/filter names to the nearest of our 16 tables, 32 warps and 12
  filters; the knob percentages to 0..127; OCT/SEMI/CENTS/PAN to the signed fields; the reference's
  own CUTOFF (0..127 curve) and KEYTRACK onto `flags` bits 2..7 (base cutoff * 2) and bit 0;
  SUB/NOISE, the E2 envelope (times converted through the firmware `TIME_MS` curve), the two LFOs
  (rate through the firmware `LFO_HZ` curve, mode, skew->shape) and the 4 strongest matrix slots;
  the amp envelope, ENV->FLT and the four FX sends go on the `preset_t` row. What the 64-byte
  patch cannot hold keeps the engine default: the 76-filter set, 16->4 matrix slots, unison
  widths/BLF/phase (B), per-note random, the FX rack, master tune, hold/curves. A preset maps its
  reference table onto our nearest built-in; the full reference waveform plays when it is loaded
  as an FSWT v3 table in sample slot 0 and table 0 (FSWT/BSC) is chosen.
- The VST desk's TABLE/IMPORT tab adds `LOAD .BIN` + `TBL < / >` (step through `tables.bin` /
  `bank_tables.bin`, pack + send to FSWT v3 slot 0, preview in the scope) and `LOAD PRE .BIN` +
  `PRE < / >` (step through `bank_patches.bin`, apply with `sk_host_wt_patch_set`).
  `tests/wt_fswt_bridge_test.cpp` parses all three assets, packs all 66 + 132 tables, loads and
  renders one of each, and applies/renders all 1347 SHPB patches (0 silent).
- Not in the engine's factory list: `npresets` is a uint8_t (255 cap, 132 used) and the app has
  ~40 KiB flash headroom, so the 1347 bank presets stay an asset (browsed in the desk from SHPB,
  or applied with `sk_host_wt_patch_set()`).
- Still open: user-preset import of the bank slots, and more than one 36 KiB table on device at a
  time (a 64-frame table exactly fills it).
