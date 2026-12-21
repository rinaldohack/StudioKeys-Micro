/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#pragma once

/* Reads a Serum-style wavetable WAV (Stage 6d, docs/SHRUB_SPEC.md "Wavetable format"): a mono WAV of
 * stacked single-cycle frames, 2048 samples each, up to 64 frames (a longer one is thinned to 64
 * evenly spaced frames, as the reference does). The frame size comes from the file's "clm " chunk
 * when it states one (Serum's own exports do), else it must be 2048. Built on SkWav.h, which already
 * mixes any channel count to mono and accepts PCM and float WAVs. */

#include "SkWav.h"

#include <cmath>
#include <cstdint>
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
  const uint32_t total = (uint32_t) a.mono.size() / kFrame;
  if (!total)
  {
    err = "shorter than one frame";
    return 0;
  }
  const uint32_t n = total > kMaxFrames ? kMaxFrames : total;   // thinned: the frame at i * total / n
  out.frames.assign(n, {});
  out.rate = a.rate;
  for (uint32_t i = 0; i < n; i++)
  {
    const uint32_t src = total > kMaxFrames ? (uint32_t) ((uint64_t) i * total / n) : i;
    const float* p = a.mono.data() + (size_t) src * kFrame;
    out.frames[i].assign(p, p + kFrame);
  }
  return 1;
}

}  // namespace skwt
