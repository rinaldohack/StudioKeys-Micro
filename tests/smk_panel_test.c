/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion */
/* Host test of the panel routing, firmware/src/smk_panel.c: the panel's keybed/pad events
 * (smk_q, source 3) and the controller CC queue, in the four panel states:
 *   SYNTH  keys play the engine and leave on cable 0; pads stay inside (they are UI actions).
 *   LIVE   keys play the engine, or leave on cable 0 when keys->Live is on; pads are sk_live_poll's.
 *   MCU    keys play the engine (no cable out); pads are sk_hui_poll's.
 *   CTRL   smk_ctrl (the dumb controller): keys leave on the cable but do not play the engine.
 * The surface packets themselves are sk_live_test / sk_hui_test / sk_surf_test. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../firmware/hal/smk_board.h"

#define SMK_Q 128u
static uint8_t smk_remote, sk_live_keys_daw, smk_ctrl;
static volatile uint8_t smk_q_st[SMK_Q], smk_q_d1[SMK_Q], smk_q_d2[SMK_Q];
static volatile uint32_t smk_qw, smk_qr;
static volatile uint8_t midi_in_overflow;
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")

static uint32_t enq_pkt[64], enq_n;
static uint32_t out_pkt[64], out_n;

static int midi_enqueue(uint32_t pkt, uint32_t source)
{
    (void) source;
    if (enq_n < 64u)
        enq_pkt[enq_n++] = pkt;
    return 1;
}
static void midi_out_event(uint32_t pkt)
{
    if (out_n < 64u)
        out_pkt[out_n++] = pkt;
}
static void fm1_uart1_tx_pump(void) {}

#include "../firmware/src/smk_panel.c"

static int fails;
static void check(const char *what, int ok)
{
    printf("%-72s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok)
        fails++;
}

static void post(uint32_t st, uint32_t d1, uint32_t d2)
{
    uint32_t at = smk_qw % SMK_Q;
    smk_q_st[at] = (uint8_t) st;
    smk_q_d1[at] = (uint8_t) d1;
    smk_q_d2[at] = (uint8_t) d2;
    smk_qw++;
}
static void reset(void)
{
    enq_n = out_n = 0;
    smk_qr = smk_qw;
    midi_in_overflow = 0;
}

int main(void)
{
    const uint32_t KEY_ON = 0x90u, KEY_OFF = 0x80u, NOTE = 60u;

    /* ---- SYNTH: keys play the engine and leave cable 0 ---- */
    smk_remote = smk_ctrl = sk_live_keys_daw = 0;
    reset();
    post(KEY_ON, NOTE, 100);
    post(KEY_OFF, NOTE, 0);
    smk_panel_poll();
    check("synth: key on/off enqueued for the engine and sent on cable 0",
          enq_n == 2u && out_n == 2u && enq_pkt[0] == out_pkt[0] && (enq_pkt[0] & 0xF0u) == 0x00u);

    /* pads in synth mode never enter smk_q (fm1_input.h smk_pad_one: the pad is its action) */

    /* ---- LIVE: keys play the synth until keys->Live is on ---- */
    smk_remote = 1u;
    reset();
    post(KEY_ON, NOTE, 100);
    smk_panel_poll();
    check("live, keys->synth: key on reaches the engine, nothing on cable 0",
          enq_n == 1u && out_n == 0u);
    sk_live_keys_daw = 1u;
    reset();
    post(KEY_ON, NOTE, 100);
    smk_panel_poll();
    check("live, keys->Live: key on leaves on cable 0 (not the engine)",
          enq_n == 0u && out_n == 1u && (out_pkt[0] & 0xF0u) == 0x00u);
    reset();
    post(KEY_OFF, NOTE, 0);
    smk_panel_poll();
    check("live, keys->Live: key off leaves on cable 0 and still clears the engine",
          enq_n == 1u && out_n == 1u);
    reset();
    post(0x90u | SMK_PAD_CH, SMK_PAD_NOTE0, 100);
    smk_panel_poll();
    check("live: a pad event is left to sk_live_poll", enq_n == 0u && out_n == 0u);
    sk_live_keys_daw = 0u;

    /* ---- MCU: keys keep the synth ---- */
    smk_remote = 2u;
    reset();
    post(KEY_ON, NOTE, 100);
    smk_panel_poll();
    check("mcu: a key on reaches the engine (keys keep the synth)", enq_n == 1u && out_n == 0u);
    reset();
    post(KEY_OFF, NOTE, 0);
    smk_panel_poll();
    check("mcu: key off reaches the engine", enq_n == 1u);
    reset();
    post(0x90u | SMK_PAD_CH, SMK_PAD_NOTE0, 100);
    smk_panel_poll();
    check("mcu: a pad event is left to sk_hui_poll", enq_n == 0u && out_n == 0u);

    /* ---- CTRL: the dumb controller, keys leave but do not play ---- */
    smk_remote = 0u;
    smk_ctrl = 1u;
    reset();
    post(KEY_ON, NOTE, 100);
    smk_panel_poll();
    check("ctrl: key on leaves on cable 0 but does not play the engine",
          enq_n == 0u && out_n == 1u);
    reset();
    post(KEY_OFF, NOTE, 0);
    smk_panel_poll();
    check("ctrl: key off still clears the engine", enq_n == 1u && out_n == 1u);

    /* the controller CC queue leaves on the current cable */
    smk_ctrl = 0u;
    smk_remote = 2u;
    reset();
    smk_ctrl_send(0, 21, 64);
    smk_panel_poll();
    check("smk_ctrl_send: in MCU the CC leaves on cable 2",
          out_n == 1u && ((out_pkt[0] >> 4) & 15u) == 2u && (out_pkt[0] & 15u) == 0xBu);

    printf("%s\n", fails ? "SMK PANEL TEST FAILED" : "smk panel test passed");
    return fails ? 1 : 0;
}
