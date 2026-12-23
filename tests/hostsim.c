/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion */
/* Host-side render of the STUDIOKEYS DSP (engines, voices, FX, seq.c's transport / event shell) to a WAV,
 * for debugging sound without hardware. Same sources as the firmware, and one patch at a time (NPART 1).
 *   tests/run_tests.sh builds it into build/host/;
 *   build/host/hostsim ENGINE PRESET MONO OUT.wav [CHORUS]
 * env: SECS=n renders n s (the 2 s note pattern repeats), CHORD[=k] holds k keys
 * (default 4, up to 8), BENCH=1 prints the render time, DIST=d, LEVEL=l, SENDS=c,d,r, SWEEP=1, NOTE=k,
 * OCT=o, PSET=id:v,..., VSWEEP=1, PSWEEP=id:a:b, PRESET=1 (the whole preset: sends, voice mode).
 * PATCH=DIR: the single-patch probes (patch_test below): voice stealing inside the one patch, an engine
 * switch while notes sound, TRS MIDI IN as one patch hears it, the render cost of every engine;
 * the WAVs they write and the checks they print go in DIR. */
#include <stdio.h>
#include <unistd.h>
#include <sys/wait.h>
#include <time.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define __attribute__(x)
#define memset skm_memset
#define memcpy skm_memcpy
#define memcmp skm_memcmp
#include "skm_tables.h"
#include "../firmware/src/libc.c"
#undef memset
#undef memcpy
#undef memcmp
static struct { volatile uint32_t notes, buttons; } fm1_in;
#include "../firmware/src/core.h"
#include "../firmware/src/engines.c"
#include "../firmware/src/params.c"
#include "../firmware/src/mod.c"
#include "../firmware/src/voice.c"
#include "../firmware/src/slicer.c"
#include "../firmware/src/fx.c"
static void fm1_delay_ms(uint32_t ms) { (void)ms; }
#include "../firmware/src/usb.c"
#include "../firmware/src/midi_uart.c"                /* TRS MIDI IN: its parser (um_byte) feeds midi_in_q */
#include "../firmware/src/seq.c"
#define inst (trk[0])                   /* the single-patch renders below: the one and only track */

static void wav_hdr(FILE *f, uint32_t frames)
{
    uint32_t v;
    fwrite("RIFF", 1, 4, f); v = 36 + frames * 4; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
    uint16_t a = 1, ch = 2, ba = 4, bits = 16; uint32_t sr = FS, br = FS * 4;
    fwrite(&a, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f);
    fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); v = frames * 4; fwrite(&v, 4, 1, f);
}

static void wav_put(FILE *f, int32_t l, int32_t r)
{
    int16_t s[2] = {(int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l),
                    (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r)};
    fwrite(s, 2, 2, f);
}

/* ---------------------------------------------------------------- PATCH ---- */
static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

static void host_tracks_init(void)                /* as skm_init: defaults, nothing held */
{
    uint32_t i, k;
    voices_reset();                                /* the shared pool: no voice of the last case */
    for (i = 0; i < G_COUNT; i++)
        song.g[i] = GP[i].def;
    for (k = 0; k < NTRK; k++)
        for (i = 0; i < P_E0; i++)
            trk[k].p[i] = TP[i].def;
    song.master_q12 = 4096;
}

/* the factory preset as ui.c apply_preset_to sets it (sound, sends; not the track's own: the mix,
 * ARP, SCL, the SLICER);
 * the engine as the UI asks for it (eng_req: the audio side switches; host_preset: at once) */
static void host_preset_values(track_t *t, uint32_t e, uint32_t pi, const preset_t *p)
{
    static const uint8_t FX_DEF[4] = {0, 24, 28, 36};
    uint32_t i;
    t->eng_req = (uint8_t)e;
    t->preset = (uint8_t)pi;
    for (i = 0; i < 8u; i++)
        t->p[P_E0 + i] = p->e[i];
    t->p[P_ATK] = p->env[0];
    t->p[P_DEC] = p->env[1];
    t->p[P_SUS] = p->env[2];
    t->p[P_REL] = p->env[3];
    t->p[P_ED_FLT] = p->fenv;
    t->p[P_VOICE] = p->mono ? V_LEGATO : V_POLY;
    for (i = 0; i < 4u; i++)
        t->p[P_DIST + i] = (int16_t)(p->fx[i] ? p->fx[i] - 1 : FX_DEF[i]);
    if (p->glide)
        t->p[P_GLIDE] = (int16_t)(p->glide - 1);
    if (p->glmode)
        t->p[P_GLMODE] = (int16_t)(p->glmode - 1);
    fm6_track_loaded(t);                          /* FM6: the preset's patch (ui.c apply_preset_to) */
    wt_track_loaded(t);                           /* WTABLE: 64-byte factory patch (13..31) or E-sync */
#if FM6_NDIGI
    if (t->eng_req == ENGI_FM6 && pi >= FM6_DIGI0 && pi < FM6_DIGI0 + FM6_NDIGI)
        fm4_fm6_sound(t, pi - FM6_DIGI0, pi);     /* (a retired DIGITAL sound, played by FM6) */
#endif
}
static void host_preset_req(track_t *t, uint32_t e, uint32_t pi)
{
    uint32_t n = ENGINES[e]->npresets;
#if !SKM_FM4
    if (e == ENGI_DIGITAL) {                      /* DIGITAL preset pi (retired): converted, as ui.c fm4_load_preset */
        uint8_t v[FP_SIZE + 1u];
        uint32_t tr = (uint32_t)(t - trk) % NTRK;
        fm4_preset_values(t->p, pi);
        t->preset = (uint8_t)fm4_convert(t->p, v);
        t->eng_req = ENGI_FM6;
        fm6_set_patch(tr, v);
        fm6_slot[tr] = (uint8_t)t->p[P_E7];
        return;
    }
#endif
    if (!n || !ENGINES[e]->presets) {
        t->eng_req = (uint8_t)e;
        t->preset = 0;
        for (uint32_t i = 0; i < 8u; i++)
            t->p[P_E0 + i] = ENGINES[e]->edit[i].def;
        return;
    }
    pi %= n;
    host_preset_values(t, e, pi, &ENGINES[e]->presets[pi]);
}
static void host_preset(track_t *t, uint32_t e, uint32_t pi)
{
    host_preset_req(t, e, pi);
    t->engine = t->eng_req;                       /* (DIGITAL without SKM_FM4: FM6) */
}

/* A saved SAMPLE PERC sound, as 1.0.2 and earlier stored it (SET 4, the GM kit; retired since: every load
 * turns it into DRUM, core.h drum_from_perc). Put straight into a track it plays SET 4's alias (HORN): only
 * for the migration tests, which pass it through a load */
static void host_legacy_sample_perc(track_t *t)
{
    static const preset_t PERC = {"PERC", {SMP_SET_PERC, 0, 0, 0, 127, 0, 0, 0}, {0, 127, 127, 60}, 0, 0, PAT(12)};
    host_preset_values(t, ENGI_SAMPLE, SMP_SET_PERC, &PERC);
    t->engine = ENGI_SAMPLE;
}
/* the drums of the render tests: SAMPLE set 0, what a stored DRUM sound loads as now (core.h
 * drum_to_sample: the DRUM engine is a tombstone) */
static void host_drums(track_t *t) { host_preset(t, ENGI_SAMPLE, 0); }

static uint32_t busy_now(void)                   /* sounding voices of the patch (none fading after a block) */
{
    uint32_t i, n = 0;
    for (i = 0; i < VOICE_POOL; i++)
        n += vpool[i].part != VOICE_FREE && vpool[i].active;
    return n;
}

/* ns per 44.1 kHz sample of the whole mix (events, the patch, the buses, master) with notes held:
 * the one patch (NPART 1) is engine e preset pi playing `notes` held notes; 0 notes = idle, which is
 * what the mixer, the sends and the master cost on their own. 2 s to settle, then the fastest of four
 * 2 s stretches (the host's other load only ever adds). Runs in a child process (a clean state each
 * time); the result comes back through a pipe. */
static double patch_cost(uint32_t e, uint32_t pi, uint32_t notes, uint32_t *busy_max)
{
    int fd[2];
    pid_t pid;
    double r[2] = {-1, 0};
    if (pipe(fd))
        return -1;
    fflush(stdout);
    if (!(pid = fork())) {
        static const uint8_t NOTES[8] = {48, 52, 55, 59, 60, 64, 67, 71};
        uint64_t ns = 0, best = ~0ull, k, nblk = 8u * FS / CTL, seg = nblk / 4u;   /* the fastest of 4 x 2 s: */
        uint32_t i, bm = 0;
        int32_t o[2 * CTL];
        host_tracks_init();
        host_preset(&trk[0], e, pi);
        trk[0].p[P_VOICE] = V_POLY;
        trk[0].p[P_SUS] = 127;                      /* held notes keep sounding */
        trk[0].p[P_AMODE] = 0;
        for (i = 0; i < notes && i < 8u; i++)       /* past the engine's own cap (engine_t.poly) the pool */
            trk_note_on(&trk[0], NOTES[i], 100);    /* simply reuses voices: what the player can do */
        for (k = 0; k < 2u * FS / CTL + nblk; k++) {   /* 2 s to settle (attacks), then measure */
            uint64_t t0;
            t0 = now_ns();
            mix_block(o, CTL);
            if (k >= 2u * FS / CTL) {                  /* (the host's own noise only ever adds) */
                ns += now_ns() - t0;
                if ((k - 2u * FS / CTL) % seg == seg - 1u) {
                    best = ns < best ? ns : best;
                    ns = 0;
                }
            }
            if (busy_now() > bm)
                bm = busy_now();
        }
        r[0] = (double)best / (double)(seg * CTL);
        r[1] = bm;
        if (write(fd[1], r, sizeof r) != sizeof r)
            _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], r, sizeof r) != sizeof r)
        r[0] = -1;
    close(fd[0]);
    waitpid(pid, 0, 0);
    if (busy_max)
        *busy_max = (uint32_t)r[1];
    return r[0];
}

/* a patch at its voice limit must not click when the next note takes a voice: one patch of plain sines
 * (ANALOG SINE KEY, smooth: the largest sample step is set by the pitches), held notes one per block until
 * the pool and the budget are spent, then one more note every 0.5 s. With no free voice
 * voice.c voice_alloc hands out one that sounds (voice_room / the "nothing free: steal" pass, the bass
 * protected), so the new note restarts a voice mid-envelope. Compares the largest sample step around each
 * take with the largest one in the 0.25 s before it; a hard cut would be several times larger. The patch is
 * polyphonic and the pool is shared (core.h VOICE_POOL), so this is what the four-part probe guarded and
 * still is, one part down to the instrument's own. Writes DIR/steal.wav. */
static int steal_test(const char *dir)
{
    const uint32_t frames = 4u * FS;
    char path[512];
    FILE *w;
    int32_t *L = calloc(frames, sizeof *L);
    uint32_t f, i, k, npress = 0, events[6], nev = 0, bad = 0, kills0;
    double worst = 0;
    track_t *t = &trk[0];
    snprintf(path, sizeof path, "%s/steal.wav", dir);
    if (!L || !(w = fopen(path, "wb")))
        return 1;
    host_tracks_init();
    host_preset(t, 0, 5);                          /* ANALOG SINE KEY, as a plain held sine: */
    t->p[P_E4] = 127;                             /* filter open, no resonance, no drive */
    t->p[P_E5] = t->p[P_E6] = 0;
    t->p[P_ED_FLT] = 0;
    t->p[P_ATK] = 40;                             /* slow attack, full sustain, no sends */
    t->p[P_SUS] = 127;
    t->p[P_DIST] = t->p[P_CHOR] = t->p[P_DLY] = t->p[P_REV] = 0;
    t->p[P_VOICE] = V_POLY;
    t->p[P_LEVEL] = 90;
    kills0 = voice_kills;
    wav_hdr(w, frames);
    for (f = 0; f < frames; f += CTL) {
        int32_t o[2 * CTL];
        uint32_t ms = f * 1000u / FS, before = busy_now();
        int pressed = -1;
        if (npress < NVOICE)
            pressed = (int)npress++;               /* (a) one note a block: the pool fills, then stops growing */
        else if (ms >= 1000u && ms % 500u == 0u && f % (FS / 2u) < CTL && ms < 3500u)
            pressed = (int)(npress += 4u);         /* (b) over the limit: spaced out, each one a take */
        if (pressed >= 0) {
            trk_note_on(t, 24u + (uint32_t)pressed % 96u, 90);     /* a note the patch does not have yet */
            mix_block(o, CTL);
            if (busy_now() <= before && npress > NVOICE && nev < 6u)
                events[nev++] = f;                 /* no voice added: this press took a sounding one */
        } else {
            mix_block(o, CTL);
        }
        for (i = 0; i < CTL; i++) {
            L[f + i] = o[2 * i];
            wav_put(w, o[2 * i], o[2 * i + 1]);
        }
    }
    fclose(w);
    for (k = 0; k < nev; k++) {                    /* around the take vs. the 0.25 s before */
        int32_t calm = 0, at = 0;
        uint32_t e = events[k];
        for (i = e - FS / 4u; i < e - 2u * CTL; i++)
            calm = abs(L[i] - L[i - 1]) > calm ? abs(L[i] - L[i - 1]) : calm;
        for (i = e; i < e + 2u * CTL; i++)
            at = abs(L[i] - L[i - 1]) > at ? abs(L[i] - L[i - 1]) : at;
        if ((double)at / calm > worst)
            worst = (double)at / calm;
        if (at > calm * 3 / 2)
            bad++;
    }
    printf("patch: stealing inside the patch: %u voices sounding, %u notes taken past the limit; %u given up to fade; "
           "largest sample step at a take / before it: at most %.2f x (a hard cut: several x) %s\n",
           busy_now(), nev, voice_kills - kills0, worst, nev >= 4u && !bad ? "ok" : "FAIL");
    free(L);
    return nev < 4u || bad;
}

/* a patch change across engines while notes sound (the PRESETS knob, the editor's PRESET, the PATCH page)
 * must go silent at once, not click: the patch as a plain sine pad (ANALOG SINE KEY, filter open, slow
 * release, no sends: smooth, so the largest sample step is set by the pitches), (a) a chord held and
 * released, the switch to DIGITAL (retired: without SKM_FM4 host_preset_req loads its sounds as FM6) in its
 * release tail; (b) twice a chord held, the switch to PHASE / LOFI while it is held; (c) a switch to SAMPLE
 * with a note in the block after it: that note must sound on the new engine. As ui.c set_engine_of +
 * apply_preset_to: eng_req, the new engine's values and panic_req at once (the main loop writes them with the
 * audio IRQ off), and voice.c engine_block snaps eng_req -> engine and kills every voice in the same block
 * (8199f5a): so the check is no longer a step ratio against the 0.1 s before — a fade is what the crossfade
 * did, and an exact-zero block is what the instrument owes the player now. Writes DIR/engine_switch.wav. */
static void xfade_sine(track_t *t)
{
    host_preset(t, 0, 5);                          /* ANALOG SINE KEY, as a plain held sine */
    t->p[P_E4] = 127;
    t->p[P_E5] = t->p[P_E6] = 0;
    t->p[P_ED_FLT] = 0;
    t->p[P_ATK] = 40;
    t->p[P_SUS] = 127;
    t->p[P_REL] = 100;
    t->p[P_DIST] = t->p[P_CHOR] = t->p[P_DLY] = t->p[P_REV] = 0;
    t->p[P_VOICE] = V_POLY;
    t->p[P_LEVEL] = 100;
}
static int patch_switch_test(const char *dir)
{
    static const uint8_t CH[3] = {57, 60, 64};
    const uint32_t frames = 4u * FS, B = FS / 10u / CTL * CTL;   /* B: 0.1 s in whole blocks */
    /* switches: (a) in a release tail, (b) twice with a chord held, (c) with a note right after it */
    const uint32_t sw[4] = {11u * B, 23u * B, 29u * B + 7u * CTL, 33u * B};
    const uint32_t on[3] = {B, 15u * B, 25u * B}, sine[3] = {14u * B, 24u * B, 32u * B};
    const uint8_t to[4] = {1, 2, 3, 4};
    uint8_t landed[4] = {0};                          /* what the request became: DIGITAL loads as FM6 */
    char path[512];
    FILE *w;
    int32_t *L = calloc(frames, sizeof *L);
    uint32_t f, i, k, bad = 0, late_ok = 0;
    track_t *t = &trk[0];
    snprintf(path, sizeof path, "%s/engine_switch.wav", dir);
    if (!L || !(w = fopen(path, "wb")))
        return 1;
    host_tracks_init();
    xfade_sine(t);
    wav_hdr(w, frames);
    for (f = 0; f < frames; f += CTL) {
        int32_t o[2 * CTL];
        for (k = 0; k < 3u; k++) {
            if (f == sine[k])
                xfade_sine(t);                     /* silent since the switch before: the sine again at once */
            if (f == on[k])
                for (i = 0; i < 3u; i++)
                    trk_note_on(t, CH[i] - 2u * k, 100);
        }
        if (f == 9u * B)
            for (i = 0; i < 3u; i++)
                trk_note_off(t, CH[i]);            /* (a): the release tail rings */
        for (k = 0; k < 4u; k++)
            if (f == sw[k]) {
                host_preset_req(t, to[k], 0);
                landed[k] = t->eng_req;
                t->p[P_DIST] = t->p[P_CHOR] = t->p[P_DLY] = t->p[P_REV] = 0;
                panic_req |= 1u;
            } else if (k == 3u && f == sw[k] + CTL) {
                trk_note_on(t, 60, 100);           /* (c): a note in the block after the kill */
            }
        if (f == sw[3] + FS / 50u / CTL * CTL) {
            uint32_t v;
            for (v = 0; v < VOICE_POOL; v++)
                late_ok |= vpool[v].part == (uint8_t)(t - trk) && vpool[v].active &&
                           vpool[v].note == 60u && vpool[v].gate;
            late_ok = late_ok && t->engine == to[3];
            trk_note_off(t, 60);
        }
        mix_block(o, CTL);
        for (i = 0; i < CTL; i++) {
            L[f + i] = o[2 * i];
            wav_put(w, o[2 * i], o[2 * i + 1]);
        }
    }
    fclose(w);
    for (k = 0; k < 3u; k++) {
        int32_t pk = 0, pre = 0;
        for (i = sw[k] - FS / 10u; i < sw[k]; i++)
            pre = abs(L[i]) > pre ? abs(L[i]) : pre;
        for (i = sw[k]; i < sw[k] + CTL; i++)
            pk = abs(L[i]) > pk ? abs(L[i]) : pk;
        printf("patch: engine switch %s -> %s%s (%s): pre peak %d, next block peak %d (instant kill)\n",
               ENGINES[0]->name, ENGINES[landed[k]]->name, to[k] != landed[k] ? " (requested DIGITAL)" : "",
               k ? "chord held" : "release tail", pre, pk);
        bad += pk != 0;
    }
    printf("patch: engine switch instant kill (exact silence on next block) %s\n", bad ? "FAIL" : "ok");
    printf("patch: a note during the switch sounds on the new engine (%s) %s\n", ENGINES[to[3]]->name,
           late_ok ? "ok" : "FAIL");
    free(L);
    return bad || !late_ok;
}

/* TRS MIDI IN (midi_uart.c, untested on hardware): bytes through its parser into the same queue as
 * USB, one patch hearing it (midi_control.c midi_event / midi_track keeps ch < NPART + 1 on MULTI).
 * ROUT MULTI (0, the default) hears channel 1 as the pretend keybed — its note takes the track's key map
 * (OCT, TRN), not the note as sent — and channel 2 as the patch's own direct channel, and ignores 3..16
 * outright: no drum channel either. ROUT SEL (1) plays the patch from every channel, none of them mapped.
 * Running status, a realtime byte inside a message, note-on velocity 0 as a note-off, and a note-off that
 * names the sent note while OCT+ moved the map in between (midi_release / midi_kb_map) are the parser's
 * own; switching back to MULTI must let go of what SEL's extra channels held (midi_route_multi), so a channel
 * that stops being heard cannot leave the patch sounding on its own. */
static int trs_held(const track_t *t, uint32_t note)
{
    uint32_t v;
    for (v = 0; v < VOICE_POOL; v++)
        if (vpool[v].part == (uint8_t)(t - trk) && vpool[v].active && vpool[v].gate &&
            vpool[v].note == note)
            return 1;
    return 0;
}
static void trs_bytes(const uint8_t *b, uint32_t n)
{
    int32_t o[2 * CTL];
    while (n--)
        um_byte(*b++);
    mix_block(o, CTL);
}
static int trs_test(const char *dir)
{
    int ok_kb, ok_multi, ok_map, ok_off, ok_sel, ok_release;
    track_t *t = &trk[0];
    (void)dir;                                       /* the parser's own: nothing to write */
    host_tracks_init();
    host_preset(t, 0, 1);
    t->p[P_VOICE] = V_POLY;
    t->p[P_SUS] = 127;
    /* (a) ROUT MULTI, the default (midi_event keeps ch < NPART + 1): ch 1 the keybed and ch 2 the patch's own
     *     channel are heard, ch 3, 5 and 10 are not — running status carries the second note-on of ch 1 and
     *     the realtime clock byte inside that message does not break it */
    trs_bytes((const uint8_t[]){0x90, 60, 100, 65, 0xF8, 100, 0x91, 62, 100, 0x92, 64, 100, 0x99, 36, 110,
                                0x94, 67, 90}, 18);
    ok_kb = trs_held(t, 60) && trs_held(t, 65);
    ok_multi = trs_held(t, 62) && !trs_held(t, 64) && !trs_held(t, 36) && !trs_held(t, 67);
    /* (b) only ch 1 is the pretend keybed: OCT +1 makes the sent 60 sound 72 (and the repeated note-on
     *     replaces the press that was sounding, midi_note_event releases it first), while ch 2 keeps playing
     *     what was sent — a direct channel takes no key map */
    song.octave = 1;
    trs_bytes((const uint8_t[]){0x90, 60, 100, 0x91, 62, 100}, 6);
    ok_map = trs_held(t, 72) && !trs_held(t, 60) && trs_held(t, 62);
    /* (c) note-offs the parser has to see through: 0x8n, a velocity-0 note-on on running status, and the
     *     release naming the note that was SENT although OCT+ moved the map after it (midi_kb_map) */
    song.octave = 0;
    trs_bytes((const uint8_t[]){0x80, 60, 0, 0x90, 65, 0, 0x81, 62, 0}, 9);
    ok_off = !trs_held(t, 72) && !trs_held(t, 60) && !trs_held(t, 65) && !trs_held(t, 62);
    /* (d) ROUT SEL: every channel plays the one patch, ch 1 with them, and no channel takes the keybed's map
     *     (OCT is +1 again: the sent 60 sounds 60, not 72) — the drum channel is only a channel here */
    song.g[G_ROUTE] = 1;
    song.octave = 1;
    trs_bytes((const uint8_t[]){0x99, 36, 110, 0x94, 67, 90, 0x90, 60, 100}, 9);
    ok_sel = trs_held(t, 36) && trs_held(t, 67) && trs_held(t, 60) && !trs_held(t, 72);
    /* (e) back to MULTI: midi_route_multi lets go of the channels MULTI does not hear, so nothing SEL played
     *     can hang on them; ch 1 survives the switch (it is the keybed under both), and a fresh note on a
     *     dropped channel stays inaudible */
    song.g[G_ROUTE] = 0;
    song.octave = 0;
    trs_bytes((const uint8_t[]){0xF8}, 1);
    trs_bytes((const uint8_t[]){0x99, 41, 100}, 3);
    ok_release = !trs_held(t, 36) && !trs_held(t, 67) && trs_held(t, 60) && !trs_held(t, 41);
    printf("patch: TRS MIDI IN on MULTI: ch 1 the keybed (running status, a clock byte inside a message) %s; "
           "ch 2 heard as sent, ch 3, 5 and 10 not heard %s\n", ok_kb ? "ok" : "FAIL", ok_multi ? "ok" : "FAIL");
    printf("patch: TRS MIDI IN on MULTI: OCT +1 maps ch 1 (72 for the sent 60, the repeat replaces the press) "
           "and leaves ch 2 as sent %s; note-offs 0x8n / velocity 0, naming the sent note %s\n",
           ok_map ? "ok" : "FAIL", ok_off ? "ok" : "FAIL");
    printf("patch: TRS MIDI IN on SEL: every channel plays the patch, as sent and un-mapped %s; back on MULTI "
           "the dropped channels let go, ch 1 keeps its note and is the only one mapped again %s\n",
           ok_sel ? "ok" : "FAIL", ok_release ? "ok" : "FAIL");
    return !ok_kb + !ok_multi + !ok_map + !ok_off + !ok_sel + !ok_release;
}

/* one probe per child process: an out-of-bounds write in an engine, a preset table that is short, a divide
   by zero in a cost path — any of them kills the probe and the run reports it, but the other probes and the
   cost sweep still get their turn. The child's exit status is its number of failed checks. */
static int forked_probe(int (*fn)(const char *), const char *dir)
{
    pid_t pid;
    int st = 0;
    fflush(stdout);
    if ((pid = fork()) < 0)
        return fn(dir);
    if (!pid) {
        int rc = fn(dir);
        fflush(stdout);
        _exit(rc > 100 ? 100 : rc);
    }
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

static int patch_test(const char *dir)
{
    uint32_t e, pi, shown = 0, worst_e = 0, worst_p = 0, heavy[NENGINES] = {0}, bm = 0, bm2 = 0;
    double worst = 0, best_e[NENGINES] = {0}, full, idle;
    int fail = 0;
    fail += forked_probe(steal_test, dir) != 0;
    fail += forked_probe(patch_switch_test, dir) != 0;
    fail += forked_probe(trs_test, dir) != 0;
    printf("patch: WAVs in %s: steal.wav (voice stealing), engine_switch.wav (the switch to DIGITAL, PHASE, "
           "LOFI, SAMPLE while notes sound)\n", dir);
    /* every engine one can pick, its whole preset bank with 8 notes held: ns per 44.1 kHz sample. DIGITAL
     * (reserved without SKM_FM4) and the DRUM tombstone are not selectable (engines.c eng_ok). */
    for (e = 0; e < NENGINES; e++) {
        if (!eng_ok(e))
            continue;
        for (pi = 0; pi < ENGINES[e]->npresets; pi++) {
            double c = patch_cost(e, pi, 8, 0);
            if (c > best_e[e]) {
                best_e[e] = c;
                heavy[e] = pi;
            }
            if (c > worst) {
                worst = c;
                worst_e = e;
                worst_p = pi;
            }
        }
    }
    printf("patch: one patch, 8 notes held (host -O2, ns per sample, heaviest preset per engine):");
    for (e = 0; e < NENGINES; e++)
        if (eng_ok(e))
            printf(" %s %s %.1f%s", ENGINES[e]->name, ENGINES[e]->presets[heavy[e]].name, best_e[e],
                   ++shown < NENG_SHOWN ? "," : "");
    printf("\n");
    {   /* the heaviest preset alone, and the same patch with nothing held: what the mixer, the sends and
         * the master cost when the instrument only idles (the floor the voice budget is spent above) */
        idle = patch_cost(worst_e, worst_p, 0, &bm2);
        full = patch_cost(worst_e, worst_p, 8, &bm);
        printf("patch: worst preset: %s %s, %.1f ns in the sweep and %.1f ns re-measured; the same patch holding "
               "nothing (buses, master) %.1f ns, so the voices are %.2f x the idle; %u sounding\n",
               ENGINES[worst_e]->name, ENGINES[worst_e]->presets[worst_p].name, worst, full, idle,
               idle > 0 ? full / idle : 0.0, bm);
        if (bm > NVOICE || bm2 > NVOICE)
            fail++;
    }
    printf("patch: %s\n", fail ? "FAILED" : "all checks ok");
    return fail;
}

int main(int argc, char **argv)
{
    int eng = argc > 1 ? atoi(argv[1]) : 0, preset = argc > 2 ? atoi(argv[2]) : 4;
    int mono = argc > 3 ? atoi(argv[3]) : 1;
    const char *out = argc > 4 ? argv[4] : "out.wav";
    uint32_t i, frames = FS * (getenv("SWEEP") ? 4 : 2), f, nk = 0;
    clock_t c0;
    FILE *w = fopen(out, "wb");
    if (getenv("SECS"))
        frames = FS * (uint32_t)atoi(getenv("SECS"));
    if (getenv("CHORD"))
        nk = atoi(getenv("CHORD")) > 4 ? (uint32_t)atoi(getenv("CHORD")) : 4u;
    for (i = 0; i < G_COUNT; i++) song.g[i] = GP[i].def;
    for (i = 0; i < P_E0; i++) inst.p[i] = TP[i].def;
    inst.eng_req = inst.engine = (uint8_t)eng;
    for (i = 0; i < 8; i++) inst.p[P_E0 + i] = ENGINES[eng]->edit[i].def;
    if (ENGINES[eng]->npresets) {
        const preset_t *p = &ENGINES[eng]->presets[preset % ENGINES[eng]->npresets];
        for (i = 0; i < 8; i++) inst.p[P_E0 + i] = p->e[i];
        inst.p[P_ATK] = p->env[0]; inst.p[P_DEC] = p->env[1];
        inst.p[P_SUS] = p->env[2]; inst.p[P_REL] = p->env[3]; inst.p[P_ED_FLT] = p->fenv;
    }
    fm6_track_loaded(&inst);                            /* FM6: the preset's patch */
    wt_track_loaded(&inst);                             /* WTABLE: 64-byte factory patch */
    inst.p[P_VOICE] = (int16_t)mono;
    inst.p[P_CHOR] = argc > 5 ? atoi(argv[5]) : 24;      /* as skm_init */
    inst.p[P_DLY] = argc > 5 ? atoi(argv[5]) : 28;
    inst.p[P_REV] = argc > 5 ? atoi(argv[5]) : 36;
    if (getenv("PRESET"))                               /* PRESET=1: sends, voice mode too (then SENDS, PSET) */
        host_preset(&inst, (uint32_t)eng, (uint32_t)preset);
    if (getenv("SENDS"))                                 /* SENDS=chorus,delay,reverb */
        sscanf(getenv("SENDS"), "%hd,%hd,%hd", &inst.p[P_CHOR], &inst.p[P_DLY], &inst.p[P_REV]);
    if (getenv("OCT"))                                   /* OCT=o: keyboard octave shift (key 7 = C4 + 12 o) */
        song.octave = (int8_t)atoi(getenv("OCT"));
    if (getenv("PSET")) {                               /* PSET=id:value,... (track parameter ids, P_E0 = 61) */
        const char *s = getenv("PSET");
        int id, val, k;
        while (sscanf(s, "%d:%d%n", &id, &val, &k) == 2) {
            if (id >= 0 && id < P_COUNT)
                inst.p[id] = (int16_t)val;
            s += k;
            if (*s == ',')
                s++;
        }
    }
    song.master_q12 = 4096;
    if (getenv("PATCH")) {                              /* PATCH=DIR: the single-patch probes, no WAV here */
        fclose(w);
        remove(out);
        return patch_test(getenv("PATCH"));
    }
    wav_hdr(w, frames);
    c0 = clock();
    for (f = 0; f < frames; f += CTL) {
        int32_t o[2 * CTL];
        uint32_t fp = f % (2u * FS);    /* position in the repeating 2 s pattern */
        {   /* C4 0.1-0.5 s, E4 0.45-0.8 s (overlap: legato/steal), G4 0.9-1.2 s */
            uint32_t n = 0, f = fp;
            if (f > FS / 10 && f < FS / 2) n |= 1u << 7;
            if (f > FS * 45 / 100 && f < FS * 8 / 10) n |= 1u << 11;
            if (f > FS * 9 / 10 && f < FS * 12 / 10) n |= 1u << 14;
            fm1_in.notes = n;                           /* the keys: the note pattern of the render */
        }
        if (nk) {                       /* keys held 0.1-1.5 s (C E G B, then D F A C) */
            static const uint8_t K[8] = {7, 11, 14, 18, 9, 12, 16, 19};
            uint32_t n = 0, k;
            for (k = 0; k < nk && k < 8u; k++)
                n |= 1u << K[k];
            fm1_in.notes = (fp > FS / 10 && fp < FS * 3 / 2) ? n : 0;
        }
        if (getenv("DIST"))
            inst.p[P_DIST] = (int16_t)atoi(getenv("DIST"));
        if (getenv("LEVEL"))
            inst.p[P_LEVEL] = (int16_t)atoi(getenv("LEVEL"));
        if (getenv("SWEEP")) {          /* cutoff and resonance sweeps while a note is held */
            uint32_t t = f * 1000 / FS;  /* ms */
            inst.p[P_E4] = (int16_t)((t / 4) % 256 < 128 ? (t / 4) % 128 : 127 - (t / 4) % 128);
            inst.p[P_E5] = (int16_t)((t / 7) % 256 < 128 ? (t / 7) % 128 : 127 - (t / 7) % 128);
            fm1_in.notes = (f > FS / 20) ? (1u << 7) : 0;
        }
        if (getenv("NOTE"))             /* NOTE=k: one key (7 = C4, see OCT) held to 0.5 s before the end */
            fm1_in.notes = (f > FS / 20 && f + FS / 2 < frames) ? 1u << atoi(getenv("NOTE")) : 0;
        if (getenv("VSWEEP"))           /* VSWEEP=1: EDIT 1 (P_E0) from 0 to 127 over the render */
            inst.p[P_E0] = (int16_t)((uint64_t)f * 128u / frames);
        if (getenv("PSWEEP")) {         /* PSWEEP=id:from:to: a track parameter from .. to over the render */
            int id, a, b;
            if (sscanf(getenv("PSWEEP"), "%d:%d:%d", &id, &a, &b) == 3 && id >= 0 && id < P_COUNT)
                inst.p[id] = (int16_t)(a + (int64_t)(b - a) * f / frames);
        }
        mix_block(o, CTL);
        {   /* VOICES=1: report the most voices active at once (engine voice caps) */
            static uint32_t vmax, hi;
            uint32_t k, a = 0;
            for (k = 0; k < VOICE_POOL; k++)
                if (vpool[k].part != VOICE_FREE && vpool[k].active) {
                    a++;
                    hi |= (k < 32u ? 1u << k : 0u);
                }
            if (a > vmax)
                vmax = a;
            if (getenv("VOICES") && f + CTL >= frames)
                fprintf(stderr, "voices: at most %u active, slots used 0x%02X\n", vmax, hi);
        }
        for (i = 0; i < 2 * CTL; i++) {
            int16_t s = (int16_t)(o[i] > 32767 ? 32767 : o[i] < -32768 ? -32768 : o[i]);
            fwrite(&s, 2, 1, w);
        }
    }
    if (getenv("BENCH"))
        fprintf(stderr, "%.1f s audio in %.1f ms (%.2f %% of real time)\n", (double)frames / FS,
                (double)(clock() - c0) * 1000.0 / CLOCKS_PER_SEC,
                (double)(clock() - c0) * 100.0 / CLOCKS_PER_SEC / ((double)frames / FS));
    fclose(w);
    return 0;
}
