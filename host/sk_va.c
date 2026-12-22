/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#include <string.h>
#include "sk_va.h"
#include "synth.h"

/* Four parts: the firmware's NPART. Each a whole sy_synth (~150 KB at the defaults): a host has the
 * memory; the device does not, which is why SKM_INFECT stays 0 there until the arena decision. */
static sy_synth parts[SK_VA_PARTS];
static int started[SK_VA_PARTS];
static float fs_now;

void sk_va_init(float fs)
{
    memset(parts, 0, sizeof parts);
    memset(started, 0, sizeof started);
    fs_now = fs > 1000.f ? fs : 44100.f;
}

void sk_va_patch(uint32_t part, const uint8_t *patch)
{
    if (part >= SK_VA_PARTS || !patch) return;
    if (!started[part]) { sy_init(&parts[part], fs_now); started[part] = 1; }
    sy_load_patch(&parts[part], patch);
}

int sk_va_get_patch(uint32_t part, uint8_t *patch)
{
    if (part >= SK_VA_PARTS || !patch || !started[part]) return 0;
    memcpy(patch, parts[part].patch, 256);
    return 1;
}

void sk_va_set_byte(uint32_t part, uint32_t byte, uint32_t value)
{
    if (part >= SK_VA_PARTS || byte > 255u || value > 255u || !started[part]) return;
    sy_set_param_queued(&parts[part], (int)byte, (int)value);
}

void sk_va_midi(uint32_t part, uint8_t status, uint8_t d1, uint8_t d2)
{
    if (part >= SK_VA_PARTS || !started[part]) return;
    sy_midi(&parts[part], status, d1, d2);
}

int sk_va_render(uint32_t part, float *L, float *R)
{
    return sk_va_render_in(part, L, R, 0, 0);
}

int sk_va_render_in(uint32_t part, float *L, float *R, const float *inL, const float *inR)
{
    if (part >= SK_VA_PARTS || !L || !R || !started[part]) {
        if (L) memset(L, 0, SK_VA_BLOCK * sizeof *L);
        if (R) memset(R, 0, SK_VA_BLOCK * sizeof *R);
        return 0;
    }
    sy_render(&parts[part], L, R, inL, inR);
    return sy_voices_active(&parts[part]) > 0;
}

int sk_va_voices(uint32_t part)
{
    return part < SK_VA_PARTS && started[part] ? sy_voices_active(&parts[part]) : 0;
}
