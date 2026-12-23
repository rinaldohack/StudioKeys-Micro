/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

/* Reads a Serum-style wavetable WAV (Stage 6d, docs/WAVETABLE_REFERENCE.md "Wavetable format"): a mono WAV of
 * stacked single-cycle frames, 2048 samples each, up to 64 frames (a longer one is thinned to 64
 * evenly spaced frames, as the reference does). The frame size comes from the file's "clm " chunk
 * when it states one (Serum's own exports do); a file that states none is taken at 2048, and a mono
 * file that is not a whole number of frames keeps its trailing partial frame zero-filled. Built on
 * SkWav.h, which already mixes any channel count to mono and accepts PCM (8/16/24/32-bit) and float
 * WAVs. */

#include "SkWav.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace skwt {

inline constexpr uint32_t kFrame = 2048u;    // samples a frame
inline constexpr uint32_t kMaxFrames = 64u;  // the table's cap

struct Table
{
  std::vector<std::vector<float>> frames;    // each kFrame samples (level 0)
  std::vector<std::vector<std::vector<float>>> mips;   // [level-1][frame]: 1024, 512, ... samples
  uint32_t rate = 0;                        // the WAV's rate (the frames are single cycles: informational)
};

/** One octave down of a frame: a 33-tap windowed-sinc half-band low-pass (cut 1/4 the rate) then
 *  every second sample. The taps come from the sinc and a Blackman window, normalised to unity DC,
 *  computed once. */
inline const std::vector<float>& HalfBand()
{
  static const std::vector<float> h = [] {
    constexpr int N = 33;                    // odd: centred
    std::vector<float> t(N);
    double sum = 0;
    for (int i = 0; i < N; i++)
    {
      const double x = i - (N - 1) / 2.0;
      const double sinc = x == 0 ? 0.5 : std::sin(3.14159265358979 * 0.5 * x) / (3.14159265358979 * x);
      const double w = 0.42 - 0.5 * std::cos(2 * 3.14159265358979 * i / (N - 1)) +
                       0.08 * std::cos(4 * 3.14159265358979 * i / (N - 1));
      t[i] = (float)(sinc * w);
      sum += t[i];
    }
    for (float& v : t)
      v = (float)(v / sum);                  // unity DC
    return t;
  }();
  return h;
}

inline std::vector<float> Down(const std::vector<float>& f)
{
  const std::vector<float>& h = HalfBand();
  const int N = (int) h.size(), c = N / 2, n = (int) f.size();
  std::vector<float> o;
  o.reserve(n / 2);
  for (int i = 0; i < n; i += 2)
  {
    double a = 0;
    for (int j = 0; j < N; j++)
    {
      int k = i + j - c;
      k = k < 0 ? -k : k >= n ? 2 * n - 2 - k : k;   // mirror at the ends (a single cycle is periodic)
      if (k < 0 || k >= n)
        k = 0;
      a += (double) f[(size_t) k] * h[(size_t) j];
    }
    o.push_back((float) a);
  }
  return o;
}

/** Builds the mip levels of every frame (down to 16 samples). */
inline void BuildMips(Table& t)
{
  t.mips.clear();
  for (std::vector<float> f : t.frames)
  {
    std::vector<std::vector<float>> lv;
    while (f.size() > 16u)
    {
      f = Down(f);
      lv.push_back(f);
    }
    t.mips.push_back(std::move(lv));
  }
}

/** A RULE table (the guide: cellular automata, e.g. RULE 30 / 90): each frame is one
 *  generation of a 1D elementary automaton on 2048 cells (row r wraps), read as a wave.
 *  Rule 30 for instance starts from one live cell and grows into a chaotic row. */
inline Table RuleTable(uint32_t rule, uint32_t frames)
{
  Table t;
  std::vector<uint8_t> row(kFrame, 0), next(kFrame, 0);
  row[kFrame / 2] = 1;
  for (uint32_t f = 0; f < frames; f++)
  {
    std::vector<float> fr(kFrame);
    for (uint32_t i = 0; i < kFrame; i++)
    {
      const uint32_t l = row[(i + kFrame - 1u) % kFrame], c = row[i], r = row[(i + 1u) % kFrame];
      next[i] = (uint8_t) ((rule >> (l * 4u + c * 2u + r)) & 1u);
      fr[i] = row[i] ? 1.f : -1.f;
    }
    row.swap(next);
    t.frames.push_back(std::move(fr));
  }
  return t;
}

/** An ADDITIVE table (the guide: 24 harmonics set by hand): one frame summing nh harmonic
 *  levels (the level of harmonic k+1 is h[k], 0..1) as sines, normalised to +-1. */
inline Table AdditiveTable(const float* h, uint32_t nh)
{
  Table t;
  std::vector<float> fr(kFrame);
  float peak = 0;
  for (uint32_t i = 0; i < kFrame; i++)
  {
    float s = 0;
    const float ph = 6.2831853f * (float) i / (float) kFrame;
    for (uint32_t k = 0; k < nh; k++)
      s += h[k] * std::sin(ph * (float) (k + 1u));
    fr[i] = s;
    peak = std::abs(s) > peak ? std::abs(s) : peak;
  }
  if (peak > 0)
    for (float& v : fr)
      v /= peak;
  t.frames.push_back(std::move(fr));
  return t;
}

/** The frame size a WAV states in its "clm " chunk ("<!>2048 10000000 wavetable (...)" Serum style),
 *  or 0. */
inline uint32_t StatedFrame(const std::vector<uint8_t>& d)
{
  using skwav::detail::U32;
  if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4))
    return 0;
  size_t i = 12;
  while (i + 8 <= d.size())
  {
    const size_t n = U32(d.data() + i + 4);
    if (!std::memcmp(d.data() + i, "clm ", 4))
    {
      // the text is "<!>2048 10000000 wavetable (...)": the frame size is the first number after "<!>"
      const size_t b = i + 8, e = b + n < d.size() ? b + n : d.size();
      const std::string t((const char*) d.data() + b, e - b);
      size_t k = t.find("<!>");
      if (k == std::string::npos)
        return 0;
      uint32_t v = 0;
      for (k += 3; k < t.size() && (t[k] == ' ' || t[k] == '>'); k++) {}
      for (; k < t.size() && t[k] >= '0' && t[k] <= '9'; k++)
        v = v * 10u + (uint32_t)(t[k] - '0');
      return v;
    }
    i += 8 + n + (n & 1u);
    if (n > d.size())
      break;
  }
  return 0;
}

/** Frames of the wavetable at path. 1 = ok, 0 = a read error (err says why). */
inline int Load(const char* path, Table& out, std::string& err)
{
  std::ifstream f(path, std::ios::binary);
  if (!f)
  {
    err = "cannot open";
    return 0;
  }
  const std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  const uint32_t stated = StatedFrame(d);
  if (stated && stated != kFrame)
  {
    err = "frame size " + std::to_string(stated) + " (only 2048)";
    return 0;
  }
  skwav::Audio a;
  if (!skwav::Load(path, a, err))
    return 0;
  const uint32_t total = ((uint32_t) a.mono.size() + kFrame - 1u) / kFrame;   // the last frame may be partial
  if (!total)
  {
    err = "shorter than one frame";
    return 0;
  }
  const uint32_t n = total > kMaxFrames ? kMaxFrames : total;   // thinned: the frame at i * total / n
  out.frames.assign(n, std::vector<float>(kFrame, 0.f));
  out.rate = a.rate;
  for (uint32_t i = 0; i < n; i++)
  {
    const uint32_t src = total > kMaxFrames ? (uint32_t) ((uint64_t) i * total / n) : i;
    const size_t from = (size_t) src * kFrame, have = a.mono.size() - from < kFrame ? a.mono.size() - from : kFrame;
    for (size_t j = 0; j < have; j++)
      out.frames[i][j] = a.mono[from + j];
  }
  return 1;
}

/** The REMAP warp curves (docs/WAVETABLE_REFERENCE.md: the 26 the guide pictures at amount 100%). Each maps
 *  the cycle position 0..1 to where in the wave it reads. The guide's own descriptions are the
 *  source; where it only names a shape ("knee", "chirp") the exact curve is ours. */
enum class Remap : uint8_t
{
  R8Sqr, R16Sqr, Flat, Black, S2Saw, S3Saw, S4Saw, S8Saw, S12Saw, S16Saw, T4ri, T8ri, T12ri, T16ri, Knee,
  Peak, Peak2, Peak4, Peak8, Sin1, Sin2, Sin3, Down4, Hold, Chirp, Rand, Reverse, Count
};
inline float RemapAt(Remap c, float x)
{
  x = x < 0 ? 0 : x >= 1 ? 0.999999f : x;
  switch (c)
  {
    case Remap::R8Sqr: return ((int) (x * 16)) % 2 ? 1.f : 0.f;       // 16 steps, low and high
    case Remap::R16Sqr: return ((int) (x * 32)) % 2 ? 1.f : 0.f;      // 32 steps
    case Remap::Flat: return 0.5f;
    case Remap::Black: return x < 0.5f ? 0.f : 1.f;
    case Remap::S2Saw: return (float) (x * 2.0 - (int) (x * 2.0));
    case Remap::S3Saw: return (float) (x * 3.0 - (int) (x * 3.0));
    case Remap::S4Saw: return (float) (x * 4.0 - (int) (x * 4.0));
    case Remap::S8Saw: return (float) (x * 8.0 - (int) (x * 8.0));
    case Remap::S12Saw: return (float) (x * 12.0 - (int) (x * 12.0));
    case Remap::S16Saw: return (float) (x * 16.0 - (int) (x * 16.0));
    case Remap::T4ri: case Remap::T8ri: case Remap::T12ri: case Remap::T16ri: {
      const float n = c == Remap::T4ri ? 4.f : c == Remap::T8ri ? 8.f : c == Remap::T12ri ? 12.f : 16.f;
      const float y = x * n - (int) (x * n);                          // one saw
      return y < 0.5f ? 2 * y : 2 - 2 * y;                            // forward and back
    }
    case Remap::Knee: return std::pow(x, 0.25f);                       // most of the wave in the first half
    case Remap::Peak: return x < 0.5f ? 2 * x : 2 - 2 * x;
    case Remap::Peak2: case Remap::Peak4: case Remap::Peak8: {
      const float n = c == Remap::Peak2 ? 2.f : c == Remap::Peak4 ? 4.f : 8.f;
      const float y = x * n - (int) (x * n);
      return y < 0.5f ? 2 * y : 2 - 2 * y;
    }
    case Remap::Sin1: case Remap::Sin2: case Remap::Sin3: {
      const float n = c == Remap::Sin1 ? 1.f : c == Remap::Sin2 ? 2.f : 3.f;
      float y = x + std::sin(6.2831853f * n * x) / 6.2831853f;         // FM by a sine at the pitch
      return y - std::floor(y);
    }
    case Remap::Down4: { const float y = x * 4 - (int) (x * 4); return 1.f - y; }   // backwards, 4 times
    case Remap::Hold: return x < 0.25f ? 2 * x : x > 0.75f ? 0.5f + 2 * (x - 0.75f) : 0.5f;   // the middle held
    case Remap::Chirp: return x * x;                                   // faster and faster
    case Remap::Rand: {
      static const uint8_t P[16] = {7, 2, 12, 0, 9, 4, 15, 6, 1, 11, 3, 14, 8, 5, 13, 10};
      return (P[(int) (x * 16)] + 0.5f) / 16.f;                        // 16 steps in no order
    }
    case Remap::Reverse: return 1.f - x;                               // the cycle read backwards
    default: return x;
  }
}
inline float PosSlope(Remap c, float amount, float x)
{
  const float e = 1.f / 1024.f, a = x - e < 0 ? 0 : x - e, b = x + e > 0.999999f ? 0.999999f : x + e;
  const float ab = x + (RemapAt(c, b) - b) * amount, aa = x + (RemapAt(c, a) - a) * amount;   // as RemapWarp
  return (ab - aa) / (b - a);
}
/** The highest harmonic a warp keeps below the rate's half: the fundamental is harmonic 1 and
 *  harmonic k is k cycles a cycle, so the warped read's fastest slope (in cycles per cycle) is the
 *  cap. A warp that squeezes the wave (SYNC at full amount: 2x) aliases its upper harmonics unless
 *  the oscillator stops at this one. Interpolated remaps stay near 1 (they fold, they do not speed up). */
inline uint32_t WarpHarmCap(Remap c, float amount)
{
  float mx = 0;
  for (int i = 0; i < 64; i++) {
    const float sl = PosSlope(c, amount, ((float) i + 0.5f) / 64.f);
    mx = sl > mx ? sl : mx;
  }
  return mx < 1.f ? 1u : (uint32_t) mx;
}

/** A REMAP warp: amount 0 leaves the position, 1 is the curve. */
inline float RemapWarp(Remap c, float amount, float x)
{
  amount = amount < 0 ? 0 : amount > 1 ? 1 : amount;
  return x + (RemapAt(c, x) - x) * amount;
}

/** The playing side: a table's mip level for a pitch (samples a cycle at the output rate), the
 *  frame crossfade and the phase interpolation, all linear. */
struct Play
{
  const Table& t;
  Play(const Table& table) : t(table) {}

  /** The level for a note: level 0 while a cycle is at least kFrame output samples long, one more
   *  for each halving after (the frame at that level is 2048 >> level samples). */
  uint32_t Level(double cycleSamples) const
  {
    uint32_t lv = 0, lvmax = t.mips.empty() ? 0u : (uint32_t) t.mips[0].size();
    double n = kFrame;
    while (cycleSamples < n && lv < lvmax)
    {
      n /= 2;
      lv++;
    }
    return lv;
  }

  /** One sample: pos 0..1 in the cycle, frame 0..frames-1 (fractional: the crossfade). */
  float Sample(double pos, double frame) const
  {
    if (t.frames.empty())
      return 0.f;
    uint32_t nf = (uint32_t) t.frames.size();
    double fp = frame < 0 ? 0 : frame > nf - 1 ? nf - 1 : frame;
    uint32_t f0 = (uint32_t) fp, f1 = f0 + 1u < nf ? f0 + 1u : f0;
    float x = (float)(fp - f0);
    double ph = pos - (double)(uint32_t) pos;
    return Read(t.frames[f0], ph) * (1.f - x) + Read(t.frames[f1], ph) * x;
  }
  /** The same at a mip level (the band-limited copy), clamped to the levels built. */
  float Sample(double pos, double frame, uint32_t level) const
  {
    if (!level || t.mips.empty())
      return Sample(pos, frame);
    uint32_t nf = (uint32_t) t.mips.size(), lv = level - 1u < t.mips[0].size() ? level - 1u : (uint32_t) t.mips[0].size() - 1u;
    double fp = frame < 0 ? 0 : frame > nf - 1 ? nf - 1 : frame;
    uint32_t f0 = (uint32_t) fp, f1 = f0 + 1u < nf ? f0 + 1u : f0;
    float x = (float)(fp - f0);
    double ph = pos - (double)(uint32_t) pos;
    const std::vector<float>& a = t.mips[f0][lv];
    const std::vector<float>& b = t.mips[f1][lv];
    return Read(a, ph) * (1.f - x) + Read(b, ph) * x;
  }
  static float Read(const std::vector<float>& f, double pos)
  {
    if (f.empty())
      return 0.f;
    double x = pos * (double) f.size();
    uint32_t i = (uint32_t) x, j = i + 1u < f.size() ? i + 1u : 0u;
    float a = (float)(x - i);
    return f[i] * (1.f - a) + f[j] * a;
  }
};

/* ---- reference table layout (the reference editor's buildTable; docs/WAVETABLE_REFERENCE.md) ----
 * Six band-limited levels of a 256-sample frame: 256 samples/127 harmonics, 128/63, 64/31, 32/15,
 * 32/8, 32/4, stored level-major, 544 bytes a frame, up to 64 frames. PackRefTableFrames() builds the FSWT
 * v3 image (the v1/v2 512-byte header offset: "FSWT", u16 version 3, u8 frames at byte 6). Level 0
 * is the frame as given; the lower levels are synthesised from its harmonics with the Catmull-Rom
 * emphasis lift (the device samples are read through an interpolator, which dulls near Nyquist). */
inline constexpr uint32_t kRefFrame = 256u;
inline constexpr uint32_t kRefMaxFrames = 64u;
inline constexpr uint32_t kRefFrameBytes = 544u;

inline const double* RefEmph()
{
  static const std::vector<double> e = [] {
    std::vector<double> v(128);
    for (int i = 0; i < 128; i++) {
      const double nu = (double) i / 256.0;
      double g = 0;
      for (int k = -2 * 8192; k < 2 * 8192; k++) {
        const double x = ((double) k + 0.5) / 8192.0, a = std::fabs(x);
        const double w = a < 1 ? 1.5 * a * a * a - 2.5 * a * a + 1 : a < 2 ? -0.5 * a * a * a + 2.5 * a * a - 4 * a + 2 : 0;
        g += w * std::cos(2 * 3.141592653589793 * nu * x);
      }
      v[(size_t) i] = 16384.0 / (g / 8192.0);
    }
    return v;
  }();
  return e.data();
}

inline std::vector<int8_t> RefLevels(const std::vector<std::vector<int8_t>>& frames)
{
  static const uint32_t kSize[6] = {256u, 128u, 64u, 32u, 32u, 32u};
  static const uint32_t kCap[6] = {127u, 63u, 31u, 15u, 8u, 4u};
  const uint32_t nf = (uint32_t) frames.size();
  std::vector<int8_t> out((size_t) nf * kRefFrameBytes, 0);
  if (!nf || nf > kRefMaxFrames)
    return out;
  static const std::vector<double> cs = [] {
    std::vector<double> v(512);
    for (int i = 0; i < 256; i++) {
      v[(size_t) i] = std::cos(2 * 3.141592653589793 * i / 256.0);
      v[(size_t) (256 + i)] = std::sin(2 * 3.141592653589793 * i / 256.0);
    }
    return v;
  }();
  const double* emph = RefEmph();
  size_t off = 0;
  for (uint32_t l = 0; l < 6u; l++) {
    const uint32_t m = kSize[l], top = std::min(kCap[l], m / 2u - 1u), step = 256u / m;
    for (uint32_t f = 0; f < nf; f++) {
      int8_t* dst = &out[off + (size_t) f * m];
      const std::vector<int8_t>& fr = frames[f];
      if (l == 0u) {
        for (uint32_t i = 0; i < 256u; i++) dst[i] = i < fr.size() ? fr[i] : 0;
        continue;
      }
      double re[128] = {}, im[128] = {};
      for (uint32_t h = 1; h <= top; h++) {
        double a = 0, b = 0;
        for (uint32_t i = 0; i < 256u; i++) {
          const double x = i < fr.size() ? (double) fr[i] : 0.0;
          const uint32_t ix = (h * i) & 255u;
          a += x * cs[ix];
          b += x * cs[256u + ix];
        }
        re[h] = 2.0 * a / 256.0;
        im[h] = -2.0 * b / 256.0;
      }
      for (uint32_t t = 0; t < m; t++) {
        double y = 0;
        for (uint32_t h = 1; h <= top; h++) {
          const uint32_t ix = (h * t * step) & 255u;
          const double lift = emph[(h * 256u) / m] / 16384.0;
          y += lift * (re[h] * cs[ix] - im[h] * cs[256u + ix]);
        }
        long q = std::lround(y);
        if (q > 127) q = 127; else if (q < -128) q = -128;
        dst[t] = (int8_t) q;
      }
    }
    off += (size_t) nf * m;
  }
  return out;
}

/** Pack 256-sample frames (int8) as an FSWT v3 image for the device sample slot. */
inline bool PackRefTableFrames(const std::vector<std::vector<int8_t>>& frames, std::vector<uint8_t>& out)
{
  if (frames.empty() || frames.size() > kRefMaxFrames)
    return false;
  const std::vector<int8_t> lv = RefLevels(frames);
  out.assign(512u + lv.size(), 0u);
  out[0] = 'F'; out[1] = 'S'; out[2] = 'W'; out[3] = 'T';
  out[4] = 3u; out[5] = 0u;
  out[6] = (uint8_t) frames.size();
  out[7] = 0u;
  for (size_t i = 0; i < lv.size(); i++) out[512u + i] = (uint8_t) lv[i];
  return true;
}

/* ---- the ported table banks (assets/wt_ref/tables.bin, bank_tables.bin; docs/WAVETABLE_REFERENCE.md) ----
 * tables.bin  ("SHTB"): u16 ver=1, u16 count, count x 24 B {name[20], u8 frames, u8 rsv, u16 scale
 *   Q12}, then each table's 256-sample frames (int8, level 0) - packed to FSWT v3 by RefLevels.
 * bank_tables.bin ("SHSB"): count x 40 B {name[20], bank[16], u8 frames, u8 rsv, u16 rsv}, then each
 *   table's 544 B frames as the reference bank stored them (6 band-limited levels, already the FSWT
 *   v3 payload). */
struct RefTable
{
  std::string name;          // the table's name
  std::string bank;          // "SHTB" or the bank's file stem
  uint32_t frames = 0;
  std::vector<int8_t> data;  // SHTB: frames x 256 level-0 samples; SHSB: frames x 544 six levels
  bool sixLevel = false;
};

inline bool ParseRefBin(const std::vector<uint8_t>& b, std::vector<RefTable>& out)
{
  if (b.size() < 12 || (std::memcmp(b.data(), "SHTB", 4) && std::memcmp(b.data(), "SHSB", 4)))
    return false;
  const bool shsb = !std::memcmp(b.data(), "SHSB", 4);
  if (b[4] != 1u || b[5] != 0u)
    return false;
  const uint32_t count = (uint32_t) b[6] | ((uint32_t) b[7] << 8);
  const size_t esz = shsb ? 40u : 24u, frame = shsb ? (size_t) kRefFrameBytes : 256u;
  if (12u + (size_t) count * esz > b.size())
    return false;
  size_t off = 12u + (size_t) count * esz;
  out.clear();
  for (uint32_t i = 0; i < count; i++)
  {
    const uint8_t* e = b.data() + 12u + (size_t) i * esz;
    RefTable t;
    char nm[24] = {}, bk[20] = {};
    std::memcpy(nm, e, 20);
    t.name = nm;
    if (shsb)
    {
      std::memcpy(bk, e + 20, 16);
      t.bank = bk;
    }
    else
      t.bank = "SHTB";
    t.frames = e[shsb ? 36 : 20];
    t.sixLevel = shsb;
    const size_t bytes = (size_t) t.frames * frame;
    if (off + bytes > b.size())
      return false;
    t.data.assign((const int8_t*) (b.data() + off), (const int8_t*) (b.data() + off + bytes));
    off += bytes;
    out.push_back(std::move(t));
  }
  return true;
}

inline bool LoadRefBin(const char* path, std::vector<RefTable>& out)
{
  std::ifstream f(path, std::ios::binary);
  if (!f)
    return false;
  const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return ParseRefBin(b, out);
}

/** One ported table -> an FSWT v3 image: RefLevels for a level-0 table, the stored frames as is
 *  for a six-level one. */
inline bool PackRefTable(const RefTable& t, std::vector<uint8_t>& out)
{
  if (t.frames == 0 || t.frames > kRefMaxFrames)
    return false;
  if (t.sixLevel)
  {
    if (t.data.size() != (size_t) t.frames * kRefFrameBytes)
      return false;
    out.assign(512u + t.data.size(), 0u);
    out[0] = 'F'; out[1] = 'S'; out[2] = 'W'; out[3] = 'T';
    out[4] = 3u; out[5] = 0u;
    out[6] = (uint8_t) t.frames;
    out[7] = 0u;
    for (size_t i = 0; i < t.data.size(); i++) out[512u + i] = (uint8_t) t.data[i];
    return true;
  }
  if (t.data.size() != (size_t) t.frames * 256u)
    return false;
  std::vector<std::vector<int8_t>> fr(t.frames, std::vector<int8_t>(256));
  for (uint32_t f = 0; f < t.frames; f++)
    std::memcpy(fr[f].data(), t.data.data() + (size_t) f * 256u, 256u);
  return PackRefTableFrames(fr, out);
}

/* ---- the ported preset banks (assets/wt_ref/bank_patches.bin, "SHPB") ----
 * "SHPB": u16 ver=1, u16 count, u32 rsv, then count x 104 B {char name[20]; char bank[16]; u8
 * category; u8 rsv[3]; u8 patch[64]} - a 64-byte wt_patch_t per bank preset, applied through
 * sk_host_wt_patch_set(). */
struct RefPreset
{
  std::string name, bank;
  uint8_t category = 0;
  std::array<uint8_t, 64> patch {};
};

inline bool ParseRefPresetBin(const std::vector<uint8_t>& b, std::vector<RefPreset>& out)
{
  if (b.size() < 12 || std::memcmp(b.data(), "SHPB", 4) || b[4] != 1u || b[5] != 0u)
    return false;
  const uint32_t count = (uint32_t) b[6] | ((uint32_t) b[7] << 8);
  if (12u + (size_t) count * 104u > b.size())
    return false;
  out.clear();
  for (uint32_t i = 0; i < count; i++)
  {
    const uint8_t* e = b.data() + 12u + (size_t) i * 104u;
    RefPreset p;
    char nm[24] = {}, bk[20] = {};
    std::memcpy(nm, e, 20);
    std::memcpy(bk, e + 20, 16);
    p.name = nm;
    p.bank = bk;
    p.category = e[36];
    std::memcpy(p.patch.data(), e + 40, 64);
    out.push_back(std::move(p));
  }
  return true;
}

inline bool LoadRefPresetBin(const char* path, std::vector<RefPreset>& out)
{
  std::ifstream f(path, std::ios::binary);
  if (!f)
    return false;
  const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return ParseRefPresetBin(b, out);
}

/** A 12 dB state-variable filter, TPT (topology-preserving, Zavalishin): unconditionally stable
 *  and exactly unity at DC; LP, BP and HP outputs. The full Serum filter set is future work. */
struct Svf
{
  float ic1 = 0, ic2 = 0;          // the integrator states
  void Reset() { ic1 = ic2 = 0; }
  /** cutoff in 0..1 of the rate (about 20 Hz..0.45 x it); res is the resonance (0 none, 1 rings). */
  void Run(float in, float cutoff, float res, float& lp, float& bp, float& hp)
  {
    cutoff = cutoff < 0 ? 0 : cutoff > 1 ? 1 : cutoff;
    res = res < 0 ? 0 : res > 1 ? 1 : res;
    const float w = 3.14159265358979f * (0.004f + 0.44f * cutoff);   // the cutoff's angle
    const float g = std::tan(w), k = 2.f - 1.9f * res;                // k: the damping (2 none)
    const float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    const float v3 = in - ic2;
    const float v1 = a1 * ic1 + a2 * v3;
    const float v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2.f * v1 - ic1;
    ic2 = 2.f * v2 - ic2;
    lp = v2;
    bp = v1;
    hp = in - k * v1 - v2;
  }
};

/** The filter types we build first (the guide's set is 76: docs/WAVETABLE_REFERENCE.md). Svf is the
 *  default; the others are variants of it or its neighbours. */
enum class FilterType : uint8_t { Svf, Ladder, Hp2, Bp2, Comb, Count };
/** One filter: the type, then its state. Run() fills lp / bp / hp as Svf does, so a caller
 *  written for the SVF works with every type. */
struct Filter
{
  FilterType type = FilterType::Svf;
  Svf svf;
  float st[4] = {};        // the ladder's four stages
  float line[64] = {};     // the comb's delay line
  uint32_t pos = 0;
  void Reset() { svf.Reset(); for (float& s : st) s = 0; for (float& s : line) s = 0; pos = 0; }
  void Run(float in, float cutoff, float res, float& lp, float& bp, float& hp)
  {
    cutoff = cutoff < 0 ? 0 : cutoff > 1 ? 1 : cutoff;
    res = res < 0 ? 0 : res > 1 ? 1 : res;
    switch (type)
    {
      case FilterType::Ladder: {   // four one-poles with feedback, tanh in the loop: the MG flavour
        const float g = 0.004f + 0.44f * cutoff, k = 3.9f * res;
        const float u = std::tanh(in - k * st[3]);
        float s = u;
        for (int i = 0; i < 4; i++) { st[i] += g * (std::tanh(s) - std::tanh(st[i])); s = st[i]; }
        lp = st[3];
        bp = st[1] - st[3];
        hp = in - lp - k * lp;
        break;
      }
      case FilterType::Hp2:         // the SVF's high-pass output again through it: 24 dB
      case FilterType::Bp2: {
        float l1, b1, h1;
        svf.Run(in, cutoff, res, l1, b1, h1);
        const float x = type == FilterType::Hp2 ? h1 : b1;
        float l2, b2, h2;
        svf.Run(x, cutoff, res, l2, b2, h2);
        lp = type == FilterType::Hp2 ? h2 : b2;
        bp = b2;
        hp = h2;
        break;
      }
      case FilterType::Comb: {     // a short delay, feedforward + feedback: the comb family
        const uint32_t len = 2u + (uint32_t)(60.f * (1.f - cutoff));
        const uint32_t i = pos % 64u, j = (i + 64u - len) % 64u;
        const float d = line[j];
        line[i] = in + d * 0.7f * res;
        pos++;
        lp = in * 0.5f + d * 0.5f;
        bp = d;
        hp = in - d;
        break;
      }
      default:
        svf.Run(in, cutoff, res, lp, bp, hp);
    }
  }
};

/** The BASS voice (the guide's pages 3-4): a monophonic 303-style saw into its own 4-pole
 *  ladder, with a decaying envelope on the cutoff, glide and an accent. CUT, RES, ENV depth,
 *  DCY, LVL, GLD and ACC are the page's knobs; BUS is the routing the FX rack's AUX INPUT /
 *  BUS MERGE read (kept here as the setting, the rack does the routing). */
struct Bass
{
  float cut = 0.5f, res = 0.3f, envDepth = 0.5f, dcy = 0.3f, lvl = 0.5f, gld = 0.f;
  uint8_t bus = 0;
  float phase = 0.f, inc = 0.f, target = 0.f, env = 0.f, accent = 0.f;
  Filter filt;
  void NoteOn(float step, float vel)
  {
    target = step;
    if (gld <= 0.f || inc <= 0.f)
      inc = step;                    // no glide (or the first note): on the pitch at once
    env = 1.f;
    accent = vel > 100.f / 127.f ? 1.f : 0.f;   // ACC: a hard velocity accents
  }
  float Tick(float sr)
  {
    inc += (target - inc) * (gld > 0 ? 1.f / (gld * sr + 1.f) : 1.f);   // GLD: the slide
    phase += inc;
    phase -= (int) phase;
    env -= env / ((0.02f + 2.f * dcy) * sr);        // DCY: the envelope's fall
    if (env < 0)
      env = 0;
    const float c = cut + envDepth * env * 0.5f + 0.2f * accent;
    float lp, bp, hp;
    filt.type = FilterType::Ladder;
    filt.Run(2.f * phase - 1.f, c < 0 ? 0 : c > 1 ? 1 : c, res * 0.9f + 0.1f * accent, lp, bp, hp);
    return lp * lvl * env * (1.f + 0.5f * accent);
  }
  void Reset() { phase = inc = target = env = accent = 0; filt.Reset(); }
};

/** A polyphonic voice pool (the guide: up to 8 notes from a 16-voice pool, smooth stealing):
 *  NoteOn picks a free voice, else fades out the quietest releasing one and reuses it. Each voice
 *  keeps a fade 0..1 the caller multiplies in, so a stolen voice does not click. */
struct Poly
{
  static constexpr uint32_t kMax = 16u;
  struct VoiceSlot
  {
    bool on = false, held = false;
    int note = 0;
    uint32_t age = 0;
    float fade = 1.f, level = 0.f;
  } v[kMax];
  uint32_t n = kMax, clock = 0;
  /** the slot a note takes: a free one, or the quietest releasing one (fading it out) */
  int NoteOn(int note)
  {
    uint32_t i, best = kMax;
    for (i = 0; i < n; i++)
      if (!v[i].on)
        break;
    if (i == n)   // full: steal the quietest releasing voice, else the oldest
    {
      for (uint32_t k = 0; k < n; k++)
        if (!v[k].held && (best == kMax || v[k].level < v[best].level || (v[k].level == v[best].level && v[k].age < v[best].age)))
          best = k;
      i = best == kMax ? 0u : best;
      v[i].fade = 0.f;    // the stolen voice fades in from silence
    }
    v[i].on = v[i].held = true;
    v[i].note = note;
    v[i].age = clock++;
    return (int) i;
  }
  void NoteOff(int note)
  {
    for (uint32_t i = 0; i < n; i++)
      if (v[i].on && v[i].held && v[i].note == note)
        v[i].held = false;
  }
  /** one sample's bookkeeping: a released voice fades out and frees; a stolen one fades in */
  void Tick()
  {
    for (uint32_t i = 0; i < n; i++)
    {
      VoiceSlot& s = v[i];
      if (!s.on)
        continue;
      if (!s.held)
      {
        s.fade -= 0.001f;
        if (s.fade <= 0.f)
        {
          s.fade = 0.f;
          s.on = false;
        }
      }
      else if (s.fade < 1.f)
        s.fade = s.fade + 0.001f > 1.f ? 1.f : s.fade + 0.001f;
    }
  }
  uint32_t Active() const
  {
    uint32_t c = 0;
    for (uint32_t i = 0; i < n; i++)
      c += v[i].on;
    return c;
  }
};

/** A wavetable oscillator: the phase, the frame position, the warp and the filter in one step. */
struct Osc
{
  double phase = 0;       // 0..1 in the cycle (unison voice 0)
  double frame = 0;       // 0..frames-1
  Filter filt;          // FILTER: the type (page 3) and its state
  uint32_t voices = 1;    // VOICES: unison copies, detuned around the pitch a spread
  float detune = 0.f;    // DETUNE: the spread, as a fraction of the pitch step
  float blend = 0.f;    // BLEND: the centre voice against the detuned copies
  float width = 0.f;    // WIDTH: the unison copies' stereo spread
  float range = 1.f;    // RANGE (page 3): scales the unison detune
  // the B-coupled warps (the guide's "(B)" modes): the other osc's last sample feeds this one
  enum BWarp : uint8_t { BOff, BPhaseDistort, BFm, BAm, BRm, BWarpCount } bWarp = BOff;
  float bWarpAmt = 0.f;  // AMOUNT for the B warp
  float last = 0.f;     // this osc's last output (the other reads it next sample)

  /** One sample; inc is the phase step (frequency / rate), wave the table. */
  float Tick(const Play& p, double inc, skwt::Remap warp, float warpAmt, float cutoff, float res, float other = 0.f)
  {
    /* the mip level for the note: a warp that squeezes the wave sweeps the table up to its cap
     * faster, so the effective step (and the level) follows the warp too */
    const double effInc = warpAmt > 0 ? inc * (double) WarpHarmCap(warp, warpAmt) : inc;
    const uint32_t lv = p.Level(1.0 / (effInc > 0 ? effInc : 1e-9));
    float x, xr = 0.f;
    double ph = phase;
    if (bWarp != BOff && bWarpAmt > 0.f)
    {   // PD bends the phase by the other's value, FM swings it, AM / RM scale the output
      const float k = bWarpAmt * other;
      if (bWarp == BPhaseDistort || bWarp == BFm)
      {
        ph += k * (bWarp == BFm ? 0.25 : 0.5);
        ph -= std::floor(ph);
      }
    }
    if (voices <= 1u)
    {
      x = p.Sample(ph, frame, lv);
      if (warpAmt > 0)
        x = p.Sample(skwt::RemapWarp(warp, warpAmt, (float) ph), frame, lv);
    }
    else
    {   // the copies spread evenly from -detune to +detune (voice 0 keeps the note's phase)
      x = 0;
      xr = 0;
      for (uint32_t u = 0; u < voices; u++)
      {
        const double off = (2.0 * (double) u / (double) (voices - 1u) - 1.0) * detune * range;
        double ph = phase + off * 0.5;
        ph -= std::floor(ph);
        const float sv = p.Sample(warpAmt > 0 ? skwt::RemapWarp(warp, warpAmt, (float) ph) : ph, frame, lv);
        x += sv;
        /* WIDTH: the copies spread across the pair (the leftmost to the left, the rightmost right) */
        const float side = voices > 1u ? (2.f * (float) u / (float) (voices - 1u) - 1.f) : 0.f;
        xr += sv * (1.f - side * width);
      }
      x /= (float) voices;
      xr /= (float) voices;
      /* BLEND: 0 the detuned copies alone, 1 the centre voice alone (the guide's page 2) */
      if (blend != 0.f)
      {
        const float centre = p.Sample(phase, frame, lv);
        x = x + (centre - x) * blend;
      }
    }
    float lp, bp, hp, lpr, bpr, hpr;
    filt.Run(x, cutoff, res, lp, bp, hp);
    if (voices > 1u && width > 0.f && xr != x) {   // the right copy through its own filter state
      filtR.Run(xr, cutoff, res, lpr, bpr, hpr);
    } else {
      lpr = lp;
    }
    rOut = lpr;
    if (bWarp == BAm || bWarp == BRm)   // AM: a unipolar multiplier (the other folded to 0..1); RM: the bipolar product
      lp = bWarp == BAm ? lp * (1.f - bWarpAmt + bWarpAmt * 0.5f * (other + 1.f))
                        : lp * (1.f - bWarpAmt + bWarpAmt * other);
    last = lp;
    phase += inc;
    if (phase >= 1)
      phase -= 1;
    return lp;
  }
  float rOut = 0.f;      // the right channel of the last Tick (WIDTH); equals the left when mono
  Filter filtR;          // the right channel's filter state
};

/** The modulation matrix (docs/WAVETABLE_REFERENCE.md): 16 slots, each a source to a destination by an
 *  amount, with BIPOLAR, a CURVE and an optional AUX source scaling it. The sources are the guide's
 *  own list, in its order. */
enum class Source : uint8_t
{
  Lfo1, Lfo2, Lfo3, Lfo4, Env1, Env2, Env3, Chaos1X, Chaos1Y, Chaos2X, Chaos2Y, Note, Rand, Velocity,
  ModWheel, Aftertouch, Bend, Macro1, Macro2, Macro3, Macro4, Cc2Breath, Cc5Glide, Fixed, VoiceMod,
  Count
};
inline constexpr uint32_t kMatrixSlots = 16u;
/** What a slot drives. The guide's full list is larger; these are the ones the voice applies. */
enum class Dst : uint8_t { Cutoff, Pitch, Level, Frame, Warp, Res, Sub, Noise, Count };
struct ModSlot
{
  Source src = Source::Lfo1, aux = Source::Count;   // Count: no aux
  Dst dst = Dst::Cutoff;
  bool bipolar = false, auxInvert = false;
  uint32_t curve = 0;                               // 0 linear, 1 exp, 2 S
  uint32_t auxCurve = 0;                             // the AUX source's own curve (page 3)
  float amount = 0.f;
};
/** The source's value (the caller supplies them; -1..1 for the oscillating ones, 0..1 for the rest). */
struct ModValues
{
  float v[(size_t) Source::Count] = {};
  float Get(Source s) const { return v[(size_t) s]; }
};
inline float ModCurve(uint32_t c, float a)
{
  a = a < 0 ? 0 : a > 1 ? 1 : a;
  if (c == 1u) return a * a;                        // exp: slow start
  if (c == 2u) return 0.5f - 0.5f * std::cos(3.14159265358979f * a);   // S
  return a;
}
/** One slot's contribution: source x amount (x aux), bipolar or unipolar (0..1 folded to 0..1). */
inline float ModRun(const ModSlot& s, const ModValues& in)
{
  float x = in.Get(s.src);
  /* the curve acts on the source's own range (0..1 shape), then BIPOLAR decides the span:
   * bipolar keeps the source's -1..1, otherwise it is folded to 0..1 */
  const bool neg = x < 0;
  x = ModCurve(s.curve, x < 0 ? -x : x);
  if (neg) x = -x;
  if (!s.bipolar) x = 0.5f * (x + 1.f);
  if (s.aux != Source::Count)
  {
    const float a0 = in.Get(s.aux);                 // the aux keeps its sign (MODE: in or inverted)
    const float a1 = s.auxInvert ? -a0 : a0;
    const float ac = ModCurve(s.auxCurve, a1 < 0 ? -a1 : a1);   // AUX CURVE on its magnitude
    x *= a1 < 0 ? -ac : ac;
  }
  return x * s.amount;
}

/** A minimal ADSR (the amp envelope): linear segments, 0..1 out. */
struct Adsr
{
  enum Stage { Idle, Attack, Hold, Decay, Sustain, Release } stage = Idle;
  float level = 0, a = 0.01f, h = 0.f, d = 0.2f, sus = 0.7f, r = 0.2f;
  uint32_t aCurve = 0, dCurve = 0, rCurve = 0;   // per stage: 0 linear, 1 exp (slow start), 2 S
  float held = 0;                  // seconds held so far
  void Reset() { stage = Idle; level = 0; held = 0; }
  void NoteOn() { stage = Attack; held = 0; }
  void NoteOff() { if (stage != Idle) stage = Release; }
  /** the progress 0..1 bent by the curve (1 exp: slow start, 2 S: slow at both ends) */
  static float CurveOf(uint32_t curve, float x)
  {
    x = x < 0 ? 0 : x > 1 ? 1 : x;
    if (curve == 1u) return x * x;
    if (curve == 2u) return 0.5f - 0.5f * std::cos(3.14159265358979f * x);
    return x;
  }
  /** the level with the stage's curve applied (A, D or R by where it is) */
  float Shape(float x) const
  {
    return CurveOf(stage == Release ? rCurve : stage == Decay || stage == Sustain ? dCurve : aCurve, x);
  }
  float Tick(float rate)
  {
    switch (stage)
    {
      case Attack: level += rate / (a * rate + 1); if (level >= 1) { level = 1; stage = Hold; } break;
      case Hold:
        held += rate;
        if (h <= 0.f || held >= h) stage = Decay;      // h 0: straight on
        break;
      case Decay: level -= rate / (d * rate + 1) * (1 - sus > 0.001f ? 1 : 0); if (level <= sus) { level = sus; stage = Sustain; } break;
      case Sustain: level = sus; break;
      case Release: level -= rate / (r * rate + 1); if (level <= 0) { level = 0; stage = Idle; } break;
      default: level = 0;
    }
    return Out();                                    // the stage's curve bends what a caller hears
  }
  /** the level with the curve applied, for a caller that reads it (not the raw ramp) */
  float Out() const { return Shape(level); }
};

/** An LFO with the guide's three modes (FREE keeps running, RETRIG restarts with each note,
 *  ENVELOPE runs once per note like an envelope) and its shape controls: SKEW moves the sine's peak
 *  earlier or later in the cycle, START / PEAK / END set the three levels it passes through, and
 *  RANDOM replaces the shape with a stepped (S&H) or smoothed random value, a new one each cycle. */
struct Lfo
{
  enum Mode : uint8_t { Free, Retrig, Envelope } mode = Free;
  enum Rand : uint8_t { Off, Sh, Smooth } random = Off;
  double phase = 0;
  float rate = 1.f;              // Hz (free-running)
  float bpm = 0.f;              // BPM (page 2): 0 = free; set, the rate is a note length at it
  float rateLen = 1.f;          // the synced length, in beats (RATE steps through these)
  double phaseStart = 0.0;     // PHASE (page 2): the cycle position a RETRIG / ENVELOPE starts from
  // the synced RATE's lengths, in beats: straight, dotted and triplet from 16 bars to 1/32
  static constexpr float kLens[43] = {
    64, 48, 32, 24, 16, 12, 8, 6, 4, 3, 2, 1.5f, 1, 0.75f, 0.5f, 0.375f, 0.25f, 0.1875f, 0.125f,
    0.09375f, 0.0625f, 0.046875f, 0.03125f, 20.0f/3.0f, 5, 10.0f/3.0f, 2.5f, 5.0f/3.0f, 1.25f, 0.625f,
    0.3125f, 0.15625f, 0.078125f, 14, 7, 3.5f, 1.75f, 0.875f, 0.4375f, 9, 4.5f, 2.25f, 1.125f
  };
  /** RATE steps through kLens (the guide: 43 lengths with BPM on); dir +1 / -1 wraps. */
  void StepRate(int dir)
  {
    int i = 0, best = 0;
    float bd = 1e9f;
    for (i = 0; i < 43; i++) {
      const float d = std::abs(kLens[i] - rateLen);
      if (d < bd) { bd = d; best = i; }
    }
    best = (best + (dir >= 0 ? 1 : 42)) % 43;
    rateLen = kLens[best];
  }
  // DRAW (page 5): up to 17 points, X in the cycle, Y its level, CURVE the bend to the next
  struct Pt { float x = 0, y = 0, curve = 0; };
  Pt pts[17];
  uint32_t nPoints = 0;        // < 2: the four-point shape
  /** DRAW editing (page 5): add a point after k (halfway to the next, on the line), delete the
   *  one at k (the two ends stay), or move point k's X between its neighbours. */
  int AddPoint(uint32_t k)
  {
    if (nPoints == 0u) {                            // the first edit keeps the current shape
      pts[0] = {0.f, Shape(0.f), 0.f};
      pts[1] = {1.f, Shape(1.f), 0.f};
      nPoints = 2;
    }
    if (nPoints >= 17u || k + 1u >= nPoints)
      return -1;
    for (uint32_t j = nPoints; j > k + 1u; j--)
      pts[j] = pts[j - 1u];
    pts[k + 1u].x = 0.5f * (pts[k].x + pts[k + 1u].x);
    pts[k + 1u].y = 0.5f * (pts[k].y + pts[k + 1u].y);
    pts[k + 1u].curve = 0.f;
    nPoints++;
    return (int)(k + 1u);
  }
  void DelPoint(uint32_t k)
  {
    if (nPoints < 3u || k == 0u || k + 1u >= nPoints)   // the two ends stay
      return;
    for (uint32_t j = k; j + 1u < nPoints; j++)
      pts[j] = pts[j + 1u];
    nPoints--;
  }
  uint32_t selPoint = 0;       // POINT: which point POINT X / Y edit
  void MovePointY(uint32_t k, float y)
  {
    if (k < nPoints)
      pts[k].y = y < -1.f ? -1.f : y > 1.f ? 1.f : y;
  }
  void MovePointX(uint32_t k, float x)
  {
    if (k >= nPoints)
      return;
    if (k == 0u) x = 0.f;
    if (k + 1u == nPoints) x = 1.f;
    if (k > 0u && x <= pts[k - 1u].x) x = pts[k - 1u].x + 1e-4f;
    if (k + 1u < nPoints && x >= pts[k + 1u].x) x = pts[k + 1u].x - 1e-4f;
    pts[k].x = x;
  }
  bool done = false;
  float skew = 0.5f;             // the peak's place in the cycle (0.5 = a plain sine)
  float start = 0.f, peak = 1.f, end = 0.f;   // the levels at phase 0, at the peak and at the cycle's end
  float rnd = 0, rndNext = 0;     // RANDOM: this cycle's value and the next one's
  float smooth = 0.f;            // SMOOTH (page 4): the one-pole time constant on the output, 0 = none
  float depth = 1.f;             // DEPTH (page 4): the output's scale
  bool bipolar = true;           // BIPOLAR (page 2): off folds the output to 0..1
  float sm = 0.f;                // the smooth filter's state
  uint32_t seed = 1;
  float NextRand() { seed = seed * 1664525u + 1013904223u; return ((seed >> 8) & 0xFFFFu) / 32768.f - 1.f; }
  void NoteOn()
  {
    if (mode != Free) { phase = phaseStart; done = false; }   // PHASE: where a restart starts
    rnd = rndNext = NextRand();
  }
  /** the shaped sine: the rising part 0..skew stretched to phase 0..1, the fall back to 0 */
  float Shape(float ph) const
  {
    if (nPoints >= 2u)                                  // DRAW (page 5): the drawn shape wins
    {
      uint32_t k = 0;
      while (k + 2u < nPoints && pts[k + 1u].x <= ph) k++;
      const Pt& p0 = pts[k];
      const Pt& p1 = pts[k + 1u < nPoints ? k + 1u : nPoints - 1u];
      const float dx = p1.x - p0.x;
      float a = dx > 1e-9f ? (ph - p0.x) / dx : 1.f;
      a = a < 0 ? 0 : a > 1 ? 1 : a;
      const float crv = p0.curve;                       // the bend to the next point
      if (crv != 0.f) a = crv > 0 ? std::pow(a, 1.f + 3.f * crv) : 1.f - std::pow(1.f - a, 1.f - 3.f * crv);
      return p0.y + (p1.y - p0.y) * a;
    }
    const float s = skew < 0.01f ? 0.01f : skew > 0.99f ? 0.99f : skew;
    if (ph < s)
    {
      const float a = ph / s;                          // 0..1 up to the peak
      return start + (peak - start) * std::sin(3.14159265358979f * 0.5f * a);
    }
    const float a = (ph - s) / (1.f - s);              // 0..1 down from the peak
    return peak + (end - peak) * (1.f - std::cos(3.14159265358979f * 0.5f * a));
  }
  /** one sample at rate; -1..1 */
  float Tick(float sr)
  {
    float v;
    if (random != Off)
      v = random == Sh ? rnd : rnd + (rndNext - rnd) * (float) phase;   // held, or the glide to the next
    else
      v = Shape((float) phase);
    if (smooth > 0) {                               // SMOOTH: a one-pole over the output
      sm += (v - sm) * (1.f - smooth);
      v = sm;
    }
    v *= depth;                                     // DEPTH
    if (!bipolar) v = 0.5f * (v + 1.f);              // BIPOLAR off: the output folded to 0..1
    /* BPM: the rate is a note length in beats (a beat is 60/bpm seconds), else Hz */
    const double hz = bpm > 0 ? (double) bpm / 60.0 / (rateLen > 0.f ? (double) rateLen : 1.0) : (double) rate;
    if (!(mode == Envelope && done))
      phase += hz / sr;
    if (phase >= 1)
    {
      if (mode == Envelope) { phase = 1; done = true; }
      else {
        phase -= 1;
        rnd = rndNext;
        rndNext = NextRand();
      }
    }
    return v;
  }
};

/** The two continuous chaos sources (the guide: CHAOS 1 Lorenz, CHAOS 2 Rossler, X and Y each).
 *  Each is an attractor integrated a step per Tick, its X and Y scaled into -1..1. */
struct Chaos
{
  enum Kind : uint8_t { Lorenz, Rossler } kind = Lorenz;
  float x = 0.1f, y = 0.f, z = 0.f;   // the state (Lorenz: x,y,z; Rossler: x,y,z)
  float rate = 0.02f;                // the step (per Tick): bigger wanders faster
  float bpm = 0.f;                  // BPM sync: 0 free, else the step scales with the tempo (120 = the base)
  float ox = 0, oy = 0;              // the attractor's centre, taken from the first state
  bool started = false;
  /** one step: a Lorenz (sigma 10, rho 28, beta 8/3) or Rossler (a 0.2, b 0.2, c 5.7) step */
  void Tick()
  {
    const float dt = rate * (bpm > 0.f ? bpm / 120.f : 1.f);   // BPM: faster tempo, faster wander
    if (kind == Lorenz)
    {
      const float dx = 10.f * (y - x), dy = x * (28.f - z) - y, dz = x * y - (8.f / 3.f) * z;
      x += dx * dt; y += dy * dt; z += dz * dt;
      z = z < 1.f ? 1.f : z > 60.f ? 60.f : z;   // the attractor's range: no runaway from a coarse step
    }
    else
    {
      const float dx = -(y + z), dy = x + 0.2f * y, dz = 0.2f + z * (x - 5.7f);
      x += dx * dt; y += dy * dt; z += dz * dt;
      x = x < -20.f ? -20.f : x > 20.f ? 20.f : x;
      y = y < -20.f ? -20.f : y > 20.f ? 20.f : y;
      z = z < -5.f ? -5.f : z > 30.f ? 30.f : z;
    }
    if (!started) { ox = x; oy = y; started = true; }
  }
  /** X and Y in -1..1: the deviation from the first state, the attractor's own spread scaled in */
  float X() const { return std::tanh((x - ox) * (kind == Lorenz ? 0.15f : 0.25f)); }
  float Y() const { return std::tanh((y - oy) * (kind == Lorenz ? 0.15f : 0.25f)); }
};

/** The FX rack (docs/WAVETABLE_REFERENCE.md "FX rack"): seven slots in order, each a module, an amount
 *  (MOVE) and an on switch. The modules are the guide's list; a slot runs its module on one
 *  sample at a time, so the rack is a chain the caller feeds. */
enum class FxModule : uint8_t
{
  None, HyperDim, Distortion, Flanger, Phaser, Chorus, Delay, Compressor, Reverb, Eq, FxFilter, Pump,
  AuxIn, BusMerge, Count
};
struct FxSlot
{
  enum Mode : uint8_t { Off, Thru, Split };   // AUX INPUT / BUS MERGE: how the two chains combine
  FxModule module = FxModule::None;
  float move = 0.5f;      // the amount, 0..1 (each module reads it its own way)
  float mix = 1.f;       // MIX: dry vs the effect's output
  float level = 1.f;     // LEVEL: the slot's output trim
  float release = 0.5f;  // RELEASE (PUMP): how much of the duck's length the swell takes
  float gain = 0.f;     // GAIN (COMPRESSOR): makeup, 0..1
  float dimSize = 0.f, dimMix = 0.f;   // HYPER/DIM page 2: the second delay's length and its mix
  uint8_t distFilt = 0, distWhen = 0;  // DISTORTION: FILTER OFF/PRE/POST (distWhen 0/1/2)
  uint8_t revType = 0;                // REVERB: 0 PLATE, 1 HALL
  bool link = false;                 // DELAY: LINK (the filtered feedback)
  float feedback = 0.f;              // FLANGER: how much of the wet returns
  float hyperUni = 0.f, hyperRate = 0.f, hyperDet = 0.f;   // HYPER: UNISON, RATE, DETUNE
  float phMix = 1.f;                 // PHASER: dry/wet
  float choLpf = 0.f;                // CHORUS: the wet's low-pass
  float dlyFreq = 0.5f, dlyBw = 0.5f; // DELAY: FREQ / BW of the feedback filter
  float fat2 = 0.f, wid = 0.f;        // FX FILTER: FAT (resonance) and STEREO
  float revLow = 0.f, revHigh = 0.f;  // its LOW CUT / HIGH CUT
  float distFreq = 0.5f, distQ = 0.f;  // its FREQ and Q
  bool distHp = false;                // its LP/HP
  float width = 0.f;   // FLANGER / CHORUS / PHASER / DELAY: 0 centered, 1 fully spread
  uint32_t poles = 4;  // PHASER: the all-pass stages
  bool ott = false;     // OTT (COMPRESSOR): three bands instead of one
  float z3 = 0.f;       // the OTT mid band's / EQ band 2's state
  uint8_t eqType1 = 0, eqType2 = 0;   // EQ: 0 PEAK, 1 SHELF, 2 the band's cut (HP / LP)
  float eq2 = 0.f;     // EQ band 2's gain
  float otto[3] = {};   // the OTT bands' envelope followers
  Mode mode = Thru;
  bool on = false;
  void MoveUp(FxSlot& above) { const FxSlot t = above; above = *this; *this = t; }   // MOVE: swap with the slot above
  // per-slot state
  float z1 = 0, z2 = 0;   // one-pole / follower state
  float ap[4] = {};       // the phaser's four all-pass states (one each, or they collapse)
  float line[2][128] = {};   // the short delay line (delay, chorus, flanger, phaser)
  uint32_t pos = 0;
  float ph = 0;
};
struct FxRack
{
  static constexpr uint32_t kSlots = 7u;
  FxSlot slot[kSlots];
  uint32_t nSlots = kSlots;       // SLOT: how many of the seven the rack runs (the rest idle)
  /** MODULE: set a slot's effect (the rack page's knob); off past the live slots. */
  bool SetModule(uint32_t k, FxModule md)
  {
    if (k >= nSlots)
      return false;
    slot[k].module = md;
    slot[k].on = md != FxModule::None;
    return true;
  }
  float rate = 44100.f;
  float bpm = 0.f;               // the tempo for the tempo-synced modules (0: free)
  // MASTER GLUE (the guide: a bus compressor after BUS MERGE): 0 off, else its amount
  float glue = 0.f;
  float glueEnv = 0.f;
  /** A note length in beats as samples at this rack's tempo and rate (0 when free-running). */
  static uint32_t Beats(float beats, float bpm, float rate)
  {
    if (bpm <= 0.f || beats <= 0.f)
      return 0;
    return (uint32_t)(beats * 60.f / bpm * rate);
  }

  /** one sample through every on slot, in order; aux is the side bus (0 when there is none) */
  float Run(float x, float aux = 0.f)
  {
    for (uint32_t k0 = 0; k0 < nSlots; k0++)
    {
      FxSlot& s = slot[k0];
      if (s.on && s.module != FxModule::None) {
        float y = One(s, x, aux, bpm, rate);
        if (s.module != FxModule::AuxIn && s.module != FxModule::BusMerge) {   // MIX and LEVEL
          y = x + (y - x) * s.mix;                    // the effect's share of the signal
          y *= s.level;                              // its output trim
        }
        x = y;
      }
    }
    if (glue > 0.f)      // the glue bus: a slow follower squashing the peaks, makeup after
    {
      const float ab = std::abs(x);
      glueEnv = ab > glueEnv ? glueEnv + (ab - glueEnv) * 0.3f : glueEnv * 0.9995f;
      const float g = 1.f / (1.f + glueEnv * glue);
      x = x * g * (1.f + 0.5f * glue);
    }
    return x;
  }
  static float One(FxSlot& s, float x, float aux, float bpm, float rate)
  {
    const float m = s.move < 0 ? 0 : s.move > 1 ? 1 : s.move;
    switch (s.module)
    {
      case FxModule::HyperDim: {   // a wide, detuned pair summed: a chorused double
        /* UNISON = the pair count, DETUNE how far apart, RATE the sweep's speed (the move scales all) */
        const uint32_t un = 1u + (uint32_t)(3.f * s.hyperUni);
        const float d = 0.5f + m * (1.f + 8.f * s.hyperDet);
        const uint32_t i = s.pos % 128u;
        s.line[0][i] = x;
        float y = x;
        for (uint32_t u = 0; u < un; u++) {
          const uint32_t nu = (uint32_t)(d * (1.f + 0.3f * (float) u));   // each copy further out
          const uint32_t j = (i + 128u - (nu ? nu : 1u)) % 128u;
          y += s.line[0][j];
        }
        y /= (float)(un + 1u);
        s.ph += 0.001f + 0.01f * s.hyperRate;          // the sweep
        if (s.ph > 6.2831853f) s.ph -= 6.2831853f;
        s.pos++;
        /* DIM: a second, longer delay mixed in by dimMix (page 2) */
        const uint32_t n2 = 2u + (uint32_t)(30.f * s.dimSize), j2 = (i + 128u - n2) % 128u;
        return y + (s.line[0][j2] - y) * s.dimMix;
      }
      case FxModule::Distortion: { // drive then a tanh, with an optional filter before or after
        const float g = 1.f + 9.f * m;
        float y = x;
        if (s.distFilt && s.distWhen == 1) {          // FILTER PRE
          s.z1 += (y - s.z1) * (0.02f + 0.4f * s.distFreq);
          y = s.distHp ? y - s.z1 : s.z1;
        }
        y = std::tanh(g * y) / std::tanh(g);
        if (s.distFilt && s.distWhen == 2) {          // FILTER POST
          s.z1 += (y - s.z1) * (0.02f + 0.4f * s.distFreq);
          y = s.distHp ? y - s.z1 : s.z1;
        }
        return y;
      }
      case FxModule::Flanger: {    // a swept short delay, mixed half
        const uint32_t n = 1u + (uint32_t)(18.f * m * (0.5f + 0.5f * std::sin(s.ph)));
        const uint32_t i = s.pos % 128u, j = (i + 128u - n) % 128u;
        s.line[0][i] = x + s.line[0][j] * (0.7f * s.feedback);   // FEEDBACK: the wet into the line again
        s.pos++;
        /* BPM: the sweep rate as a note length at the tempo, else the free rate; WIDTH widens the sweep */
        const uint32_t syn = FxRack::Beats(1.f, bpm, rate);
        s.ph = s.ph + (syn ? 6.2831853f / (float)syn : 0.0005f + 0.002f * m);
        if (s.ph > 6.2831853f) s.ph -= 6.2831853f;
        const float wet = s.line[0][j];
        return (1.f - 0.5f * (1.f - s.width)) * x + 0.5f * (1.f + s.width) * wet;   // WIDTH: dry vs wet
      }
      case FxModule::Phaser: {     // a chain of all-pass stages (POLES 2..8), summed with the dry
        const float a = 0.2f + 0.7f * m * (0.5f + 0.5f * std::sin(s.ph));
        const uint32_t poles = s.poles < 2u ? 2u : s.poles > 8u ? 8u : s.poles;
        float y = x;
        for (uint32_t k = 0; k < poles; k++)
        {
          const float o = -a * y + s.ap[k & 3u];       // each stage its own state (four held)
          s.ap[k & 3u] = y + a * o;
          y = o;
        }
        const uint32_t syn = FxRack::Beats(1.f, bpm, rate);
        s.ph = s.ph + (syn ? 6.2831853f / (float)syn : 0.001f);
        if (s.ph > 6.2831853f) s.ph -= 6.2831853f;
        /* MIX dry/wet; WIDTH blends the wet back toward the dry on a second tap (a wider swirl) */
        const float wet = y * (1.f - 0.5f * s.wid);
        return x + (wet - x) * s.phMix;               // MIX: 0 dry, 1 wet

      }
      case FxModule::Chorus: {     // a slow, deeper sweep
        const uint32_t n = 1u + (uint32_t)(8.f * m * (0.5f + 0.5f * std::sin(s.ph)));
        const uint32_t i = s.pos % 128u, j = (i + 128u - n) % 128u;
        s.line[0][i] = x;
        s.pos++;
        const uint32_t synC = FxRack::Beats(1.f, bpm, rate);
        s.ph = s.ph + (synC ? 6.2831853f / (float)synC : 0.0002f);
        if (s.ph > 6.2831853f) s.ph -= 6.2831853f;
        /* DELAY 2: a second tap; LPF: a one-pole on the wet */
        const uint32_t n2 = 1u + (uint32_t)(8.f * m * (0.5f + 0.5f * std::sin(s.ph * 1.7f + 1.f)));
        const uint32_t j2 = (i + 128u - n2) % 128u;
        float wet = 0.5f * (s.line[0][j] + s.line[0][j2]);
        s.z1 += (wet - s.z1) * (0.05f + 0.6f * s.choLpf);
        return 0.7f * x + 0.3f * s.z1;
      }
      case FxModule::Delay: {      // an echo; with BPM set, at the move's note length
        uint32_t n;
        const uint32_t synced = FxRack::Beats(0.0625f * 64.f * m, bpm, rate);   // 1/16..4 beats, 0 free
        if (synced) {
          n = synced < 1u ? 1u : synced > 126u ? 126u : synced;   // the line is 128 samples
        } else {
          n = 32u + (uint32_t)(95.f * m);
        }
        const uint32_t i = s.pos % 128u, j = (i + 128u - n) % 128u;
        const float y = s.line[0][j];
        /* FREQ / BW: the feedback through a band-pass (a one-pole pair), LINK mixes L and R */
        const float fcut = 0.02f + 0.5f * s.dlyFreq, fbw = 0.05f + 0.4f * s.dlyBw;
        s.z1 += (y - s.z1) * fcut;
        s.z3 += (s.z1 - s.z3) * fbw;
        const float fb = s.link ? s.z3 : y;
        s.line[0][i] = x + fb * 0.5f;                   // the feedback
        s.pos++;
        return x + 0.5f * y;
      }
      case FxModule::Compressor: { // a peak follower squashing the loud part
        /* OTT: three bands (the one-pole's low, its mid residue, the high), each compressed
         * harder than the single band; GAIN is the makeup on either */
        if (s.ott) {
          const float lo = s.z1 + (x - s.z1) * 0.05f;
          s.z1 = lo;
          const float midRaw = x - lo;
          const float mid = s.z3 + (midRaw - s.z3) * 0.2f;
          s.z3 = mid;
          const float hi = midRaw - mid;
          float y = 0;
          const float bands[3] = {lo, mid, hi};
          for (int k = 0; k < 3; k++) {
            const float ab = std::abs(bands[k]);
            float& st = s.otto[k];
            st = ab > st ? ab : st * 0.999f;              // each band its own follower
            y += bands[k] / (1.f + st * (1.f + 6.f * m));  // a stronger ratio, upward-ish
          }
          return y * (1.f + 3.f * s.gain);
        }
        const float env = std::abs(x) > s.z2 ? std::abs(x) : s.z2 * 0.999f;
        s.z2 = env;
        const float g = 1.f / (1.f + env * (0.5f + 3.f * m));
        return x * g * (1.f + 3.f * s.gain);
      }
      case FxModule::Reverb: {      // a short diffuse tail: three combs over one line
        const uint32_t n1 = 37u, n2 = 53u, n3 = 71u;
        const uint32_t i = s.pos % 128u;
        const float d1 = s.line[0][(i + 128u - n1) % 128u], d2 = s.line[0][(i + 128u - n2) % 128u],
                    d3 = s.line[0][(i + 128u - n3) % 128u];
        s.line[0][i] = x + (d1 + d2 + d3) * (0.25f + 0.5f * m);
        s.pos++;
        float y = x + 0.6f * (d1 + d2 + d3) / 3.f;
        /* LOW CUT / HIGH CUT: the tail trimmed at both ends (two one-poles) */
        s.z1 += (y - s.z1) * (0.005f + 0.1f * s.revLow);          // the high-pass
        s.z2 += ((y - s.z1) - s.z2) * (0.02f + 0.6f * (1.f - s.revHigh));   // the low-pass
        return s.z2 * (s.revType == 1 ? 1.2f : 1.f);              // HALL is a touch longer/brighter
      }
      case FxModule::Eq: {         // two bands: a low shelf / peak / high-pass, and a high one
        /* band 1 (the move is its gain), band 2 (eq2 the gain, eqType2 its type) */
        const float lo = s.z1 + (x - s.z1) * 0.1f;    // the split for band 1
        s.z1 = lo;
        const float hi = s.z3 + (x - s.z3) * 0.5f;    // the split for band 2
        s.z3 = hi;
        float y = x;
        switch (s.eqType1) {
          case 1: y += (lo - y) * 0.5f * m; break;    // LO SHELF
          case 2: y += (x - lo) * m; break;           // HP
          default: y += lo * m; break;                // PEAK
        }
        const float m2 = s.eq2;
        switch (s.eqType2) {
          case 1: y += (x - hi) * m2; break;          // LP
          case 2: y += (hi - y) * 0.5f * m2; break;   // HI SHELF
          default: y += hi * m2; break;               // PEAK
        }
        return y;
      }
      case FxModule::FxFilter: {   // a resonant low-pass, the move opening it
        const float c = 0.01f + 0.25f * m;
        /* FAT: the resonance (a feedback around the one-pole); STEREO opens the right side more */
        s.z1 = s.z1 + (x - s.z1 + s.z2 * (0.9f * s.fat2)) * c;
        s.z2 = s.z1;
        /* STEREO: a second channel of the same filter with the cutoff opened further, blended in */
        s.z3 = s.z3 + (x - s.z3) * (c * (1.f + s.wid));
        return s.z1 + (s.z3 - s.z1) * s.wid;
      }
      case FxModule::Pump: {       // tempo-synced ducking: RATE the length, the move its depth
        const uint32_t len = FxRack::Beats(0.25f, bpm, rate) ? FxRack::Beats(0.25f, bpm, rate) : 11025u;   // a 16th, or 1/4 s free
        s.ph += 1.f / (float)len;
        if (s.ph >= 1.f) s.ph -= 1.f;
        /* ducked at the start of each length, swelling back over `release` of it */
        const float rel = 0.05f + 0.9f * s.release;
        const float g = s.ph < rel ? s.ph / rel : 1.f;
        return x * (1.f - m * (1.f - g));
      }
      case FxModule::AuxIn:          // MODE: OFF bypasses, THRU sums the aux bus in, SPLIT the
        if (s.mode == FxSlot::Off)    // move blends the two (the guide's three settings)
          return x;
        if (s.mode == FxSlot::Split)
          return x * (1.f - m) + aux * m;
        return x + aux;
      case FxModule::BusMerge:       // the two buses blended: 0 all this one, 1 all the aux
        return s.mode == FxSlot::Off ? x : x * (1.f - m) + aux * m;
      default:
        return x;
    }
  }
};

/** The voice (docs/WAVETABLE_REFERENCE.md "Voice architecture"): two wavetable oscs, a sine sub and one shared
 *  filter, with the amp envelope (ENV 1), ENV 2 into the filter, ENV 3 and four LFOs, and the matrix.
 *  Render fills a block. */
/** The sub oscillator's shapes (the guide: SINE, TRIANGLE, SQUARE, SAW, ROUND RECT, PULSE). */
enum class SubShape : uint8_t { Sine, Tri, Square, Saw, RoundRect, Pulse, White, Pink, Count };
/** The noise shapes' state: the firmware's LCG chain and pink's one-pole (eng_wt.c wt_sub). */
struct SubNoise
{
  uint32_t lcg = 1;
  int32_t pink = 0;
};
inline float SubAt(SubShape sh, float ph, SubNoise& n)
{
  ph = ph - std::floor(ph);
  switch (sh)
  {
    case SubShape::Tri: return ph < 0.25f ? 4.f * ph : ph < 0.75f ? 2.f - 4.f * ph : 4.f * ph - 4.f;   // 0 rising, as the firmware
    case SubShape::Square: return ph < 0.5f ? 1.f : -1.f;
    case SubShape::Saw: return 2.f * ph - 1.f;
    case SubShape::RoundRect: {                  // the square's edges as ramps (the firmware's trapezoid)
      const float half = ph < 0.5f ? ph * 2.f : (ph - 0.5f) * 2.f;
      const float to = half < 1.f - half ? half : 1.f - half, edge = 0.125f;
      return (ph < 0.5f ? 1.f : -1.f) * (to < edge ? to / edge : 1.f);
    }
    case SubShape::Pulse: return ph < 0.25f ? 1.f : -1.f;
    case SubShape::White:                         // the LCG advanced per sample, as the firmware
      n.lcg = n.lcg * 1664525u + 1013904223u;
      return (float) (int32_t) (n.lcg >> 19) / 4096.f - 1.f;
    case SubShape::Pink:                          // white averaged down (the same one-pole)
      n.lcg = n.lcg * 1664525u + 1013904223u;
      n.pink += (((int32_t) (n.lcg >> 19) - 4096) - n.pink) >> 2;
      return (float) n.pink / 2048.f;
    default: return std::sin(6.2831853f * ph);
  }
}
inline float SubAt(SubShape sh, float ph)   // no state kept: the deterministic shapes only
{
  SubNoise n;
  return SubAt(sh, ph, n);
}

/** A small deterministic random per note (RAND CUT / TUN / PAN / VOL, VOICING page 2). */
struct NoteRandom
{
  uint32_t seed = 1;
  float Next() { seed = seed * 1664525u + 1013904223u; return ((seed >> 8) & 0xFFFFu) / 32768.f - 1.f; }
};

struct Voice
{
  Osc a, b;
  double frame = 0;                 // the matrix's frame movement (added to posBase)
  float posBase = 0;                // WT POS: the table position in frames, the osc page's first knob
  Remap warp = Remap::Flat;          // WARP: the read curve (page 1)
  float warpAmt = 0.f;              // AMOUNT: how far toward it
  float oscLevel = 1.f;             // LEVEL: the oscs' output level
  int oct = 0, semi = 0;             // OCT / SEMI (page 3), in octaves and semitones
  float fine = 0.f;                 // FINE, in cents
  bool phaseRand = false;            // PHASE RAND (page 4): a random start phase each note
  float pan = 0.f;                 // PAN: -1 left .. +1 right
  bool filterA = true, filterB = true, filterNoise = true;   // FILTER page 3: A, B, N through it
  bool filterSub = false;          // S: the sub through it too (off: the sub joins after)
  float drive = 0.f;              // DRIVE: gain into the filter's soft clip (page 1)
  float filterMix = 1.f;          // MIX: dry vs filtered (page 1)
  float keyTrack = 0.f;           // KEY TRK: the cutoff follows the note (page 2)
  float stereo = 0.f;            // STEREO: the cutoff spread between L and R (page 2)
  float fat = 0.5f;             // FAT (page 2): the filter type's extra character, here a damping bias
  float subPhase = 0, subLevel = 0.25f;
  float subBus = 0.f;              // SUB BUS: 0 the sub in the mix, 1 all of it on the aux bus
  SubShape subShape = SubShape::Sine;
  int subOct = 0;                  // SUB OCT (-4..+4): the sub's pitch, octaves from OSC A
  float subPitch = 0.f;             // SUB PITCH: fine, in semitones
  float noiseLevel = 0.f;          // NOISE level (the sub/noise page)
  float noiseColor = 0.f;          // NOISE COLOR: 0 dark .. 1 bright (a one-pole's cutoff)
  float noiseZ = 0.f;              // the noise filter's state
  float noiseZ2 = 0.f;             // the second stage (PINK)
  // the guide's seven noise colours: WHITE, PINK, BROWN, BLUE, CRUSH, RADIO, SID
  enum NoiseKind : uint8_t { White, Pink, Brown, Blue, Crush, Radio, Sid, NoiseCount } kind = White;
  uint32_t crushHold = 0;          // CRUSH: the held sample and its counter
  float crushVal = 0.f;
  uint32_t lfsr = 1u;              // SID: the 16-bit LFSR (a maximal-length Galois one, period 65535)
  SubNoise subNoise;                           // the noise shapes' LCG / pink state, per voice
  NoteRandom rnd;                              // per note: the seed changes on NoteOn
  float rndCut = 0, rndTune = 0, rndPan = 0, rndVol = 0;   // the last note's offsets (-1..1)
  float randAmount[4] = {0, 0, 0, 0};           // CUT, TUN, PAN, VOL depth
  Svf shared;                                  // the one filter for all notes (a voice here)
  Svf sharedR;                                 // its right-channel twin (STEREO's cutoff spread)
  Adsr amp, env2, env3;
  /* ENV 2 and ENV 3 are shared by every voice of a patch (the guide: each new note restarts
   * them from their current level, and they release when the last key is up). A caller that
   * keeps one SharedEnv per patch sets shEnv on every voice; left null, each voice has its own. */
  struct SharedEnv { Adsr env2, env3; uint32_t held = 0; int holdNotes[16] = {}; uint32_t nHeld = 0; };
  SharedEnv* shEnv = nullptr;
  Adsr& Env2() { return shEnv ? shEnv->env2 : env2; }
  Adsr& Env3() { return shEnv ? shEnv->env3 : env3; }
  float env2ToCutoff = 0.f;
  Lfo lfo[4];
  Chaos chaos[2];
  float vel = 0.5f;                  // the matrix's VELOCITY (0..1) and the wheel sources, set by the caller
  float wheel = 0.f, aftertouch = 0.f, bend = 0.f;
  float macros[4] = {};
  /* what each macro drives (HOME's "M1: CUTOFF" readout): filled from the matrix's slots whose
   * source is that macro, at most kMacroTargets each */
  static constexpr uint32_t kMacroTargets = 4u;
  Dst macroTargets[4][kMacroTargets] = {};
  uint32_t nMacroTargets[4] = {};
  void ScanMacroTargets()
  {
    for (uint32_t k = 0; k < 4u; k++) nMacroTargets[k] = 0;
    for (const ModSlot& sl : slots) {
      const int mk = (int) sl.src - (int) Source::Macro1;
      if (mk < 0 || mk > 3 || nMacroTargets[mk] >= kMacroTargets)
        continue;
      macroTargets[mk][nMacroTargets[mk]++] = sl.dst;
    }
  }
  /** LFO page 1's DEST shortcut: the first matrix slot LFO lf feeds, or -1 (the page reads it). */
  int LfoDest(uint32_t lf) const
  {
    if (lf >= 4u)
      return -1;
    const Source s = (Source) ((int) Source::Lfo1 + (int) lf);
    for (uint32_t k = 0; k < kMatrixSlots; k++)
      if (slots[k].src == s && slots[k].amount != 0.f)
        return (int) k;
    return -1;
  }
  /** LFO page 1's DEST / AMOUNT set: edits the slot LFO lf feeds, or takes a free one (a slot with
   *  no effect, amount 0) when it feeds none - the guide's "it grabs a free slot for it".
   *  Returns the slot index, -1 when every slot is in use. */
  int LfoAssign(uint32_t lf, Dst dst, float amount)
  {
    if (lf >= 4u)
      return -1;
    int k = LfoDest(lf);
    if (k < 0)
      for (uint32_t f = 0; f < kMatrixSlots; f++)
        if (slots[f].amount == 0.f) {
          k = (int) f;
          slots[f].src = (Source) ((int) Source::Lfo1 + (int) lf);
          break;
        }
    if (k < 0)
      return -1;
    slots[k].dst = dst;
    slots[k].amount = amount;
    return k;
  }
  int note = 60;
  // the voice-control steps (the guide: up to 8 steps of PAN, TUNE and MOD, the last the matrix's
  // VOICE MOD source, -64..+64): the note takes the next step
  struct VStep { float pan = 0, tune = 0; int mod = 0; };
  VStep steps[8];
  uint32_t nSteps = 0, stepIdx = 0;
  VStep step() const { return nSteps ? steps[stepIdx % nSteps] : VStep{}; }
  ModSlot slots[kMatrixSlots];
  // VOICING: glide and the monophonic modes (the guide's page)
  enum GlideMode : uint8_t { GlideOff, GlideLegato, GlideAlways } glideMode = GlideOff;
  float glideTime = 0.f;             // seconds to the new pitch
  bool mono = false, legato = false;
  bool held = false;                // a key is down
  /* MONO's stack of the keys held lives with the patch (SharedEnv), since the keys span voices */
  static void Hold(SharedEnv* sh, int nt)
  {
    uint32_t k;
    if (!sh) return;
    for (k = 0; k < sh->nHeld && sh->holdNotes[k] != nt; k++)
      ;
    if (k == sh->nHeld && sh->nHeld < 16u) sh->holdNotes[sh->nHeld++] = nt;
  }
  static void Unhold(SharedEnv* sh, int nt)
  {
    uint32_t k;
    if (!sh) return;
    for (k = 0; k < sh->nHeld && sh->holdNotes[k] != nt; k++)
      ;
    if (k == sh->nHeld) return;
    for (; k + 1u < sh->nHeld; k++) sh->holdNotes[k] = sh->holdNotes[k + 1u];
    sh->nHeld--;
  }
  /** the top key still held, or 0 (MONO falls back to it). */
  static int TopHeld(const SharedEnv* sh) { return sh && sh->nHeld ? sh->holdNotes[sh->nHeld - 1u] : 0; }
  double aCur = 0, bCur = 0, aTgt = 0, bTgt = 0;   // the oscs' step, sliding toward the target
  float glideStep = 0;              // per-sample fraction of the way (set in Render)
  bool targetSet = false;           // NoteOn set the oscs' step

  /** a note: in MONO a sounding voice slides to it (and, LEGATO, keeps its envelope) */
  void NoteOn(double aInc = 0, double bInc = 0)
  {
    const bool slide = glideMode == GlideAlways || (glideMode == GlideLegato && held);
    if (!slide) {
      aCur = aInc; bCur = bInc;       // no glide: the oscs start at the note
    }
    if (aInc != 0 || bInc != 0) {          // the caller gave the note's step: the glide path
      aTgt = aInc; bTgt = bInc;
      targetSet = true;
    }
    Hold(shEnv, note);
    /* MONO keeps the keys held: a note played over another is "over" while an earlier key is
     * still down (the top one released, the next still held, goes back to it) */
    const bool over = legato && (held || (shEnv && shEnv->held > 0u) || (shEnv && shEnv->nHeld > 1u));
    if (!(mono && over)) {
      rnd.seed = rnd.seed * 1664525u + 1u;
      rndCut = rnd.Next() * randAmount[0];
      rndTune = rnd.Next() * randAmount[1];
      rndPan = rnd.Next() * randAmount[2];
      rndVol = rnd.Next() * randAmount[3];
      amp.NoteOn();
      if (!over || !shEnv) {                       /* LEGATO over another note: the shared envs go on */
        Env2().NoteOn();
        Env3().NoteOn();
      }
      if (shEnv) shEnv->held++;
      if (over) amp.stage = Adsr::Sustain;          // its amp jumps to sustain rather than attacking
      for (Lfo& l : lfo)
        l.NoteOn();
      if (phaseRand) {                     // a random start phase (the osc page's RAND)
        a.phase = (rnd.Next() * 0.5f + 0.5f);
        b.phase = (rnd.Next() * 0.5f + 0.5f);
      }
    }
    held = true;
  }
  /** A CC from the keyboard or the DAW: the four macros ride CC 16-19 (the guide's factory map);
   *  anything else is ignored here. Returns true when it was one of them. */
  bool Cc(uint32_t cc, float val01)
  {
    const float c01 = val01 < 0 ? 0 : val01 > 1 ? 1 : val01;
    if (cc >= 16u && cc <= 19u) { macros[cc - 16u] = c01; return true; }
    if (cc == 2u) { breath = c01; return true; }     // CC2 BREATH (a wind controller)
    if (cc == 5u) { cc5Glide = c01; return true; }   // CC5 GLIDE
    return false;
  }
  float breath = 0.f, cc5Glide = 0.f;   // the matrix's CC2 BREATH / CC5 GLIDE sources
  /** a key up: the next note takes the next step (the first note took step 0) */
  void NoteOff()
  {
    const bool wasHeld = held;                       // a second NoteOff must not free another voice's hold
    held = false;
    Unhold(shEnv, note);
    if (nSteps) stepIdx++;
    amp.NoteOff();
    if (!shEnv) {
      Env2().NoteOff();
      Env3().NoteOff();
    } else if (wasHeld && shEnv->held > 0u && --shEnv->held == 0u) {   // the shared envs release on the last key
      Env2().NoteOff();
      Env3().NoteOff();
    }
  }

  /** n samples at rate into out; aInc/bInc are the oscs' phase steps, cutoff/res the filter's. */
  void Render(const Play& ta, const Play& tb, float* out, uint32_t n, float rate, double aInc, double bInc,
              float cutoff, float res, float* outAux = nullptr)
  {
    ModValues mv;
    if (!targetSet) { aTgt = aInc; bTgt = bInc; aCur = aInc; bCur = bInc; }   // NoteOn not called: no glide
    glideStep = glideTime > 0 ? 1.f / (glideTime * rate) : 1.f;
    const double koct = std::pow(2.0, (double) oct + (double) semi / 12.0 + (double) fine / 1200.0);   // OCT/SEMI/FINE
    const double ksub = std::pow(2.0, (double) subOct + (double) subPitch / 12.0);                    // SUB OCT / PITCH
    /* PAN: the voice's knob plus this note's voice-control step (VOICING page 3) */
    const float pstep = step().pan + rndPan;         // the step's PAN + the note's random pan
    const float pnet = pan + pstep < -1 ? -1 : pan + pstep > 1 ? 1 : pan + pstep;
    const float gl = pnet > 0 ? 1.f - pnet : 1.f, gr = pnet < 0 ? 1.f + pnet : 1.f;
    for (uint32_t i = 0; i < n; i++)
    {
      if (targetSet) {
        aCur += (aTgt - aCur) * glideStep;
        bCur += (bTgt - bCur) * glideStep;
        aInc = aCur; bInc = bCur;
      }
      mv.v[(size_t) Source::Lfo1] = lfo[0].Tick(rate);
      mv.v[(size_t) Source::Lfo2] = lfo[1].Tick(rate);
      mv.v[(size_t) Source::Lfo3] = lfo[2].Tick(rate);
      mv.v[(size_t) Source::Lfo4] = lfo[3].Tick(rate);
      mv.v[(size_t) Source::Env1] = amp.level;
      mv.v[(size_t) Source::Env2] = Env2().Tick(1.f / rate);
      mv.v[(size_t) Source::Env3] = Env3().Tick(1.f / rate);
      chaos[0].Tick();
      chaos[1].Tick();
      mv.v[(size_t) Source::Chaos1X] = chaos[0].X();
      mv.v[(size_t) Source::Chaos1Y] = chaos[0].Y();
      mv.v[(size_t) Source::Chaos2X] = chaos[1].X();
      mv.v[(size_t) Source::Chaos2Y] = chaos[1].Y();
      mv.v[(size_t) Source::Note] = (float)(note - 60) / 60.f;
      mv.v[(size_t) Source::Rand] = rnd.Next();
      mv.v[(size_t) Source::Velocity] = vel;
      mv.v[(size_t) Source::VoiceMod] = (float)step().mod / 64.f;
      mv.v[(size_t) Source::ModWheel] = wheel;
      mv.v[(size_t) Source::Aftertouch] = aftertouch;
      mv.v[(size_t) Source::Bend] = bend;
      mv.v[(size_t) Source::Cc2Breath] = breath;
      mv.v[(size_t) Source::Cc5Glide] = cc5Glide;
      for (int k = 0; k < 4; k++)
        mv.v[(size_t) Source::Macro1 + (size_t)k] = macros[k];
      float mod = 0, mpitch = 0, mlevel = 0, mframe = 0, mwarp = 0, mres = 0, msub = 0, mnoise = 0;
      for (const ModSlot& s : slots) {
        const float c = ModRun(s, mv);
        switch (s.dst) {
          case Dst::Pitch: mpitch += c; break;
          case Dst::Level: mlevel += c; break;
          case Dst::Frame: mframe += c; break;
          case Dst::Warp: mwarp += c; break;
          case Dst::Res: mres += c; break;
          case Dst::Sub: msub += c; break;
          case Dst::Noise: mnoise += c; break;
          default: mod += c;
        }
      }
      const float cut = cutoff + mod + env2ToCutoff * Env2().level + rndCut;
      const double pmul = (1.0 + mpitch) * std::pow(2.0, (double) step().tune / 12.0 + (double) rndTune);   // the step's TUNE + the note's random tune
      frame += mframe;                               // its frame position, shared by both oscs
      if (frame < 0) frame = 0;
      a.frame = b.frame = posBase + frame;            // WT POS, then the matrix on top
      /* FILTER page 3 (A / B / N / S): each source goes through the shared filter or around it;
       * both oscs always tick (their phase must run) and only their routing changes */
      const float wsum = warpAmt + mwarp;             // WARP dest
      const float wAmt = wsum < 0 ? 0 : wsum > 1 ? 1 : wsum;
      const float xa = a.Tick(ta, aInc * pmul * koct, warp, wAmt, 1.f, 0.f, b.last);
      const float xb = b.Tick(tb, bInc * pmul * koct, warp, wAmt, 1.f, 0.f, a.last);
      const float xaR = a.rOut, xbR = b.rOut;          /* WIDTH's right side */
      float xs, xn;
      {
        const double subInc = aInc * ksub;            /* the sub at SUB OCT / SUB PITCH from OSC A */
        subPhase = subPhase + (float) subInc >= 1 ? subPhase + (float) subInc - 1 : subPhase + (float) subInc;
        xs = (subLevel + msub) * SubAt(subShape, subPhase, subNoise);   // the SUB dest moves its level
        xn = 0;
        if (noiseLevel > 0) {
          const float wn = (float)(int32_t) (rnd.Next() * 4096.f);      /* the voice's LCG, -4096..4096 */
          const float cutf = 0.02f + 0.5f * noiseColor;                 /* COLOR: the one-pole's cutoff */
          float nv;
          switch (kind) {
          case Pink:                                  // two averaged stages: more low end than white
            noiseZ += (wn - noiseZ) * cutf;
            noiseZ2 += (noiseZ - noiseZ2) * cutf;
            nv = noiseZ2;
            break;
          case Brown:                                 // an integrated (leaky) white: the low rumble
            noiseZ = (noiseZ + wn * 0.05f) * 0.99f;
            nv = noiseZ * 2.f;
            break;
          case Blue:                                  // the difference: the high hiss
            nv = (wn - noiseZ) * 0.5f;
            noiseZ = wn;
            break;
          case Crush:                                 // a held, quantized sample
            if ((crushHold++ & 7u) == 0u) crushVal = (float)((int)wn / 512 * 512) * 0.4f;
            nv = crushVal;
            break;
          case Radio:                                 // bursts of white, gated slowly
            noiseZ += (wn - noiseZ) * 0.0005f;
            nv = wn * (((crushHold++ >> 8) & 1u) ? 1.f : 0.05f);   /* bursts of white */
            break;
          case Sid: {                                 // a clocked LFSR, the chiptune crunch
            if ((crushHold++ & 3u) == 0u) {
              lfsr = (lfsr >> 1) ^ ((lfsr & 1u) ? 0xB400u : 0u);   // the 16-bit sequence, one bit per clock
              crushVal = (lfsr & 1u) ? 3072.f : -3072.f;           // 0.75: a square is the loudest colour as it is
            }
            noiseZ += (crushVal - noiseZ) * cutf;      // the same one-pole as white: the edges toned
            nv = noiseZ;
            break;
          }
          default:                                    // WHITE
            noiseZ += (wn - noiseZ) * cutf;
            nv = noiseZ;
          }
          xn = (noiseLevel + mnoise) * nv;          // the NOISE dest moves its level
        }
      }
      /* S through the filter; but the bus is a DRY send: with SUB BUS open the sub leaves the filter */
      const float subToFilt = filterSub && subBus <= 0.f ? xs : 0.f;
      const float inF = ((filterA ? xa : 0.f) + (filterB ? xb : 0.f)) * oscLevel +
                        subToFilt + (filterNoise ? xn : 0.f);
      const float around = ((filterA ? 0.f : xa) + (filterB ? 0.f : xb)) * oscLevel;   /* past the filter */
      float lp, bp, hp;
      /* DRIVE: gain in, a tanh soft clip; KEY TRK: the cutoff follows the note */
      const float drv = 1.f + 6.f * drive;
      const float din = drive > 0 ? std::tanh(drv * inF) / drv : inF;
      const float kcut = cut + keyTrack * (float)(note - 60) / 60.f * 0.4f;
      const float cin = kcut < 0 ? 0 : kcut > 1 ? 1 : kcut;
      const float rres = res + mres < 0 ? 0 : res + mres > 1 ? 1 : res + mres;   // the RES dest
      /* FAT: a damping bias on the resonance (0 leaner and tighter, 1 rounder and fuller) */
      const float fres = rres + (fat - 0.5f) * 0.2f;
      shared.Run(din, cin, fres < 0 ? 0 : fres > 1 ? 1 : fres, lp, bp, hp);
      const float filtered = lp + around + (filterSub && subBus <= 0.f ? 0.f : xs) + (filterNoise ? 0.f : xn);
      const float dry = ((xa + xb) * oscLevel + xs + xn);
      const float sig = dry + (filtered - dry) * filterMix;   // MIX: 0 dry, 1 filtered
      const float env = amp.Tick(1.f / rate) * (1.f + rndVol) * (1.f + mlevel);
      /* SUB BUS: the sub's share of the output goes to the aux bus instead (FX A <- DRY -> AUX),
       * the rest of the signal stays dry */
      if (subBus > 0.f) {
        const float subOut = xs * env * gl * subBus;
        out[i] = sig * env * gl - subOut;
        if (outAux)
          outAux[i] += subOut;
      } else
        out[i] = sig * env * gl;
      if (outR) {   // the right channel: the pan, the oscs' stereo width, and STEREO's cutoff spread
        const float sigR = sig + ((xaR + xbR) - (xa + xb)) * oscLevel * filterMix;
        const float kR = cin + stereo * 0.25f;        // STEREO: the right cutoff opens a little
        float lR, bR, hR;
        sharedR.Run(din, kR < 0 ? 0 : kR > 1 ? 1 : kR, fres < 0 ? 0 : fres > 1 ? 1 : fres, lR, bR, hR);   // the same resonance + FAT as the left
        outR[i] = (sigR + (lR - lp) * filterMix) * env * gr;
      }
    }
  }
  float* outR = nullptr;             // optional right channel: PAN gives the pair; null keeps mono
};

}  // namespace skwt
