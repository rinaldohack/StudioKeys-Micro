/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* Raw stereo float dump of the INIT patch with byte overrides, for comparing two builds of the engine
 * (vendor/infekt/engine, the float tables, against build/va_engine, tools/make_va_engine.py's int16
 * copy). Usage: va_render_dump [blocks] [byte=value]... ; the samples go to stdout. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "synth.h"
#include "init_patch.h"

int main(int argc, char **argv)
{
    static sy_synth S;
    float l[SY_BLOCK], r[SY_BLOCK];
    uint8_t p[256];
    int b, k, blocks = 160;

    memcpy(p, INIT_PATCH, sizeof p);
    for (k = 1; k < argc; k++) {
        unsigned i, v;
        if (strchr(argv[k], '=')) {
            if (sscanf(argv[k], "%u=%u", &i, &v) != 2 || i > 255u || v > 255u) return 2;
            p[i] = (uint8_t)v;
        } else {
            blocks = atoi(argv[k]);
            if (blocks <= 0 || blocks > 4096) return 2;
        }
    }
    sy_init(&S, 44100.f);
    sy_load_patch(&S, p);
    sy_midi(&S, 0x90, 60, 100);
    for (b = 0; b < blocks; b++) {
        sy_render(&S, l, r, 0, 0);
        if (fwrite(l, sizeof l, 1, stdout) != 1) return 1;
        if (fwrite(r, sizeof r, 1, stdout) != 1) return 1;
    }
    return 0;
}
