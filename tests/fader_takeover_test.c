/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* Host test of the musician 4-fader system and shared post-engine SVF:
 *   - 3 takeover modes: PICKUP (cross/+-2 latch), RAMP (proportional catch-up), JUMP (immediate)
 *   - Engine-aware routing: F1 CUTOFF, F2 RESO (native params vs shared SVF), F3 FX SPACE, F4 MASTER
 *   - Patch switch reset: F1..F3 + shared SVF reset, global F4 MASTER never resets
 *   - Shared SVF DSP: exact 0-diff bypass at 127/0, low-pass attenuation when lowered, overflow-safe
 *   - FADER BANK short press cycles settings_fader_mode; B_REC tap cycles smk_pad_mode. */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t host_slots[3u * 0x14000u / 4u];
#define SMP_USER_XIP(k) ((const uint8_t *)host_slots + (k) * SMP_USER_SIZE)
#define main hostsim_main
#include "hostsim.c"
#undef main

#define FM1_NCOL 11u
static const int8_t FM1_KEYMAP[6][FM1_NCOL];
static uint8_t fm1_led[FM1_NCOL], fm1_led_dim[FM1_NCOL], fm1_led_breath[FM1_NCOL];
static uint32_t host_dim_lo;
static void fm1_led_dim_level(uint32_t lo) { host_dim_lo = lo; }
#define FM1_TICKS_PER_US 1u
static uint32_t host_ticks, host_pressed, host_notes;
static int32_t host_enc[8];
static uint32_t fm1_ticks(void) { return host_ticks; }
static uint32_t fm1_input_edges(int x) { uint32_t p = host_pressed; (void)x; host_pressed = 0; return p; }
static uint32_t fm1_input_note_edges(void) { uint32_t n = host_notes; host_notes = 0; return n; }
static int32_t fm1_enc_take(uint32_t e) { int32_t s = host_enc[e % 8u]; host_enc[e % 8u] = 0; return s; }
static void fm1_wdt_feed(void) {}
static void fm1_irq_off(void) {}
static void fm1_irq_on(void) {}
static uint16_t host_screen[240 * 240];
static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c)
{
    uint32_t i, j;
    for (j = 0; j < h && y + j < 240u; j++)
        for (i = 0; i < w && x + i < 240u; i++)
            host_screen[(y + j) * 240u + x + i] = c;
}
static void lcd_sync(void) {}
#define SCOPE_N 512u
static int16_t scope_buf[SCOPE_N];
static uint32_t scope_w;
static void lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *p)
{
    uint32_t i, j;
    for (j = 0; j < h && y + j < 240u; j++)
        for (i = 0; i < w && x + i < 240u; i++)
            host_screen[(y + j) * 240u + x + i] = p[j * w + i];
}
static struct { uint32_t stage; } skm_dbg;
#define SKM_FLASH 0
#ifndef SKM_VERSION
#define SKM_VERSION "TEST"
#endif
#include "../firmware/src/gfx.c"
#include "../firmware/src/panel.c"
#include "../firmware/src/ui.c"
#include "../firmware/src/menu_items.c"
#include "../firmware/src/icons.c"
#include "../firmware/src/ui_graph.c"
#include "../firmware/src/sk_live.c"
#include "../firmware/src/sk_hui.c"
#include "../firmware/src/sk_surf.c"
#include "../firmware/src/ui_draw.c"
#include "../firmware/src/ui_menu.c"
#include "../firmware/src/ui_diag.c"
#include "../firmware/src/ui_input.c"
#include "../firmware/src/game.c"
#include "../firmware/src/ui_layer.c"
#include "../firmware/src/ui_hints.c"
#include "../firmware/src/upreset.c"
#include "../firmware/src/project.c"

static int fails;
static void check(const char *what, int ok)
{
    printf("faders: %-66s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok)
        fails++;
}

static int16_t v_to_adc(int v)
{
    if (v <= 0) return 0;
    if (v >= 127) return 1023;
    return (int16_t)((v * 1023 + 63) / 127);
}

static void reset_faders(uint32_t mode)
{
    uint32_t i;
    settings_fader_mode = (uint8_t)mode;
    smk_ctrl = 0;
    smk_remote = 0;
    for (i = 0; i < 4u; i++) {
        smk_fader_latched[i] = 0;
        smk_fader_raw[i] = -1;
        smk_fader_val[i] = 0;
        smk_fader_tgt[i] = 0;
    }
    smk_an[SMK_FADER1] = -1;
    smk_an[SMK_FADER2] = -1;
    smk_an[SMK_FADER3] = -1;
    smk_an[SMK_FADER4] = -1;
    perf_cut = 127;
    perf_res = 0;
}

static double rms_render(uint32_t blocks)
{
    double sum = 0.0;
    uint32_t b, i, n = 0;
    int32_t out[2 * CTL];
    for (b = 0; b < blocks; b++) {
        mix_block(out, CTL);
        for (i = 0; i < CTL; i++) {
            double s = (double)out[2u * i];
            sum += s * s;
            n++;
        }
    }
    return n ? sqrt(sum / (double)n) : 0.0;
}

int main(void)
{
    fader_hud_t hud[4];

    /* Init clean defaults on ANALOG (engine 0) */
    song.master_q12 = 4096;
    panel = PANEL_DEFAULT;
    set_engine(0);
    trk[0].eng_req = trk[0].engine = 0;
    trk[0].p[P_E4] = 80;
    trk[0].p[P_E5] = 20;
    trk[0].p[P_REV] = 40;
    trk[0].p[P_DLY] = 30;

    /* ---- 1. PICKUP mode ---- */
    reset_faders(FADER_MODE_PICKUP);
    smk_an[SMK_FADER1] = v_to_adc(20);
    smk_faders();
    smk_fader_hud(hud);
    check("PICKUP init: does not snap stored value, unlatched",
          trk[0].p[P_E4] == 80 && hud[0].latched == 0 && hud[0].val == 80 && hud[0].target == 20);

    smk_an[SMK_FADER1] = v_to_adc(50);
    smk_faders();
    smk_fader_hud(hud);
    check("PICKUP approaching target: still unlatched, value unchanged",
          trk[0].p[P_E4] == 80 && hud[0].latched == 0 && hud[0].target == 50);

    smk_an[SMK_FADER1] = v_to_adc(95);
    smk_faders();
    smk_fader_hud(hud);
    check("PICKUP crosses target: latches and tracks to 95",
          trk[0].p[P_E4] == 95 && hud[0].latched == 1 && hud[0].val == 95);

    smk_an[SMK_FADER1] = v_to_adc(40);
    smk_faders();
    check("PICKUP latched: tracks 1:1 downward", trk[0].p[P_E4] == 40);

    /* PICKUP +-2 window latch */
    reset_faders(FADER_MODE_PICKUP);
    trk[0].p[P_E4] = 64;
    smk_an[SMK_FADER1] = v_to_adc(10);
    smk_faders();
    smk_an[SMK_FADER1] = v_to_adc(63);
    smk_faders();
    check("PICKUP within +-2 of target: latches immediately",
          smk_fader_latched[0] == 1 && abs(trk[0].p[P_E4] - 63) <= 1);

    /* ---- 2. RAMP mode ---- */
    reset_faders(FADER_MODE_RAMP);
    trk[0].p[P_E4] = 100;
    smk_an[SMK_FADER1] = v_to_adc(100);
    smk_an[SMK_FADER1] = v_to_adc(20);
    smk_faders();
    check("RAMP init: unseen read records pos without jumping", trk[0].p[P_E4] == 100 && !smk_fader_latched[0]);

    {
        int prev, cur, step_ok = 1, k;
        prev = trk[0].p[P_E4];
        /* Move slightly each pass toward 0 to exercise proportional catch-up */
        for (k = 0; k < 20; k++) {
            int target_v = (k & 1) ? 0 : 4;
            smk_an[SMK_FADER1] = v_to_adc(target_v);
            smk_faders();
            cur = trk[0].p[P_E4];
            if (k == 0 && !(cur < prev && cur > 50))
                step_ok = 0;
            if (cur > prev)
                step_ok = 0;
            prev = cur;
            if (smk_fader_latched[0])
                break;
        }
        check("RAMP moves smoothly without jumping and latches within +-2",
              step_ok && smk_fader_latched[0] == 1 && trk[0].p[P_E4] <= 4);
    }

    /* ---- 3. JUMP mode ---- */
    reset_faders(FADER_MODE_JUMP);
    trk[0].p[P_E4] = 100;
    smk_an[SMK_FADER1] = v_to_adc(10);
    smk_faders();
    smk_an[SMK_FADER1] = v_to_adc(30);
    smk_faders();
    check("JUMP mode: first move snaps immediately and latches",
          trk[0].p[P_E4] == 30 && smk_fader_latched[0] == 1);

    /* ---- 4. Engine-aware routing ---- */
    /* TRIO (6): F1 -> P_E5, F2 -> P_E6 */
    trk[0].eng_req = trk[0].engine = 6;
    reset_faders(FADER_MODE_JUMP);
    smk_an[SMK_FADER1] = v_to_adc(10); smk_an[SMK_FADER2] = v_to_adc(10); smk_faders();
    smk_an[SMK_FADER1] = v_to_adc(77); smk_an[SMK_FADER2] = v_to_adc(55); smk_faders();
    check("TRIO routing: F1->P_E5, F2->P_E6, perf SVF untouched",
          trk[0].p[P_E5] == 77 && trk[0].p[P_E6] == 55 && perf_cut == 127 && perf_res == 0);

    /* SAMPLE (4): F1 -> P_E4, F2 -> perf_res */
    trk[0].eng_req = trk[0].engine = 4;
    reset_faders(FADER_MODE_JUMP);
    smk_an[SMK_FADER1] = v_to_adc(10); smk_an[SMK_FADER2] = v_to_adc(10); smk_faders();
    smk_an[SMK_FADER1] = v_to_adc(88); smk_an[SMK_FADER2] = v_to_adc(42); smk_faders();
    check("SAMPLE routing: F1->P_E4, F2->perf_res",
          trk[0].p[P_E4] == 88 && perf_res == 42 && perf_cut == 127);

    /* NOISE (11): F1 -> P_E2, F2 -> P_E3 */
    trk[0].eng_req = trk[0].engine = 11;
    reset_faders(FADER_MODE_JUMP);
    smk_an[SMK_FADER1] = v_to_adc(10); smk_an[SMK_FADER2] = v_to_adc(10); smk_faders();
    smk_an[SMK_FADER1] = v_to_adc(61); smk_an[SMK_FADER2] = v_to_adc(33); smk_faders();
    check("NOISE routing: F1->P_E2, F2->P_E3",
          trk[0].p[P_E2] == 61 && trk[0].p[P_E3] == 33 && perf_cut == 127 && perf_res == 0);

    /* WTABLE (13): F1 -> perf_cut (no native cut param), F2 -> P_E6 (RES) */
    trk[0].eng_req = trk[0].engine = 13;
    reset_faders(FADER_MODE_JUMP);
    smk_an[SMK_FADER1] = v_to_adc(10); smk_an[SMK_FADER2] = v_to_adc(10); smk_faders();
    smk_an[SMK_FADER1] = v_to_adc(44); smk_an[SMK_FADER2] = v_to_adc(72); smk_faders();
    check("WTABLE routing: F1->perf_cut, F2->P_E6 (RES)",
          perf_cut == 44 && trk[0].p[P_E6] == 72 && perf_res == 0);

    /* FM6 (12): F1 -> perf_cut, F2 -> perf_res */
    trk[0].eng_req = trk[0].engine = 12;
    reset_faders(FADER_MODE_JUMP);
    smk_an[SMK_FADER1] = v_to_adc(10); smk_an[SMK_FADER2] = v_to_adc(10); smk_faders();
    smk_an[SMK_FADER1] = v_to_adc(52); smk_an[SMK_FADER2] = v_to_adc(38); smk_faders();
    check("FM6 routing: F1->perf_cut, F2->perf_res",
          perf_cut == 52 && perf_res == 38);

    /* ---- 5. F3 FX SPACE ---- */
    reset_faders(FADER_MODE_JUMP);
    smk_an[SMK_FADER3] = v_to_adc(0); smk_faders();
    smk_an[SMK_FADER3] = v_to_adc(100); smk_faders();
    check("F3 FX SPACE: v=100 sets P_REV=100 and P_DLY=75",
          trk[0].p[P_REV] == 100 && trk[0].p[P_DLY] == 75);
    smk_an[SMK_FADER3] = v_to_adc(127); smk_faders();
    check("F3 FX SPACE: v=127 sets P_REV=127 and P_DLY=95",
          trk[0].p[P_REV] == 127 && trk[0].p[P_DLY] == 95);
    smk_an[SMK_FADER3] = v_to_adc(0); smk_faders();
    check("F3 FX SPACE: v=0 sets P_REV=0 and P_DLY=0",
          trk[0].p[P_REV] == 0 && trk[0].p[P_DLY] == 0);

    /* ---- 6. F4 MASTER global & patch-change reset ---- */
    reset_faders(FADER_MODE_JUMP);
    smk_an[SMK_FADER1] = v_to_adc(10);
    smk_an[SMK_FADER2] = v_to_adc(10);
    smk_an[SMK_FADER3] = v_to_adc(10);
    smk_an[SMK_FADER4] = v_to_adc(10);
    smk_faders();
    smk_an[SMK_FADER1] = v_to_adc(30);
    smk_an[SMK_FADER2] = v_to_adc(60);
    smk_an[SMK_FADER3] = v_to_adc(80);
    smk_an[SMK_FADER4] = v_to_adc(64);
    smk_faders();
    {
        uint32_t m_q12 = song.master_q12;
        uint8_t m_byte = MASTER_BYTE;
        int16_t m_raw = smk_fader_raw[3];
        uint8_t m_lat = smk_fader_latched[3];
        check("F4 MASTER latched and updated global master_q12",
              m_lat == 1 && m_q12 > 500u && m_q12 < 2000u);
        patch_kill_now(&trk[0]);
        check("patch_kill_now resets F1..F3 + perf SVF, NEVER F4 MASTER",
              !smk_fader_latched[0] && !smk_fader_latched[1] && !smk_fader_latched[2] &&
              smk_fader_raw[0] == -1 && smk_fader_raw[1] == -1 && smk_fader_raw[2] == -1 &&
              perf_cut == 127 && perf_res == 0 &&
              perf_svf_ic1[0] == 0 && perf_svf_ic2[0] == 0 &&
              smk_fader_latched[3] == 1 && smk_fader_raw[3] == m_raw &&
              song.master_q12 == m_q12 && MASTER_BYTE == m_byte);
    }

    /* ---- 7. Shared SVF bypass (0-diff) and LP attenuation ---- */
    {
        int32_t a[CTL], b[CTL], i, diff = 0;
        for (i = 0; i < CTL; i++)
            a[i] = b[i] = ((i & 1) ? 18000 : -18000);
        perf_cut = 127;
        perf_res = 0;
        track_perf_svf(&trk[0], b, CTL);
        for (i = 0; i < CTL; i++)
            if (a[i] != b[i]) diff++;
        check("SVF bypass at 127/0: exact 0-diff sample for sample", diff == 0);

        /* Overflow guard at full-scale square wave + max resonance */
        perf_cut = 20;
        perf_res = 127;
        perf_svf_ic1[0] = perf_svf_ic2[0] = 0;
        for (i = 0; i < CTL; i++)
            b[i] = ((i & 1) ? 32767 : -32767);
        track_perf_svf(&trk[0], b, CTL);
        check("SVF stability: finite bounded output at max Q and full scale",
              abs(perf_svf_ic1[0]) <= 65536 && abs(perf_svf_ic2[0]) <= 65536);

        /* Real audio render attenuation check */
        double rms_open, rms_lp;
        voices_reset();
        set_engine(0);
        song.master_q12 = 4096;
        trk[0].p[P_LEVEL] = 100;
        trk[0].p[P_E4] = 120;
        trk[0].p[P_E5] = 0;
        trk[0].p[P_DIST] = 0;
        trk[0].p[P_CHOR] = trk[0].p[P_DLY] = trk[0].p[P_REV] = 0;
        patch_kill_now(&trk[0]);
        perf_cut = 127; perf_res = 0;
        trk_note_on(&trk[0], 60, 120);
        rms_open = rms_render(24);

        patch_kill_now(&trk[0]);
        perf_cut = 16; perf_res = 0;
        trk_note_on(&trk[0], 60, 120);
        rms_lp = rms_render(24);
        printf("   SVF RMS: open=%.1f cut16=%.1f\n", rms_open, rms_lp);
        check("SVF low-pass at cut=16 significantly attenuates bright note",
              rms_open > 100.0 && rms_lp < rms_open * 0.55);
        patch_kill_now(&trk[0]);
    }

    /* ---- 8. FADER BANK short press & B_REC tap ---- */
    {
        settings_fader_mode = FADER_MODE_PICKUP;
        smk_ctrl = 0;
        smk_remote = 0;
        /* Press FADER BANK (short tap) */
        fm1_ms = 1000;
        sk_host_extra = 1u << SMK_X_FADER;
        smk_side_buttons();
        fm1_ms = 1100;
        sk_host_extra = 0;
        smk_side_buttons();
        check("FADER BANK tap 1: PICKUP -> RAMP (persisted byte 22)",
              settings_fader_mode == FADER_MODE_RAMP && favorites.factory[15][22] == FADER_MODE_RAMP);
        fm1_ms = 1200;
        sk_host_extra = 1u << SMK_X_FADER;
        smk_side_buttons();
        fm1_ms = 1300;
        sk_host_extra = 0;
        smk_side_buttons();
        check("FADER BANK tap 2: RAMP -> JUMP",
              settings_fader_mode == FADER_MODE_JUMP && favorites.factory[15][22] == FADER_MODE_JUMP);
        fm1_ms = 1400;
        sk_host_extra = 1u << SMK_X_FADER;
        smk_side_buttons();
        fm1_ms = 1500;
        sk_host_extra = 0;
        smk_side_buttons();
        check("FADER BANK tap 3: JUMP -> PICKUP wrap",
              settings_fader_mode == FADER_MODE_PICKUP && favorites.factory[15][22] == FADER_MODE_PICKUP);

        /* B_REC tap cycles smk_pad_mode */
        smk_pad_mode = PADM_SNAP;
        rec_tap();
        check("rec_tap 1: SNAP -> PFX", smk_pad_mode == PADM_PFX);
        rec_tap();
        check("rec_tap 2: PFX -> ENG", smk_pad_mode == PADM_ENG);
        rec_tap();
        check("rec_tap 3: ENG -> SNAP wrap", smk_pad_mode == PADM_SNAP);
    }

    printf("%s\n", fails ? "FADER TAKEOVER TEST FAILED" : "fader takeover test passed");
    return fails ? 1 : 0;
}
