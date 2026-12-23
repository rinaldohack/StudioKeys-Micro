/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* INFECT inside the firmware stack (SKM_INFECT=1): the part voice must hand over exactly what the
 * engine rendered. A note through trk_note_on / track_render is compared with a direct sy_render
 * of the same patch and MIDI, mono-folded and scaled as infekt_render does - bit for bit, so a
 * changed block drain, scaling or fold fails here. Then the note-off: the part voice ends after the
 * release and a second note still sounds. Built like hostsim (tests/run_tests.sh) with the nine
 * vendor TUs. */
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

/* ANALOG preset 0 on a track, as hostsim's host_preset_values sets it (the engine index directly:
 * there is no audio side to switch here). */
static void preset0(track_t *t)
{
    const preset_t *p = &ENGINES[0]->presets[0];
    uint32_t i;
    t->eng_req = 0;
    t->preset = 0;
    for (i = 0; i < 8u; i++) t->p[P_E0 + i] = p->e[i];
    t->p[P_ATK] = p->env[0]; t->p[P_DEC] = p->env[1]; t->p[P_SUS] = p->env[2]; t->p[P_REL] = p->env[3];
    t->p[P_ED_FLT] = p->fenv;
    t->p[P_VOICE] = p->mono ? V_LEGATO : V_POLY;
    for (i = 0; i < 4u; i++) t->p[P_DIST + i] = p->fx[i] ? (int16_t)(p->fx[i] - 1) : (int16_t) i;
    if (p->glide) t->p[P_GLIDE] = (int16_t)(p->glide - 1);
    if (p->glmode) t->p[P_GLMODE] = (int16_t)(p->glmode - 1);
    t->engine = t->eng_req;
}

static sy_synth ref;

static int32_t fold(float l, float r)
{
    int32_t x = (int32_t)((l + r) * 16384.f);
    return x < -32768 ? -32768 : x > 32767 ? 32767 : x;
}

/* Two modes, two processes: the engine keeps process-global state (sy_work, cached tables), so two
 * instances interleaved in one process are not bit-comparable - the device renders serially.
 *   va_fw_test fw  > fw.txt     the firmware path (trk_note_on / track_render)
 *   va_fw_test ref > ref.txt   a direct sy_synth render of the same patch and MIDI
 * run_tests.sh compares the files with cmp. The release check runs in fw mode. */
int main(int argc, char **argv)
{
    int32_t buf[CTL];
    float rl[SY_BLOCK], rr[SY_BLOCK];
    uint32_t c, i, half, k;
    int isref = argc > 1 && argv[1][0] == 'r';
    int fail = 0;

    voices_reset();
    for (i = 0; i < G_COUNT; i++) song.g[i] = GP[i].def;
    for (i = 0; i < NTRK; i++) {
        for (k = 0; k < P_COUNT; k++) trk[i].p[k] = TP[k].def;
        trk[i].p[P_MUTE] = i ? 1 : 0;
    }
    trk[0].p[P_LEVEL] = 127;
    preset0(&trk[0]);
    if (ENGINES[trk[0].engine]->note_on != infekt_note_on)
        return 2;

    if (isref) {
        memset(&ref, 0, sizeof ref);
        sy_init(&ref, 44100.f);
        sy_load_patch(&ref, INIT_PATCH);
        sy_midi(&ref, 0x90, 60, 100);
        for (k = 0; k < VA_NPARAM; k++)
            sy_set_param_queued(&ref, va_map[k], va_value(&trk[0], k));
        for (half = 0; half < 8; half++) {
            sy_render(&ref, rl, rr, 0, 0);
            for (i = 0; i < SY_BLOCK; i++)
                printf("%d\n", (int) fold(rl[i], rr[i]));
        }
        return 0;
    }

    {   /* the patch read-back of an instance the engine has not started yet: it holds INIT (not 256
         * zeros, which is silence), because va_get lazy-starts and copies INIT_PATCH in. With one patch
         * this is only true before the first note, so it is checked here rather than at the end. */
        uint8_t p[256];
        int ok = infekt_patch_get(&trk[0], p) && memcmp(p, INIT_PATCH, 256) == 0;
        fprintf(stderr, "unstarted patch reads INIT %s\n", ok ? "ok" : "WRONG");
        if (!ok) fail = 1;
    }

    trk_note_on(&trk[0], 60, 100);
    for (half = 0; half < 8; half++)
        for (c = 0; c < 4; c++) {
            track_render(&trk[0], buf, 0, CTL);
            for (i = 0; i < CTL; i++)
                printf("%d\n", (int) buf[i]);
        }

    /* rest of the line, after the samples: the note off and a second note */
    trk_note_off(&trk[0], 60);
    for (half = 0; half < 700; half++) {
        uint32_t active = 0;
        for (c = 0; c < 4; c++)
            track_render(&trk[0], buf, 0, CTL);
        for (i = 0; i < VOICE_POOL; i++)
            active += vpool[i].part == 0 && vpool[i].active;
        if (!active)
            break;
    }
    trk_note_on(&trk[0], 64, 100);
    {
        uint32_t voiced = 0;
        for (c = 0; c < 64; c++) {
            track_render(&trk[0], buf, 0, CTL);
            for (i = 0; i < CTL; i++) voiced |= buf[i] != 0;
        }
        fprintf(stderr, "released after %u halves, second note %s\n", half, voiced ? "sounds" : "SILENT");
        if (half >= 700 || !voiced) fail = 1;
    }
    {   /* the read-back of a playing instance: the window the firmware params own (up_store stores what
         * this returns), which is what the unstarted read above must have moved on from */
        uint8_t p[256];
        int ok = infekt_patch_get(&trk[0], p) && p[va_map[0]] == (uint8_t) va_value(&trk[0], 0);
        ok = ok && memcmp(p, INIT_PATCH, 256) != 0;
        fprintf(stderr, "patch read-back %s\n", ok ? "ok" : "WRONG");
        if (!ok) fail = 1;
    }
    {   /* the budget hook (voice.c): sy_bud is set while the firmware's voice pot is under its
         * full value and cleared once it creeps back (SKM_INFECT sets SY_UNI_CAP, so it exists) */
        int ok;
        voice_budget_shed();
        ok = sy_bud == 1;
        for (i = 0; i < 64u; i++) voice_budget_rest();
        ok = ok && sy_bud == 0;
        fprintf(stderr, "sy_bud follows the pot %s\n", ok ? "ok" : "WRONG");
        if (!ok) fail = 1;
    }
    {   /* va_value's last four (EDIT 2's FATK/FDEC/FSUS/FREL) are P_E8..P_E11, not P_ED_FLT..
         * (the envelope-to-target amounts, default 0): they were read as those and always gave 0.
         * A track of its own: va_value only reads p[], and there is no second track to borrow. */
        static track_t other;
        track_t *t = &other;
        int ok;
        for (k = 0; k < P_COUNT; k++) t->p[k] = TP[k].def;
        t->p[P_E8] = 37; t->p[P_E9] = 46; t->p[P_E10] = 0; t->p[P_E11] = 127;
        ok = va_value(t, 12) == 37 && va_value(t, 13) == 46 && va_value(t, 14) == 0 && va_value(t, 15) == 127;
        fprintf(stderr, "va_value reads E8..E11 %s\n", ok ? "ok" : "WRONG");
        if (!ok) fail = 1;
    }
    {   /* trk_all_off -> infekt_panic: the engine's own voices go silent, and the part voice ends
         * (infekt_done: nothing held, nothing sounding) so the slot is free */
        track_t *t = &trk[0];
        uint32_t silent = 1, h;
        trk_note_on(t, 67, 100);
        for (c = 0; c < 8; c++) track_render(t, buf, 0, CTL);
        trk_all_off(t);                     /* sy_all_off releases: the voices ring out, then stop */
        for (h = 0; h < 800u; h++) {
            uint32_t any = 0;
            for (c = 0; c < 4; c++) {
                track_render(t, buf, 0, CTL);
                for (i = 0; i < CTL; i++) any |= buf[i] != 0;
            }
            if (!any)
                break;
        }
        silent = h < 800u;
        for (h = 0; h < 400u && sy_voices_active(va_of(t)) > 0; h++)
            for (c = 0; c < 4; c++) track_render(t, buf, 0, CTL);
        for (i = 0; i < CTL; i++) silent &= buf[i] == 0;
        {
            const int done = ENGINES[t->engine]->done(t, voice_pi(t, 0));
            fprintf(stderr, "panic silences %s, part voice ends %s\n", silent ? "ok" : "WRONG", done ? "ok" : "WRONG");
            if (!silent || !done) fail = 1;
        }
    }
    {   /* shed1 (audio.c's overrun path hands a voice to the engine): the render keeps working */
        track_t *t = &trk[0];
        int ok = 1;
        trk_note_on(t, 60, 100);
        for (c = 0; c < 8; c++) track_render(t, buf, 0, CTL);
        ENGINES[t->engine]->shed1(t);
        {
            uint32_t voiced = 0;
            for (c = 0; c < 32; c++) {
                track_render(t, buf, 0, CTL);
                for (i = 0; i < CTL; i++) voiced |= buf[i] != 0;
            }
            ok = voiced != 0;
        }
        trk_all_off(t);
        fprintf(stderr, "shed1 then a note still sounds %s\n", ok ? "ok" : "WRONG");
        if (!ok) fail = 1;
    }
    return fail;
}
