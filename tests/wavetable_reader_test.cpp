// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
// The Serum-style wavetable WAV reader (plugin/StudioKEYS/WavetableReader.h) on synthetic tables:
// 2048-sample frames, the 64-frame cap (thinned evenly), the "clm " frame size honoured and refused,
// and the error cases. The WAVs are written here with a minimal RIFF writer.
#include "WavetableReader.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int fails;

static void check(const char* what, bool ok)
{
  std::printf("%-70s %s\n", what, ok ? "ok" : "FAIL");
  fails += !ok;
}

static void put32(std::vector<uint8_t>& d, uint32_t v) { for (int i = 0; i < 4; i++) d.push_back((uint8_t)(v >> (8 * i))); }
static void put16(std::vector<uint8_t>& d, uint16_t v) { d.push_back((uint8_t)v); d.push_back((uint8_t)(v >> 8)); }

// a mono 16-bit WAV of `frames` frames, each 2048 samples of a value that says its frame, plus
// `extra` samples after them (a partial last frame), and an optional "clm " chunk with `clm` text
static std::string writeWav(const char* path, uint32_t frames, const char* clm, uint32_t extra = 0)
{
  std::vector<uint8_t> data;
  for (uint32_t f = 0; f < frames; f++)
    for (uint32_t i = 0; i < 2048; i++)
      put16(data, (uint16_t)((f * 4u + (i % 4u)) * 100u));   // within int16 up to 70 frames
  for (uint32_t i = 0; i < extra; i++)
    put16(data, (uint16_t)(10000u + i));
  std::vector<uint8_t> body;
  body.insert(body.end(), {'W', 'A', 'V', 'E'});
  body.insert(body.end(), {'f', 'm', 't', ' '});
  put32(body, 16);
  put16(body, 1);
  put16(body, 1);
  put32(body, 44100);
  put32(body, 44100 * 2);
  put16(body, 2);
  put16(body, 16);
  if (clm)
  {
    const uint32_t n = (uint32_t) std::strlen(clm);
    body.insert(body.end(), {'c', 'l', 'm', ' '});
    put32(body, n);
    body.insert(body.end(), clm, clm + n);
    if (n & 1u)
      body.push_back(0);
  }
  body.insert(body.end(), {'d', 'a', 't', 'a'});
  put32(body, (uint32_t) data.size());
  body.insert(body.end(), data.begin(), data.end());
  std::vector<uint8_t> out;
  out.insert(out.end(), {'R', 'I', 'F', 'F'});
  put32(out, (uint32_t) body.size());
  out.insert(out.end(), body.begin(), body.end());
  FILE* f = std::fopen(path, "wb");
  if (f)
  {
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
  }
  return path;
}

int main()
{
  skwt::Table t;
  std::string err;
  const char* p = "/tmp/wt_test.wav";

  writeWav(p, 4, "<!>2048 10000000 wavetable (from Serum)");
  check("4 frames of 2048 load, the clm frame size accepted", skwt::Load(p, t, err) == 1 && t.frames.size() == 4u);
  check("  each frame is 2048 samples", !t.frames.empty() && t.frames[0].size() == 2048u);
  check("  the frame's samples are its own", !t.frames.empty() && t.frames[1][0] > t.frames[0][0]);

  writeWav(p, 2, nullptr);
  check("no clm chunk: 2048 assumed", skwt::Load(p, t, err) == 1 && t.frames.size() == 2u);

  writeWav(p, 2, nullptr, 1000);   // 2 frames + 1000 samples
  check("a trailing partial frame is kept, zero-filled",
        skwt::Load(p, t, err) == 1 && t.frames.size() == 3u && t.frames[2].size() == 2048u &&
        t.frames[2][999] != 0.f && t.frames[2][1000] == 0.f);

  writeWav(p, 70, nullptr);
  check("70 frames thinned to the 64 cap", skwt::Load(p, t, err) == 1 && t.frames.size() == 64u);
  check("  thinned evenly: frame i is source frame i * 70 / 64",
        t.frames.size() == 64u && t.frames[0][0] == 0.f && t.frames[32][0] == 14000.f / 32768.f &&
        t.frames[63][0] == 27200.f / 32768.f);   // (SkWav normalises to -1..1)

  writeWav(p, 4, "<!>1024 10000000 wavetable");
  check("a stated frame size that is not 2048 is refused", skwt::Load(p, t, err) == 0 && err.find("2048") != std::string::npos);

  check("a missing file is an error", skwt::Load("/tmp/no_such_wt.wav", t, err) == 0 && !err.empty());

  writeWav(p, 2, nullptr);
  skwt::Load(p, t, err);
  skwt::BuildMips(t);
  check("mips: one chain per frame, halving to 16 samples",
        t.mips.size() == 2u && t.mips[0].size() == 7u && t.mips[0][0].size() == 1024u &&
        t.mips[0][1].size() == 512u && t.mips[0][6].size() == 16u);
  {   // a full-rate square wave (a high harmonic): its 1024-sample level has about half its energy
    std::vector<float> sq(2048), lo;
    for (uint32_t i = 0; i < 2048u; i++)
      sq[i] = (i / 2u) % 2u ? 1.f : -1.f;
    lo = skwt::Down(sq);
    double e0 = 0, e1 = 0;
    for (float v : sq) e0 += (double) v * v;
    for (float v : lo) e1 += (double) v * v;
    check("  the half-band low-pass halves the rate and keeps the passband's DC",
          lo.size() == 1024u && e1 > 0 && e1 < e0 * 0.75);
  }

  {   // the playing side on a two-frame table whose frames are constants 0.25 and 0.75
    skwt::Table c;
    c.frames.assign(2, std::vector<float>(2048, 0.f));
    for (float& v : c.frames[0]) v = 0.25f;
    for (float& v : c.frames[1]) v = 0.75f;
    skwt::BuildMips(c);
    skwt::Play pl(c);
    check("play: level 0 at 2048+ samples a cycle, +1 per halving",
          pl.Level(2048) == 0u && pl.Level(1200) == 1u && pl.Level(600) == 2u && pl.Level(17) == 7u);
    check("play: frame 0 is the first frame's constant, frame 1 the second, 0.5 the crossfade",
          pl.Sample(0.3, 0) == 0.25f && pl.Sample(0.3, 1) == 0.75f && pl.Sample(0.3, 0.5) > 0.49f &&
          pl.Sample(0.3, 0.5) < 0.51f);
    check("play: beyond the last frame it clamps", pl.Sample(0.3, 9) == 0.75f);
    check("play: at a mip level the same constant", pl.Sample(0.3, 0.5, 3) > 0.49f && pl.Sample(0.3, 0.5, 3) < 0.51f);
    std::vector<float> ramp(2048);
    for (uint32_t i = 0; i < 2048u; i++) ramp[i] = (float) i;
    skwt::Table rt; rt.frames = {ramp}; skwt::Play rp(rt);
    check("play: the phase interpolates between samples", rp.Sample(0.5 / 2048.0, 0) > 0.49f && rp.Sample(0.5 / 2048.0, 0) < 0.51f);
    check("play: the phase wraps", rp.Sample(1.0 + 10.0 / 2048.0, 0) > 9.99f && rp.Sample(1.0 + 10.0 / 2048.0, 0) < 10.01f);
  }

  {   // the REMAP curves (the guide's descriptions): range, key points and the amount blend
    bool rng = true;
    for (uint32_t c = 0; c < (uint32_t) skwt::Remap::Count; c++)
      for (int i = 0; i < 100; i++)
      {
        const float v = skwt::RemapAt((skwt::Remap) c, i / 100.f);
        rng &= v >= 0.f && v < 1.001f;
      }
    check("remap: every curve stays in 0..1", rng);
    check("remap: SQUARE steps alternate, BLACK jumps once, FLAT holds",
          skwt::RemapAt(skwt::Remap::R8Sqr, 0.01f) == 0.f && skwt::RemapAt(skwt::Remap::R8Sqr, 0.07f) == 1.f &&
          skwt::RemapAt(skwt::Remap::Black, 0.4f) == 0.f && skwt::RemapAt(skwt::Remap::Black, 0.6f) == 1.f &&
          skwt::RemapAt(skwt::Remap::Flat, 0.77f) == 0.5f);
    check("remap: 2SAW is two rising ramps, 2SIN bends around a sine",
          skwt::RemapAt(skwt::Remap::S2Saw, 0.25f) < 0.51f && skwt::RemapAt(skwt::Remap::S2Saw, 0.24f) <
          skwt::RemapAt(skwt::Remap::S2Saw, 0.26f) && skwt::RemapAt(skwt::Remap::Sin1, 0.25f) > 0.25f);
    check("remap: HOLD keeps the middle, 4DOWN goes back, CHIRP starts slow",
          skwt::RemapAt(skwt::Remap::Hold, 0.5f) == 0.5f && skwt::RemapAt(skwt::Remap::Down4, 0.1f) > 0.5f &&
          skwt::RemapAt(skwt::Remap::Chirp, 0.1f) < 0.1f);
    check("remap: REVERSE reads the cycle backwards",
          std::abs(skwt::RemapAt(skwt::Remap::Reverse, 0.25f) - 0.75f) < 1e-6f);
    check("remap: the harmonic cap is 1 at amount 0, deeper for a repeating curve",
          skwt::WarpHarmCap(skwt::Remap::S8Saw, 0.f) == 1u && skwt::WarpHarmCap(skwt::Remap::S8Saw, 1.f) == 7u &&
          skwt::WarpHarmCap(skwt::Remap::Sin3, 1.f) == 2u && skwt::WarpHarmCap(skwt::Remap::Reverse, 1.f) == 1u);
    {   // every remap stays in 0..1 over the cycle
      bool ok = true;
      for (uint32_t c = 0; c < (uint32_t) skwt::Remap::Count; c++)
        for (int i = 0; i < 64; i++) {
          const float y = skwt::RemapAt((skwt::Remap) c, i / 64.f);
          ok &= y >= 0.f && y <= 1.f;
        }
      check("remap: every curve stays in 0..1", ok);
    }
    check("remap: amount 0 is the plain position, 1 the curve, half between",
          skwt::RemapWarp(skwt::Remap::Black, 0.f, 0.3f) == 0.3f &&
          skwt::RemapWarp(skwt::Remap::Black, 1.f, 0.3f) == 0.f &&
          skwt::RemapWarp(skwt::Remap::Black, 0.5f, 0.3f) > 0.14f && skwt::RemapWarp(skwt::Remap::Black, 0.5f, 0.3f) < 0.16f);
  }

  {   // the osc: a 100 Hz sine table at 44.1 kHz renders a near-sine; the filter takes the top off
    skwt::Table sn;
    sn.frames.assign(1, std::vector<float>(2048));
    for (uint32_t i = 0; i < 2048u; i++) sn.frames[0][i] = (float) std::sin(2 * 3.14159265358979 * i / 2048.0);
    skwt::BuildMips(sn);
    skwt::Play pl(sn);
    skwt::Osc o;
    double e = 0;
    float mx = 0;
    for (int i = 0; i < 4410; i++) {
      const float v = o.Tick(pl, 100.0 / 44100.0, skwt::Remap::Flat, 0.f, 1.f, 0.2f);
      e += (double) v * v;
      mx = v > mx ? v : mx;
    }
    const double rms = std::sqrt(e / 4410.0);
    check("osc: a sine table at 100 Hz renders (rms about 1/sqrt 2, peak about 1)",
          rms > 0.6 && rms < 0.75 && mx > 0.9f && mx < 1.05f);
    check("  the phase wrapped (a bounded signal, no drift)", std::abs(o.phase) < 1.0);
    {   // the filter: a closed cutoff keeps the low content, an open one passes more of a bright wave
      skwt::Table sq;
      sq.frames.assign(1, std::vector<float>(2048));
      for (uint32_t i = 0; i < 2048u; i++) sq.frames[0][i] = i < 1024u ? 1.f : -1.f;
      skwt::BuildMips(sq);
      skwt::Play ps(sq);
      skwt::Osc a, b;
      double ea = 0, eb = 0;
      for (int i = 0; i < 4096; i++) {
        const float va = a.Tick(ps, 220.0 / 44100.0, skwt::Remap::Flat, 0.f, 0.05f, 0.f);
        const float vb = b.Tick(ps, 220.0 / 44100.0, skwt::Remap::Flat, 0.f, 1.f, 0.f);
        ea += (double) va * va;
        eb += (double) vb * vb;
      }
      check("  the filter: a low cutoff keeps less of a square's energy than an open one", ea < eb);
    }
  }

  {   // the mod matrix: 16 slots, the sources, amount, bipolar fold, curves and the aux
    skwt::ModValues in;
    in.v[(size_t) skwt::Source::Lfo1] = 0.5f;
    in.v[(size_t) skwt::Source::ModWheel] = 1.0f;
    in.v[(size_t) skwt::Source::Velocity] = 0.25f;
    skwt::ModSlot s;
    check("matrix: 16 slots, ANALOG-like source list from the guide", skwt::kMatrixSlots == 16u &&
          (uint32_t) skwt::Source::Count == 25u && skwt::Source::Lfo1 != skwt::Source::Lfo2);
    s.src = skwt::Source::ModWheel; s.amount = 1.f;
    check("matrix: a unipolar source passes as it is", skwt::ModRun(s, in) == 1.f);
    s.src = skwt::Source::Lfo1;
    check("matrix: -1..1 folded to 0..1 when not bipolar", skwt::ModRun(s, in) == 0.75f);
    s.bipolar = true;
    check("matrix: bipolar keeps the sign", skwt::ModRun(s, in) == 0.5f);
    s.amount = 0.5f;
    check("matrix: the amount scales", skwt::ModRun(s, in) == 0.25f);
    s.aux = skwt::Source::Velocity;
    check("matrix: an aux source scales it", std::abs(skwt::ModRun(s, in) - 0.0625f) < 1e-6f);
    s.auxInvert = true;
    check("matrix: an inverted aux negates it", skwt::ModRun(s, in) == -0.0625f);
    s.aux = skwt::Source::Count; s.amount = 1.f; s.bipolar = false;
    {   // a bipolar source with a curve keeps its sign, the curve on its magnitude
      skwt::ModValues bv;
      bv.v[(size_t) skwt::Source::Lfo1] = -0.5f;
      skwt::ModSlot bs;
      bs.src = skwt::Source::Lfo1;
      bs.bipolar = true;
      bs.curve = 1;
      bs.amount = 1.f;
      const float y = skwt::ModRun(bs, bv);
      check("matrix: a negative source keeps its sign under a curve", y < 0.f && std::abs(y + 0.25f) < 1e-6f);
    }
    check("matrix: the exp curve starts slow, the S curve is symmetric",
          skwt::ModCurve(1, 0.25f) < 0.25f && std::abs(skwt::ModCurve(2, 0.5f) - 0.5f) < 1e-6f &&
          std::abs(skwt::ModCurve(2, 0.25f) + skwt::ModCurve(2, 0.75f) - 1.f) < 1e-6f);
  }

  {   // the voice: two oscs + sub through one filter, the amp envelope shaping the block
    skwt::Table sn;
    sn.frames.assign(1, std::vector<float>(2048));
    for (uint32_t i = 0; i < 2048u; i++) sn.frames[0][i] = (float) std::sin(2 * 3.14159265358979 * i / 2048.0);
    skwt::BuildMips(sn);
    skwt::Play pl(sn);
    static float buf[2048];
    skwt::Voice v;
    v.slots[0].src = skwt::Source::Lfo1; v.slots[0].amount = 0.05f;
    v.NoteOn();
    v.Render(pl, pl, buf, 2048, 44100.f, 220.0 / 44100.0, 330.0 / 44100.0, 0.5f, 0.3f);
    float pk = 0; double e = 0;
    for (float x : buf) { pk = x > pk ? x : pk; e += (double) x * x; }
    check("voice: renders a block (a signal, bounded)", pk > 0.05f && pk < 4.f && e > 0.0);
    check("  the amp envelope rose and is in its decay/sustain", v.amp.level > 0.f && v.amp.stage != skwt::Adsr::Idle);
    v.NoteOff();
    for (int i = 0; i < 40; i++) v.Render(pl, pl, buf, 2048, 44100.f, 220.0 / 44100.0, 330.0 / 44100.0, 0.5f, 0.3f);
    check("  after the release the envelope is idle", v.amp.stage == skwt::Adsr::Idle && v.amp.level == 0.f);
  }

  {   // MONO's held-note stack: the top held key comes back when one is let go
    skwt::Voice::SharedEnv sh;                      // the patch's state, shared by the voices
    skwt::Voice v60, v64, v67;                       // like the pool: a voice per key
    v60.shEnv = v64.shEnv = v67.shEnv = &sh;
    v60.note = 60; v60.NoteOn();
    v64.note = 64; v64.NoteOn();
    v67.note = 67; v67.NoteOn();
    v67.NoteOff();                                  // 67 up: 64 is the top again
    const int a1 = skwt::Voice::TopHeld(&sh);
    v64.NoteOff();
    const int a2 = skwt::Voice::TopHeld(&sh);
    v60.NoteOff();
    check("voice: the held-note stack returns to the next key",
          a1 == 64 && a2 == 60 && skwt::Voice::TopHeld(&sh) == 0);
  }
  {   // WT POS (posBase): the table position is a voice control, not only the matrix's job
    skwt::Table tf;
    tf.frames.assign(2, std::vector<float>(2048, 0.5f));
    for (uint32_t i = 0; i < 2048u; i++) tf.frames[1][i] = -0.5f;   // frame 1 is the inverse
    skwt::BuildMips(tf);
    skwt::Play pl(tf);
    static float f0[256], f1[256];
    skwt::Voice w;
    w.NoteOn();
    w.Render(pl, pl, f0, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
    w.posBase = 1.f;                               // the second frame, no matrix slot
    w.NoteOn();
    w.Render(pl, pl, f1, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
    check("voice: WT POS (posBase) selects the frame (frame 1 inverts frame 0)",
          std::abs(f0[100]) > 1e-3f && f0[100] * f1[100] < 0.f);
  }

  {   // the voice's WARP / AMOUNT / LEVEL (the osc page's other knobs)
    skwt::Table ts;
    ts.frames.assign(1, std::vector<float>(2048));
    for (uint32_t i = 0; i < 2048u; i++) ts.frames[0][i] = (float) (i / 2048.0);   // a ramp
    skwt::Play pl(ts);
    static float plain[256], warped[256], quiet[256];
    auto render = [&](skwt::Voice& w, float* out) {
      w.NoteOn();
      w.Render(pl, pl, out, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
    };
    skwt::Voice w;
    render(w, plain);
    w = skwt::Voice();
    w.warp = skwt::Remap::Reverse; w.warpAmt = 1.f;
    render(w, warped);
    w = skwt::Voice();
    w.oscLevel = 0.25f;
    render(w, quiet);
    double dw = 0, ep = 0, eq = 0;
    for (int i = 32; i < 256; i++) {              // past the attack: WARP changes the block, LEVEL scales it
      dw += std::abs(warped[i] - plain[i]);
      ep += (double) plain[i] * plain[i];
      eq += (double) quiet[i] * quiet[i];
    }
    check("voice: WARP reads the curve, AMOUNT blends, LEVEL scales the oscs",
          dw > 0.05 && ep > 0 && eq < ep * 0.5);
    {   // VOICES / DETUNE: four spread copies differ from one, in one bounded signal
      static float uni[256];
      skwt::Voice uw;
      uw.a.voices = 4; uw.a.detune = 0.3f;
      uw.NoteOn();
      uw.Render(pl, pl, uni, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
      bool bounded = true, differs = false;
      for (int i = 0; i < 256; i++) {
        bounded &= uni[i] > -4.f && uni[i] < 4.f;
        differs |= uni[i] != plain[i];
      }
      check("voice: 4 unison voices with detune change the sound and stay bounded", bounded && differs);
      {   // BLEND 1 is the centre voice alone: it differs from the spread average
        static float bl[256];
        skwt::Voice bw;
        bw.a.voices = 4; bw.a.detune = 0.3f; bw.a.blend = 1.f;
        bw.NoteOn();
        bw.Render(pl, pl, bl, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
        bool d2 = false;
        for (int i = 0; i < 256; i++) d2 |= bl[i] != uni[i];
        check("voice: BLEND pulls toward the centre voice", d2);
      }
      {   // WIDTH: with unison copies the right channel differs from the left
        static float wl[256], wr[256];
        skwt::Voice ww;
        ww.a.voices = 4; ww.a.detune = 0.3f; ww.a.width = 1.f;
        ww.outR = wr;
        ww.NoteOn();
        ww.Render(pl, pl, wl, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
        bool d3 = false;
        for (int i = 0; i < 256; i++) d3 |= wl[i] != wr[i];
        check("voice: WIDTH spreads the unison copies across the pair", d3);
      }
      {   // the voice-control step's PAN and TUNE reach the render (VOICING pages 3-4)
        static float sl[256], st2[256], sr[256];
        skwt::Voice sv;
        sv.NoteOn();
        sv.Render(pl, pl, sl, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
        skwt::Voice sv2;
        sv2.steps[0].tune = 12.f;                    // an octave up on the first step
        sv2.nSteps = 1;
        sv2.NoteOn();
        sv2.Render(pl, pl, st2, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
        static float pl3[256];
        skwt::Voice sv3;
        sv3.steps[0].pan = 1.f;                      // hard right on the first step
        sv3.outR = sr;
        sv3.nSteps = 1;
        sv3.NoteOn();
        sv3.Render(pl, pl, pl3, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
        bool pt = false, pp = false;
        for (int i = 0; i < 256; i++) {
          pt |= st2[i] != sl[i];
          pp |= std::abs(sr[i]) > std::abs(pl3[i]);  // hard right: the right channel is louder
        }
        check("voice: the step's TUNE shifts the pitch, its PAN moves the pair", pt && pp);
        {   // RAND CUT / TUN / PAN / VOL: with amounts set a note gets offsets, which the render uses
          static float rl[256], rr[256];
          skwt::Voice rw2;
          rw2.randAmount[0] = rw2.randAmount[1] = rw2.randAmount[2] = rw2.randAmount[3] = 0.5f;
          rw2.outR = rr;
          rw2.NoteOn();
          const bool got = (rw2.rndTune != 0.f || rw2.rndPan != 0.f || rw2.rndVol != 0.f || rw2.rndCut != 0.f);
          rw2.Render(pl, pl, rl, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
          bool chan = false;
          for (int i = 0; i < 256; i++) chan |= rr[i] != rl[i];
          check("voice: the per-note random offsets are drawn and reach the render", got && chan);
        }
        {   // STEREO spreads the cutoff: the right channel differs from the left
          static float str[256];
          skwt::Voice stv;
          stv.stereo = 1.f;
          stv.outR = str;
          stv.NoteOn();
          stv.Render(pl, pl, pl3, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.3f, 0.5f);
          bool sd = false;
          for (int i = 0; i < 256; i++) sd |= str[i] != pl3[i];
          check("voice: STEREO spreads the cutoff between the channels", sd);
        }
      }
      {   // ENV 2 / ENV 3 shared: two voices on one state advance it once between them, and it
          // releases only when the last key lifts
        static float sb[256];
        skwt::Voice::SharedEnv se;
        skwt::Voice v1, v2;
        v1.shEnv = &se;
        v2.shEnv = &se;
        v1.NoteOn();
        v2.NoteOn();
        v1.Render(pl, pl, sb, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
        const float lv = se.env2.level;
        {   // LEGATO over another note (poly): no env restart, the amp starts at sustain
          skwt::Voice v3;
          v3.shEnv = &se;
          v3.legato = true;
          se.env2.level = 0.4f;                       // a level a restart would reset
          se.env2.Tick(1.f);                          // mid-attack, so a restart would show as Attack
          const skwt::Adsr::Stage before = se.env2.stage;
          v3.NoteOn();
          check("  LEGATO over another note: the shared envs go on, the amp starts at sustain",
                se.env2.stage == before &&
                v3.amp.stage == skwt::Adsr::Sustain);
          v3.NoteOff();
        }
        v1.NoteOff();
        v1.NoteOff();                                // a second release must not free v2's hold
        const bool stillHeld = se.env2.stage != skwt::Adsr::Release && se.held == 1u;
        v2.NoteOff();
        check("env2/3 shared: one state for the voices, released by the last key",
              se.held == 0u && lv > 0.f && stillHeld && se.env2.stage == skwt::Adsr::Release);
      }
      {   // RANGE scales the detune: 0 collapses the copies onto the centre
        static float rg[256];
        skwt::Voice rw;
        rw.a.voices = 4; rw.a.detune = 0.3f; rw.a.range = 0.f;
        rw.NoteOn();
        rw.Render(pl, pl, rg, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
        bool d4 = false;
        for (int i = 0; i < 256; i++) d4 |= rg[i] != uni[i];
        check("voice: RANGE 0 collapses the unison spread", d4);
      }
    }
    {   // OCT/SEMI/FINE move the pitch; PAN splits the pair; PHASE RAND starts off zero
      static float up[256], ur[256];
      skwt::Voice tw;
      tw.oct = 1;                                   // an octave up
      tw.NoteOn();
      tw.Render(pl, pl, up, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
      float d = 0;
      for (int i = 0; i < 256; i++) d += std::abs(up[i] - plain[i]);
      check("voice: OCT raises the pitch (the block differs)", d > 0.05f);
      skwt::Voice pw;
      pw.pan = 1.f;                                 // hard right
      pw.outR = ur;
      pw.NoteOn();
      pw.Render(pl, pl, up, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
      float el = 0, er = 0;
      for (int i = 0; i < 256; i++) { el += std::abs(up[i]); er += std::abs(ur[i]); }
      check("voice: PAN hard right silences the left channel", el < 1e-6f && er > 0.01f);
      skwt::Voice pr;
      pr.phaseRand = true;
      pr.NoteOn();
      check("voice: PHASE RAND starts the oscs off zero", pr.a.phase != 0.0 || pr.b.phase != 0.0);
      {   // the B-coupled warps: each changes the osc's read, and 0 amount does not
        skwt::Table bt;
        bt.frames.assign(1, std::vector<float>(skwt::kFrame));
        for (uint32_t i = 0; i < skwt::kFrame; i++)
          bt.frames[0][i] = std::sin(6.2831853f * (float) i / (float) skwt::kFrame);
        skwt::Play bp(bt);
        skwt::Osc o0;
        o0.phase = 0.3;
        const float plain = o0.Tick(bp, 0.01, skwt::Remap::Flat, 0.f, 1.f, 0.f, 0.5f);
        bool all = plain != 0.f;
        for (uint8_t k = (uint8_t) skwt::Osc::BPhaseDistort; k < (uint8_t) skwt::Osc::BWarpCount; k++) {
          skwt::Osc oa, ob;
          oa.phase = ob.phase = 0.3;
          oa.bWarp = (skwt::Osc::BWarp) k; oa.bWarpAmt = 1.f;
          ob.bWarp = (skwt::Osc::BWarp) k; ob.bWarpAmt = 0.f;
          const float with = oa.Tick(bp, 0.01, skwt::Remap::Flat, 0.f, 1.f, 0.f, 0.5f);
          const float without = ob.Tick(bp, 0.01, skwt::Remap::Flat, 0.f, 1.f, 0.f, 0.5f);
          all &= without == plain && with != without;
        }
        check("osc: every B-coupled warp changes the read, 0 amount does not", all);
      }
    }
    {   // NOISE + COLOR: the noise adds energy, and more COLOR is brighter (more sample-to-sample moves)
      static float nb[256];
      auto noiseRun = [&](float col, double& e, double& rough) {
        skwt::Voice nv;
        nv.noiseLevel = 0.5f; nv.noiseColor = col;
        nv.NoteOn();
        nv.Render(pl, pl, nb, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
        e = 0; rough = 0;
        for (int i = 1; i < 256; i++) { e += (double) nb[i] * nb[i]; rough += std::abs(nb[i] - nb[i - 1]); }
      };
      double eDark, rDark, eBright, rBright;
      noiseRun(0.f, eDark, rDark);
      noiseRun(1.f, eBright, rBright);
      check("voice: NOISE adds energy, COLOR brightens it", eDark > 0 && rBright > rDark * 1.5);
      {   // the seven colours are all bounded, and each differs from white
        static float nw[256], nc[256];
        bool ok = true, differ = true;
        for (uint8_t kd = 0; kd < (uint8_t) skwt::Voice::NoiseCount; kd++) {
          skwt::Voice cv;
          cv.kind = (skwt::Voice::NoiseKind) kd;
          cv.noiseLevel = 0.5f; cv.noiseColor = 0.5f;
          cv.NoteOn();
          cv.Render(pl, pl, nc, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
          for (int i = 0; i < 256; i++) ok &= std::abs(nc[i]) < 10.f;   // the target signal is ~+-8; a colour is not a hot one
          if (kd == 0)
            std::memcpy(nw, nc, sizeof nw);
          else {
            bool d = false;
            for (int i = 0; i < 256; i++) d |= nc[i] != nw[i];
            differ &= d;
          }
        }
        check("voice: the seven noise colours are bounded and differ from white", ok && differ);
      }
    }
    {   // SUB OCT: an octave down halves the sub's phase step (the block changes)
      static float s0[256], s1[256];
      skwt::Voice sw;
      sw.subLevel = 0.5f;
      sw.NoteOn();
      sw.Render(pl, pl, s0, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
      sw = skwt::Voice();
      sw.subLevel = 0.5f; sw.subOct = -1;
      sw.NoteOn();
      sw.Render(pl, pl, s1, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f);
      bool d = false;
      for (int i = 0; i < 256; i++) d |= s0[i] != s1[i];
      check("voice: SUB OCT moves the sub's pitch", d);
    }
    {   // FILTER page 3: B routed around the filter changes the block (its signal skips the LP)
      static float fa[256], fb2[256];
      skwt::Voice fv;
      fv.NoteOn();
      fv.Render(pl, pl, fa, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.2f, 0.5f);
      fv = skwt::Voice();
      fv.filterB = false;                            // OSC B joins after the filter
      fv.NoteOn();
      fv.Render(pl, pl, fb2, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.2f, 0.5f);
      bool d = false;
      for (int i = 0; i < 256; i++) d |= fa[i] != fb2[i];
      check("voice: the filter's A/B/N/S routing changes the block", d);
    }
    {   // FILTER page 1-2: DRIVE, MIX, KEY TRK
      static float fa[256], fd[256], fm[256], fk[256];
      skwt::Voice rv;
      rv.NoteOn();
      rv.Render(pl, pl, fa, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.3f, 0.2f);
      skwt::Voice dv;
      dv.drive = 0.8f;
      dv.NoteOn();
      dv.Render(pl, pl, fd, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.3f, 0.2f);
      skwt::Voice mv;
      mv.filterMix = 0.f;                            // all dry
      mv.NoteOn();
      mv.Render(pl, pl, fm, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.3f, 0.2f);
      skwt::Voice kv;
      kv.keyTrack = 1.f; kv.note = 96;               // a high note opens the cutoff
      kv.NoteOn();
      kv.Render(pl, pl, fk, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.3f, 0.2f);
      bool dd = false, md = false, kd = false;
      for (int i = 0; i < 256; i++) {
        dd |= fd[i] != fa[i];
        md |= fm[i] != fa[i];
        kd |= fk[i] != fa[i];
      }
      check("voice: DRIVE, MIX and KEY TRK each change the block", dd && md && kd);
      {   // FAT biases the resonance: the two ends of its knob differ
        static float f0[256], f1[256];
        skwt::Voice fv;
        fv.fat = 0.f;
        fv.NoteOn();
        fv.Render(pl, pl, f0, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.4f, 0.9f);
        fv = skwt::Voice();
        fv.fat = 1.f;
        fv.NoteOn();
        fv.Render(pl, pl, f1, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.4f, 0.9f);
        bool fd = false;
        for (int i = 0; i < 256; i++) fd |= f0[i] != f1[i];
        check("voice: FAT changes the resonant character", fd);
      }
    }
    {   // the matrix's newer destinations: WARP, RES, SUB, NOISE each move the block
      static float ref[256], md[256];
      skwt::Voice rv;
      rv.warp = skwt::Remap::Reverse; rv.subLevel = 0.3f; rv.noiseLevel = 0.3f;
      rv.NoteOn();
      rv.Render(pl, pl, ref, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.5f, 0.3f);
      const skwt::Dst ds[4] = {skwt::Dst::Warp, skwt::Dst::Res, skwt::Dst::Sub, skwt::Dst::Noise};
      bool all = true;
      for (int k = 0; k < 4; k++) {
        skwt::Voice mv2;
        mv2.warp = skwt::Remap::Reverse; mv2.subLevel = 0.3f; mv2.noiseLevel = 0.3f;
        mv2.slots[0].src = skwt::Source::Fixed;
        mv2.slots[0].dst = ds[k];
        mv2.slots[0].amount = 0.5f;
        mv2.NoteOn();
        mv2.Render(pl, pl, md, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 0.5f, 0.3f);
        bool d = false;
        for (int i = 0; i < 256; i++) d |= md[i] != ref[i];
        all &= d;
      }
      check("voice: the matrix's WARP / RES / SUB / NOISE destinations each move the block", all);
    }
    {   // the AUX source's curve and invert: both change what the aux scales the slot by
      skwt::ModValues val;
      val.v[(size_t) skwt::Source::Fixed] = 1.f;
      val.v[(size_t) skwt::Source::Macro1] = 0.5f;
      skwt::ModSlot sl;
      sl.src = skwt::Source::Fixed;
      sl.aux = skwt::Source::Macro1;
      sl.amount = 1.f;
      const float plain = skwt::ModRun(sl, val);
      sl.auxCurve = 1;
      const float curved = skwt::ModRun(sl, val);
      sl.auxInvert = true;
      const float inv = skwt::ModRun(sl, val);
      {   // the macro target list: each slot a macro's source lands in its list, capped
        skwt::Voice mvv;
        mvv.slots[0].src = skwt::Source::Macro2; mvv.slots[0].dst = skwt::Dst::Cutoff;
        mvv.slots[1].src = skwt::Source::Macro2; mvv.slots[1].dst = skwt::Dst::Warp;
        mvv.slots[2].src = skwt::Source::Macro1; mvv.slots[2].dst = skwt::Dst::Pitch;
        mvv.ScanMacroTargets();
        {   // LFO DEST / AMOUNT: none first, the assign takes a free slot, a second edit reuses it
          skwt::Voice lv;
          const int none = lv.LfoDest(1);
          const int k1 = lv.LfoAssign(1, skwt::Dst::Warp, 0.4f);
          const int back = lv.LfoDest(1);
          const int k2 = lv.LfoAssign(1, skwt::Dst::Res, 0.2f);
          check("lfo dest: none reports -1, an assign takes a free slot and later edits reuse it",
                none == -1 && k1 >= 0 && back == k1 && k2 == k1 &&
                lv.slots[k1].dst == skwt::Dst::Res && lv.slots[k1].amount == 0.2f);
        }
        {   // the macro CCs (16-19): each sets its macro, clamped; other CCs are ignored
          skwt::Voice mc;
          const bool took = mc.Cc(17, 0.6f) && mc.Cc(19, 2.f);
          check("macros: CC 16-19 set MACRO 1-4 (clamped), others are ignored",
                took && mc.macros[1] == 0.6f && mc.macros[3] == 1.f && mc.macros[0] == 0.f && !mc.Cc(1, 0.5f));
          check("cc sources: CC2 sets BREATH and CC5 GLIDE (the matrix sources)",
                mc.Cc(2, 0.3f) && mc.Cc(5, 0.7f) && mc.breath == 0.3f && mc.cc5Glide == 0.7f);
        }
        check("macro targets: the slots a macro feeds are listed per macro",
              mvv.nMacroTargets[1] == 2u && mvv.macroTargets[1][0] == skwt::Dst::Cutoff &&
              mvv.macroTargets[1][1] == skwt::Dst::Warp && mvv.nMacroTargets[0] == 1u &&
              mvv.macroTargets[0][0] == skwt::Dst::Pitch && mvv.nMacroTargets[3] == 0u);
      }
      check("matrix: the AUX source's curve and invert both apply",
            std::abs(plain - 0.5f) < 1e-6f && std::abs(curved - 0.25f) < 1e-6f && inv == -0.25f);   // inverted: the sign flips
    }
  }

  {   // the LFO modes: FREE keeps running, RETRIG restarts with a note, ENVELOPE runs once
    skwt::Lfo f, r, e;
    f.mode = skwt::Lfo::Free; r.mode = skwt::Lfo::Retrig; e.mode = skwt::Lfo::Envelope;
    f.rate = r.rate = e.rate = 1000.f;
    for (int i = 0; i < 30; i++) { f.Tick(44100.f); r.Tick(44100.f); e.Tick(44100.f); }
    const double fp = f.phase;
    f.NoteOn(); r.NoteOn(); e.NoteOn();
    check("lfo: FREE keeps its phase on a note, RETRIG restarts, ENVELOPE restarts",
          f.phase == fp && r.phase == 0.0 && e.phase == 0.0 && !e.done);
    for (int i = 0; i < 200; i++) e.Tick(44100.f);
    check("  ENVELOPE stops at the end of its cycle, the others keep cycling",
          e.done && e.phase == 1.0 && !r.done);
    for (int i = 0; i < 40; i++) r.Tick(44100.f);
    check("  RETRIG wraps back around", r.phase < 1.0);
    {   // SMOOTH and DEPTH (page 4): depth scales the output, smooth shrinks the step-to-step change
      skwt::Lfo raw, sm, dp;
      raw.rate = sm.rate = dp.rate = 200.f;
      sm.smooth = 0.999f;                            // a heavy one-pole: the step changes shrink a lot
      dp.depth = 0.5f;
      double rawJump = 0, smJump = 0;
      float rawPrev = 0, smPrev = 0;
      bool dpHalf = true;
      for (int i = 0; i < 200; i++) {
        const float a = raw.Tick(44100.f), b = sm.Tick(44100.f), c = dp.Tick(44100.f);   // all three together: same phase
        if (i == 0) { rawPrev = a; smPrev = b; }
        rawJump += std::abs(a - rawPrev);
        smJump += std::abs(b - smPrev);
        rawPrev = a; smPrev = b;
        dpHalf &= std::abs(c * 2.f - a) < 1e-5f;       // depth 0.5 is half the raw shape at the same phase
      }
      check("lfo: SMOOTH flattens the steps, DEPTH scales the output", smJump < rawJump * 0.5 && dpHalf);
    }
    {   // BPM: at 120 bpm a beat is 0.5 s: a 1-beat length is 2 Hz (half a cycle in 11025 samples)
      skwt::Lfo bs;
      bs.bpm = 120.f; bs.rateLen = 1.f;
      for (int i = 0; i < 11025; i++) bs.Tick(44100.f);
      const double half = bs.phase;
      skwt::Lfo bh;
      bh.bpm = 120.f; bh.rateLen = 0.5f;            // twice as fast
      for (int i = 0; i < 11025; i++) bh.Tick(44100.f);
      check("lfo: BPM sync - one beat at 120 bpm is half a cycle in half a second, half a beat is a cycle",
            std::abs(half - 0.5) < 0.01 && bh.phase < 0.05);
    }
    {   // PHASE: a RETRIG LFO restarts from the set phase, not zero
      skwt::Lfo rr;
      rr.mode = skwt::Lfo::Retrig;
      rr.phaseStart = 0.25;
      rr.NoteOn();
      check("lfo: PHASE sets where a RETRIG LFO restarts", std::abs(rr.phase - 0.25) < 1e-9);
      {   // BIPOLAR off folds the output to 0..1
        skwt::Lfo ub, bp2;
        ub.bipolar = false;
        bool ok01 = true, diff = false;
        for (int i = 0; i < 300; i++) {
          const float a = ub.Tick(44100.f), b = bp2.Tick(44100.f);
          ok01 &= a >= 0.f && a <= 1.f;
          diff |= a != b;
        }
        check("lfo: BIPOLAR off keeps the output in 0..1 (and differs from bipolar)", ok01 && diff);
      }
    }
    {   // DRAW: a point list replaces the four-point shape, and a curve bends a segment
      skwt::Lfo dr;
      dr.pts[0] = {0.f, 0.f, 0.f};
      dr.pts[1] = {0.5f, 1.f, 0.f};
      dr.pts[2] = {1.f, 0.f, 0.f};
      dr.nPoints = 3;
      const float mid1 = dr.Shape(0.25f), pk = dr.Shape(0.5f);
      dr.pts[0].curve = 1.f;                     // the first segment bends
      const float mid2 = dr.Shape(0.25f);
      check("lfo: DRAW uses the points (peak at its point), CURVE bends the segment",
            std::abs(mid1 - 0.5f) < 1e-5f && std::abs(pk - 1.f) < 1e-5f && mid2 != mid1);
      {   // the DRAW editing: add (between its neighbours), delete (ends stay), X clamped
        skwt::Lfo ed;
        ed.pts[0] = {0.f, 0.f, 0.f};
        ed.pts[1] = {1.f, 0.f, 0.f};
        ed.nPoints = 2;
        const int added = ed.AddPoint(0);
        const float midX = ed.pts[1].x;
        ed.MovePointX(1, 0.9f);
        const float afterMove = ed.pts[1].x;
        ed.MovePointX(1, 2.f);                        // clamped below the last point
        const float clamped = ed.pts[1].x;
        ed.DelPoint(1);
        ed.DelPoint(0);                              // an end: refused
        ed.MovePointY(1, 2.f);                        // clamped to 1
        const float py = ed.pts[1].y;
        check("lfo: POINT Y sets the point's level (clamped)", py == 1.f && ed.selPoint == 0u);
        check("lfo: DRAW add / delete / X clamp",
              added == 1 && std::abs(midX - 0.5f) < 1e-6f && std::abs(afterMove - 0.9f) < 1e-6f &&
              clamped < ed.pts[1].x + 1.f && ed.nPoints == 2u);
      }
    }
    {   // RATE steps through the 43 synced lengths, wrapping
      skwt::Lfo rs;
      rs.rateLen = 1.f;
      rs.StepRate(+1);
      const float fwd = rs.rateLen;              // 1 beat -> 0.75
      rs.rateLen = 1.f;
      rs.StepRate(-1);
      const float back = rs.rateLen;             // 1 beat -> 1.5
      rs.rateLen = skwt::Lfo::kLens[42];
      rs.StepRate(+1);
      const float wrap = rs.rateLen;             // the last -> the first
      check("lfo: RATE steps the synced lengths (and wraps)",
            std::abs(fwd - 0.75f) < 1e-6f && std::abs(back - 1.5f) < 1e-6f &&
            std::abs(wrap - skwt::Lfo::kLens[0]) < 1e-6f);
    }
  }

  {   // the LFO's shape: SKEW moves the peak, START/PEAK/END its levels, RANDOM steps or glides
    skwt::Lfo s;
    s.rate = 1000.f;
    bool pk = s.Shape(0.5f) >= s.Shape(0.25f) && s.Shape(0.5f) >= s.Shape(0.75f), ends;
    s.skew = 0.25f;
    pk = pk && s.Shape(0.25f) > s.Shape(0.3f) && s.Shape(0.24f) < s.Shape(0.25f);
    check("lfo shape: the peak sits at SKEW, the plain sine at half a cycle", pk);
    s.start = -0.5f; s.end = 0.5f; s.peak = 1.f;
    ends = std::abs(s.Shape(0.f) - (-0.5f)) < 1e-6f && std::abs(s.Shape(0.9999f) - 0.5f) < 1e-3f;
    check("  START and END are the levels at the cycle's two ends", ends);
    skwt::Lfo r1, r2;
    r1.random = r2.random = skwt::Lfo::Sh;
    r1.seed = r2.seed = 7;
    r1.NoteOn(); r2.NoteOn();
    bool same = true, held = true, bounded = true;
    for (int i = 0; i < 500; i++)
    {
      const float a = r1.Tick(44100.f), b = r2.Tick(44100.f);
      same &= a == b;
      bounded &= a >= -1.f && a <= 1.f;
      if (i > 0 && i < 40) held &= a == r1.rnd;       // flat within a cycle
    }
    check("lfo random: S&H is deterministic from the seed, held, in -1..1", same && held && bounded);
    skwt::Lfo sm, sh;
    sm.random = skwt::Lfo::Smooth;
    sh.random = skwt::Lfo::Sh;
    sm.seed = sh.seed = 3;
    sm.rate = sh.rate = 1000.f;
    sm.NoteOn(); sh.NoteOn();
    int moves = 0, holds = 0;
    float prev = sm.Tick(44100.f);
    for (int i = 0; i < 500; i++)
    {
      const float v = sm.Tick(44100.f), h = sh.Tick(44100.f);
      moves += std::abs(v - prev) > 1e-6f;
      holds += h == sh.rnd;
      prev = v;
    }
    check("  SMOOTH moves every sample, S&H holds (a cycle's wrap is the one flat sample)",
          moves >= 500 - 44 && holds >= 500 - 44);
  }

  {   // the sub's six shapes and the per-note random
    bool ok = true;
    for (uint32_t sh = 0; sh < (uint32_t) skwt::SubShape::Count; sh++)
      for (int i = 0; i < 64; i++)
      {
        const float v = skwt::SubAt((skwt::SubShape) sh, i / 64.f);
        ok &= v >= -1.01f && v <= 1.01f;
      }
    check("sub: every shape stays in -1..1", ok);
    check("sub: SINE starts at 0 rising, SQUARE holds +1 then -1, SAW rises through 0",
          std::abs(skwt::SubAt(skwt::SubShape::Sine, 0.25f) - 1.f) < 1e-6f &&
          skwt::SubAt(skwt::SubShape::Square, 0.25f) == 1.f && skwt::SubAt(skwt::SubShape::Square, 0.75f) == -1.f &&
          std::abs(skwt::SubAt(skwt::SubShape::Saw, 0.5f)) < 1e-6f);
    {   // WHITE advances its LCG every call, PINK follows it (the firmware's chain and one-pole)
      skwt::SubNoise n;
      float w[8], p[8];
      for (float& v : w) v = skwt::SubAt(skwt::SubShape::White, 0.f, n);
      bool moves = true, bounded = true;
      for (int i = 1; i < 8; i++) moves &= w[i] != w[i - 1];
      for (int i = 0; i < 8; i++) bounded &= w[i] >= -1.f && w[i] <= 1.f;
      uint32_t lcg = 1;
      lcg = lcg * 1664525u + 1013904223u;   // the first step, checked against the firmware's formula
      const float first = (float) (int32_t) (lcg >> 19) / 4096.f - 1.f;
      check("sub WHITE: moves every sample, in -1..1, matches the firmware's LCG",
            moves && bounded && w[0] == first);
      skwt::SubNoise pn;
      for (float& v : p) v = skwt::SubAt(skwt::SubShape::Pink, 0.f, pn);
      float var = 0;
      for (int i = 1; i < 8; i++) var += std::abs(p[i] - p[i - 1]);
      check("sub PINK: smoothed white (small steps), bounded", var < 8.f && var > 0.f);
    }
    skwt::NoteRandom r1, r2;
    r1.seed = 7;
    float seq1[16];
    for (float& v : seq1) v = r1.Next();
    r2.seed = 7;
    bool same = true, rng = true;
    for (int i = 0; i < 16; i++)
    {
      const float z = r2.Next();
      same &= z == seq1[i];
      rng &= z >= -1.f && z <= 1.f;
    }
    check("random: deterministic from its seed, in -1..1", same && rng);
  }

  {   // BPM sync: the same attractor wanders faster at a faster tempo
    skwt::Chaos slow, fast;
    slow.bpm = 120.f;
    fast.bpm = 240.f;
    float dSlow = 0, dFast = 0;
    float sx = 0, fx = 0;
    for (int i = 0; i < 200; i++) {
      slow.Tick(); fast.Tick();
      if (i > 0) { dSlow += std::abs(slow.X() - sx); dFast += std::abs(fast.X() - fx); }
      sx = slow.X(); fx = fast.X();
    }
    check("chaos: BPM sync - a faster tempo moves the attractor further", dFast > dSlow * 1.5f);
  }
  {   // the chaos sources: bounded, moving, X and Y apart, deterministic
    for (uint8_t k = 0; k < 2; k++)
    {
      skwt::Chaos a, b;
      a.kind = b.kind = k ? skwt::Chaos::Rossler : skwt::Chaos::Lorenz;
      float ax[400], ay[400];
      bool bounded = true, xy = false;
      for (int i = 0; i < 400; i++)
      {
        a.Tick(); b.Tick();
        ax[i] = a.X(); ay[i] = a.Y();
        bounded &= std::abs(ax[i]) < 1.01f && std::abs(ay[i]) < 1.01f;
        xy |= std::abs(ax[i] - ay[i]) > 0.01f;
      }
      bool moves = false;
      for (int i = 0; i < 400; i++)
        moves |= std::abs(ax[i] - ax[0]) > 0.05f;
      skwt::Chaos c;                               // the same start and step: the same path
      c.kind = a.kind;
      float cmin = 1, cmax = -1;
      for (int i = 0; i < 400; i++)
      {
        c.Tick();
        cmin = c.X() < cmin ? c.X() : cmin;
        cmax = c.X() > cmax ? c.X() : cmax;
      }
      float amin = 1, amax = -1;
      for (int i = 0; i < 400; i++) { amin = ax[i] < amin ? ax[i] : amin; amax = ax[i] > amax ? ax[i] : amax; }
      const bool same = std::abs(cmin - amin) < 1e-5f && std::abs(cmax - amax) < 1e-5f;
      check(k ? "chaos: Rossler bounded, X and Y apart, deterministic"
              : "chaos: Lorenz bounded, X and Y apart, deterministic", bounded && xy && same && moves);
    }
  }

  {   // the voice fills the matrix's whole source list: chaos and velocity reach a slot
    skwt::Table sn;
    sn.frames.assign(1, std::vector<float>(2048));
    for (uint32_t i = 0; i < 2048u; i++) sn.frames[0][i] = (float) std::sin(2 * 3.14159265358979 * i / 2048.0);
    skwt::BuildMips(sn);
    skwt::Play pl(sn);
    static float buf[1024];
    skwt::Voice w;
    w.slots[0].src = skwt::Source::Velocity; w.slots[0].amount = 0.5f;
    w.slots[1].src = skwt::Source::Chaos1X;  w.slots[1].amount = 0.5f;
    w.vel = 0.9f;
    w.NoteOn();
    float first = 0, last = 0;
    for (int k = 0; k < 200; k++)
    {
      w.Render(pl, pl, buf, 1024, 44100.f, 220.0 / 44100.0, 330.0 / 44100.0, 0.5f, 0.3f);
      if (k == 0) first = buf[0];
      last = buf[1023];
    }
    bool bounded = true, nonzero = false;
    for (float x : buf) { bounded &= std::abs(x) < 8.f; nonzero |= std::abs(x) > 1e-4f; }
    check("voice: the matrix's chaos and velocity sources sound (bounded, nonzero)",
          bounded && nonzero && w.chaos[0].started && first != last);
  }

  {   // the voice-control steps: each note takes the next, its MOD reaches the matrix as VOICE MOD
    skwt::Table sn;
    sn.frames.assign(1, std::vector<float>(2048));
    for (uint32_t i = 0; i < 2048u; i++) sn.frames[0][i] = (float) std::sin(2 * 3.14159265358979 * i / 2048.0);
    skwt::BuildMips(sn);
    skwt::Play pl(sn);
    static float buf[64];
    skwt::Voice w;
    w.nSteps = 2;
    w.steps[0].mod = 0;
    w.steps[1].mod = 64;
    w.slots[0].src = skwt::Source::VoiceMod;
    w.slots[0].amount = 1.f;
    w.NoteOn();
    const int first = w.step().mod;
    w.Render(pl, pl, buf, 64, 44100.f, 0.01, 0.01, 0.5f, 0.f);
    w.NoteOff();
    w.NoteOn();
    const int second = w.step().mod;
    check("voice steps: a note takes the next step, its MOD is the VOICE MOD source",
          first == 0 && second == 64);
  }

  {   // VOICING: glide slides the oscs' step to the new note, off jumps to it
    skwt::Table sn;
    sn.frames.assign(1, std::vector<float>(2048));
    for (uint32_t i = 0; i < 2048u; i++) sn.frames[0][i] = (float) std::sin(2 * 3.14159265358979 * i / 2048.0);
    skwt::BuildMips(sn);
    skwt::Play pl(sn);
    static float buf[256];
    skwt::Voice g, j;
    g.glideMode = skwt::Voice::GlideAlways; g.glideTime = 0.5f;
    j.glideMode = skwt::Voice::GlideOff;
    g.NoteOn(0.01, 0.01); j.NoteOn(0.01, 0.01);
    g.Render(pl, pl, buf, 256, 44100.f, 0.01, 0.01, 0.5f, 0.3f);   // settle at the first note
    j.Render(pl, pl, buf, 256, 44100.f, 0.01, 0.01, 0.5f, 0.3f);
    g.NoteOn(0.02, 0.02); j.NoteOn(0.02, 0.02);                   // the second note
    g.Render(pl, pl, buf, 256, 44100.f, 0.02, 0.02, 0.5f, 0.3f);
    j.Render(pl, pl, buf, 256, 44100.f, 0.02, 0.02, 0.5f, 0.3f);
    check("voicing: glide slides toward the note (a step between), off jumps to it",
          g.aCur > 0 && g.aCur < 0.02 && std::abs(j.aCur - 0.02) < 1e-9);
  }

  {   // the env's HOLD stage and the curves
    skwt::Adsr e;
    e.a = 0.001f; e.h = 0.05f; e.d = 0.01f; e.sus = 0.5f; e.r = 0.01f;
    e.NoteOn();
    int holdSeen = 0;
    for (int i = 0; i < 110000 && e.stage != skwt::Adsr::Sustain; i++)
    {
      e.Tick(1.f / 44100.f);
      holdSeen += e.stage == skwt::Adsr::Hold;
    }
    check("adsr: HOLD keeps the peak before the decay (then the sustain)", holdSeen > 100 && e.stage == skwt::Adsr::Sustain);
    skwt::Adsr lin, ex;
    ex.aCurve = 1;
    check("adsr: the exp curve starts slower than linear", ex.Shape(0.25f) < lin.Shape(0.25f));
    skwt::Adsr sy;
    sy.aCurve = 2;
    check("  the S curve is symmetric around its middle",
          std::abs(sy.Shape(0.5f) - 0.5f) < 1e-6f && std::abs(sy.Shape(0.25f) + sy.Shape(0.75f) - 1.f) < 1e-6f);
    {   // Tick returns the curved level: an exp release sits below the linear one at the same point
      skwt::Adsr la, ea;
      la.r = ea.r = 1.f;
      ea.rCurve = 1;
      la.NoteOn(); ea.NoteOn();
      la.level = ea.level = 1.f;
      la.stage = ea.stage = skwt::Adsr::Sustain;
      la.NoteOff(); ea.NoteOff();
      const float ll = la.Tick(1.f), el = ea.Tick(1.f);
      check("  Tick applies the stage's curve", el < ll && ll > 0.f);
    }
  }

  {   // a slot's destination: PITCH bends the osc, FRAME moves the table, LEVEL the amp
    skwt::Table sn;
    sn.frames.assign(1, std::vector<float>(2048));
    for (uint32_t i = 0; i < 2048u; i++) sn.frames[0][i] = (float) std::sin(2 * 3.14159265358979 * i / 2048.0);
    skwt::BuildMips(sn);
    skwt::Play pl(sn);
    static float ba[512], bb[512];
    skwt::Voice va, vb;
    va.slots[0].src = vb.slots[0].src = skwt::Source::Velocity;
    va.slots[0].amount = vb.slots[0].amount = 0.5f;
    va.slots[0].dst = skwt::Dst::Cutoff;
    vb.slots[0].dst = skwt::Dst::Pitch;
    va.vel = vb.vel = 1.f;
    va.NoteOn(); vb.NoteOn();
    va.Render(pl, pl, ba, 512, 44100.f, 220.0 / 44100.0, 330.0 / 44100.0, 0.5f, 0.3f);
    vb.Render(pl, pl, bb, 512, 44100.f, 220.0 / 44100.0, 330.0 / 44100.0, 0.5f, 0.3f);
    bool diff = false, bounded = true;
    for (int i = 0; i < 512; i++) { diff |= ba[i] != bb[i]; bounded &= std::abs(bb[i]) < 8.f; }
    check("voice: a slot's destination routes it (the same source: cutoff vs pitch differ)", diff && bounded);
  }

  {   // the FX rack: off slots pass, on ones shape, the chain is bounded and order matters
    skwt::FxRack r;
    bool off = true, bounded = true, shaped = false;
    r.slot[0].module = skwt::FxModule::Distortion;
    r.slot[0].on = true;
    r.slot[1].module = skwt::FxModule::FxFilter;
    r.slot[1].on = true;
    r.slot[2].module = skwt::FxModule::Reverb;      // off: no effect
    for (int i = 0; i < 2000; i++)
    {
      const float x = std::sin(0.05f * i);
      const float y = r.Run(x);
      off &= r.slot[2].pos == 0u;                   // the off slot never ran
      bounded &= std::abs(y) < 4.f && y == y;
      shaped |= std::abs(y - x) > 0.05f;
    }
    check("fx: the rack runs the on slots, bounded", off && bounded && shaped);
    skwt::FxRack a, b;
    a.slot[0].module = skwt::FxModule::Distortion; a.slot[0].on = true;
    a.slot[1].module = skwt::FxModule::FxFilter;   a.slot[1].on = true;
    b.slot[0].module = skwt::FxModule::FxFilter;   b.slot[0].on = true;
    b.slot[1].module = skwt::FxModule::Distortion; b.slot[1].on = true;
    float diff = 0;
    for (int i = 0; i < 500; i++)
    {
      const float x = std::sin(0.05f * i);
      diff += std::abs(a.Run(x) - b.Run(x));
    }
    check("  the slots run in order (distort-then-filter differs from filter-then-distort)", diff > 1.f);
    skwt::FxRack n;
    bool pass = true;
    for (int i = 0; i < 100; i++)
      pass &= n.Run(0.3f) == 0.3f;
    check("  an empty rack passes the signal", pass);
    skwt::FxRack ax;
    ax.slot[0].module = skwt::FxModule::BusMerge;
    ax.slot[0].on = true;
    ax.slot[0].move = 0.f;
    const float all_dry = ax.Run(0.2f, -0.6f);
    ax.slot[0].move = 1.f;
    const float all_aux = ax.Run(0.2f, -0.6f);
    ax.slot[0].module = skwt::FxModule::AuxIn;
    ax.slot[0].move = 0.5f;
    const float joined = ax.Run(0.2f, -0.6f);        // THRU: the aux bus sums in
    ax.slot[0].mode = skwt::FxSlot::Split;
    const float split = ax.Run(0.2f, -0.6f);          // SPLIT: the move blends
    ax.slot[0].mode = skwt::FxSlot::Off;
    const float bypassed = ax.Run(0.2f, -0.6f);      // OFF: bypassed
    check("fx: BUS MERGE blends (0 all dry, 1 all aux), AUX IN THRU sums, SPLIT blends, OFF bypasses",
          std::abs(all_dry - 0.2f) < 1e-6f && std::abs(all_aux + 0.6f) < 1e-6f &&
          std::abs(joined + 0.4f) < 1e-6f && std::abs(split + 0.2f) < 1e-6f && std::abs(bypassed - 0.2f) < 1e-6f);
    {   // MIX and LEVEL: 0 mix is the dry signal, a halved level halves it
      skwt::FxRack mx;
      mx.slot[0].module = skwt::FxModule::Distortion;
      mx.slot[0].on = true;
      mx.slot[0].move = 1.f;
      mx.slot[0].mix = 0.f;
      const float dry = mx.Run(0.3f);
      mx.slot[0].mix = 1.f;
      mx.slot[0].level = 0.5f;
      const float half = mx.Run(0.3f);
      mx.slot[0].level = 1.f;
      const float full = mx.Run(0.3f);
      check("fx: MIX 0 is dry, LEVEL scales the slot",
            std::abs(dry - 0.3f) < 1e-6f && full != dry && std::abs(half - full * 0.5f) < 1e-6f);
    }
    {   // the DELAY's BPM: the same move is a different time at 60 and 240 bpm
      auto delayRun = [](float bpm, float* out) {
        skwt::FxRack dx;
        dx.bpm = bpm;
        dx.rate = 1000.f;                        // so a note length fits the 128-sample line
        dx.slot[0].module = skwt::FxModule::Delay;
        dx.slot[0].on = true;
        dx.slot[0].move = 0.5f;
        for (int i = 0; i < 128; i++)             // a click, then the echo's tail
          out[i] = dx.Run(i == 0 ? 1.f : 0.f);
      };
      static float ds[128], df[128];
      delayRun(400.f, ds);
      delayRun(2000.f, df);
      int atS = -1, atF = -1;
      for (int i = 1; i < 128; i++) {
        if (atS < 0 && ds[i] != 0.f) atS = i;
        if (atF < 0 && df[i] != 0.f) atF = i;
      }
      check("fx: the DELAY's BPM changes its echo time", atS > 0 && atF > 0 && atF < atS);
      {
        skwt::FxRack bx;
        bx.bpm = 120.f;
        bx.rate = 44100.f;
        check("fx: a beat at 120 bpm is half a second of samples",
              std::abs((double) skwt::FxRack::Beats(1.f, 120.f, 44100.f) - 22050.0) < 1.0 &&
              skwt::FxRack::Beats(0.f, 120.f, 44100.f) == 0u);
      }
    }
    {   // the PUMP ducks and swells: its gain rises through a length, and a faster tempo cycles sooner
      auto pumpLow = [](float bpm) {
        skwt::FxRack px;
        px.bpm = bpm;
        px.rate = 1000.f;
        px.slot[0].module = skwt::FxModule::Pump;
        px.slot[0].on = true;
        px.slot[0].move = 1.f;
        int cycles = 0; bool wasLow = false;
        for (int i = 0; i < 500; i++) {
          const bool low = px.Run(1.f) < 0.05f;       // the duck's bottom, once per length
          if (low && !wasLow) cycles++;
          wasLow = low;
        }
        return cycles;
      };
      const int slow = pumpLow(60.f), fast = pumpLow(240.f);
      check("fx: the PUMP follows the tempo (more ducks at a faster one)", fast > slow && slow > 0);
    }
    {   // the COMPRESSOR's OTT and GAIN: each changes the output
      auto compRun = [](bool ott, float gain) {
        skwt::FxRack cx;
        cx.slot[0].module = skwt::FxModule::Compressor;
        cx.slot[0].on = true;
        cx.slot[0].move = 0.8f;
        cx.slot[0].ott = ott;
        cx.slot[0].gain = gain;
        double acc = 0;
        for (int i = 0; i < 256; i++)
          acc += std::abs(cx.Run(0.6f * std::sin((float) i * 0.3f)));
        return acc;
      };
      const double plain = compRun(false, 0.f), ott = compRun(true, 0.f), gained = compRun(false, 0.5f);
      check("fx: the COMPRESSOR's OTT and GAIN change the output", ott != plain && gained > plain);
    }
    {   // the EQ's two bands and types: each band's gain and the type change the output
      auto eqRun = [](uint8_t t1, uint8_t t2, float g2) {
        skwt::FxRack ex;
        ex.slot[0].module = skwt::FxModule::Eq;
        ex.slot[0].on = true;
        ex.slot[0].move = 0.5f;
        ex.slot[0].eqType1 = t1;
        ex.slot[0].eqType2 = t2;
        ex.slot[0].eq2 = g2;
        double acc = 0;
        for (int i = 0; i < 256; i++)
          acc += std::abs(ex.Run(0.5f * std::sin((float) i * 0.2f)));
        return acc;
      };
      const double a0 = eqRun(0, 0, 0.f), a1 = eqRun(0, 0, 0.5f), a2 = eqRun(2, 1, 0.5f);
      check("fx: the EQ's second band and the types change the output", a1 != a0 && a2 != a1);
    }
    {   // SLOT: only the live slots run, and MODULE sets one
      skwt::FxRack sr;
      sr.nSlots = 1u;
      const bool set = sr.SetModule(0, skwt::FxModule::Distortion);
      const bool refused = !sr.SetModule(1, skwt::FxModule::Reverb);   // past nSlots
      sr.slot[0].move = 1.f;
      sr.slot[1].module = skwt::FxModule::Reverb;     // past nSlots: never runs
      sr.slot[1].on = true;
      auto block = [&]() {
        double acc = 0;
        for (int i = 0; i < 128; i++) acc += std::abs(sr.Run(0.3f));
        return acc;
      };
      const double one = block();                   // reverb is past the live slots
      sr.nSlots = 2u;
      const double two = block();                   // now it runs
      check("fx: only the live slots run, MODULE sets one of them", set && refused && one != two);
    }
    {   // HYPER's DIM: the second delay mixed in changes the output
      auto hyperRun = [](float dimMix, float* out) {
        skwt::FxRack hx;
        hx.slot[0].module = skwt::FxModule::HyperDim;
        hx.slot[0].on = true;
        hx.slot[0].move = 0.5f;
        hx.slot[0].dimSize = 0.5f;
        hx.slot[0].dimMix = dimMix;
        for (int i = 0; i < 128; i++)
          out[i] = hx.Run(i == 0 ? 1.f : 0.f);
      };
      static float h0[128], h1[128];
      hyperRun(0.f, h0);
      hyperRun(1.f, h1);
      bool hd = false;
      for (int i = 0; i < 128; i++) hd |= h0[i] != h1[i];
      check("fx: HYPER's DIM mix changes the output", hd);
    }
    {   // the FLANGER's WIDTH and BPM: both change the output over a block
      auto flRun = [](float width, float bpm) {
        skwt::FxRack fx2;
        fx2.bpm = bpm;
        fx2.rate = 1000.f;
        fx2.slot[0].module = skwt::FxModule::Flanger;
        fx2.slot[0].on = true;
        fx2.slot[0].move = 0.8f;
        fx2.slot[0].width = width;
        double acc = 0;
        for (int i = 0; i < 128; i++)
          acc += std::abs(fx2.Run(0.5f * std::sin((float) i * 0.3f)));
        return acc;
      };
      check("fx: the FLANGER's WIDTH and BPM change the output",
            flRun(0.f, 0.f) != flRun(1.f, 0.f) && flRun(0.5f, 0.f) != flRun(0.5f, 120.f));
    }
    {   // the PHASER's POLES: two and eight stages notch differently
      auto phRun = [](uint32_t poles) {
        skwt::FxRack px;
        px.slot[0].module = skwt::FxModule::Phaser;
        px.slot[0].on = true;
        px.slot[0].move = 0.7f;
        px.slot[0].poles = poles;
        double acc = 0;
        for (int i = 0; i < 256; i++)
          acc += std::abs(px.Run(0.5f * std::sin((float) i * 0.2f)));
        return acc;
      };
      check("fx: the PHASER's POLES change the output", phRun(2u) != phRun(8u));
    }
    {   // the DISTORTION's filter: OFF, PRE and POST each give a different output
      auto distRun = [](uint8_t when, bool hp) {
        skwt::FxRack dx;
        dx.slot[0].module = skwt::FxModule::Distortion;
        dx.slot[0].on = true;
        dx.slot[0].move = 0.6f;
        dx.slot[0].distFilt = when != 0;
        dx.slot[0].distWhen = when;
        dx.slot[0].distFreq = 0.3f;
        dx.slot[0].distHp = hp;
        double acc = 0;
        for (int i = 0; i < 256; i++)
          acc += std::abs(dx.Run(0.5f * std::sin((float) i * 0.2f) + 0.2f * std::sin((float) i * 1.7f)));
        return acc;
      };
      const double off = distRun(0, false), pre = distRun(1, false), post = distRun(2, false), hp = distRun(2, true);
      check("fx: the DISTORTION's FILTER (pre / post / LP / HP) changes the output",
            pre != off && post != off && pre != post && hp != post);
    }
    {   // the REVERB's type and cuts: each changes the tail
      auto revRun = [](uint8_t type, float lo, float hi) {
        skwt::FxRack rx;
        rx.slot[0].module = skwt::FxModule::Reverb;
        rx.slot[0].on = true;
        rx.slot[0].move = 0.7f;
        rx.slot[0].revType = type;
        rx.slot[0].revLow = lo;
        rx.slot[0].revHigh = hi;
        double acc = 0;
        for (int i = 0; i < 512; i++)
          acc += std::abs(rx.Run(i == 0 ? 1.f : 0.2f * std::sin((float) i * 0.4f)));
        return acc;
      };
      const double base = revRun(0, 0.f, 0.f), hall = revRun(1, 0.f, 0.f), low = revRun(0, 0.8f, 0.f), high = revRun(0, 0.f, 0.8f);
      check("fx: the REVERB's type and LOW / HIGH CUT change the tail", hall != base && low != base && high != base);
    }
    {   // the FX FILTER's FAT and STEREO: each changes the output
      auto fxRun = [](float fat, float wid) {
        skwt::FxRack fx3;
        fx3.slot[0].module = skwt::FxModule::FxFilter;
        fx3.slot[0].on = true;
        fx3.slot[0].move = 0.6f;
        fx3.slot[0].fat2 = fat;
        fx3.slot[0].wid = wid;
        double acc = 0;
        for (int i = 0; i < 256; i++)
          acc += std::abs(fx3.Run(0.6f * std::sin((float) i * 0.25f)));
        return acc;
      };
      const double plain = fxRun(0.f, 0.f);
      check("fx: the FX FILTER's FAT and STEREO change the output", fxRun(0.8f, 0.f) != plain && fxRun(0.f, 0.8f) != plain);
    }
    {   // the DELAY's LINK / FREQ / BW: the filtered feedback changes the repeats
      auto dlyRun = [](bool link, float freq) {
        skwt::FxRack dx;
        dx.slot[0].module = skwt::FxModule::Delay;
        dx.slot[0].on = true;
        dx.slot[0].move = 0.2f;
        dx.slot[0].link = link;
        dx.slot[0].dlyFreq = freq;
        dx.slot[0].dlyBw = 0.3f;
        double acc = 0;
        for (int i = 0; i < 512; i++)
          acc += std::abs(dx.Run(i == 0 ? 1.f : i < 40 ? 0.3f * std::sin((float) i) : 0.f));
        return acc;
      };
      const double raw = dlyRun(false, 0.5f), linked = dlyRun(true, 0.5f), dark = dlyRun(true, 0.1f);
      check("fx: the DELAY's LINK and FREQ shape the feedback", linked != raw && dark != linked);
    }
    {   // the FLANGER's FEEDBACK: the repeats build up
      auto fbRun = [](float fb) {
        skwt::FxRack fx4;
        fx4.slot[0].module = skwt::FxModule::Flanger;
        fx4.slot[0].on = true;
        fx4.slot[0].move = 0.8f;
        fx4.slot[0].feedback = fb;
        double acc = 0;
        for (int i = 0; i < 512; i++)
          acc += std::abs(fx4.Run(i < 20 ? std::sin((float) i) : 0.f));
        return acc;
      };
      check("fx: the FLANGER's FEEDBACK changes the output", fbRun(0.f) != fbRun(0.8f));
    }
    {   // HYPER's UNISON / DETUNE: more copies, further apart
      auto hyRun = [](float uni, float det) {
        skwt::FxRack hx2;
        hx2.slot[0].module = skwt::FxModule::HyperDim;
        hx2.slot[0].on = true;
        hx2.slot[0].move = 0.5f;
        hx2.slot[0].hyperUni = uni;
        hx2.slot[0].hyperDet = det;
        double acc = 0;
        for (int i = 0; i < 256; i++)
          acc += std::abs(hx2.Run(0.5f * std::sin((float) i * 0.2f)));
        return acc;
      };
      check("fx: HYPER's UNISON and DETUNE change the output", hyRun(0.f, 0.f) != hyRun(1.f, 0.f) && hyRun(1.f, 0.f) != hyRun(1.f, 1.f));
    }
    {   // the PHASER's WIDTH and MIX: both change the output
      auto ph2 = [](float wid, float mix) {
        skwt::FxRack px2;
        px2.slot[0].module = skwt::FxModule::Phaser;
        px2.slot[0].on = true;
        px2.slot[0].move = 0.6f;
        px2.slot[0].wid = wid;
        px2.slot[0].phMix = mix;
        double acc = 0;
        for (int i = 0; i < 256; i++)
          acc += std::abs(px2.Run(0.5f * std::sin((float) i * 0.2f)));
        return acc;
      };
      check("fx: the PHASER's WIDTH and MIX change the output", ph2(0.f, 0.5f) != ph2(1.f, 0.5f) && ph2(0.f, 0.5f) != ph2(0.f, 1.f));
    }
    {   // the CHORUS's second tap and LPF: each changes the output
      auto choRun = [](float lpf) {
        skwt::FxRack cx;
        cx.slot[0].module = skwt::FxModule::Chorus;
        cx.slot[0].on = true;
        cx.slot[0].move = 0.7f;
        cx.slot[0].choLpf = lpf;
        double acc = 0;
        for (int i = 0; i < 256; i++)
          acc += std::abs(cx.Run(0.5f * std::sin((float) i * 0.2f)));
        return acc;
      };
      check("fx: the CHORUS's LPF changes the output", choRun(0.f) != choRun(1.f));
      {   // MASTER GLUE: off it does not touch the signal; on, after the follower settles, a loud
          // peak is turned down and a quiet sample is still passed (with makeup)
        skwt::FxRack r0, r1;
        r1.glue = 1.f;
        bool ok = r0.Run(0.5f) == 0.5f;
        float loud = 0.f;
        for (int i = 0; i < 200; i++) { r0.Run(0.01f); loud = r1.Run(0.9f); }
        const float quiet = r1.Run(0.01f);
        ok &= loud < 0.9f && quiet > 0.f;
        check("fx: the MASTER GLUE compresses (off it passes the signal)", ok);
      {   // SUB BUS: 0 the sub in the mix, 1 all of it on the aux bus (the dry send)
        skwt::Table bt;
        bt.frames.assign(1, std::vector<float>(skwt::kFrame));
        for (uint32_t i = 0; i < skwt::kFrame; i++)
          bt.frames[0][i] = std::sin(6.2831853f * (float) i / (float) skwt::kFrame);
        skwt::Play bp(bt);
        auto run = [&](float bus, float* main, float* aux) {
          skwt::Voice v;
          v.subLevel = 0.5f; v.subBus = bus;
          v.NoteOn();
          for (int i = 0; i < 256; i++) main[i] = aux[i] = 0.f;
          v.Render(bp, bp, main, 256, 44100.f, 220.0 / 44100.0, 220.0 / 44100.0, 1.f, 0.f, aux);
          double eo = 0, ea = 0;
          for (int i = 0; i < 256; i++) { eo += main[i] * main[i]; ea += aux[i] * aux[i]; }
          return std::pair<double, double>(eo, ea);
        };
        static float om[256], oa[256], am[256], aa[256];
        const std::pair<double, double> off = run(0.f, om, oa), on = run(1.f, am, aa);
        check("voice: SUB BUS moves the sub from the mix to the aux output",
              off.second == 0 && on.second > 0 && on.first < off.first);
      }
      {   // FILTER: every type is bounded and renders its own response to the same input
        static float resp[(size_t) skwt::FilterType::Count][8];
        bool ok2 = true;
        for (uint8_t ft = 0; ft < (uint8_t) skwt::FilterType::Count; ft++) {
          skwt::Filter fl;
          fl.type = (skwt::FilterType) ft;
          for (int i = 0; i < 8; i++) {
            float lp, bp, hp;
            fl.Run(i == 0 ? 1.f : 0.f, 0.3f, 0.7f, lp, bp, hp);   // an impulse in
            resp[ft][i] = lp;
            ok2 &= std::abs(lp) < 2.f;
          }
        }
        for (uint8_t ft = 0; ft < (uint8_t) skwt::FilterType::Count; ft++)
          for (uint8_t f2 = 0; f2 < ft; f2++) {
            bool same = true;
            for (int i = 0; i < 8; i++) same &= resp[ft][i] == resp[f2][i];
            ok2 &= !same;
          }
        check("filter: every type is bounded and has its own impulse response", ok2);
      }
      {   // the warp raises the mip level: a squeezing warp's faster read bands-limits like a higher note
        skwt::Table bt;
        bt.frames.assign(1, std::vector<float>(skwt::kFrame));
        for (uint32_t i = 0; i < skwt::kFrame; i++)
          bt.frames[0][i] = std::sin(6.2831853f * (float) i / (float) skwt::kFrame);
        skwt::BuildMips(bt);
        skwt::Play bp(bt);
        const double inc = 1.0 / 640.0;        // a cycle of 640 samples: level 1 plain
        const uint32_t cap = skwt::WarpHarmCap(skwt::Remap::S8Saw, 1.f);   // 7
        const uint32_t l0 = bp.Level(1.0 / inc), l1 = bp.Level(1.0 / (inc * (double) cap)),
                       l2 = bp.Level(1.0 / (inc / (double) cap));
        check("osc: a squeezing warp selects the mip level of its faster read",
              cap > 1u && l1 >= l0 && l2 <= l0 && !(l1 == l0 && l2 == l0));
      }
      {   // RULE tables: RULE 30 from one live cell is asymmetric, RULE 90 is symmetric; ADDITIVE sums sines
        const skwt::Table r30 = skwt::RuleTable(30u, 8u), r90 = skwt::RuleTable(90u, 8u);
        auto symmetric = [](const std::vector<float>& f) {
          const uint32_t n = skwt::kFrame, c = n / 2;   // about the centre cell (where the seed is)
          for (uint32_t i = 0; i < n; i++)
            if (f[i] != f[(n + 2u * c - i) % n])
              return false;
          return true;
        };
        bool ok3 = r30.frames.size() == 8u && r30.frames[0].size() == skwt::kFrame;
        bool a30 = false, all90 = true;
        for (const std::vector<float>& f : r30.frames) a30 |= !symmetric(f);
        for (const std::vector<float>& f : r90.frames) all90 &= symmetric(f);
        ok3 &= a30 && all90;
        const float h[3] = {1.f, 0.f, 0.5f};
        const skwt::Table ad = skwt::AdditiveTable(h, 3u);
        float mx = 0;
        for (float v : ad.frames[0]) mx = std::abs(v) > mx ? std::abs(v) : mx;
        ok3 &= ad.frames.size() == 1u && mx > 0.99f && mx < 1.01f;
        check("table sources: RULE 30 / 90 differ by symmetry, ADDITIVE is normalised", ok3);
      }
      {   // BASS: the 303-style voice - a note sounds, the envelope decays the output, an accent is louder
        skwt::Bass bs;
        bs.gld = 0.01f;
        bs.NoteOn(220.f / 44100.f, 0.5f);
        float e0 = 0, e1 = 0, pk = 0, pkAcc = 0;
        for (int i = 0; i < 4410; i++) {          // 0.1 s at 44.1k
          const float y = bs.Tick(44100.f);
          pk = std::abs(y) > pk ? std::abs(y) : pk;
          e0 += y * y;
        }
        for (int i = 0; i < 4410; i++) e1 += std::pow(bs.Tick(44100.f), 2.f);
        skwt::Bass ba;
        ba.NoteOn(220.f / 44100.f, 1.f);          // a hard velocity: accented
        for (int i = 0; i < 441; i++) { const float y = std::abs(ba.Tick(44100.f)); pkAcc = y > pkAcc ? y : pkAcc; }
        skwt::Bass bn;
        bn.NoteOn(220.f / 44100.f, 0.5f);
        float pkNorm = 0;
        for (int i = 0; i < 441; i++) { const float y = std::abs(bn.Tick(44100.f)); pkNorm = y > pkNorm ? y : pkNorm; }
        check("bass: sounds, decays, and an accent is louder",
              pk > 0.f && e1 < e0 && pkAcc > pkNorm);
      }
      {   // POLY: a free voice per note; when full, the quietest releasing one is stolen and fades
        skwt::Poly po;
        po.n = 2;
        const int a = po.NoteOn(60), b = po.NoteOn(64);
        po.v[a].level = 0.5f;
        po.v[b].level = 0.1f;
        po.NoteOff(60);
        po.NoteOff(64);
        const int c = po.NoteOn(67);            // full of released voices: steals the quieter (b)
        check("poly: a note takes a free voice, then steals the quietest released one",
              a == 0 && b == 1 && c == 1 && po.v[c].fade == 0.f && po.Active() == 2u);
        for (int i = 0; i < 1001; i++) po.Tick();
        check("poly: a stolen voice fades back in, a released one frees",
              po.v[c].fade == 1.f && !po.v[a].on);
      }
      }
    }
    {   // MOVE: a slot swaps with the one above
      skwt::FxRack mv;
      mv.slot[0].module = skwt::FxModule::Distortion;
      mv.slot[1].module = skwt::FxModule::Reverb;
      mv.slot[1].MoveUp(mv.slot[0]);
      check("fx: MOVE swaps a slot with the one above",
            mv.slot[0].module == skwt::FxModule::Reverb && mv.slot[1].module == skwt::FxModule::Distortion);
    }
  }

  {   // the phaser's four all-pass stages keep four states (one shared state collapses them to one)
    skwt::FxRack rx;
    rx.slot[0].module = skwt::FxModule::Phaser;
    rx.slot[0].on = true;
    rx.slot[0].move = 0.7f;
    for (int i = 0; i < 64; i++) rx.Run((i & 1) ? 0.5f : -0.5f);
    bool all = true;
    for (int k = 0; k < 4; k++) all &= rx.slot[0].ap[k] != 0.f;
    check("fx: PHASER runs four independent all-pass stages", all);
  }

  std::printf("%s\n", fails ? "WAVETABLE READER TEST FAILED" : "wavetable reader test passed");
  return fails ? 1 : 0;
}
