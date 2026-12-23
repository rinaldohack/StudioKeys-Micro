# StudioKEYS Micro — hardware test card

**Build under test:** `flash-2026-11-04/` — identity `SKM_1001`, version `v1.0.0`,
USB product `StudioKEYS Micro`, app PID `0x4B4D` (**Elite**), flash part `0x9D000` B
(643,072: the app slot is the SMK's `0x97B08`, not the FM-1's `0x8DFBC`).
SHA-256 of the four files: see `SHA256SUMS`.

The build flashed earlier today from this same folder name did not boot: the packer put the linker's
plain output in the app slot, and the part decrypts that region in the SPI controller, so the CPU was
handed noise — blank screen, and no u-boot fallback because every descriptor CRC still validated.
`flash-2026-11-04/UNBOOTABLE-raw-slot/` is that image, kept only so it cannot be mistaken for this
one; the folder's four files above are the rebuilt, encrypted splice. `tools/fm1pkg_check.py` now
fails on a slot that is not encrypted, so this specific mistake cannot ship twice.

Nothing newer than this build has been flashed, so every line below is still open — this card has
never been run end to end.

Tick each line. A section is done only when every line is **Pass**; write the step number in the
notes when it fails.

**Rules for this session**

1. On this Mac the install path is **USB-MIDI OTA** (`tools/fm1_install.py`). `jl-uboot-tool`'s
   SCSI layer has no macOS support, so a raw flash dump/write is not possible from this laptop.
   Do not try; use the OTA path.
2. Never power off or unplug while the installer is writing. If it is cut off, leave the keyboard
   in update mode and run the same command again — it resumes.
3. Do not touch SETTINGS → **CALIBRATION**. BTIF / calibration (`0xC0000–0xC1FFF`) are outside
   everything the package writes.
4. One instance per keyboard. A second instance must be refused, not share it.

---

## 0. One-time setup on the laptop

- [ ] `python3 -m venv ~/.venvs/sk-ota && ~/.venvs/sk-ota/bin/pip install mido python-rtmidi`
- [ ] `bash tools/field_check.sh` → *local side OK* (release checksums, VST3 id + signature)
- [ ] Run Terminal.app for anything MIDI. CoreMIDI fails inside a sandboxed agent shell.

## A. Install, then prove the install

- [ ] **A1** `bash tools/field_check.sh ../flash-2026-11-04` with the keyboard plugged in →
      four ports found, installer reaches the keyboard.
- [ ] **A2** `~/.venvs/sk-ota/bin/python tools/fm1_install.py --info` → identity starts with
      `SKM_`. An `ota-…` identity means the keyboard is still in update mode: run A3 to finish it.
      A different model (`FM-1`, `MKE`, `STARRYKEY`) means this package is not for this unit.
- [ ] **A3** Install:
      `~/.venvs/sk-ota/bin/python tools/fm1_install.py ../flash-2026-11-04/studiokeys.fwsc`
      Expect: progress to the end, exit 0, the keyboard restarts **by itself**.
      To go in without a running app instead (forced download / `jluboottool`, from Linux):
      write `../flash-2026-11-04/studiokeys-flash.bin` at address **0**, whole, and nothing else —
      it is the base image with only the app slot replaced. Recover with
      `recovery/bootable/restore_0_9D000.bin`, also at 0.
- [ ] **A4** `--info` again after the restart → identity `SKM_1001` (no `ota-` prefix).
- [ ] **A5** SYSTEM → **ABOUT** (menu, SYSTEM tab, OCT+) shows `v1.1.2` and the StudioKEYS line.
- [ ] **A6** Power-cycle three times. Boots to the home screen every time, no
      `bootguard`/rollback message, settings and theme kept.
- [ ] **A7** User data survived: USER page still lists the previous `Uxx` presets, PROJECT still
      lists the saves, Bluetooth name unchanged (pair to a phone once).
- [ ] **A8** Audio out (phones/line) works in single-patch mode; keys, pads, encoders, four faders,
      all 18 panel buttons respond.

**Abort rule:** if A3 exits non-zero or A4 shows the loader identity, stop and re-run A3 before
testing anything else.

## B. VST3 in the DAW

- [ ] **B1** Live scans and shows `StudioKEYS` (VST3). Insert it on a MIDI track.
- [ ] **B2** Status line reads `v1.1.2 · Limited · 91 voices · …`; no "not linked" error when nothing is
      connected (standalone operation).
- [ ] **B3** DAW MIDI plays the engine; keybed strip follows; octave, velocity and sustain behave.
- [ ] **B4** Remove/re-insert the plugin, restart the DAW: settings, theme and patch reload
      (`~/Library/Application Support/StudioKEYS/nor.bin`).

## C. Sample rates and the resampler

Run the same short phrase at each rate, with a tuner after the plugin.

- [ ] **C1** 44.1 kHz — bit-exact bypass path: pitch A4 = 440 Hz ±1 cent, no clicks.
- [ ] **C2** 48 kHz — same pitch and level; no aliasing on C7 with `SUPER`/`NEON LEAD`.
- [ ] **C3** 88.2 / 96 kHz — same pitch; high notes clean; block boundaries silent.
- [ ] **C4** Change the session rate *while* a note is held — note continues, no jump or crash.
- [ ] **C5** 60 s sustained pad at 48 kHz: no drift (tuner stays put), no periodic ticking.

## D. Link and lock (the point of the companion)

Ports on the keyboard: **StudioKEYS** (perf), **StudioKEYS Live**, **StudioKEYS MCU**,
**StudioKEYS Link**.

- [ ] **D1** **LINK** → pick `StudioKEYS Link` → **Connect** → status
      `Connected · StudioKEYS Link · unlocked`; the sync dialog appears.
- [ ] **D2** **Plugin → Keyboard** → status `locked`, save indicator on. The keyboard's screen
      follows the plugin's current page.
- [ ] **D3** Turn a plugin knob → same parameter moves on the keyboard (screen value + sound).
      Turn the hardware encoder → the plugin's control moves. Page does not fork.
- [ ] **D4** SETTINGS → **COLOR**: change palette in the plugin; hardware panel repaints too
      while locked and keeps that theme after unlock.
- [ ] **D5** **Disconnect**: both sides keep their own state and keep sounding.
- [ ] **D6** Relink → **Keyboard → Plugin**: plugin loads the keyboard's patch; lock ON.
- [ ] **D7** Second instance (plugin + standalone, or two plugins): the second is refused the
      keyboard; the first keeps the lock.
- [ ] **D8** Declining the sync (dismiss) leaves both independent and unlocked — no partial state.
- [ ] **D9** Unplug mid-lock: plugin keeps sounding, keyboard keeps its patch. Replug → the sync
      question returns; it does not silently relock.
- [ ] **D10** With the lock on, edit for two minutes, quit the DAW, reopen: the plugin's state
      matches the keyboard's, and the keyboard still has it after a power cycle.

## E. Desks, pages, panel

12 engine desks + SETTINGS; 25 firmware pages (single-patch mode).

- [ ] **E1** Every desk draws and its eight knobs match the labels the hardware shows: ANALOG,
      FM6, PHASE, LOFI, SAMPLE, VOICE, TRIO, WHEEL, GRAIN, PHYS, NOISE, WTABLE. (DRUM and SLICE
      retired: their stored sounds load as SAMPLE.)
- [ ] **E2** All 25 pages reachable from the plugin: ENV, LFO, MOD, FX, SLICER, DLY, REVERB,
      CHORUS, SCL, CHORD, EDIT, EDIT 2, OP1–OP4 ENV, VOICE, GLOBAL, SYSTEM, PRESETS, USER,
      PROJECT, TOOLS, PERFORM, ARP.
      (EDIT 2 — the engine's tail params E8–E11 — is WHEEL/WTABLE; check it on those desks.)
- [ ] **E3** Changing a control jumps to the page that owns it (both directions while locked).
- [ ] **E4** SETTINGS rows all present and effective: COLOR, STYLE, LARGE, ANIM, LEDS, LANG, HOLD,
      KNOB ACCEL, FX LATCH, BPM SYNC, MASTER, MASTER EQ, USB LEVEL, REMOTE OUT, METRO, COUNT-IN,
      USB SERIAL, CALIBRATION, CALIBRATE PITCH BEND, CALIBRATE MOD WHEEL, FLAPPY, TETRIS, UPDATE,
      TEST MODE, ABOUT (SYSTEM's last row). (Open CALIBRATION only to look; do not save.)
- [ ] **E4a** MENU > SYSTEM > CALIBRATE PITCH BEND: the wizard asks for the wheel released, then the top,
      then the bottom, each recorded with `>`; the raw count follows the pot on screen and every step
      recorded so far stays listed. A travel under 16 counts is refused (NOT ENOUGH TRAVEL). In normal
      use, pushing past the learned ends still gives exactly ±8191 / −8192, and the released wheel still
      reads a centred bend. **CALIBRATE MOD WHEEL** asks only for down (CC1 0) and up (CC1 127); the
      SMK-37's mod pot counts up as the wheel goes down, so check the wheel is at 0 with the wheel down.
      `<` / OCT− cancels; a step left alone for a minute gives up. The record is its own flash object:
      reimport the settings and the wheels keep their learned ends.
- [ ] **E4b** MENU > SYSTEM > TEST MODE (OCT+ on START TEST MODE?): the QA page counts the 37 keys, the
      8 knobs, the 4 faders, pitch / mod / sustain, the 18 buttons and the 16 pads as each is touched,
      and every key and pad still sounds. **The only way out is a power cycle**; after the restart the
      machine boots normally with nothing stored. On the plugin, the TEST MODE row (and the same menu
      path on the screen) answers with the roast modal instead of a page. It is the row above ABOUT.
- [ ] **E4c** Pads, after a cold boot (the scan learns each pad's own rest level over its first four
      samples, hal/fm1_input.h `smk_pad_step`): tap all 16 lightly, then firmly, then hold one down for 2 s
      and let go — every pad presses and every one releases (nothing stays lit with a finger off it, and no
      pad needs a hard hit while its neighbour is fine). A shim that loads a pad's rest high (the old fixed
      72 / 32 pair read that as held for ever) still presses and still releases; a pad held during power-on
      is not heard until it is let go once (the level then walks down to it at 2 counts a pass, ~1 s). A single bad sample on
      a preloaded pad must not wedge it down — that is what the level's slew and the boot run are for.
- [ ] **E4d** Pads while the LEDs animate — the case that hid the back row for two sessions. PC9 is both
      the back row's ADC input and SPI1 group B's clock, so every RGB frame owns the pin for ~0.76 ms
      (hal/fm1_input.h `smk_pc9_blocked`). Start something that keeps a pad colour moving (Leslie on and
      running, so its pad breathes; or a game), and **while it moves** play the back row (pads 9-16) and
      the front row (1-8) in turn: all sixteen press and release the same, with no pad needing a harder
      hit than its neighbour. Then check the lights: light pads 1, 9 and 16 one after another and each
      lights **its own** pixel, never its chain neighbour's, and both rows change colour in the same
      refresh — one row lagging or holding the old colour is the two-pass flush / short-latch bug.
- [ ] **E4e** Back row after a long animation: leave a pad animating for 60 s, then tap pads 9-16. They
      must still answer (the guard drops a sample, it no longer relearns the row's rest level).
- [ ] **E5** LANG switches EN ↔ ID on the menu; effect labels (CUTOFF, ATK, …) stay English.
- [ ] **E6** COLOR spot-check GREYSCALE, MONO, HI-CON, LCSL BLUE, LUNA, ELITE: panel and screen
      repaint together.
- [ ] **E7** 44 px rule: every button, pad, encoder, fader and wheel is ≥ 44 px and hits on the
      first click, including the holds.
- [ ] **E8** Hold a key, tap **OCT+** then **OCT−**, release: the note stops at the pitch it
      started (no hanging voice).
- [ ] **E9** Right column shows the single-patch `PATCH OUTPUT` panel above the 8-up `PAGE` inspector
      (no 4-track mixer, no `SPLIT` chip); PERFORM pads recall U01…U15 and pad 16 jumps to the edit page.
- [ ] **E10** Undo/Redo (⌘Z / ⇧⌘Z, and SAVE hold on hardware) swaps the active patch back and
      forward — engine, preset, params, FM6/WTABLE/InfeKt patch payload.
- [ ] **E11** HOME's bottom strip is the **pads' legend**: 16 cells in the pads' order, each in the
      colour its LED shows, labelled with what it does. Turn a drawbar, toggle DRIVE / CHORUS /
      REVERB, cycle the Leslie and press an engine's pads on every engine page: the strip follows
      within a frame, and the labels stay readable on bright and dark fills.
- [ ] **E12** WHEEL: HOME **SOUND** is `16' 5 1/3' 8' 4' 2 2/3' REG DRV CHOR` — the 2 2/3' knob is
      there — and **MORE** is `PERC CLICK ROTR LEVEL PAN DLY REV 1'`, with no disabled cell. The
      Leslie pad is solid red at STOP, and breathes amber (slow) / green (fast) once per
      revolution.
- [ ] **E13** **BPM SYNC off**: start the DAW at another tempo (or drag its tempo) — the keyboard's
      tempo does not move and ARP/SLICER keep their own; turn SYNC on and they follow.
- [ ] **E14** **Instant patch-kill**: hold a note or sustain pad with delay/reverb tail, then switch
      patches (same engine and cross-engine, incl. WTABLE/FM6/ANALOG): previous sound and FX tails cut
      immediately before the new patch loads.
- [ ] **E15** **VirusDesk (ANALOG)** & **WavetableDesk (WTABLE)**: all 31 InfeKt-aligned pages +
      16-slot Easy Edit update live without clobbering other pages; 3-tab `WavetableDesk` additive
      drawbars and `.skwt` save/load work cleanly.

## F. Sound parity (keyboard vs plugin, same preset)

Method: hardware phones/line out into the interface, record 4 s; then plugin solo, same preset,
same note and velocity. Compare pitch, level (±1 dB), attack/decay shape, filter sweep, FX tail.

- [ ] **F1** ANALOG: `WARM CHORD`, `BALLAD PAD`, `TALK LEAD` (glide + legato).
- [ ] **F2** **UNISON width** (`SUPER`, `DIST`/detune): hardware and plugin have the same spread
      and level. This is the `SK_UNISON 8` fix — 8 voices on both, not 16.
- [ ] **F3** MONO / LEGATO / POLY: legato does not retrigger; glide time matches; poly voice
      stealing matches at the same note count.
- [ ] **F4** FM6: cartridge patch loads on both, operator envelopes (OP1–OP4 ENV) identical.
- [ ] **F5** PHASE, LOFI, SAMPLE (start/end + audition), VOICE, TRIO, WHEEL, GRAIN, PHYS,
      NOISE — each sounds like its hardware counterpart and its page edits the same
      parameter.
- [ ] **F6** FX: per-track DIST/CHORUS/DLY/REV and global DLY/REVERB/CHORUS; tail lengths match.
- [ ] **F7** Mod matrix: four slots, source/dest/amount behave the same; velocity and aftertouch.
- [ ] **F8** Voice budget: Limited mirrors the device's cost budget (a supersaw pad stops at 12
      voices, a SAMPLE or WHEEL patch plays 48); Unleashed keeps the chord
      and shows `Polyphony won't match the keyboard`.
- [ ] **F9** Fast knob sweeps produce no zipper noise or dropouts (audio-thread hygiene).

## G. Librarian, import/export, projects

- [ ] **G1** DX7 32-voice `.syx` → bay shows 32 rows; drag to librarian stores FM6 patches with
      names; the original dump stays attached.
- [ ] **G2** Virus B/C (or TI) single dump → ANALOG rows; export one row back, name matches.
- [ ] **G3** Export program (`.skp`), export USER bank, re-import both.
- [ ] **G4** USER slots to U100: save, load, favorite, erase.
- [ ] **G5** Project saved on the keyboard loads in the plugin; a project saved in the plugin
      pushes back over the lock; A/B slots keep their own data.
- [ ] **G6** Per-patch glide/voice mode: two patches with different glide times do not leak into
      each other when switching.

## H. Live and HUI

- [ ] **H1** Hold `>` 0.5 s → `ABLETON LIVE`. Script installed, Live surface = StudioKEYS.
- [ ] **H2** Pads and transport reach Live on the **StudioKEYS Live** port; `Face` flips
      Session ↔ Mixer; `Keys` routes the keys to Live and back.
- [ ] **H3** Four faders ride four tracks; eight knobs move the selected device; Mixer shows
      level and pan.
- [ ] **H4** Hold **Fader Bank** 0.5 s → `MACKIE MCU`; four faders + transport/timecode follow.
- [ ] **H5** Unplug: remote commands stop, the synth keeps playing, and a lock survives.
- [ ] **H6** In remote mode the keyboard's own audio is muted; SETTINGS → **REMOTE OUT** on
      restores it. Toggle both ways.

## I. USB audio and console

- [ ] **I1** macOS shows the keyboard as a USB audio input (44.1 or 48 kHz, 16-bit stereo). Record
      two minutes while playing; no dropouts, level matches the line out.
- [ ] **I2** SETTINGS → **USB LEVEL** changes the capture level.
- [ ] **I3** CDC console (optional): `screen /dev/tty.usbmodem* 115200` prints the boot banner.
      USB playback into the keyboard is on too (`SKM_UAC_PLAY=1`): the computer plays through
      the keyboard's output.

## J. Soak

- [ ] **J1** 30 minutes of playing, page switching and lock on/off; no crash, no audio dropout.
- [ ] **J2** OPEN FLAPPY and TETRIS for 5 minutes each, then close: audio returns, UI redraws.
- [ ] **J2b** FLAPPY: every pipe passed scores (+1, the score in the header). MIDI notes from the
      DAW (and the panel keys) flap the bird. TETRIS: hold a piece against either wall and rotate
      it — it never disappears; a note-on drops / moves it by octave.
- [ ] **J3** 20 lock ↔ unlock cycles, including unplug/replug.
- [ ] **J4** Power-cycle after the soak: same patch, same theme, same page.

## Known gaps (do not count as failures)

- Windows/Linux DAW hashes are still placeholders (`host/preset_hash.{win,linux}.sha256`).
- Standalone APP needs full Xcode (`ibtool` absent here).
- AU/CLAP are not built.
- USB audio playback into the keyboard (`SKM_UAC_PLAY`) is on; a DAW can play through it.
- BLE-MIDI is **not in this image**: the codec and the adapter are in `ble_midi.c` behind
  `SKM_BLE_MIDI=0` and its host test is green, but no radio stack is linked, so the BT key still
  answers `BT: NO RADIO YET`. Nothing to test on the bench until `SPACE_BUDGET.md` §15.4 step 1
  produces a number.
- Raw flash dump/write from macOS: not supported by `jl-uboot-tool`.

## If something fails

Capture, in this order: the step number, a photo of the keyboard screen, the DAW's plugin window
(status line), and `~/Library/Logs/DiagnosticReports/*.ips` if the plugin or DAW crashed.
Then `bash host/check_phase1.sh` and `AC79_SDK=~/jl-ref/fw-AC79_AIoT_SDK bash tests/run_tests.sh`
(both were green at this commit) so we know whether the host side reproduces it.

Old backups that still exist if a flash ever goes wrong: `recovery/elite_016/elite_brick_dump.bin`
(full 1 MiB), `btif_usrtrim_C0000.bin`, `restore_0_9D000.bin`.
