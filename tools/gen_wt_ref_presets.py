#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion
"""Turns assets/wt_ref/presets.json (tools/wt_ref_extract.mjs) into the WTABLE engine's factory
preset entries: firmware/src/wt_port_presets.inc (preset_t) and firmware/src/wt_port_patch.inc
(wt_patch_t), included inside WT_PRESETS[] / WT_FACTORY_PATCH[] in eng_wt.c, and into the bank
preset file assets/wt_ref/bank_patches.bin.

The reference presets are 503-parameter sounds; our WTABLE patch is 64 bytes with 16 built-in
tables, 32 warps, 12 filters and 4 mod slots, so this is a best-effort mapping onto what the
engine has (docs/WAVETABLE_REFERENCE.md). Times and rates are converted through the firmware's
own curves (TIME_MS_X10, LFO_HZ_X100) so a mapped stage lasts as long as the reference's.
"""
import json
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "assets/wt_ref/presets.json"
OUT_P = ROOT / "firmware/src/wt_port_presets.inc"
OUT_A = ROOT / "firmware/src/wt_port_patch.inc"

# reference table name -> our built-in table id (1..16; 0 = FSWT if a user table is loaded)
TABLE = {
    "DEFAULT": 1, "BASIC SHAPES": 1, "SAW>SQUARE": 2, "MODEL D": 2, "SOLINA VIOLA": 3,
    "BIG SLAB": 2, "808 SUB": 13, "TRI SUB": 13, "ACID": 5, "4088": 5, "BASIC MG": 2,
    "JNO": 6, "HARMONICS": 9, "FFT ADD 3RDS": 9, "LONGREECE": 12, "REESE": 12, "RAZOR": 2,
    "SCREAM": 16, "FMFM": 4, "BASIC OPL": 4, "DX BRASS 2": 4, "FM PIANO": 4, "MEMORY ORGAN": 7,
    "HARDWARE": 7, "MARIO": 14, "YOY64": 14, "MONSTER 1": 3, "REESEY MESS": 12, "BOWED METAL": 11,
    "OOH YAH OO": 10, "ICANHASKICK": 13, "DUDA CHOIR": 10, "S1 PACK 1": 1, "S1 PACK 2": 1,
    "PWM JUNO": 6, "HARM SERIES": 9, "MATRIXY C64": 14, "PERFECT SQ": 1, "SUBBASS 1": 13,
    "PWM C64": 6, "NATIVE CURSE": 1, "BOTTLEBLOW": 3, "DEBUSSY": 1, "PWM MDC": 6,
    "VINTAGESYNTH": 2, "FFT ADD 4THS": 9, "SWEEP20": 16, "FRED BASS": 2, "E YEAH": 1,
    "FM SPLAT": 4, "PRIME": 1, "SAW ROUNDED": 2, "FFT ADD 2NDS": 9, "RETRO SPEAK": 3,
    "NICE PLUGGER": 1, "NU SKOOL RAV": 1, "S1 PRESETS 1": 1, "S1 PRESETS 2": 1,
    "RULE 90": 14, "RULE 90 ZOOM": 14, "RULE 60 ROT": 14, "RULE 150": 14, "RULE 90 TWIN": 14,
    "RULE 30": 14, "BRUSHY": 15, "ADDITIVE": 9,
}

# reference warp name -> our N_WT_WARP index
WARP = {
    "OFF": 0, "SYNC": 1, "SYNC WIN": 15, "BEND+": 2, "BEND-": 3, "BEND+/-": 17, "PWM": 7,
    "ASYM+": 8, "ASYM-": 9, "ASYM+/-": 18, "FLIP": 19, "MIRROR": 4, "QUANTIZE": 10,
    "PD (B)": 11, "FM (B)": 12, "FM (NOISE)": 23, "FM (SUB)": 20, "AM (B)": 13,
    "AM (NOISE)": 24, "AM (SUB)": 21, "RM (B)": 14, "RM (NOISE)": 25, "RM (SUB)": 22,
    "SYNC 1/2 WIN": 16,
    "REMAP 8SQR": 31, "REMAP 16SQR": 31, "REMAP FLAT": 30, "REMAP BLACK": 29,
    "REMAP 2SAW": 26, "REMAP 3SAW": 26, "REMAP 4SAW": 26, "REMAP 8SAW": 26,
    "REMAP 12SAW": 26, "REMAP 16SAW": 26, "REMAP 4TRI": 27, "REMAP 8TRI": 27,
    "REMAP 12TRI": 27, "REMAP 16TRI": 27, "REMAP KNEE": 28, "REMAP PEAK": 29,
    "REMAP PEAK2": 29, "REMAP PEAK4": 29, "REMAP PEAK8": 29, "REMAP 1SIN": 28,
    "REMAP 2SIN": 28, "REMAP 3SIN": 28, "REMAP 4DOWN": 6, "REMAP HOLD": 30, "REMAP CHIRP": 28,
    "REMAP RAND": 29,
}

# reference filter name -> our N_WT_FILT index (0 MG LP 12, 1 MG LP 24, 2 BP 12, 3 HP 12, 4 NOTCH,
# 5 PEAK, 6 ACID, 7 COMB+, 8 COMB-, 9 LP 6, 10 ALLPASS, 11 FLANGE)
FILTER = {
    "LP 6": 9, "MG LOW 6": 9, "LP 12": 0, "MG LOW 12": 0, "MG LOW 18": 0,
    "LP 24": 1, "MG LOW 24": 1, "MG LADDER": 1, "MG DIRTY": 1, "FRENCH LP": 1,
    "ACID LADDER": 6, "HP 6": 3, "HP 12": 3, "HP 24": 3, "BP 12": 2, "BP 24": 2,
    "PEAK 12": 5, "PEAK 24": 5, "NOTCH 12": 4, "NOTCH 24": 4, "BANDREJECT": 4,
    "ALLPASSES": 10, "REVERB": 10, "COMB +": 7, "COMB -": 8, "COMB L6+": 7, "COMB L6-": 8,
    "COMB H6+": 7, "COMB H6-": 8, "COMB HL6+": 7, "COMB HL6-": 8,
    "FLANGE +": 11, "FLANGE -": 11, "FLANGE L6+": 11, "FLANGE L6-": 11, "FLANGE H6+": 11,
    "FLANGE H6-": 11, "FLANGE HL6+": 11, "FLANGE HL6-": 11, "PHASE 12+": 10, "PHASE 12-": 10,
    "PHASE 24+": 10, "PHASE 24-": 10, "PHASE 36+": 10, "PHASE 36-": 10, "PHASE 48+": 10,
    "PHASE 48-": 10, "PHS48 L6+": 10, "PHS48 L6-": 10, "PHS48 H6+": 10, "PHS48 H6-": 10,
    "PHS48 HL6+": 10, "PHS48 HL6-": 10, "FLG PHS +": 11, "FLG PHS -": 11,
    "L+H 6": 0, "L+H 12": 0, "L+B 12": 2, "L+P 12": 5, "L+N 12": 4, "H+B 12": 2, "H+P 12": 5,
    "H+N 12": 4, "B+P 12": 2, "B+N 12": 4, "P+P 12": 5, "P+N 12": 4, "L/B/H 12": 1,
    "L/B/H 24": 1, "L/P/H 12": 1, "L/P/H 24": 1, "L/N/H 12": 1, "L/N/H 24": 1, "B/P/N 12": 2,
    "B/P/N 24": 2, "FORMANT I": 10, "FORMANT II": 10, "FORMANT III": 10,
    "POLY LP 12": 0, "POLY LP 24": 1, "POLY BP 12": 2, "POLY BP 24": 2, "POLY HP 12": 3,
    "POLY HP 24": 3,
}

# reference matrix source name -> our WT_NMOD_SRC (0 NONE, 1 ENV2, 2 LFO1, 3 LFO2, 4 VEL, 5 NOTE,
# 6 RAND, 7 MODW, 8 CHAOS, 9 BEND)
MSRC = {
    "ENV 1": 1, "ENV 2": 1, "ENV 3": 1, "LFO 1": 2, "LFO 2": 3, "LFO 3": 2, "LFO 4": 3,
    "CHAOS 1X": 8, "CHAOS 1Y": 8, "CHAOS 2X": 8, "CHAOS 2Y": 8, "VELOCITY": 4, "NOTE": 5,
    "MOD WHEEL": 7, "BEND": 9, "RAND": 6,
}
# reference matrix destination name -> our WT_NMOD_DST (0 NONE, 1 CUTOFF, 2 WT A, 3 WT B, 4 WARP,
# 5 PITCH, 6 RES, 7 LEVEL, 8 WARP B, 9 PAN)
MDST = {
    "A WT POS": 2, "B WT POS": 3, "A WARP": 4, "B WARP": 8, "CUTOFF": 1, "ENV2 CUT": 1,
    "RES": 6, "A LEVEL": 7, "SUB LEVEL": 7, "B LEVEL": 7, "NOISE LEVEL": 7, "AMP": 7,
    "A PAN": 9, "B PAN": 9, "A SEMI": 5, "B SEMI": 5, "A FINE": 5, "B FINE": 5,
    "A OCT": 5, "B OCT": 5, "A COARSE": 5, "B COARSE": 5, "MAST TUNE": 5, "A DETUNE": 5,
    "B DETUNE": 5,
}

SUB_SHAPE = ["SINE", "TRIANGLE", "SQUARE", "SAW", "ROUND RECT", "PULSE"]

# The firmware curves the mapper converts through (tools/gen_tables.py).
#   cutoff: 30 Hz .. 16 kHz, 128 points, exponential            (CUTOFF_HZ)
#   time:   1 ms .. 10 s, 128 points, exponential               (TIME_MS_X10, ms * 10)
#   lfo:    0.05 .. 40 Hz, 128 points, exponential              (LFO_HZ_X100, Hz * 100)
CUT_LO, CUT_HI = 30.0, 16000.0
T_LO, T_HI = 0.001, 10.0
HZ_LO, HZ_HI = 0.05, 40.0


def s(v):
    return int(v.get("step", 0))


def r127(v):
    return max(0, min(127, round(v.get("value", 0) * 127 / 65535)))


def octave(v):
    return max(-4, min(4, round(v.get("value", 0) * 8 / 65535) - 4))


def semi(v):
    return max(-12, min(12, round(v.get("value", 0) * 24 / 65535) - 12))


def fine(v):
    ct = v.get("value", 0) * 200 / 65535 - 100
    return max(-64, min(63, round(ct * 64 / 100)))


def pan(v):
    return max(-64, min(63, round((v.get("value", 0) / 65535 * 2 - 1) * 63)))


def bip64(v):
    return max(-64, min(63, round((v.get("value", 0) - 32768) * 64 / 32768)))


def clamp(v, lo, hi):
    return max(lo, min(hi, v))


def lin127(v):
    return clamp(round(v.get("value", 0) * 127 / 65535), 0, 127)


def idx_exp(x, lo, hi):
    """The 0..127 point on a 128-step exponential curve lo..hi closest to x."""
    if x <= lo:
        return 0
    if x >= hi:
        return 127
    return clamp(round(127.0 * math.log(x / lo) / math.log(hi / lo)), 0, 127)


def plain_to_unit(v):
    """The reference engine stores a rate in Hz, a cutoff in Hz and a time in s x 1000 as .plain;
    return the raw unit (Hz, or seconds)."""
    p = v.get("plain")
    return None if p is None else p / 1000.0


def hz_to_idx(v):
    hz = plain_to_unit(v)
    return None if hz is None or hz <= 0 else idx_exp(hz, HZ_LO, HZ_HI)


def cutoff_to_idx(v):
    hz = plain_to_unit(v)
    return None if hz is None or hz <= 0 else idx_exp(hz, CUT_LO, CUT_HI)


def time_to_idx(v):
    """An envelope stage's time. The reference's env text is the time to reach ~99 %; our
    TIME_MS curve is the full stage time, so a 3 s decay maps to the nearest 3 s point."""
    # Prefer the reference's own per-stage seconds from its text ("5.4 ms", "1.51 s").
    t = v.get("text")
    if isinstance(t, str) and t.endswith((" ms", " s")):
        try:
            num, unit = t.rsplit(" ", 1)
            sec = float(num) * (0.001 if unit == "ms" else 1.0)
            return idx_exp(sec, T_LO, T_HI)
        except ValueError:
            pass
    return r127(v)


def env_time(v):
    return time_to_idx(v)


def map_preset(p):
    v = p["vals"]

    def choice(k):
        return v[k].get("choice", "")

    a_table = TABLE.get(port_name(choice("A_TABLE")), 1)
    b_table = TABLE.get(port_name(choice("B_TABLE")), 1)
    a_warp = WARP.get(choice("A_WARP"), 0)
    b_warp = WARP.get(choice("B_WARP"), 0)
    flt = FILTER.get(choice("FILTER_MODE"), 0)
    sub_shape = SUB_SHAPE.index(choice("SUB_SHAPE")) if choice("SUB_SHAPE") in SUB_SHAPE else 0
    noise = clamp(v["NOISE_COLOR"].get("step", 0), 0, 6)
    flt_env2 = bip64(v["ENV2_CUTOFF"])
    route = 0
    for i, k in enumerate(("FILTER_A", "FILTER_B", "FILTER_N", "FILTER_S")):
        if v[k].get("value", 0) > 0:
            route |= 1 << i
    if not route:
        route = 0x0F

    # mod slots: keep the four with the largest |amount|, so a preset's main modulation survives
    cand = []
    for n in range(1, 17):
        src = MSRC.get(v[f"M{n}_SRC"].get("choice", ""), 0)
        dst = MDST.get(v[f"M{n}_DEST"].get("choice", ""), 0)
        amt = bip64(v[f"M{n}_AMT"])
        if src and dst and amt:
            cand.append((abs(amt), n, src, dst, amt))
    cand.sort(reverse=True)
    kept = cand[:4]
    mods = [(src, dst, amt) for _, _, src, dst, amt in kept]
    while len(mods) < 4:
        mods.append((0, 0, 0))
    # LFO motion must not vanish with the trim: for LFO1 (src 2) and LFO2 (src 3), if their strongest
    # row did not make the 4 slots, drive the LFO's own destination/amount instead (the engine applies
    # lfo_dest/lfo_depth in a second path beside the matrix). Depth 0 = 0..127 of that LFO's amount.
    lfo_dest = [0, 0]
    lfo_depth = [0, 0]
    for li, src_l in enumerate((2, 3)):
        best = next((c for c in cand if c[2] == src_l), None)
        if best is None:
            continue
        if any(k[2] == src_l and k[3] == best[3] for k in kept):
            continue                                   # already carried by a matrix slot
        depth_key = "L1_DEPTH" if li == 0 else "L2_DEPTH"
        depth = r127(v[depth_key])
        if depth <= 0:
            continue
        lfo_dest[li] = best[3]
        lfo_depth[li] = depth

    # base cutoff: the reference's own filter cutoff, in its 0..127 curve, on flags bits 2..7 (* 2)
    cut_idx = cutoff_to_idx(v["CUTOFF"])
    cut_byte = clamp((cut_idx if cut_idx is not None else 96) // 2, 0, 63)
    keytrk = 1 if v["KEYTRACK"].get("value", 0) > 32768 else 0
    flags = (cut_byte << 2) | (keytrk & 1)

    l1m = clamp(s(v["L1_MODE"]), 0, 2)
    l2m = clamp(s(v["L2_MODE"]), 0, 2)
    skew1 = v["L1_SKEW"].get("value", 32768) / 65535
    skew2 = v["L2_SKEW"].get("value", 32768) / 65535
    shape1 = 1 if 0.3 <= skew1 <= 0.7 else (2 if skew1 < 0.3 else 3)
    shape2 = 1 if 0.3 <= skew2 <= 0.7 else (2 if skew2 < 0.3 else 3)
    l1r = hz_to_idx(v["L1_RATE"])
    l2r = hz_to_idx(v["L2_RATE"])

    patch = {
        "ver": 1, "flags": flags,
        "a_table": a_table, "a_pos": r127(v["A_POS"]), "a_warp": a_warp,
        "a_warp_amt": r127(v["A_AMT"]), "a_uni": clamp(s(v["A_UNISON"]) + 1, 1, 8),
        "a_detune": r127(v["A_DETUNE"]), "a_blend": r127(v["A_BLEND"]),
        "a_width": r127(v["A_WIDTH"]), "a_oct": octave(v["A_OCT"]), "a_semi": semi(v["A_SEMI"]),
        "a_fine": fine(v["A_FINE"]), "a_pan": pan(v["A_PAN"]),
        "a_level": r127(v["A_LEVEL"]), "a_rand": r127(v["A_RAND"]),
        "b_table": b_table, "b_pos": r127(v["B_POS"]), "b_warp": b_warp,
        "b_warp_amt": r127(v["B_AMT"]), "b_uni": clamp(s(v["B_UNISON"]) + 1, 1, 4),
        "b_detune": r127(v["B_DETUNE"]), "b_oct": octave(v["B_OCT"]),
        "b_semi": semi(v["B_SEMI"]), "b_fine": fine(v["B_FINE"]), "b_pan": pan(v["B_PAN"]),
        "b_level": r127(v["B_LEVEL"]),
        "sub_shape": sub_shape, "sub_oct": clamp(octave(v["SUB_OCT"]), -2, 2),
        "sub_level": r127(v["SUB_LEVEL"]), "noise_color": noise,
        "noise_pitch": r127(v["NOISE_PITCH"]), "noise_level": r127(v["NOISE_LEVEL"]),
        "flt_type": flt, "flt_res": r127(v["RES"]), "flt_drive": r127(v["DRIVE"]),
        "flt_fat": r127(v["FAT"]), "flt_mix": r127(v["FILTER_MIX"]), "flt_env2": flt_env2,
        "flt_route": route,
        "env2_atk": env_time(v["E2_ATTACK"]), "env2_dec": env_time(v["E2_DECAY"]),
        "env2_sus": r127(v["E2_SUSTAIN"]), "env2_rel": env_time(v["E2_RELEASE"]),
        "lfo_rate": [l1r if l1r is not None else r127(v["L1_RATE"]), l2r if l2r is not None else r127(v["L2_RATE"])],
        "lfo_shape": [shape1, shape2],
        "lfo_mode": [l1m, l2m],
        "lfo_depth": lfo_depth,   # 0 unless this LFO's matrix row fell outside the 4 kept slots
        "lfo_smooth": [0, 0],
        "lfo_dest": lfo_dest,
        "mod_sd": [m[0] | (m[1] << 4) for m in mods],
        "mod_amt": [m[2] for m in mods],
    }

    if not (patch["a_level"] or patch["b_level"] or patch["sub_level"] or patch["noise_level"]):
        # a patch with every source level at 0 is silent: the source presets carry amplitude inside
        # the patch (our patch has no separate AMP level slot, the track ADSR is the amp).
        patch["a_level"] = 64

    e1 = [env_time(v["E1_ATTACK"]), env_time(v["E1_DECAY"]), r127(v["E1_SUSTAIN"]), env_time(v["E1_RELEASE"])]
    fx = [r127(v[k]) + 1 for k in ("DIST_MIX", "CHORUS_MIX", "DELAY_MIX", "REVERB_MIX")]
    fx = [x if x > 1 else 0 for x in fx]    # 0 = engine default send
    mono = 1 if s(v["MONO"]) else 0
    glide = r127(v["GLIDE"])
    flt_e11 = {2: 1, 3: 2, 4: 3, 5: 4}.get(flt, 0)
    b_pos = patch["b_pos"]
    sub_or_noise = (patch["noise_level"] if patch["noise_level"] > patch["sub_level"] else patch["sub_level"])
    e = [
        patch["a_pos"], patch["a_uni"] - 1, patch["a_level"], b_pos, sub_or_noise,
        (6 + patch["noise_color"]) if patch["noise_level"] > patch["sub_level"] and patch["noise_level"] else patch["sub_shape"],
        patch["flt_res"], clamp(patch["flt_env2"] * 2, 0, 127), patch["b_level"],
        patch["lfo_rate"][0], patch["a_warp"], flt_e11,
    ]
    preset = {
        "name": p["name"], "e": e, "env": e1, "fenv": flt_env2, "mono": mono,
        "fx": fx, "pat": 0, "glide": (glide + 1) if glide else 0, "glmode": 0,
    }
    return preset, patch


def patch_fields(pa):
    return [
        pa["ver"], pa["flags"], pa["a_table"], pa["a_pos"], pa["a_warp"], pa["a_warp_amt"],
        pa["a_uni"], pa["a_detune"], pa["a_blend"], pa["a_width"], pa["a_oct"], pa["a_semi"],
        pa["a_fine"], pa["a_pan"], pa["a_level"], pa["a_rand"],
        pa["b_table"], pa["b_pos"], pa["b_warp"], pa["b_warp_amt"], pa["b_uni"],
        pa["b_detune"], pa["b_oct"], pa["b_semi"], pa["b_fine"], pa["b_pan"], pa["b_level"],
        pa["sub_shape"], pa["sub_oct"], pa["sub_level"], pa["noise_color"], pa["noise_pitch"],
        pa["noise_level"], pa["flt_type"], pa["flt_res"], pa["flt_drive"], pa["flt_fat"],
        pa["flt_mix"], pa["flt_env2"], pa["flt_route"],
        pa["env2_atk"], pa["env2_dec"], pa["env2_sus"], pa["env2_rel"],
        *pa["lfo_rate"], *pa["lfo_shape"], *pa["lfo_mode"], *pa["lfo_depth"],
        *pa["lfo_smooth"], *pa["lfo_dest"], *pa["mod_sd"], *pa["mod_amt"],
    ]


def write_bank_patches():
    """assets/wt_ref/banks.json -> assets/wt_ref/bank_patches.bin: every bank preset's 64-byte patch
    (the same mapping as the engine presets), "SHPB" u16 ver=1 u16 count u32 rsv, then count x 104 B
    {char name[20]; char bank[16]; u8 category; u8 rsv[3]; u8 patch[64]}."""
    src = ROOT / "assets/wt_ref/banks.json"
    if not src.exists():
        return
    banks = json.loads(src.read_text())["banks"]
    ent = []
    for b in banks:
        for pr in b["presets"]:
            _, pa = map_preset({"name": pr["name"], "vals": pr["vals"]})
            pf = patch_fields(pa)
            assert len(pf) == 64
            ent.append((pr["name"], b["file"], pr["category"], bytes(x & 0xFF for x in pf)))
    out = bytearray()
    out += b"SHPB" + bytes([1, 0]) + len(ent).to_bytes(2, "little") + bytes(4)
    for name, bank, cat, patch in ent:
        out += name.encode("ascii", "replace")[:19].ljust(20, b"\0")
        out += bank.encode("ascii", "replace")[:15].ljust(16, b"\0")
        out += bytes([cat & 0xFF, 0, 0, 0]) + patch
    (ROOT / "assets/wt_ref/bank_patches.bin").write_bytes(out)
    print("wrote assets/wt_ref/bank_patches.bin -", len(ent), "presets")


# Some of the reference's own asset names carry a product name; the assets are shipped already
# renamed (assets/wt_ref was produced with those two names replaced), so the generator needs no
# rename table here and the ported names never reach the repo or the firmware.
def port_name(n):
    return n


def cstr(x):
    return '"' + x.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    data = json.loads(SRC.read_text())
    presets = data["presets"]
    pl, al = [], []
    for p in presets:
        pr, pa = map_preset(p)
        pl.append("    {%s, {%s}, {%s}, %d, %d, {%s}, %d, %d, %d}   /* %s */" % (
            cstr(pr["name"]), ", ".join(str(x) for x in pr["e"]), ", ".join(str(x) for x in pr["env"]),
            pr["fenv"], pr["mono"], ", ".join(str(x) for x in pr["fx"]), pr["pat"], pr["glide"],
            pr["glmode"], port_name(p["name"])))
        al.append(
            "    {%s}   /* %s */" % (", ".join(str(x) for x in patch_fields(pa)), p["name"]))
    hdr = ("/* generated: the 100 ported factory presets, clean-room mapped onto the 64-byte WTABLE\n"
           " * patch (docs/WAVETABLE_REFERENCE.md) */\n")
    OUT_P.write_text(hdr + ",\n".join(pl) + "\n")
    OUT_A.write_text(hdr + ",\n".join(al) + "\n")
    print("wrote", OUT_P.relative_to(ROOT), "and", OUT_A.relative_to(ROOT), "-", len(presets), "presets")
    write_bank_patches()


if __name__ == "__main__":
    main()
