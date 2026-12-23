/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* The ANALOG factory presets, measured on the engine this build carries: with SKM_INFECT=0 that is
 * eng_analog.c, with SKM_INFECT=1 the vendored InfeKt engine. Two processes (the engine keeps
 * process-global state), one line a preset:
 *
 *   analog_ab <preset>   idx name peak rms   (peak and rms in the track's Q15 units, 0..32767)
 *
 * tools/analog_ab_report.py builds both and writes docs/ANALOG_AB_REPORT.md: the plan's Stage 4c
 * "golden A/B report lists what changed" (open risk: preset fidelity is stated, not assumed). */
#include <stdio.h>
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
static void fm1_delay_ms(uint32_t ms) { (void) ms; }

/* hostsim's host_preset_values: preset pi of engine 0 onto a track */
static void preset_at(track_t *t, uint32_t pi)
{
    const preset_t *p = &ENGINES[0]->presets[pi];
    uint32_t i;
    t->eng_req = 0;
    t->preset = (int16_t) pi;
    for (i = 0; i < 8u; i++) t->p[P_E0 + i] = p->e[i];
    for (i = 8u; i < 12u; i++) t->p[P_E0 + i] = ENGINES[0]->edit[i].def;
    t->p[P_ATK] = p->env[0]; t->p[P_DEC] = p->env[1]; t->p[P_SUS] = p->env[2]; t->p[P_REL] = p->env[3];
    t->p[P_ED_FLT] = p->fenv;
    t->p[P_VOICE] = p->mono ? V_LEGATO : V_POLY;
    for (i = 0; i < 4u; i++) t->p[P_DIST + i] = p->fx[i] ? (int16_t)(p->fx[i] - 1) : (int16_t) i;
    if (p->glide) t->p[P_GLIDE] = (int16_t)(p->glide - 1);
    if (p->glmode) t->p[P_GLMODE] = (int16_t)(p->glmode - 1);
    t->engine = t->eng_req;
}

int main(int argc, char **argv)
{
    const uint32_t n = ENGINES[0]->npresets;
    int32_t buf[CTL];
    uint32_t pi, c, k, i;
    (void) argc;
    for (i = 0; i < G_COUNT; i++) song.g[i] = GP[i].def;
    for (pi = 0; pi < n; pi++) {
        double e = 0, pk = 0;
        uint32_t cnt = 0;
        voices_reset();
        for (i = 0; i < NTRK; i++) {
            for (k = 0; k < P_COUNT; k++) trk[i].p[k] = TP[k].def;
            trk[i].p[P_MUTE] = i ? 1 : 0;
        }
        trk[0].p[P_LEVEL] = 127;
        preset_at(&trk[0], pi);
        trk_note_on(&trk[0], 60, 100);
        /* 0.5 s of a held note: the attack, the body and a little of the sustain */
        for (c = 0; c < 690; c++) {
            track_render(&trk[0], buf, 0, CTL);
            for (i = 0; i < CTL; i++) {
                const double x = buf[i];
                e += x * x;
                if (fabs(x) > pk) pk = fabs(x);
                cnt++;
            }
        }
        trk_note_off(&trk[0], 60);
        if (cnt)
            printf("%2u %-12s %8.0f %8.1f\n", (unsigned) pi, ENGINES[0]->presets[pi].name, pk,
                   sqrt(e / cnt));
    }
    (void) argv;
    return 0;
}
