/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion */
/* Host test of the Mackie MCU surface, firmware/src/sk_hui.c with sk_surf.c: the reset, cable-2 DAW
 * input (faders, rec / solo / mute / sel, transport, the bank window, the 7-segment timecode), the
 * outbound panel map (pads, transport, bank keys, v-pots, jog, the four analog faders, the FADER key
 * flipping the 4-strip window), the SysEx (device query, host connection reply, version request,
 * LCD text) and what is ignored. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define __attribute__(x)
#undef memset
#undef memcpy
#undef memcmp
#define memset skm_memset
#define memcpy skm_memcpy
#define memcmp skm_memcmp
#include "../firmware/src/libc.c"
#undef memset
#undef memcpy
#undef memcmp
#include "../firmware/src/core.h"
#define SKM_VERSION "v7.6"                               /* the version reply follows this */

static struct { volatile uint32_t notes, buttons; } fm1_in;

/* ---- the HAL / UI stubs sk_live.c, sk_hui.c and sk_surf.c ask for ------- */
static int32_t host_enc[8];
static int32_t fm1_enc_take(uint32_t e);
static int32_t fm1_enc_take(uint32_t e) { int32_t s = host_enc[e % 8u]; host_enc[e % 8u] = 0; return s; }
#define NPALETTES 24u
#define UI_ICE_INDEX 1u
#define UI_GREY_INDEX 0u
static uint8_t fx_lowcut;
static uint32_t palette_from_stored(uint32_t v) { return v; }
static void palette_set(uint32_t i) { (void)i; }
static void settings_save(void) {}
static uint8_t *palette_ice_mark(void) { static uint8_t m; return &m; }
#include "../firmware/src/panel.c"

static void midi_out_event(uint32_t pkt);
static const char *host_msg;
static void ui_message(const char *s) { host_msg = s; }
uint8_t smk_remote;                                       /* ui.c: 0 synth, 1 Live, 2 MCU */
#include "../firmware/src/sk_live.c"
#include "../firmware/src/sk_hui.c"

/* usb.c: the surface ring (filled by the test, drained by sk_surf_dispatch) and the
 * outbound queue midi_out_event writes */
static uint32_t usb_surf_q[64], usb_surf_w, usb_surf_r;
static uint32_t host_out[256], host_out_n;
static int usb_surf_pop(uint32_t *pkt)
{
    if (usb_surf_r == usb_surf_w)
        return 0;
    *pkt = usb_surf_q[usb_surf_r++ % 64u];
    return 1;
}
static void midi_out_event(uint32_t pkt) { host_out[host_out_n++ % 256u] = pkt; }
#include "../firmware/src/sk_surf.c"

static int check(const char *what, int ok)
{
    printf("%-70s %s\n", what, ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

static void put(uint32_t pkt) { usb_surf_q[usb_surf_w++ % 64u] = pkt; }
static void clear(void) { usb_surf_r = usb_surf_w; host_out_n = 0; }
static void frame(uint32_t pressed) { fm1_in.buttons = pressed; sk_hui_poll(pressed); }

/* one cable-2 USB-MIDI packet, as midi_in_event receives it */
static uint32_t pkt2(uint32_t cin, uint32_t st, uint32_t d1, uint32_t d2)
{
    return (2u << 4) | cin | (st << 8) | ((d1 & 127u) << 16) | ((d2 & 127u) << 24);
}

/* the outbound packet as the wire spells it: cable 2, CIN, then the three bytes */
static uint32_t um(uint32_t cin, uint32_t b0, uint32_t b1, uint32_t b2)
{
    return (2u << 4) | cin | (b0 << 8) | (b1 << 16) | (b2 << 24);
}

/* a SysEx on cable 2, 3 bytes per CIN 4 packet, the tail CIN 5/6/7 */
static void sysex2(const uint8_t *d, uint32_t n)
{
    uint32_t i = 0;
    while (i < n) {
        uint32_t left = n - i, b0 = 0, b1 = 0, b2 = 0, cin = 4;
        if (left >= 3u) {
            b0 = d[i]; b1 = d[i + 1u]; b2 = d[i + 2u];
            i += 3u;
        } else if (left == 2u) {
            b0 = d[i]; b1 = d[i + 1u]; cin = 6;
            i += 2u;
        } else {
            b0 = d[i]; cin = 5;
            i++;
        }
        put((2u << 4) | cin | (b0 << 8) | (b1 << 16) | (b2 << 24));
    }
}

int main(void)
{
    uint32_t bad = 0;
    const sk_hui_t *h = sk_hui_state();

    sk_hui_enter();
    bad += (uint32_t)check("reset: faders 100, names ----, timecode --:--:--:--, dirty",
        h->fader[0] == 100u && !strcmp(h->name[0], "----") && !strcmp(h->tc, "--:--:--:--") && h->dirty);
    bad += (uint32_t)check("enter: the connection query goes out (0x01, serial, then the challenge)",
        host_out_n >= 1u && host_out[0] == um(4u, 0xF0u, 0x00u, 0x00u) &&
        host_out_n >= 2u && host_out[1] == um(4u, 0x66u, 0x14u, 0x01u));
    sk_hui_ack_dirty();
    bad += (uint32_t)check("ack: the dirty flag clears", !h->dirty);
    panel_init();

    /* the analog inputs settle first: nothing read, so no pitch bend is sent */
    smk_an[0] = smk_an[1] = smk_an[2] = smk_an[3] = smk_an[4] = -1;
    clear();
    frame(0);
    bad += (uint32_t)check("poll: nothing moved, nothing sent", host_out_n == 0u);

    /* ---- DAW input on cable 2 -------------------------------------------- */
    clear();
    put(pkt2(14u, 0xE0u, 0u, 64u));           /* strip 0: 14-bit 0x2000 -> 64 */
    put(pkt2(14u, 0xE5u, 0x7Fu, 0x7Fu));      /* strip 5: 0x3FFF -> 127 */
    put(pkt2(9u, 0x90u, 0x00u, 1u));          /* rec 0 */
    put(pkt2(9u, 0x90u, 0x08u, 1u));          /* solo 0 */
    put(pkt2(9u, 0x90u, 0x10u, 1u));          /* mute 0 */
    put(pkt2(9u, 0x90u, 0x18u, 1u));          /* sel 0 */
    put(pkt2(9u, 0x90u, 0x5Eu, 1u));          /* play */
    put(pkt2(9u, 0x90u, 0x5Fu, 1u));          /* record */
    frame(0);
    bad += (uint32_t)check("DAW in: the pitch bends set faders 0 / 5 (64, 127)",
        h->fader[0] == 64u && h->fader[5] == 127u);
    sk_hui_ack_dirty();
    put(pkt2(14u, 0xE8u, 0x7Fu, 0x10u));      /* master fader (ch 8): must not touch strip 0 */
    put(pkt2(14u, 0xEFu, 0x00u, 0x20u));      /* ch 15: ignored */
    frame(0);
    bad += (uint32_t)check("DAW in: master fader 0xE8 (and ch >= 8) does not overwrite strip 0",
        h->fader[0] == 64u && h->fader[7] == 100u && !h->dirty);
    bad += (uint32_t)check("DAW in: rec / solo / mute / sel 0, play and record armed",
        h->rec[0] && h->solo[0] && h->mute[0] && h->sel[0] && h->playing && h->recording);
    put(pkt2(8u, 0x80u, 0x5Eu, 0u));          /* play released */
    put(pkt2(13u, 0xD0u, (3u << 4) | 0x09u, 0u));  /* strip 3 meter level 9/12 -> 95 */
    put(pkt2(13u, 0xD0u, (7u << 4) | 0x0Cu, 0u));  /* strip 7 meter level 12/12 -> 127 */
    put(pkt2(13u, 0xD0u, (2u << 4) | 0x0Eu, 0u));  /* strip 2 clip on */
    put(pkt2(13u, 0xD0u, (3u << 4) | 0x0Du, 0u));  /* reserved 0xD: ignored */
    put(pkt2(13u, 0xD3u, (1u << 4) | 0x0Cu, 0u));  /* non-zero channel: ignored */
    frame(0);
    bad += (uint32_t)check("DAW in: note-off releases play, ch-0 meter decodes (strip<<4)|level",
        !h->playing && h->meter[3] == 95u && h->meter[7] == 127u && h->clip[2] == 1u && h->meter[1] == 0u);
    put(pkt2(13u, 0xD0u, (2u << 4) | 0x0Fu, 0u));  /* strip 2 clip off */
    put(pkt2(13u, 0xD0u, (3u << 4) | 0x00u, 0u));  /* strip 3 meter level 0 -> 0 */
    frame(0);
    bad += (uint32_t)check("DAW in: meter 0xF clears clip and level 0 clears strip 3",
        h->clip[2] == 0u && h->meter[3] == 0u);

    /* the 7-segment timecode & assignment: MCU 6-bit charset (0x30..0x39 '0'..'9',
     * 0x01..0x1A 'A'..'Z', 0x20 space, 0x2D '-'), bit 6 = dot */
    clear();
    put(pkt2(11u, 0xB0u, 0x40u, 0x31u));         /* FF ones: '1' */
    put(pkt2(11u, 0xB0u, 0x41u, 0x32u | 0x40u)); /* FF tens: '2' + dot */
    put(pkt2(11u, 0xB0u, 0x42u, 0x33u));         /* SS ones: '3' */
    put(pkt2(11u, 0xB0u, 0x47u, 0x39u));         /* HH tens: '9' */
    put(pkt2(11u, 0xB0u, 0x48u, 0x01u));         /* ext right: 'A' */
    put(pkt2(11u, 0xB0u, 0x49u, 0x1Au | 0x40u)); /* ext left: 'Z' + dot */
    put(pkt2(11u, 0xB0u, 0x4Au, 0x0Eu));         /* assign right: 'N' */
    put(pkt2(11u, 0xB0u, 0x4Bu, 0x10u | 0x40u)); /* assign left: 'P' + dot */
    put(pkt2(11u, 0xB1u, 0x40u, 0x38u));         /* non-zero ch: ignored */
    frame(0);
    bad += (uint32_t)check("DAW in: 7-seg timecode decodes MCU 6-bit charset as HH:MM:SS:FF",
        !strcmp(h->tc, "90:00:03:21") && (h->tc_dot & (1u << 1)) && !(h->tc_dot & 1u));
    bad += (uint32_t)check("DAW in: 7-seg ext (0x48..0x49) and assign (0x4A..0x4B) + dots",
        !strcmp(h->tc_ext, "ZA") && (h->tc_dot & (1u << 9)) &&
        !strcmp(h->assign, "PN") && h->assign_dot == 0x02u);
    put(pkt2(11u, 0xB0u, 0x4Au, 0x20u));         /* assign right: space, dot off */
    put(pkt2(11u, 0xB0u, 0x4Bu, 0x2Du));         /* assign left: '-', dot off */
    frame(0);
    bad += (uint32_t)check("DAW in: 7-seg space, dash, and dot clearing",
        !strcmp(h->assign, "- ") && h->assign_dot == 0u);

    /* V-pot LED ring feedback: CC 0x30..0x37 (bit 6 center, bits 5..4 mode, bits 3..0 pos) */
    clear();
    sk_hui_ack_dirty();
    put(pkt2(11u, 0xB0u, 0x30u, 0x56u));         /* strip 0: center + boost/cut (1) + pos 6 */
    put(pkt2(11u, 0xB0u, 0x37u, 0x2Bu));         /* strip 7: wrap (2) + pos 11 */
    put(pkt2(11u, 0xB1u, 0x31u, 0x15u));         /* non-zero ch: ignored */
    frame(0);
    bad += (uint32_t)check("DAW in: v-pot ring CC 0x30..0x37 stores center, mode, and position",
        h->vpot_ring[0] == 0x56u && h->vpot_ring[7] == 0x2Bu && h->vpot_ring[1] == 0u && h->dirty);

    /* the bank window: steps of 8, clamped at both ends */
    put(pkt2(9u, 0x90u, 0x2Eu, 1u));          /* bank L at 0: stays */
    frame(0);
    put(pkt2(9u, 0x90u, 0x2Fu, 1u));          /* bank R */
    put(pkt2(9u, 0x90u, 0x2Fu, 1u));          /* bank R */
    frame(0);
    bad += (uint32_t)check("DAW in: bank L at 0 stays, two R: 16", h->bank == 16u);
    put(pkt2(9u, 0x90u, 0x2Eu, 1u));
    frame(0);
    bad += (uint32_t)check("DAW in: bank L: 8", h->bank == 8u);

    /* ---- the panel, outbound --------------------------------------------- */
    clear();
    skl_pad_down[0] = 1;
    frame(0);
    skl_pad_down[0] = 0;
    frame(0);
    bad += (uint32_t)check("pads: pad 0 -> sel note 0x18 on at 127, off on release",
        host_out_n == 2u && host_out[0] == um(9u, 0x90u, 0x18u, 127u) &&
        host_out[1] == um(8u, 0x80u, 0x18u, 0u));
    clear();
    skl_pad_down[4] = 1;                      /* mute 0 */
    skl_pad_down[15] = 1;                     /* rec 3 */
    frame(0);
    skl_pad_down[4] = skl_pad_down[15] = 0;
    frame(0);
    bad += (uint32_t)check("pads: pad 4 -> mute 0x10, pad 15 -> rec 3 of the window",
        host_out_n == 4u && host_out[0] == um(9u, 0x90u, 0x10u, 127u) &&
        host_out[1] == um(9u, 0x90u, 0x03u, 127u));

    clear();
    frame(1u << panel.btn[B_PLAY]);
    frame(0);
    bad += (uint32_t)check("transport: PLAY -> note 0x5E on, then off",
        host_out_n == 2u && host_out[0] == um(9u, 0x90u, 0x5Eu, 127u) &&
        host_out[1] == um(8u, 0x80u, 0x5Eu, 0u));

    clear();
    sk_host_extra = 1u << MCU_X_LEFT;         /* the < extra key: bank L */
    frame(0);
    sk_host_extra = 0;
    frame(0);
    bad += (uint32_t)check("bank L key -> note 0x2E on, then off",
        host_out_n == 2u && host_out[0] == um(9u, 0x90u, 0x2Eu, 127u) &&
        host_out[1] == um(8u, 0x80u, 0x2Eu, 0u));

    host_enc[0] = 10;                        /* v-pot 0: CC 0x10 = 10 */
    host_enc[7] = -5;                        /* v-pot 7: CC 0x17 = 0x40 + 5 */
    clear();
    frame(0);
    bad += (uint32_t)check("v-pots: CC 16 = steps, CC 23 = 64 + steps when turned down",
        host_out_n == 2u && host_out[0] == um(11u, 0xB0u, 0x10u, 10u) &&
        host_out[1] == um(11u, 0xB0u, 0x17u, 0x45u));

    fm1_ms = 1000u;
    smk_an[3] = 400;                          /* FADER1 mux 3 -> strip 0: 14-bit (400<<4)|(400>>6) = 6406 (lsb 6, msb 50) */
    clear();
    frame(0);
    bad += (uint32_t)check("fader: touch-on 0x68 + full 14-bit pitch bend on strip 0",
        host_out_n == 2u && host_out[0] == um(9u, 0x90u, 0x68u, 127u) &&
        host_out[1] == um(14u, 0xE0u, 6u, 50u));
    fm1_ms += 100u;
    smk_an[3] = 404;                          /* +4 raw counts (same MSB 50, LSB 70): no dup touch-on */
    clear();
    frame(0);
    bad += (uint32_t)check("fader: keeps 10-bit resolution inside old >>3 step (LSB 70, MSB 50)",
        host_out_n == 1u && host_out[0] == um(14u, 0xE0u, 70u, 50u));
    fm1_ms += 200u;                           /* only 200 ms idle: still touched */
    clear();
    frame(0);
    bad += (uint32_t)check("fader: still touched after 200 ms idle", host_out_n == 0u);
    fm1_ms += 100u;                           /* 300 ms idle: touch-off */
    clear();
    frame(0);
    bad += (uint32_t)check("fader: touch-off 0x68 after 300 ms idle",
        host_out_n == 1u && host_out[0] == um(8u, 0x80u, 0x68u, 0u));
    smk_an[3] = 405;                          /* 1-count jitter while idle: ignored */
    clear();
    frame(0);
    bad += (uint32_t)check("fader: ignores 1-count jitter while idle (no spurious touch)",
        host_out_n == 0u);
    smk_an[0] = 1023;                         /* FADER2 mux 0 -> strip 1 full scale: 0x3FFF */
    clear();
    frame(0);
    frame(0);                                 /* unchanged: not sent again */
    bad += (uint32_t)check("fader: full-scale 1023 -> touch 0x69 + 14-bit 0x3FFF, no repeat",
        host_out_n == 2u && host_out[0] == um(9u, 0x90u, 0x69u, 127u) &&
        host_out[1] == um(14u, 0xE1u, 127u, 127u));

    smk_an[4] = 100;                          /* the jog wheel settles */
    frame(0);
    smk_an[4] = 120;                          /* +20 -> 2 steps */
    clear();
    frame(0);
    bad += (uint32_t)check("jog: CC 0x3C = 2 after 20 raw counts", host_out_n == 1u &&
        host_out[0] == um(11u, 0xB0u, 0x3Cu, 2u));

    /* the FADER key flips the 4-strip window (and releases touch on strip 1) */
    smk_an[0] = smk_an[3] = -1;
    clear();
    sk_host_extra = 1u << MCU_X_FADER;
    frame(0);
    sk_host_extra = 0;
    frame(0);
    bad += (uint32_t)check("FADER key: window flips to 5-8 and releases active touch 0x69",
        h->nibble == 1u && host_msg && !strcmp(host_msg, "STRIPS 5-8") &&
        host_out_n == 1u && host_out[0] == um(8u, 0x80u, 0x69u, 0u));
    clear();
    skl_pad_down[0] = 1;
    frame(0);
    skl_pad_down[0] = 0;
    frame(0);
    bad += (uint32_t)check("pads in the upper window: pad 0 -> sel note 0x1C",
        host_out_n == 2u && host_out[0] == um(9u, 0x90u, 0x1Cu, 127u));
    smk_an[3] = 800;                          /* mux 3 now drives strip 4: (800<<4)|(800>>6) = 12812 (lsb 12, msb 100) */
    clear();
    frame(0);
    bad += (uint32_t)check("faders follow the window: mux 3 -> touch 0x6C + strip 4 14-bit",
        host_out_n == 2u && host_out[0] == um(9u, 0x90u, 0x6Cu, 127u) &&
        host_out[1] == um(14u, 0xE4u, 12u, 100u));

    /* ---- SysEx: the handshake and the LCD --------------------------------- */
    {
        static const uint8_t dq[] = {0xF0, 0x00, 0x00, 0x66, 0x14, 0x00, 0xF7};
        clear();
        sysex2(dq, sizeof dq);
        frame(0);
        /* the reply: F0 00 00 66 14 01 <7 serial> <4 challenge> F7 = 16 bytes */
        bad += (uint32_t)check("device query: answered with our connection query (serial + challenge)",
            host_out_n == 6u && host_out[0] == um(4u, 0xF0u, 0x00u, 0x00u) &&
            host_out[1] == um(4u, 0x66u, 0x14u, 0x01u) &&
            host_out[2] == um(4u, 'S', 'K', 'M') && host_out[3] == um(4u, '3', '7', '0') &&
            host_out[4] == um(4u, '1', 0x10u, 0x20u) && host_out[5] == um(7u, 0x30u, 0x40u, 0xF7u));
    }
    {
        /* host connection reply (0x02): the host answered our challenge, so we confirm (0x03) with
         * our serial - the spec's handshake, not an echo of the reply */
        static const uint8_t cr[] = {0xF0, 0x00, 0x00, 0x66, 0x14, 0x02, 'A', 'B', 'C', 'D', 'E', 'F', 'G',
                                    0x10, 0x20, 0x30, 0x40, 0xF7};
        clear();
        sysex2(cr, sizeof cr);
        frame(0);
        bad += (uint32_t)check("host reply: answered with the connection confirmation (0x03 + serial)",
            host_out_n == 5u && host_out[0] == um(4u, 0xF0u, 0x00u, 0x00u) &&
            host_out[1] == um(4u, 0x66u, 0x14u, 0x03u) && host_out[2] == um(4u, 'S', 'K', 'M') &&
            host_out[3] == um(4u, '3', '7', '0') && host_out[4] == um(6u, '1', 0xF7u, 0u));
    }
    {
        static const uint8_t ver[] = {0xF0, 0x00, 0x00, 0x66, 0x14, 0x13, 0x00, 0xF7};
        clear();
        sysex2(ver, sizeof ver);
        frame(0);
        bad += (uint32_t)check("version request: answered F0 00 00 66 14 14 V 7 . 6 F7",
            host_out_n == 4u && host_out[1] == um(4u, 0x66u, 0x14u, 0x14u) &&
            host_out[2] == um(4u, 'V', '7', '.') && host_out[3] == um(6u, '6', 0xF7u, 0u));
    }
    {
        static const uint8_t nm[] = {0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, 0x00, 'K', 'i', 'c', 'k', 0xF7};
        sysex2(nm, sizeof nm);
        frame(0);
        bad += (uint32_t)check("LCD: offset 0 -> strip 0 \"Kick\"", !strcmp(h->name[0], "Kick"));
    }
    {
        static const uint8_t off[] = {0xF0, 0x00, 0x00, 0x66, 0x14, 0x0B, 0x00, 0xF7};
        static const uint8_t on[] = {0xF0, 0x00, 0x00, 0x66, 0x14, 0x0B, 0x0F, 0xF7};
        sysex2(off, sizeof off);
        frame(0);
        bad += (uint32_t)check("backlight: 0 turns the LCD off", h->lcd_off != 0u);
        sysex2(on, sizeof on);
        frame(0);
        bad += (uint32_t)check("backlight: a nonzero timeout turns it back on", h->lcd_off == 0u);
    }
    {
        static const uint8_t leds_off[] = {0xF0, 0x00, 0x00, 0x66, 0x14, 0x62, 0xF7};
        put(pkt2(13u, 0xD0u, (4u << 4) | 0x0Eu, 0u));  /* strip 4 clip on */
        put(pkt2(11u, 0xB0u, 0x32u, 0x25u));           /* strip 2 v-pot ring lit */
        frame(0);
        sysex2(leds_off, sizeof leds_off);
        frame(0);
        bad += (uint32_t)check("all LEDs off: mute / solo / rec / sel / clip / ring lamps clear",
            !h->mute[0] && !h->solo[0] && !h->rec[0] && !h->sel[0] && !h->clip[4] &&
            !h->vpot_ring[2] && !h->playing && !h->recording);
    }
    {
        static const uint8_t other[] = {0xF0, 0x00, 0x00, 0x67, 0x14, 0x12, 4, 'X', 'X', 'X', 'X', 0xF7};
        static const uint8_t cut[] = {0xF0, 0x00, 0x00, 0x66, 0x14, 0xF7};
        sysex2(other, sizeof other);
        sysex2(cut, sizeof cut);
        frame(0);
        bad += (uint32_t)check("SysEx: another manufacturer id or a short body is ignored",
            !strcmp(h->name[0], "Kick"));
    }
    {
        /* Reset clears skh_tc_digit so a partial update after re-entering does not resurrect old digits. */
        put(pkt2(0x0B, 0xB0, 0x40, 0x39));
        put(pkt2(0x0B, 0xB0, 0x47, 0x35));
        put(pkt2(0x0B, 0xB0, 0x48, 0x01 | 0x40));
        put(pkt2(0x0B, 0xB0, 0x4A, 0x02 | 0x40));
        frame(0);
        sk_hui_reset();
        put(pkt2(0x0B, 0xB0, 0x40, 0x32));
        frame(0);
        bad += (uint32_t)check("reset clears stale 7-seg timecode, ext, assign and dots",
            !strcmp(h->tc, "00:00:00:02") && !strcmp(h->tc_ext, "  ") &&
            !strcmp(h->assign, "--") && h->tc_dot == 0u && h->assign_dot == 0u);
    }

    /* ---- entering while the hold key is still down: the strip window stays ---- */
    {
        sk_host_extra = 1u << MCU_X_FADER;      /* the FADER key that switched the panel to MCU */
        sk_hui_enter();
        clear();
        frame(0);
        bad += (uint32_t)check("enter while FADER is held: the strip window does not flip",
            h->nibble == 0u);
        sk_host_extra = 0;
        frame(0);
        clear();
    }

    /* ---- leaving the surface releases held notes --------------------------- */
    {
        smk_an[3] = -1;
        sk_hui_leave();
        clear();
        skl_pad_down[0] = 1;                    /* sel 0 (strips 1-4 window) */
        frame(0);
        clear();
        sk_hui_leave();
        bad += (uint32_t)check("leave: a held sel pad sends its note-off (nibble 0: note 0x18)",
            host_out_n == 1u && host_out[0] == um(8u, 0x80u, 0x18u, 0u));
        skl_pad_down[0] = 0;
        clear();
        sk_hui_leave();
        bad += (uint32_t)check("leave: a second leave sends nothing", host_out_n == 0u);
        frame(1u << panel.btn[B_PLAY]);
        clear();
        sk_hui_leave();
        bad += (uint32_t)check("leave: a held PLAY sends its note-off",
            host_out_n == 1u && host_out[0] == um(8u, 0x80u, MCU_N_PLAY, 0u));
        frame(0);
        smk_an[0] = smk_an[1] = smk_an[2] = smk_an[4] = -1;
        smk_an[3] = 512;                      /* touch strip 0, then leave before 300 ms */
        sk_hui_enter();
        clear();
        frame(0);
        clear();
        sk_hui_leave();
        bad += (uint32_t)check("leave: an active fader touch sends its note-off (0x68)",
            host_out_n == 1u && host_out[0] == um(8u, 0x80u, 0x68u, 0u));
    }

    printf("%s\n", bad ? "MCU SURFACE TEST FAILED" : "mcu surface test passed");
    return (int)bad;
}
