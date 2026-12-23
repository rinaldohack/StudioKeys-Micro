# StudioKEYS Live surface protocol (USB cable 1)

Custom MIDI map for StudioKEYS Micro (firmware `sk_live.c`).

All messages on MIDI channel 1 unless noted. Firmware sends; script listens on the **StudioKEYS Live** port.

## Notes (momentary: vel &gt; 0 = down)

| Note | Function |
|------|----------|
| 36–43 | Session: clip pads (2 scenes × 4 tracks). Drum face: drum rack pads |
| 44 | Stop all clips |
| 46 / 47 | Track bank − / + (steps of 4) |
| 48–51 | Mute tracks in bank |
| 52–55 | Solo |
| 56–59 | Arm |
| 60–63 | Select |
| 70 | **PARA** — Session ↔ Mixer face |
| 71 | **SCALE** — Clips ↔ Drum pad face |
| 72 | **GLOBE** — Keys → synth vs armed Live track (notes leave on Performance port) |
| 80 | Play |
| 81 | Stop |
| 82 | Session record |
| 83 | Metronome |
| 84 | Capture MIDI |
| 85 / 86 | Scene − / + |

## CCs

| CC | Function |
|----|----------|
| 21–28 | Relative knobs (64 + Δ): Session = device macros; Mixer = pan 0–3 + send A 0–3 |
| 41–44 | Absolute faders: track volume for bank |

## Feedback (Live → device)

Same note numbers for LED/state. Fader positions on CC 41–44.

SysEx header `F0 7D 53 4B 4D` (`7D` + `SKM`):

- `01 face pad_face bank keys playing recording metro F7` — state
- `02 strip name[8] F7` — track name (strip 0–3)

## Hardware holds

- Hold **&gt;** ≈ 0.5 s — enter/leave Ableton Live (cable 1)
- Hold **Fader Bank** ≈ 0.5 s — enter/leave Mackie MCU (cable 2)

## Mackie MCU (cable 2)

Standard Mackie Control Universal (replaced earlier HUI spec, owner's call). All messages on MIDI channel 0 unless noted:

- **Faders:** pitch bend ch 0–7 (strips 1–8; incoming ch 8 / `0xE8` master and higher ignored). Outbound sends full 10-bit ADC resolution mapped to 14-bit (`(r10 << 4) | (r10 >> 6)`), with ±1 LSB idle deadband.
- **Fader touch:** notes `0x68–0x6F` (strip 1–8) — vel 127 when a physical fader moves, vel 0 after 300 ms idle, on Fader Bank window flip, or on leaving MCU.
- **V-pots:** relative outbound CC `0x10–0x17` (1–63 up, `0x40 + steps` down); host LED ring feedback CC `0x30–0x37` (bit 6 center LED, bits 5–4 mode, bits 3–0 position `0–11`).
- **Strip & transport notes:** rec `0x00–0x07`, solo `0x08–0x0F`, mute `0x10–0x17`, select `0x18–0x1F`, bank `0x2E/0x2F`, channel `0x30/0x31`, transport `0x5B–0x5F` (REW/FF/STOP/PLAY/REC), jog CC `0x3C`.
- **Meters:** channel pressure on ch 0 (`0xD0`) with data byte `(strip << 4) | level` (`0x0–0xC` scaled to `0–127`, `0xE` clip on, `0xF` clip off; `0xD` and non-zero channels ignored).
- **7-segment display:** CC `0x40–0x49` timecode digits right-to-left (`0x40–0x47` assemble `HH:MM:SS:FF`, `0x48–0x49` extension), CC `0x4A–0x4B` assignment digits (right/left). MCU 6-bit charset: `0x30–0x39` = `'0'..'9'`, `0x01–0x1A` = `'A'..'Z'`, `0x20` = space, `0x2D` = `'-'`; bit 6 = dot flag.
- **SysEx:** `F0 00 00 66 14 …` (handshake `0x00–0x03`, backlight `0x0B`, LCD `0x12`, version `0x13/0x14`, all-LEDs-off `0x62` — clears strip lamps, clip flags, and V-pot rings).

Physical faders bank by 4 inside the eight-strip window (Fader Bank tap).
