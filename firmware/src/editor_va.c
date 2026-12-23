/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion */
/* Editor protocol: the ANALOG (InfeKt) patch (cmds 74..75, after MENU's 72..73). The 256-byte Virus patch of
 * the selected track travels as 512 7-bit bytes (each byte's low 7 bits then its high bit), GET out and
 * PUT in, so the companion's multi-page desk and the editor edit the whole patch, not only the 8-knob
 * window. With no InfeKt engine in the build (SKM_INFECT=0) both answer rc 3 (no such patch). */
enum { ED_VA_GET = 74, ED_VA_PUT };
#define ED_VA_NOPATCH 3u                                  /* rc: no InfeKt patch in this build */

static int ed_va_args(uint32_t cmd, uint32_t n)
{
    return cmd == ED_VA_GET ? n == 0u : n == 512u;
}

static void ed_va_handle(uint32_t cmd, const uint8_t *a)
{
#if SKM_INFECT
    uint8_t p[256];
    uint32_t i, rc = 0;
    if (cmd == ED_VA_GET) {
        rc = infekt_patch_get(TSEL, p) ? 0u : 1u;
        ed_b(rc);
        for (i = 0; !rc && i < 256u; i++) {
            ed_b(p[i]);
            ed_b(p[i] >> 7);
        }
        return;
    }
    for (i = 0; i < 256u; i++)                       /* each field is 7-bit: the mask per field, not the sum */
        p[i] = (uint8_t)((a[2u * i] & 0x7Fu) | ((uint32_t)(a[2u * i + 1u] & 0x7Fu) << 7));
    patch_kill_now(TSEL);                            /* kill sounding voices & FX before loading */
    infekt_patch_load(TSEL, p);
    ui.force = 1;
    ed_b(rc);
#else
    (void)a;
    ed_b(ED_VA_NOPATCH);
#endif
}
