/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* Host size probe for the vendored InfeKt engine (vendor/infekt/engine): the bytes the device
 * would have to find before any of it is integrated. A host sizeof, not a cross-compiled image:
 * pi32v2 alignment differs in the details, the order of magnitude is what decides the voice
 * count and whether SKM_INFECT ships on the device at all. */
#include <stdio.h>
#include <stddef.h>
#include "synth.h"
/* A variant's -D that never reaches the compiler must stop the build: a matrix row that silently
 * compiled the defaults would print a plausible number (this happened once). Pass -DEXPECT_VOICES
 * with -DSY_MAX_VOICES. */
#if defined(EXPECT_VOICES) && SY_MAX_VOICES != EXPECT_VOICES
#error "SY_MAX_VOICES did not take: the -D never reached the compiler"
#endif
#if defined(EXPECT_DELAY) && SY_DELAY_FRAMES != EXPECT_DELAY
#error "SY_DELAY_FRAMES did not take: the -D never reached the compiler"
#endif
#if defined(EXPECT_WLEV) && SY_WAVE_LEVELS != EXPECT_WLEV
#error "SY_WAVE_LEVELS did not take (the vendored header defines it unconditionally)"
#endif

int main(void)
{
    printf("voices %d cores %d delay %d rvbits %d wlev %d\n",
           SY_MAX_VOICES, SY_CORES, SY_DELAY_FRAMES, HYB_RV_BITS, SY_WAVE_LEVELS);
    printf("sizeof sy_synth    %7zu\n", sizeof(sy_synth));
    printf("sizeof sy_voice_t  %7zu x %d\n", sizeof(sy_voice_t), SY_MAX_VOICES);
    printf("sizeof sy_vwork_t  %7zu x %d\n", sizeof(sy_vwork_t), SY_CORES);
    printf("  v      %7zu\n", offsetof(sy_synth, v));
    printf("  wt     %7zu\n", offsetof(sy_synth, wt));
    printf("  tables %7zu\n", offsetof(sy_synth, tables));
    printf("  dl_buf %7zu\n", offsetof(sy_synth, dl_buf));
    printf("  ch_buf %7zu\n", offsetof(sy_synth, ch_buf));
    printf("  in_dl  %7zu\n", offsetof(sy_synth, in_dl));
    return 0;
}
