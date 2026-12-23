/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
// Layout verifier for skfm6::AttachFm6Desk & skfm6::AttachFmxDesk
// (plugin/StudioKEYS/Fm6Desk.h).
// Re-implements both FM (6-op DX7) and FM-X (8-op) desk IRECT math with the
// exact iPlug2 helpers used in Fm6Desk.h and asserts that no two control
// rectangles overlap, every panel contains its children, everything stays
// inside the desk body, and every knob has a readable dial (>= 16 px).
// Build/run: tools/check_fm6_layout.sh (or cl /std:c++17 /EHsc on Windows)
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

struct R
{
  float L, T, Rr, B;
  float W() const { return Rr - L; }
  float H() const { return B - T; }
  float MW() const { return 0.5f * (L + Rr); }
  float MH() const { return 0.5f * (T + B); }
  R GetPadded(float p) const { return {L - p, T - p, Rr + p, B + p}; }
  R GetFromTop(float a) const { return {L, T, Rr, T + a}; }
  R GetFromBottom(float a) const { return {L, B - a, Rr, B}; }
  R GetFromRight(float a) const { return {Rr - a, T, Rr, B}; }
  R GetFromLeft(float a) const { return {L, T, L + a, B}; }
  R GetReducedFromTop(float a) const { return {L, T + a, Rr, B}; }
  R GetReducedFromBottom(float a) const { return {L, T, Rr, B - a}; }
  R GetReducedFromRight(float a) const { return {L, T, Rr - a, B}; }
  R GetMidVPadded(float p) const { return {L, MH() - p, Rr, MH() + p}; }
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
  R GridCell(int row, int col, int nr, int nc) const { return SubV(nr, row).SubH(nc, col); }
  R GridCell(int idx, int nr, int nc) const
  {
    const int row = idx / nc, col = idx % nc;
    return SubV(nr, row).SubH(nc, col);
  }
};

struct Ctrl
{
  std::string name;
  R rect;
  int group;
  bool isPanel;
  bool isKnob;
};

static std::vector<Ctrl> g;

static void Add(const char* name, R r, int group, bool isPanel = false, bool isKnob = false)
{
  g.push_back({name, r, group, isPanel, isKnob});
}

static R Stacked(const R& a, int i, int n)
{
  const float rh = a.H() / (float) std::max(1, n);
  return {a.L, a.T + rh * i, a.Rr, a.T + rh * (i + 1)};
}

static bool Overlap(const R& a, const R& b)
{
  const float iw = std::min(a.Rr, b.Rr) - std::max(a.L, b.L);
  const float ih = std::min(a.B, b.B) - std::max(a.T, b.T);
  return iw > 0.5f && ih > 0.5f; // >0.5px counts as a real overlap
}

static void GridRow(const R& row, int n, float pad, const char* tag, int group, bool isKnob = true)
{
  for (int i = 0; i < n; ++i)
    Add((std::string(tag) + std::to_string(i)).c_str(),
        row.GridCell(i, 1, n).GetPadded(-pad), group, false, isKnob);
}

static void AddModeStrip(const R& modeStrip, int group)
{
  Add("modeStrip", modeStrip, group, true, false);
  Add("modeBadge", modeStrip.GetFromLeft(modeStrip.W() * 0.46f).GetPadded(-1.f), group);
  const float x0 = modeStrip.L + modeStrip.W() * 0.46f;
  const float x1 = modeStrip.L + modeStrip.W() * 0.78f;
  Add("modeAct", R{x0, modeStrip.T, x1, modeStrip.B}.GetPadded(-1.f), group);
  Add("modeInit", modeStrip.GetFromRight(modeStrip.W() * 0.22f).GetPadded(-1.f), group);
}

// Mirror of AttachFm6Desk (DX7 6-op FM mode, post-P5g + mode strip).
static void BuildFm6(float W, float H, bool verbose)
{
  g.clear();
  const R body {0, 0, W, H};
  const float c0w = W * 0.26f, c1w = W * 0.44f;
  const R c0 {body.L, body.T, body.L + c0w, body.B};
  const R c1 {body.L + c0w, body.T, body.L + c0w + c1w, body.B};
  const R c2 {body.L + c0w + c1w, body.T, body.Rr, body.B};

  { // Left column (group 0 for modeStrip, group 1 for alg/ops/globals)
    const R col = c0.GetPadded(-2.f);
    const float modeH = std::clamp(col.H() * 0.085f, 18.f, 22.f);
    AddModeStrip(col.GetFromTop(modeH), 10);

    const R rem = col.GetReducedFromTop(modeH + 3.f);
    const float gH = std::max(38.f, rem.H() * 0.19f);
    const R gRow = rem.GetFromBottom(gH).GetPadded(-1.f);
    const R top = rem.GetReducedFromBottom(gH + 3.f);

    const float algH = top.H() * 0.48f;
    const R algArea = top.GetFromTop(algH);
    Add("alg", algArea.GetPadded(-2.f), 0);

    const R sel = top.GetReducedFromTop(algH + 3.f);
    for (int op = 0; op < 6; ++op)
      Add(("opsel" + std::to_string(op)).c_str(), sel.GridCell(op, 2, 3).GetPadded(-3.f), 0);

    GridRow(gRow, 3, 3.f, "glob", 0, true);
  }
  { // Middle column (group 1)
    const R col = c1.GetPadded(-3.f);
    const R hdr = col.GetFromTop(22.f);
    const float mw = std::min(150.f, hdr.W() * 0.42f);
    Add("header", hdr.GetReducedFromRight(mw), 1);
    Add("mode", hdr.GetFromRight(mw).GetPadded(-2.f), 1);

    const R rest = col.GetReducedFromTop(22.f + 4.f);
    const R egBand = rest.GetFromTop(rest.H() * 0.30f);
    Add("eg", egBand.GetPadded(-1.f), 1);

    const R grid = rest.GetReducedFromTop(egBand.H() + 3.f);
    const float rowH = grid.H() * 0.25f;
    const R r0 {grid.L, grid.T, grid.Rr, grid.T + rowH};
    const R r1 {grid.L, grid.T + rowH, grid.Rr, grid.T + rowH * 2.f};
    const R r2 {grid.L, grid.T + rowH * 2.f, grid.Rr, grid.T + rowH * 3.f};
    const R r3 {grid.L, grid.T + rowH * 3.f, grid.Rr, grid.B};
    GridRow(r0.GetPadded(-1.f), 8, 2.f, "r0k", 1, true);
    GridRow(r1.GetPadded(-1.f), 4, 2.f, "r1k", 1, true);
    GridRow(r2.GetPadded(-1.f), 4, 2.f, "r2k", 1, true);
    GridRow(r3.GetPadded(-1.f), 4, 2.f, "r3k", 1, true);
  }
  { // Right column (post-P5g: PITCH EG 40% + LFO taking remaining space with LFO KEY / OSC KEY)
    const R col = c2.GetPadded(-3.f);
    const R peg = col.GetFromTop(col.H() * 0.40f);
    const R lfo = col.GetReducedFromTop(peg.H() + 4.f);
    Add("pegPanel", peg, 2, true, false);
    Add("lfoPanel", lfo, 3, true, false);
    {
      const R in = peg.GetReducedFromTop(15.f).GetPadded(-4.f);
      const R gph = in.GetFromLeft(in.W() * 0.40f).GetPadded(-2.f).GetMidVPadded(in.H() * 0.34f);
      Add("pegGraph", gph, 2);
      const R kn = in.GetFromRight(in.W() * 0.58f);
      GridRow(Stacked(kn, 0, 2).GetPadded(-1.f), 4, 2.f, "pr", 2, true);
      GridRow(Stacked(kn, 1, 2).GetPadded(-1.f), 4, 2.f, "pl", 2, true);
    }
    {
      const R in = lfo.GetReducedFromTop(15.f).GetPadded(-4.f);
      const float togH = std::clamp(in.H() * 0.16f, 14.f, 24.f);
      const R tog = in.GetFromBottom(togH);
      const R lbody = in.GetReducedFromBottom(togH + 2.f);
      const R rows = lbody.GetFromTop(std::min(lbody.H(), 2.f * 74.f));
      GridRow(Stacked(rows, 0, 2).GetPadded(-1.f), 3, 2.f, "lfoA", 3, true);
      GridRow(Stacked(rows, 1, 2).GetPadded(-1.f), 3, 2.f, "lfoB", 3, true);
      Add("lks", tog.GridCell(0, 1, 2).GetPadded(-2.f), 3);
      Add("oks", tog.GridCell(1, 1, 2).GetPadded(-2.f), 3);
    }
  }

  if (verbose)
  {
    printf("  [FM 6-OP] body %.1fx%.1f -> %zu controls (c0[%.0f..%.0f] c1[%.0f..%.0f] c2[%.0f..%.0f])\n",
           W, H, g.size(), c0.L, c0.Rr, c1.L, c1.Rr, c2.L, c2.Rr);
  }
}

// Mirror of AttachFmxDesk (8-op FM-X mode).
static void BuildFmx(float W, float H, bool verbose)
{
  g.clear();
  const R body {0, 0, W, H};
  const float c0w = W * 0.28f, c1w = W * 0.44f;
  const R c0 {body.L, body.T, body.L + c0w, body.B};
  const R c1 {body.L + c0w, body.T, body.L + c0w + c1w, body.B};
  const R c2 {body.L + c0w + c1w, body.T, body.Rr, body.B};

  { // Left column (0.28 W)
    const R col = c0.GetPadded(-2.f);
    const float modeH = std::clamp(col.H() * 0.085f, 18.f, 22.f);
    AddModeStrip(col.GetFromTop(modeH), 10);

    const R rem = col.GetReducedFromTop(modeH + 3.f);
    const float gH = std::max(36.f, rem.H() * 0.185f);
    const R gRow = rem.GetFromBottom(gH).GetPadded(-1.f);
    const R top = rem.GetReducedFromBottom(gH + 3.f);

    const float algH = top.H() * 0.50f;
    const R algArea = top.GetFromTop(algH);
    Add("fmxAlg", algArea.GetPadded(-1.f), 0);

    const R selArea = top.GetReducedFromTop(algH + 3.f);
    for (int op = 0; op < 8; ++op)
      Add(("fmxOp" + std::to_string(op)).c_str(), selArea.GridCell(op, 2, 4).GetPadded(-2.f), 0);

    GridRow(gRow, 4, 2.f, "fmxGlob", 0, true);
  }
  { // Middle column (0.44 W)
    const R col = c1.GetPadded(-3.f);
    const float hdrH = std::clamp(col.H() * 0.085f, 20.f, 24.f);
    const R hdr = col.GetFromTop(hdrH);
    const float wOp = hdr.W() * 0.28f;
    const float wMode = std::min(126.f, hdr.W() * 0.34f);
    Add("fmxOpHdr", hdr.GetFromLeft(wOp).GetPadded(-1.f), 1);
    Add("fmxSpecSel", R{hdr.L + wOp + 2.f, hdr.T + 1.f, hdr.Rr - wMode - 2.f, hdr.B - 1.f}, 1);
    Add("fmxMode", hdr.GetFromRight(wMode).GetPadded(-1.f), 1);

    const R rest = col.GetReducedFromTop(hdrH + 3.f);
    const R visBand = rest.GetFromTop(rest.H() * 0.28f);
    const float glyphW = visBand.W() * 0.28f;
    Add("fmxAeg", visBand.GetReducedFromRight(glyphW + 3.f).GetPadded(-1.f), 1);
    Add("fmxGlyph", visBand.GetFromRight(glyphW).GetPadded(-1.f), 1);

    const R grid = rest.GetReducedFromTop(visBand.H() + 3.f);
    GridRow(Stacked(grid, 0, 4).GetPadded(-1.f), 9, 1.5f, "fmxAegK", 1, true);
    GridRow(Stacked(grid, 1, 4).GetPadded(-1.f), 6, 1.5f, "fmxToneK", 1, true);
    GridRow(Stacked(grid, 2, 4).GetPadded(-1.f), 6, 1.5f, "fmxScaleK", 1, true);
    GridRow(Stacked(grid, 3, 4).GetPadded(-1.f), 6, 1.5f, "fmxPegK", 1, true);
  }
  { // Right column (0.28 W): PITCH EG + FILTER + LFO
    const R col = c2.GetPadded(-3.f);
    const R peg = col.GetFromTop(col.H() * 0.25f);
    const R flt = col.GetReducedFromTop(peg.H() + 3.f).GetFromTop(col.H() * 0.27f);
    const R lfo = col.GetReducedFromTop(peg.H() + 3.f + flt.H() + 3.f);

    Add("fmxPegPanel", peg, 2, true, false);
    {
      const R in = peg.GetReducedFromTop(13.f).GetPadded(-3.f);
      const float kw = std::max(44.f, in.W() * 0.28f);
      Add("fmxPegGraph", in.GetReducedFromRight(kw + 3.f).GetPadded(-1.f), 2);
      Add("fmxPegDepth", in.GetFromRight(kw).GetPadded(-1.f), 2, false, true);
    }

    Add("fmxFltPanel", flt, 3, true, false);
    {
      const R in = flt.GetReducedFromTop(13.f).GetPadded(-3.f);
      GridRow(in.GetPadded(-1.f), 5, 1.5f, "fmxFlt", 3, true);
    }

    Add("fmxLfoPanel", lfo, 4, true, false);
    {
      const R in = lfo.GetReducedFromTop(13.f).GetPadded(-3.f);
      const float togH = std::clamp(in.H() * 0.17f, 14.f, 18.f);
      const R tog = in.GetFromBottom(togH);
      const R lbody = in.GetReducedFromBottom(togH + 2.f);
      const R rows = lbody.GetFromTop(std::min(lbody.H(), 2.f * 64.f));
      GridRow(Stacked(rows, 0, 2).GetPadded(-1.f), 3, 1.5f, "fmxLfoA", 4, true);
      GridRow(Stacked(rows, 1, 2).GetPadded(-1.f), 3, 1.5f, "fmxLfoB", 4, true);
      Add("fmxLfoKey", tog.GetPadded(-1.f), 4);
    }
  }

  if (verbose)
  {
    printf("  [FM-X 8-OP] body %.1fx%.1f -> %zu controls (c0[%.0f..%.0f] c1[%.0f..%.0f] c2[%.0f..%.0f])\n",
           W, H, g.size(), c0.L, c0.Rr, c1.L, c1.Rr, c2.L, c2.Rr);
  }
}

static int VerifyCurrent(float W, float H)
{
  int fails = 0;

  // 1. Nothing escapes the body & nothing is degenerate.
  for (const auto& c : g)
  {
    if (c.rect.L < -0.5f || c.rect.T < -0.5f || c.rect.Rr > W + 0.5f || c.rect.B > H + 0.5f)
    {
      printf("  OUT OF BOUNDS %-12s [%.1f,%.1f %.1f,%.1f] body %.0fx%.0f\n",
             c.name.c_str(), c.rect.L, c.rect.T, c.rect.Rr, c.rect.B, W, H);
      ++fails;
    }
    if (c.rect.W() <= 1.f || c.rect.H() <= 1.f)
    {
      printf("  DEGENERATE    %-12s %.1fx%.1f\n", c.name.c_str(), c.rect.W(), c.rect.H());
      ++fails;
    }
  }

  // 2. No two controls overlap unless one is a panel containing its own child.
  for (size_t i = 0; i < g.size(); ++i)
  {
    for (size_t j = i + 1; j < g.size(); ++j)
    {
      if (!Overlap(g[i].rect, g[j].rect))
        continue;
      const bool panelContain =
        ((g[i].isPanel && !g[j].isPanel) || (g[j].isPanel && !g[i].isPanel)) &&
        (g[i].group == g[j].group);
      if (panelContain)
        continue;
      printf("  OVERLAP       %s <-> %s\n", g[i].name.c_str(), g[j].name.c_str());
      ++fails;
    }
  }

  // 2b. Every panel must fully contain its own children.
  for (size_t i = 0; i < g.size(); ++i)
  {
    if (!g[i].isPanel)
      continue;
    for (size_t j = 0; j < g.size(); ++j)
    {
      if (i == j || g[j].group != g[i].group)
        continue;
      const R& pan = g[i].rect;
      const R& kid = g[j].rect;
      if (kid.L < pan.L - 0.5f || kid.T < pan.T - 0.5f || kid.Rr > pan.Rr + 0.5f || kid.B > pan.B + 0.5f)
      {
        printf("  ESCAPES       %s from %s\n", g[j].name.c_str(), g[i].name.c_str());
        ++fails;
      }
    }
  }

  // 3. Every knob must show a readable dial (>= 16 px after its adaptive label strip).
  float minDial = 1e9f;
  std::string minKnob;
  for (const auto& c : g)
  {
    if (!c.isKnob)
      continue;
    const float labH = std::min(11.f, c.rect.H() * 0.34f);
    const float dial = std::min(c.rect.W(), c.rect.H() - labH) * 0.96f;
    if (dial < minDial)
    {
      minDial = dial;
      minKnob = c.name;
    }
    if (dial < 16.f)
    {
      printf("  TOO SMALL     %-12s dial %.1f (cell %.1fx%.1f)\n",
             c.name.c_str(), dial, c.rect.W(), c.rect.H());
      ++fails;
    }
  }
  printf("    min knob dial: %.1f px (%s)\n", minDial, minKnob.c_str());
  return fails;
}

int main()
{
  const float sizes[][2] = {
      {1200.f, 320.f}, // resizable / wide window
      {937.f, 248.f}}; // native 1280x880 desk band
  int fails = 0;
  for (const auto& s : sizes)
  {
    printf("== %gx%g ==\n", s[0], s[1]);
    BuildFm6(s[0], s[1], true);
    fails += VerifyCurrent(s[0], s[1]);
    BuildFmx(s[0], s[1], true);
    fails += VerifyCurrent(s[0], s[1]);
  }
  if (fails)
  {
    printf("FAIL: %d layout problems\n", fails);
    return 1;
  }
  printf("PASS: FM (6-op) and FM-X (8-op) — no overlaps, all inside bounds, all knobs readable\n");
  return 0;
}
