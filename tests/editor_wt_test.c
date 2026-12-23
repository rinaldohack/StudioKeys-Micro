/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* firmware/src/editor_wt.c: the WTABLE 64-byte patch over the editor link.
 * Travels as 128 7-bit bytes (each byte's low 7 bits then its high bit), GET/PUT. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails;
static void check(const char *what, int ok)
{
    printf("%-70s %s\n", what, ok ? "ok" : "FAIL");
    fails += !ok;
}

#define WT_PATCH_SIZE 64u
#define NENGINES 14u
#define ENGI_WTABLE 13u

typedef struct { uint8_t eng_req; } track_t;
typedef struct { uint32_t force; } ui_t;
static track_t g_trk;
static track_t *TSEL = &g_trk;
static ui_t ui;

static uint8_t outb[256];
static uint32_t nout;
static void ed_b(uint32_t v) { if (nout < sizeof outb) outb[nout++] = (uint8_t)(v & 0x7Fu); }

static uint8_t stored[WT_PATCH_SIZE];
static int kill_calls, load_calls, kill_before_load;
static void patch_kill_now(track_t *t)
{
    (void)t;
    kill_calls++;
    if (load_calls == 0)
        kill_before_load = 1;
}
static int wt_patch_get(const track_t *t, uint8_t *out, uint32_t cap)
{
    (void)t;
    if (!out || cap < WT_PATCH_SIZE) return -1;
    memcpy(out, stored, WT_PATCH_SIZE);
    return (int)WT_PATCH_SIZE;
}
static int wt_patch_load(track_t *t, const uint8_t *buf, uint32_t len)
{
    (void)t;
    load_calls++;
    if (!buf || len < WT_PATCH_SIZE) return -1;
    memcpy(stored, buf, WT_PATCH_SIZE);
    return 0;
}

#include "editor_wt.c"

int main(void)
{
    uint8_t wire[WT_PATCH_SIZE * 2u], expect[WT_PATCH_SIZE];
    uint32_t i;

    check("args: GET takes 0, PUT takes 128, unrelated cmds rejected",
          ed_wt_args(ED_WT_GET, 0) && !ed_wt_args(ED_WT_GET, 128) &&
          ed_wt_args(ED_WT_PUT, 128) && !ed_wt_args(ED_WT_PUT, 0) &&
          !ed_wt_args(1u, 0) && !ed_wt_args(1u, 128) && !ed_wt_args(74u, 0));

    /* Non-WTABLE track answers rc 1 on GET */
    g_trk.eng_req = 0u;
    nout = 0;
    ed_wt_handle(ED_WT_GET, 0);
    check("GET on non-WTABLE track answers rc 1 alone", nout == 1 && outb[0] == 1);

    /* WTABLE track GET -> PUT round-trip including high-bit bytes (>127) */
    g_trk.eng_req = ENGI_WTABLE;
    for (i = 0; i < WT_PATCH_SIZE; i++)
        expect[i] = stored[i] = (i == 0u) ? 1u : (uint8_t)(i * 11u + 5u);
    nout = 0;
    ed_wt_handle(ED_WT_GET, 0);
    check("GET: rc 0 then 128 7-bit bytes", nout == 129 && outb[0] == 0);
    for (i = 0; i < WT_PATCH_SIZE; i++) {
        wire[2u * i] = outb[1u + 2u * i];
        wire[2u * i + 1u] = outb[2u + 2u * i];
    }
    check("GET: high-bit byte splits into low 7 bits + bit 7",
          expect[15] > 127 && wire[30] == (expect[15] & 0x7Fu) && wire[31] == (expect[15] >> 7));

    memset(stored, 0, sizeof stored);
    ui.force = 0;
    nout = 0;
    kill_calls = load_calls = kill_before_load = 0;
    ed_wt_handle(ED_WT_PUT, wire);
    check("PUT: valid 128-byte payload returns rc 0 and sets ui.force",
          nout == 1 && outb[0] == 0 && ui.force == 1);
    check("PUT: calls patch_kill_now strictly before wt_patch_load",
          kill_calls == 1 && load_calls == 1 && kill_before_load == 1);
    {
        int same = 1;
        for (i = 0; i < WT_PATCH_SIZE; i++) same &= (stored[i] == expect[i]);
        check("PUT: byte-for-byte round trip matches GET", same);
    }

    /* Bad version byte answers rc 2 without overwriting stored patch */
    wire[0] = 9u;
    wire[1] = 0u;
    ui.force = 0;
    nout = 0;
    kill_calls = load_calls = kill_before_load = 0;
    ed_wt_handle(ED_WT_PUT, wire);
    check("PUT: bad version answers rc 2 and leaves ui.force clear",
          nout == 1 && outb[0] == 2 && ui.force == 0 && stored[0] == 1u);
    check("PUT: bad version skips patch_kill_now and wt_patch_load",
          kill_calls == 0 && load_calls == 0);

    printf(fails ? "EDITOR WT TEST FAILED\n" : "editor wt test passed\n");
    return fails;
}
