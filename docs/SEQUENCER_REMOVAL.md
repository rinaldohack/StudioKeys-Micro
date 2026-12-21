# Sequencer and 4-track mixer removal (Stage 7, design only)

Status: **proposal, awaiting owner sign-off.** Nothing here is implemented; this round is doc-only by
the roadmap's own rule. Owner approval is required before any code round.

## Why

The instrument's identity is a playable multi-engine synth with a companion editor. The step
sequencer, songs, automation and the 4-track mixer were inherited from the upstream lineage (see LICENSING.md) and cost
RAM (four `track_t`, each with 64 `step_t`), flash (seq, chain, motion, mixer code and their UI
pages), and a large share of the UI's complexity. Removing them frees room for the engines that are
planned (WAVETABLE, INFEKT on device) and simplifies every page.

## Scope (what would go)

Code:

| File | What | Lines |
| --- | --- | --- |
| `firmware/src/seq.c` | the step sequencer, arp, live record, key handling | 1,005 |
| `firmware/src/song_chain.c` | SONG mode (chain A-D) | 111 |
| `firmware/src/mixer_keep.c` | the four parts' engine/preset recall sector | 121 |
| `firmware/src/motion.c` | per-step automation | 232 |
| sequencer parts of `perform.c` | FX-layer steps that follow the sequencer | - |

Data (`firmware/src/core.h`):

- `step_t step[NSTEP]`, `seq_*`, `rskip_*`, `rh_*`, `rat_left` fields of `track_t` (core.h:373-410 area)
- `song_t`'s `playing`, `seq_mode`, `grid`, `rec`, `sel`, `tick` (core.h:437 area)
- `chain_config_t` (core.h:350-353 area)
- `NTRK` collapses from `NPART` (4) to 1 active part

Pages (`firmware/src/params.c:385-391`): MIXER, STEP, PATTERN, PHRASES, SONG, CHANCE, AUTOMATION.

UI: `firmware/src/ui_pads.c` step grid, `firmware/src/smk_panel.c` step keys, piano-roll and drum-grid
drawing in `ui_graph.c`, the SEQ/GLO pages in `ui_input.c` (~80 seq/song/chain references).

Formats: stored patterns in projects and user presets. `project.c` (20 seq references) and
`upreset.c` (2) would drop the step arrays with a format bump.

## What stays

- Everything sound-related: engines, voice pool, FX, arp? (see decisions), chord keys, split,
  presets/favourites/librarian, modulation matrix, MIDI in/out, USB audio, the VST3 companion.
- The `DRUM` engine removal is a separate stage (Stage 3), not this one.

## Decisions to take (owner)

1. **ARP**: keep the arpeggiator (it is part of the playable sound) or remove it with the sequencer?
   Proposed: keep.
2. **4 faders, repurposed**: currently hard-wired to `trk[i] P_LEVEL` (ui_input.c:1138). Proposed:
   four global performance macros, declared per desk (`DeskParams.h`), mirrored by a `PERF` page,
   soft takeover.
3. **8 knobs**: stay page slots (unchanged).
4. **16 pads, repurposed**: proposed 16 preset/snapshot pads in 4 banks (bank buttons A-D).
5. **Layering**: keep a LAYER desk for multiple parts, or collapse to a single active part?
   Proposed: single active part first; a LAYER desk later if wanted.
6. **Stored patterns**: drop them with a format bump (old projects keep loading, their patterns
   ignored), or keep a read-only migration that loads the first pattern into a snapshot pad?

## Proposed round split (after approval)

- **Round (a)** - strip sequencer UI/data, single part, rebase `tests/golden.txt`,
  `tests/cpu_baseline.txt`, `tests/target_budget.txt`; format bump; migration tests with frozen
  v1.0.9 fixtures.
- **Round (b)** - macros + pad banks + desk macro metadata (`DeskParams.h`, `StudioKEYS.cpp`
  RebuildDesk draws a 4-macro strip).

Each round keeps the house rules: version bump in the four homes, `tests/run_tests.sh` and
`host/check_phase1.sh` green, one commit per topic, owner device check in `FIELD_TEST.md`.
