/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* The InfeKt engine for the host builds (the VST companion, the host tests): one instance per part,
 * the 256-byte Virus patch as the unit of state, MIDI in, 128-frame stereo blocks out. This is the
 * engine of vendor/infekt/engine behind a small C interface; it does not replace sk_host's ANALOG
 * path (the 12 P_E* values) - it sits beside it until the device decides (SKM_INFECT). */
#ifndef SK_VA_H
#define SK_VA_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SK_VA_PARTS 4
#define SK_VA_BLOCK 128

void sk_va_init(float fs);
void sk_va_patch(uint32_t part, const uint8_t *patch /* 256 */);
int sk_va_get_patch(uint32_t part, uint8_t *patch /* 256 */);
void sk_va_set_byte(uint32_t part, uint32_t byte, uint32_t value);
void sk_va_midi(uint32_t part, uint8_t status, uint8_t d1, uint8_t d2);
/* renders one 128-frame stereo block; L and R get SK_VA_BLOCK floats each. 1: something
 * sounded (a voice active), 0: silence. */
int sk_va_render(uint32_t part, float *L, float *R);
/* the same with the engine's audio input (the Virus TI's external in, filtered or mixed by the
 * patch's input mode): inL / inR may be null, then it is the plain render. */
int sk_va_render_in(uint32_t part, float *L, float *R, const float *inL, const float *inR);
int sk_va_voices(uint32_t part);

#ifdef __cplusplus
}
#endif
#endif
