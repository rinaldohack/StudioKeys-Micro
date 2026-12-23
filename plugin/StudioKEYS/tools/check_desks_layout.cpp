/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
// Layout verifier for the P7 engine desks (plugin/StudioKEYS/{Lofi,Sample,Voice,Trio,Grain,
// Phys,Noise}Desk.h).
//
// The nine desks share one skeleton: three module columns (scope | params | params) over a
// full-width ADSR strip. This re-implements the IRECT math with the same iPlug2 helpers and
// asserts, for the real editor size and a few smaller ones, that nothing overlaps, everything
// stays inside the desk body, and the knobs/scope keep a usable size.
//
// Build/run: tools/check_desks_layout.sh
#include "../VirusParams.gen.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

struct R
{
  float L, T, Rr, B;
  float W() const { return Rr - L; }
  float H() const { return B - T; }
  float MH() const { return 0.5f * (T + B); }
  R GetPadded(float p) const { return {L - p, T - p, Rr + p, B + p}; }
  R GetFromTop(float a) const { return {L, T, Rr, T + a}; }
  R GetFromBottom(float a) const { return {L, B - a, Rr, B}; }
  R GetFromRight(float a) const { return {Rr - a, T, Rr, B}; }
  R GetFromLeft(float a) const { return {L, T, L + a, B}; }
  R GetReducedFromTop(float a) const { return {L, T + a, Rr, B}; }
  R GetReducedFromBottom(float a) const { return {L, T, Rr, B - a}; }
  R GetReducedFromLeft(float a) const { return {L + a, T, Rr, B}; }
  R GetReducedFromRight(float a) const { return {L, T, Rr - a, B}; }
  R GetHPadded(float p) const { return {L - p, T, Rr + p, B}; }
  R SubV(int n, int i) const
  {
    const float h = H() / (float) n;
    return {L, T + h * i, Rr, T + h * (i + 1)};
  }
  R SubH(int n, int i) const
  {
    const float w = W() / (float) n;
    return {L + w * i, T, L + w * (i + 1), B};
  }
  R GridCell(int idx, int nr, int nc) const { return SubV(nr, idx / nc).SubH(nc, idx % nc); }
  R GetCentredInside(float side) const
  {
    const float x = std::min(side, W()), y = std::min(side, H());
    const float cx = 0.5f * (L + Rr), cy = 0.5f * (T + B);
    return {cx - x * 0.5f, cy - y * 0.5f, cx + x * 0.5f, cy + y * 0.5f};
  }
};

static int gFail = 0;

static bool Overlaps(const R& a, const R& b)
{
  const float ix = std::min(a.Rr, b.Rr) - std::max(a.L, b.L);
  const float iy = std::min(a.B, b.B) - std::max(a.T, b.T);
  return ix > 0.01f && iy > 0.01f;
}

static void Check(bool ok, const char* desk, const char* what, float w = 0.f, float h = 0.f)
{
  if (ok)
    return;
  std::printf("FAIL %-7s %-28s (%.1f x %.1f)\n", desk, what, w, h);
  ++gFail;
}

static void Sane(const R& r, const char* desk, const char* what)
{
  Check(r.W() > 0.f && r.H() > 0.f, desk, what, r.W(), r.H());
}

/** Desk skeleton check. Fractions come from each desk's Attach*Desk(). */
static void Desk(const char* name, float scopeFrac, float midFrac, float rightFrac, float w, float h)
{
  const R body{0.f, 0.f, w, h};
  const float stripH = std::clamp(h * 0.28f, 60.f, 92.f);
  const R top = body.GetReducedFromBottom(stripH + 6.f);
  const R strip = body.GetFromBottom(stripH);

  const R scopeCol = top.GetFromLeft(w * scopeFrac).GetPadded(-3.f);
  const R midCol = top.GetReducedFromLeft(w * scopeFrac).GetFromLeft(w * midFrac).GetPadded(-3.f);
  const R rightCol = top.GetFromRight(w * rightFrac).GetPadded(-3.f);

  Sane(top, name, "top");
  Sane(strip, name, "strip");
  Sane(scopeCol, name, "scope column");
  Sane(midCol, name, "mid column");
  Sane(rightCol, name, "right column");

  /* Columns must not touch: the -3 gutters are what keeps them apart. */
  Check(!Overlaps(scopeCol, midCol), name, "scope/mid overlap", w, h);
  Check(!Overlaps(midCol, rightCol), name, "mid/right overlap", w, h);
  Check(!Overlaps(scopeCol, rightCol), name, "scope/right overlap", w, h);
  Check(!Overlaps(top, strip), name, "top/strip overlap", w, h);
  Check(rightCol.Rr <= body.Rr + 0.01f, name, "right column spills", w, h);
  Check(strip.B <= body.B + 0.01f, name, "strip spills", w, h);

  /* The scope's control area. */
  const R scope = scopeCol.GetReducedFromTop(22.f).GetPadded(-5.f);
  Sane(scope, name, "scope area");
  Check(scope.W() >= 120.f && scope.H() >= 60.f, name, "scope too small", scope.W(), scope.H());
  Check(!Overlaps(scope, strip), name, "scope/strip overlap", w, h);

  /* Two 2x2 param blocks. A knob cell needs room for its label, dial and value. */
  for (int c = 0; c < 2; ++c)
  {
    const R col = c == 0 ? midCol : rightCol;
    const R inner = col.GetReducedFromTop(22.f).GetPadded(-3.f);
    Sane(inner, name, "param block");
    std::vector<R> cells;
    for (int i = 0; i < 4; ++i)
      cells.push_back(inner.GridCell(i, 2, 2).GetPadded(-3.f));
    for (int i = 0; i < 4; ++i)
    {
      Sane(cells[(size_t) i], name, "param cell");
      /* SkParamKnob sizes its label and value strips from the cell, so 52 px still gives a
       * ~25 px dial — below that the desk reads as a grid of dots. */
      Check(cells[(size_t) i].W() >= 44.f && cells[(size_t) i].H() >= 52.f, name, "param cell too small",
            cells[(size_t) i].W(), cells[(size_t) i].H());
      for (int j = i + 1; j < 4; ++j)
        Check(!Overlaps(cells[(size_t) i], cells[(size_t) j]), name, "param cells overlap", w, h);
    }
    for (const R& cell : cells)
      Check(cell.Rr <= col.Rr + 0.01f && cell.B <= col.B + 0.01f, name, "param cell spills", w, h);
  }

  /* The ADSR strip: compact (no title row) when it is short, as AttachAdsrStrip() does. */
  const bool compact = strip.H() < 92.f;
  const R inner = strip.GetReducedFromTop(compact ? 6.f : 22.f).GetPadded(compact ? -4.f : -6.f);
  const R graph = inner.GetFromLeft(inner.W() * 0.44f).GetPadded(-2.f);
  const R knobs = inner.GetReducedFromLeft(inner.W() * 0.46f).GetPadded(-2.f);
  Sane(graph, name, "adsr graph");
  Sane(knobs, name, "adsr knobs");
  Check(!Overlaps(graph, knobs), name, "graph/knobs overlap", w, h);
  for (int i = 0; i < 4; ++i)
  {
    const R k = knobs.GridCell(i, 1, 4).GetCentredInside(54.f);
    Sane(k, name, "adsr knob");
    Check(k.H() >= 42.f, name, "adsr knob too small", k.W(), k.H());
    Check(k.B <= strip.B + 0.01f, name, "adsr knob spills", w, h);
  }
}

/**
 * SAMPLE skeleton: scope (with the USR1..USR3 drop bay under it) | params | params over the
 * ADSR strip. P19 moved the bay from a full-width row into the scope column precisely because the
 * old stack left the 2x2 param cells ~36 px tall at the shipped size: a menu needs 38 px for its
 * label + value bands, so they printed over each other. This now asserts the cells have that room.
 */
static void DeskWithBay(const char* name, float scopeFrac, float midFrac, float rightFrac, float w,
                        float h)
{
  const R body{0.f, 0.f, w, h};
  const float stripH = std::clamp(h * 0.28f, 60.f, 92.f);
  const R strip = body.GetFromBottom(stripH);
  const R top = body.GetReducedFromBottom(stripH + 6.f);

  const R scopeCol = top.GetFromLeft(w * scopeFrac).GetPadded(-3.f);
  const float bayH = std::clamp(scopeCol.H() * 0.30f, 42.f, 54.f);
  const R bay = scopeCol.GetFromBottom(bayH).GetPadded(-2.f);
  const R scopeBox = scopeCol.GetReducedFromBottom(bayH + 8.f);

  const R midCol = top.GetReducedFromLeft(w * scopeFrac).GetFromLeft(w * midFrac).GetPadded(-3.f);
  const R rightCol = top.GetFromRight(w * rightFrac).GetPadded(-3.f);

  Sane(top, name, "top");
  Sane(scopeBox, name, "scope box");
  Sane(bay, name, "slot bay");
  Check(!Overlaps(scopeCol, midCol), name, "scope/mid overlap", w, h);
  Check(!Overlaps(midCol, rightCol), name, "mid/right overlap", w, h);
  Check(!Overlaps(scopeBox, bay), name, "scope/bay overlap", w, h);
  Check(!Overlaps(top, strip), name, "top/strip overlap", w, h);
  Check(scopeBox.H() >= 60.f, name, "scope box too short", scopeBox.W(), scopeBox.H());
  Check(bay.H() >= 40.f, name, "bay too short", bay.W(), bay.H());
  for (int k = 0; k < 3; ++k)
  {
    const R pad = bay.GridCell(k, 1, 3).GetPadded(-3.f);
    Sane(pad, name, "slot pad");
    Check(pad.W() >= 56.f && pad.H() >= 34.f, name, "slot pad too small", pad.W(), pad.H());
  }

  for (int c = 0; c < 2; ++c)
  {
    const R col = c == 0 ? midCol : rightCol;
    const R inner = col.GetReducedFromTop(22.f).GetPadded(-3.f);
    Sane(inner, name, "param block");
    for (int i = 0; i < 4; ++i)
    {
      const R cell = inner.GridCell(i, 2, 2).GetPadded(-3.f);
      Sane(cell, name, "param cell");
      /* 52 px is the smallest cell that still gives SkParamKnob a dial and leaves a
       * SkParamMenu's label and value bands apart (the P19 bug had cells at 36 px). */
      Check(cell.W() >= 44.f && cell.H() >= 52.f, name, "param cell too small", cell.W(), cell.H());
      Check(cell.Rr <= col.Rr + 0.01f && cell.B <= col.B + 0.01f, name, "param cell spills", w, h);
    }
  }

  const bool compact = strip.H() < 92.f;
  const R inner = strip.GetReducedFromTop(compact ? 6.f : 22.f).GetPadded(compact ? -4.f : -6.f);
  const R graph = inner.GetFromLeft(inner.W() * 0.44f).GetPadded(-2.f);
  const R knobs = inner.GetReducedFromLeft(inner.W() * 0.46f).GetPadded(-2.f);
  Check(!Overlaps(graph, knobs), name, "graph/knobs overlap", w, h);
  for (int i = 0; i < 4; ++i)
  {
    const R k = knobs.GridCell(i, 1, 4).GetCentredInside(54.f);
    Sane(k, name, "adsr knob");
    Check(k.H() >= 42.f, name, "adsr knob too small", k.W(), k.H());
  }
}

static const char* VirusShortPill(const char* title)
{
  if (!title) return "";
  if (!std::strcmp(title, "Sub / Noise / Ring")) return "Sub/Noise";
  if (!std::strcmp(title, "Filter Common")) return "Flt Common";
  if (!std::strcmp(title, "Filter Env")) return "Flt Env";
  if (!std::strcmp(title, "Amp Env")) return "Amp Env";
  if (!std::strcmp(title, "Mod Matrix 1-3")) return "Matrix 1-3";
  if (!std::strcmp(title, "Mod Matrix 4-6")) return "Matrix 4-6";
  if (!std::strcmp(title, "Distortion / Sat")) return "Dist/Sat";
  if (!std::strcmp(title, "EQ / Boost")) return "EQ/Boost";
  if (!std::strcmp(title, "Delay / Reverb")) return "Dly/Rev";
  if (!std::strcmp(title, "Arpeggiator")) return "Arp";
  if (!std::strcmp(title, "Voice / Pitch")) return "Voice/Pitch";
  if (!std::strcmp(title, "Amp / Output")) return "Output";
  return title;
}

/** Osirus Virus B/C desk layout check (mirrors AttachVirusDesk in VirusDesk.h). */
static void VirusOsirusDesk(float heroW, float heroH)
{
  const R body{0.f, 22.f, heroW - 4.f, heroH - 2.f};
  constexpr float kPad = 4.f, kTabH = 24.f, kGap1 = 3.f, kPillH = 22.f, kGap2 = 4.f;
  const R inner = body.GetPadded(-kPad);
  const R tabBar = inner.GetFromTop(kTabH);
  const R pillBar = inner.GetReducedFromTop(kTabH + kGap1).GetFromTop(kPillH);
  const R gridWell = inner.GetReducedFromTop(kTabH + kGap1 + kPillH + kGap2);
  const R gIn = gridWell.GetPadded(-3.f);

  Check(!Overlaps(tabBar, pillBar), "VIRUS", "tab/pill overlap", heroW, heroH);
  Check(!Overlaps(pillBar, gridWell), "VIRUS", "pill/grid overlap", heroW, heroH);
  Check(gridWell.B <= body.B + 0.01f, "VIRUS", "grid spills body", heroW, heroH);

  std::vector<R> tabs;
  for (int t = 0; t < skvirus::kTITabCount; ++t)
  {
    const R tr = tabBar.GridCell(t, 1, skvirus::kTITabCount).GetHPadded(-2.f);
    Check(tr.W() >= 90.f && tr.H() >= 20.f, "VIRUS", "tab too small", tr.W(), tr.H());
    Check(tr.Rr <= tabBar.Rr + 0.01f, "VIRUS", "tab spills", heroW, heroH);
    tabs.push_back(tr);
  }
  for (size_t i = 0; i < tabs.size(); ++i)
    for (size_t j = i + 1; j < tabs.size(); ++j)
      Check(!Overlaps(tabs[i], tabs[j]), "VIRUS", "tabs overlap", heroW, heroH);

  for (int t = 1; t < skvirus::kTITabCount; ++t)
  {
    const skvirus::TITab& tb = skvirus::kTITabs[t];
    float totalW = 0.f;
    float weights[16] {};
    for (int i = 0; i < tb.npages; ++i)
    {
      weights[i] = (float) std::strlen(VirusShortPill(skvirus::kTIPages[tb.pages0 + i].title)) + 4.5f;
      totalW += weights[i];
    }
    float x = pillBar.L + 2.f;
    const float avail = std::max(1.f, pillBar.W() - 4.f);
    std::vector<R> pills;
    for (int i = 0; i < tb.npages; ++i)
    {
      const float pw = avail * (weights[i] / totalW);
      const R pr = R{x, pillBar.T, x + pw, pillBar.B}.GetHPadded(-1.5f);
      x += pw;
      Check(pr.W() >= 48.f && pr.H() >= 18.f, "VIRUS", "pill too small", pr.W(), pr.H());
      Check(pr.Rr <= pillBar.Rr + 0.01f, "VIRUS", "pill spills", heroW, heroH);
      pills.push_back(pr);
    }
    for (size_t i = 0; i < pills.size(); ++i)
      for (size_t j = i + 1; j < pills.size(); ++j)
        Check(!Overlaps(pills[i], pills[j]), "VIRUS", "pills overlap", heroW, heroH);
  }

  for (int pg = 0; pg <= skvirus::kTIPageCount; ++pg)
  {
    int nb = 16;
    if (pg > 0)
    {
      nb = 0;
      const skvirus::TIPage& p = skvirus::kTIPages[pg - 1];
      for (int r = 0; r < p.nruns; ++r)
        nb += skvirus::kTIPageRuns[p.runs0 + r][1] - skvirus::kTIPageRuns[p.runs0 + r][0] + 1;
    }
    std::vector<R> cells;
    if (nb > 8)
    {
      for (int i = 0; i < nb; ++i)
        cells.push_back(gIn.GridCell(i, 2, 8).GetPadded(-2.f));
    }
    else
    {
      const int cols = std::max(nb, 4);
      const float cellW = std::min(gIn.W() / (float) cols, 164.f);
      const float rowW = cellW * (float) nb;
      const float x0 = 0.5f * (gIn.L + gIn.Rr) - rowW * 0.5f;
      for (int i = 0; i < nb; ++i)
        cells.push_back(R{x0 + cellW * (float) i, gIn.T, x0 + cellW * (float) (i + 1), gIn.B}.GetPadded(-3.f));
    }
    for (size_t i = 0; i < cells.size(); ++i)
    {
      Check(cells[i].W() >= 76.f && cells[i].H() >= 56.f, "VIRUS", "knob cell too small", cells[i].W(), cells[i].H());
      Check(cells[i].L >= gIn.L - 0.01f && cells[i].Rr <= gIn.Rr + 0.01f &&
            cells[i].T >= gIn.T - 0.01f && cells[i].B <= gIn.B + 0.01f,
            "VIRUS", "knob cell spills", heroW, heroH);
      for (size_t j = i + 1; j < cells.size(); ++j)
        Check(!Overlaps(cells[i], cells[j]), "VIRUS", "knob cells overlap", heroW, heroH);
    }
  }
}

int main()
{
  struct D
  {
    const char* name;
    float a, b, c;
  };
  /* scope | params | params — each row sums to 1.0 (the -3 gutters make the gaps). */
  static const D desks[] = {
    {"LOFI", 0.32f, 0.30f, 0.38f},   {"SAMPLE", 0.40f, 0.28f, 0.32f},
    {"VOICE", 0.40f, 0.28f, 0.32f},  {"TRIO", 0.36f, 0.30f, 0.34f},
    {"GRAIN", 0.40f, 0.28f, 0.32f},  {"PHYS", 0.38f, 0.30f, 0.32f},
    {"NOISE", 0.40f, 0.28f, 0.32f},  {"PHASE", 0.42f, 0.30f, 0.28f},
  };

  /* The hero desk body at the shipped editor size (1280x880, PanelLayout.h): the desk band is
   * 46% of the padded height, minus the chrome, the 32 px title row and the shared 92 px VOICE
   * strip, so an engine desk gets ~237 px of height — not the 280 a naive body reads. */
  struct Size
  {
    const char* label;
    float w, h;
  };
  static const Size sizes[] = {{"1280x880 (shipped)", 937.4f, 237.6f},
                               {"narrow window", 860.f, 230.f},
                               {"smallest supported", 800.f, 225.f}};

  for (const D& d : desks)
    for (const Size& s : sizes)
    {
      std::printf("== %s @ %s\n", d.name, s.label);
      if (!std::strcmp(d.name, "SAMPLE"))
        DeskWithBay(d.name, d.a, d.b, d.c, s.w, s.h);
      else
        Desk(d.name, d.a, d.b, d.c, s.w, s.h);
    }

  for (const Size& s : sizes)
  {
    std::printf("== VIRUS (Osirus 5-tab / 24-page) @ %s\n", s.label);
    VirusOsirusDesk(s.w, s.h);
  }

  if (gFail)
  {
    std::printf("\n%d layout check(s) failed\n", gFail);
    return 1;
  }
  std::printf("\nall engine desk layouts ok\n");
  return 0;
}
