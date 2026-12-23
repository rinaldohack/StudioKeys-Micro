/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
 *
 * Verify instant patch kill: switching presets on the same engine OR switching
 * to a different engine kills all sounding voices, long release envelopes, and
 * DIST/CHORUS/DELAY/REVERB tails immediately, yielding exact digital silence
 * (peak == 0) on the very next rendered audio block. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#define main hostsim_main
#include "hostsim.c"
#undef main

static int32_t render_peak(uint32_t blocks)
{
    int32_t buf[2u * CTL];
    int32_t pk = 0;
    uint32_t b, i;
    for (b = 0; b < blocks; b++) {
        memset(buf, 0, sizeof buf);
        mix_block(buf, CTL);
        for (i = 0; i < 2u * CTL; i++) {
            int32_t a = buf[i] < 0 ? -buf[i] : buf[i];
            if (a > pk)
                pk = a;
        }
    }
    return pk;
}

static int run_case(const char *label, uint32_t src_eng, uint32_t src_pre,
                    uint32_t dst_eng, uint32_t dst_pre, int use_raw_eng_req)
{
    track_t *t = &trk[0];
    int32_t pre_pk, kill_pk, tail_pk, new_pk;

    host_tracks_init();
    song.master_q12 = 4096;
    host_preset(t, src_eng, src_pre);
    t->p[P_MUTE] = 0;
    t->p[P_REL] = 127;
    t->p[P_DIST] = 90;
    t->p[P_CHOR] = 100;
    t->p[P_DLY] = 110;
    t->p[P_REV] = 120;
    song.g[G_DFDBK] = 110;
    song.g[G_DMIX] = 120;
    song.g[G_RSIZE] = 120;

    trk_note_on(t, 48, 120);
    trk_note_on(t, 55, 120);
    trk_note_on(t, 64, 120);
    pre_pk = render_peak(120u);
    trk_note_off(t, 48);
    trk_note_off(t, 55);
    trk_note_off(t, 64);
    (void)render_peak(40u); /* let release + wet FX tails ring strongly */

    if (use_raw_eng_req) {
        host_preset_req(t, dst_eng, dst_pre); /* handled inside engine_block() */
    } else {
        host_preset(t, dst_eng, dst_pre);
        patch_kill_now(t); /* same path ui.c apply_preset_to / up_load / undo_swap call */
    }

    kill_pk = render_peak(1u);
    tail_pk = render_peak(32u);

    trk_note_on(t, 60, 120);
    new_pk = render_peak(64u);
    trk_note_off(t, 60);

    printf("patch_kill %-28s pre=%5d next_blk=%d tail32=%d new_note=%5d %s\n",
           label, pre_pk, kill_pk, tail_pk, new_pk,
           (pre_pk > 100 && kill_pk == 0 && tail_pk == 0 && new_pk > 50) ? "ok" : "FAIL");
    return !(pre_pk > 100 && kill_pk == 0 && tail_pk == 0 && new_pk > 50);
}

static int run_wt_put_case(void)
{
    track_t *t = &trk[0];
    uint8_t wb[WT_PATCH_SIZE];
    int32_t pre_pk, kill_pk, tail_pk, new_pk;

    host_tracks_init();
    song.master_q12 = 4096;
    host_preset(t, ENGI_WTABLE, 0u);
    t->p[P_MUTE] = 0;
    t->p[P_REL] = 127;
    t->p[P_DIST] = 90;
    t->p[P_CHOR] = 100;
    t->p[P_DLY] = 110;
    t->p[P_REV] = 120;
    song.g[G_DFDBK] = 110;
    song.g[G_DMIX] = 120;
    song.g[G_RSIZE] = 120;

    trk_note_on(t, 48, 120);
    trk_note_on(t, 55, 120);
    trk_note_on(t, 64, 120);
    pre_pk = render_peak(120u);
    trk_note_off(t, 48);
    trk_note_off(t, 55);
    trk_note_off(t, 64);
    (void)render_peak(40u);

    wt_patch_get(t, wb, sizeof wb);
    wb[0] = 1u;
    patch_kill_now(t); /* same order as ED_WT_PUT and sk_host_wt_patch_set */
    wt_patch_load(t, wb, sizeof wb);

    kill_pk = render_peak(1u);
    tail_pk = render_peak(32u);

    trk_note_on(t, 60, 120);
    new_pk = render_peak(64u);
    trk_note_off(t, 60);

    printf("patch_kill %-28s pre=%5d next_blk=%d tail32=%d new_note=%5d %s\n",
           "WTABLE same (wt_patch_load)", pre_pk, kill_pk, tail_pk, new_pk,
           (pre_pk > 100 && kill_pk == 0 && tail_pk == 0 && new_pk > 50) ? "ok" : "FAIL");
    return !(pre_pk > 100 && kill_pk == 0 && tail_pk == 0 && new_pk > 50);
}

static int run_fm6_slot_case(void)
{
    track_t *t = &trk[0];
    int32_t pre_pk, kill_pk, tail_pk, new_pk;
    uint32_t m;

    host_tracks_init();
    song.master_q12 = 4096;
    host_preset(t, ENGI_FM6, 0u);
    t->p[P_MUTE] = 0;
    t->p[P_REL] = 127;
    t->p[P_DIST] = 90;
    t->p[P_CHOR] = 100;
    t->p[P_DLY] = 110;
    t->p[P_REV] = 120;
    song.g[G_DFDBK] = 110;
    song.g[G_DMIX] = 120;
    song.g[G_RSIZE] = 120;

    trk_note_on(t, 48, 120);
    trk_note_on(t, 55, 120);
    trk_note_on(t, 64, 120);
    pre_pk = render_peak(120u);
    trk_note_off(t, 48);
    trk_note_off(t, 55);
    trk_note_off(t, 64);
    (void)render_peak(40u);

    t->p[P_E7] = (int16_t)((t->p[P_E7] + 1) % FM6_NFACTORY);
    m = fm6_poll(); /* same path as ui_input.c main loop */
    if (m & 1u)
        patch_kill_now(t);

    kill_pk = render_peak(1u);
    tail_pk = render_peak(32u);

    trk_note_on(t, 60, 120);
    new_pk = render_peak(64u);
    trk_note_off(t, 60);

    printf("patch_kill %-28s pre=%5d next_blk=%d tail32=%d new_note=%5d %s\n",
           "FM6 SLOT (fm6_poll)", pre_pk, kill_pk, tail_pk, new_pk,
           ((m & 1u) && pre_pk > 100 && kill_pk == 0 && tail_pk == 0 && new_pk > 50) ? "ok" : "FAIL");
    return !((m & 1u) && pre_pk > 100 && kill_pk == 0 && tail_pk == 0 && new_pk > 50);
}

int main(void)
{
    int bad = 0;
    bad += run_case("ANALOG same-engine", 0u, 0u, 0u, 1u, 0);
    bad += run_case("ANALOG -> PHASE (patch_kill)", 0u, 0u, 2u, 0u, 0);
    bad += run_case("ANALOG -> PHASE (raw eng_req)", 0u, 0u, 2u, 0u, 1);
    bad += run_case("WTABLE same-engine", ENGI_WTABLE, 0u, ENGI_WTABLE, 1u, 0);
    bad += run_case("WTABLE -> ANALOG (raw eng_req)", ENGI_WTABLE, 0u, 0u, 0u, 1);
    bad += run_case("FM6 -> ANALOG", ENGI_FM6, 0u, 0u, 2u, 1);
    bad += run_case("FM6 -> WTABLE (patch_kill)", ENGI_FM6, 0u, ENGI_WTABLE, 0u, 0);
    bad += run_wt_put_case();
    bad += run_fm6_slot_case();
    printf("patch_kill: %s\n", bad ? "FAIL" : "all ok");
    return bad;
}
