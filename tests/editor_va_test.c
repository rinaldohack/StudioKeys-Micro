/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* firmware/src/editor_va.c: the ANALOG (InfeKt) patch over the editor link. The 256-byte patch
 * travels as 512 7-bit bytes (each byte's low 7 bits, then its high bit), GET out and PUT in - the
 * packing the companion desk depends on. Built both ways: SKM_INFECT=1 against a stub patch store
 * (the round trip), SKM_INFECT=0 (both commands answer rc 3, the no-patch reply). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails;
static void check(const char* what, int ok)
{
    printf("%-70s %s\n", what, ok ? "ok" : "FAIL");
    fails += !ok;
}

/* the editor's byte sink and the pieces editor_va.c reads */
static uint8_t outb[600];
static uint32_t nout;
static void ed_b(uint32_t v) { if (nout < sizeof outb) outb[nout++] = (uint8_t) (v & 0x7Fu); }   /* as editor.c: 7-bit */
static uint32_t TSEL;
typedef struct { uint32_t force; } ui_t;
static ui_t ui;

#if SKM_INFECT
static uint8_t stored[256];
static int have_patch = 1;
static int seq, kill_at, load_at;
static int infekt_patch_get(uint32_t part, uint8_t* p) { (void) part; if (!have_patch) return 0; memcpy(p, stored, 256); return 1; }
static void infekt_patch_load(uint32_t part, const uint8_t* p) { (void) part; load_at = ++seq; memcpy(stored, p, 256); }
static void patch_kill_now(uint32_t part) { (void) part; kill_at = ++seq; }
#endif

#include "editor_va.c"

int main(void)
{
    uint8_t wire[512];
    uint32_t i;

    check("args: GET takes none, PUT takes 512",
          ed_va_args(ED_VA_GET, 0) && !ed_va_args(ED_VA_GET, 512) && ed_va_args(ED_VA_PUT, 512) && !ed_va_args(ED_VA_PUT, 0));
#if SKM_INFECT
    for (i = 0; i < 256; i++)
        stored[i] = (uint8_t) (i * 7u + 3u);   /* every value, high bits too */
    nout = 0;
    ed_va_handle(ED_VA_GET, 0);
    check("GET: rc 0 then 512 7-bit bytes", nout == 513 && outb[0] == 0);
    for (i = 0; i < 256; i++)
        wire[2 * i] = outb[1 + 2 * i], wire[2 * i + 1] = outb[2 + 2 * i];
    check("GET: each byte is its low 7 bits then its high bit",
          wire[2 * 19] == (stored[19] & 0x7F) && wire[2 * 19 + 1] == (stored[19] >> 7) && stored[19] > 127);
    for (i = 0; i < 256; i++)
        stored[i] = 0;
    nout = 0;
    seq = kill_at = load_at = 0;
    ed_va_handle(ED_VA_PUT, wire);
    check("PUT: the 512 bytes unpack to the patch and rc 0", nout == 1 && outb[0] == 0 && ui.force == 1);
    check("PUT: patch_kill_now runs strictly before infekt_patch_load", kill_at > 0 && load_at > kill_at);
    {
        int same = 1;
        for (i = 0; i < 256; i++)
            same &= stored[i] == (uint8_t) (i * 7u + 3u);
        check("PUT: byte for byte what GET sent (the round trip)", same);
    }
    have_patch = 0;
    nout = 0;
    ed_va_handle(ED_VA_GET, 0);
    check("GET: no patch answers rc 1 alone", nout == 1 && outb[0] == 1);
#else
    nout = 0;
    ed_va_handle(ED_VA_GET, 0);
    ed_va_handle(ED_VA_PUT, wire);
    check("SKM_INFECT=0: both commands answer rc 3 (no such patch)", nout == 2 && outb[0] == 3 && outb[1] == 3);
#endif
    printf(fails ? "EDITOR VA TEST FAILED\n" : "editor va test passed\n");
    return fails;
}
