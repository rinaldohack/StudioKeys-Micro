/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion */
/* Editor protocol: the WTABLE 64-byte patch (cmds 76..77, after VA's 74..75).
 * Travels as 128 7-bit bytes (each byte's low 7 bits then its high bit):
 *   ED_WT_GET (76): 0 args -> rc (0 ok, 1 not WTABLE / unavailable) + 128 7-bit bytes.
 *   ED_WT_PUT (77): 128 args -> rc (0 ok, 2 bad version / load failure). */
enum { ED_WT_GET = 76, ED_WT_PUT };

static int ed_wt_args(uint32_t cmd, uint32_t n)
{
    return (cmd == ED_WT_GET && n == 0u) || (cmd == ED_WT_PUT && n == WT_PATCH_SIZE * 2u);
}

static void ed_wt_handle(uint32_t cmd, const uint8_t *a)
{
    uint8_t p[WT_PATCH_SIZE];
    uint32_t i;
    if (cmd == ED_WT_GET) {
        if ((TSEL->eng_req % NENGINES) != ENGI_WTABLE ||
            wt_patch_get(TSEL, p, WT_PATCH_SIZE) != (int)WT_PATCH_SIZE) {
            ed_b(1u);
            return;
        }
        ed_b(0u);
        for (i = 0; i < WT_PATCH_SIZE; i++) {
            ed_b(p[i]);
            ed_b(p[i] >> 7);
        }
        return;
    }
    for (i = 0; i < WT_PATCH_SIZE; i++)
        p[i] = (uint8_t)((a[2u * i] & 0x7Fu) | ((uint32_t)(a[2u * i + 1u] & 0x7Fu) << 7));
    if (p[0] != 1u) {
        ed_b(2u);
        return;
    }
    patch_kill_now(TSEL);                            /* kill sounding voices & FX before loading */
    if (wt_patch_load(TSEL, p, WT_PATCH_SIZE) != 0) {
        ed_b(2u);
        return;
    }
    ui.force = 1;
    ed_b(0u);
}
