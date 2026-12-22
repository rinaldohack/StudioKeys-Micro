/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion */
/* Host test of the surface dispatcher, firmware/src/sk_surf.c with sk_live.c and sk_hui.c:
 *   DISPATCH  the inbox routes cable-1 packets to the Live surface and cable-2 packets to MCU,
 *             one state each (a cable-1 SysEx lands in sk_live, never in sk_hui, and back),
 *             and cables 0 / 3 are dropped.
 *   LINK      sk_surf_link_sysex (F0 7D 53 4B 53 cmd … F7): a Live note and CC go out on cable 1
 *             (the Live card LEDs / faders follow only while in Live), an MCU fader bend and note
 *             on cable 2 (the strip follows only while in MCU), and the malformed frames refused. */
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
#define SKM_VERSION "v7.6"   /* sk_hui.c's MCU version reply follows this (as sk_hui_test) */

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
static void frame(void) { sk_live_poll(0); }               /* drains the inbox via sk_surf_dispatch */

/* an inbound USB-MIDI packet on a cable, as midi_in_event queues it */
static uint32_t pkt(uint32_t cable, uint32_t cin, uint32_t st, uint32_t d1, uint32_t d2)
{
    return (cable << 4) | cin | (st << 8) | ((d1 & 127u) << 16) | ((d2 & 127u) << 24);
}

/* an outbound packet as the wire spells it: cable, CIN, then the three bytes */
static uint32_t um(uint32_t cable, uint32_t cin, uint32_t b0, uint32_t b1, uint32_t b2)
{
    return (cable << 4) | cin | (b0 << 8) | (b1 << 16) | (b2 << 24);
}

/* a SysEx on a cable, 3 bytes per CIN 4 packet, the tail CIN 5/6/7 */
static void sysex(uint32_t cable, const uint8_t *d, uint32_t n)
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
        put((cable << 4) | cin | (b0 << 8) | (b1 << 16) | (b2 << 24));
    }
}

int main(void)
{
    uint32_t bad = 0, i;
    const sk_live_t *s = sk_live_state();
    const sk_hui_t *h = sk_hui_state();

    sk_live_enter();
    sk_hui_enter();
    sk_live_ack_dirty();
    sk_hui_ack_dirty();
    panel_init();
    for (i = 0; i < 8u; i++)
        smk_an[i] = -1;                                   /* nothing read: no pitch bends of its own */

    /* ---- the inbox dispatch --------------------------------------------- */
    clear();
    put(pkt(1u, 9u, 0x90u, 36u, 127u));    /* cable 1: Live pad LED */
    put(pkt(2u, 14u, 0xE2u, 0u, 64u));     /* cable 2: MCU strip 2 */
    put(pkt(0u, 9u, 0x90u, 37u, 127u));    /* cable 0: dropped */
    put(pkt(3u, 14u, 0xE5u, 0u, 64u));     /* cable 3: dropped */
    frame();
    bad += (uint32_t)check("dispatch: cable 1 -> Live clip LED 0, cable 2 -> MCU fader 2",
        s->clip_led[0] == 127u && h->fader[2] == 64u);
    bad += (uint32_t)check("dispatch: cables 0 and 3 are dropped",
        s->clip_led[1] == 0u && h->fader[5] == 100u);
    bad += (uint32_t)check("dispatch: it only routes, nothing is sent back", host_out_n == 0u);

    {
        static const uint8_t live[] = {0xF0, 0x7D, 0x53, 0x4B, 0x4D, 0x01, 1, 1, 8, 1, 1, 0, 1, 0xF7};
        static const uint8_t hui[] = {0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, 0, 'K', 'i', 'c', 'k', 0xF7};
        static const uint8_t live2[] = {0xF0, 0x7D, 0x53, 0x4B, 0x4D, 0x01, 0, 0, 0, 0, 0, 0, 0, 0xF7};
        static const uint8_t hui2[] = {0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, 0, 'L', 'o', 's', 'e', 0xF7};
        clear();
        sysex(1u, live, sizeof live);
        sysex(2u, hui, sizeof hui);
        frame();
        bad += (uint32_t)check("dispatch: a cable-1 SysEx sets Live state (Mixer, bank 8, keys, play)",
            s->face == SKL_FACE_MIXER && s->pad_face == SKL_PAD_DRUMS && s->bank == 8u &&
            s->keys_to_daw && s->playing && s->metro && !s->recording);
        bad += (uint32_t)check("dispatch: a cable-2 SysEx names MCU strip 0 \"Kick\"",
            !strcmp(h->name[0], "Kick") && !strcmp(h->name[1], "----"));
        sysex(2u, live2, sizeof live2);   /* Live framing on cable 2: MCU refuses it */
        sysex(1u, hui2, sizeof hui2);     /* MCU framing on cable 1: Live refuses it */
        frame();
        bad += (uint32_t)check("dispatch: the other cable's SysEx is refused (state unchanged)",
            s->face == SKL_FACE_MIXER && s->bank == 8u && !strcmp(h->name[0], "Kick"));
    }

    /* ---- the plugin link, Live side ------------------------------------- */
    {
        static const uint8_t note_on[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x01, 38, 100, 0xF7};
        static const uint8_t note_off[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x01, 38, 0, 0xF7};
        static const uint8_t cc[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x02, 41, 55, 0xF7};
        static const uint8_t cc_off_map[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x02, 45, 9, 0xF7};

        clear();
        smk_remote = 0u;
        sk_surf_link_sysex(note_on, sizeof note_on);
        bad += (uint32_t)check("link: Live note 38 on at 100 -> cable 1, CIN 9, 90 26 64",
            host_out_n == 1u && host_out[0] == um(1u, 9u, 0x90u, 38u, 100u));
        bad += (uint32_t)check("link: not in Live, the clip LED is not touched", s->clip_led[2] == 0u);

        clear();
        smk_remote = 1u;
        sk_surf_link_sysex(note_on, sizeof note_on);
        sk_surf_link_sysex(cc, sizeof cc);
        sk_surf_link_sysex(cc_off_map, sizeof cc_off_map);
        bad += (uint32_t)check("link: in Live, the note lights clip 2 and the CC 41 sets fader 0",
            s->clip_led[2] == 1u && s->fader[0] == 55u && s->dirty);
        bad += (uint32_t)check("link: the CCs past the fader map are sent but do not move a fader",
            host_out_n == 3u && host_out[1] == um(1u, 11u, 0xB0u, 41u, 55u) &&
            host_out[2] == um(1u, 11u, 0xB0u, 45u, 9u) && s->fader[3] == 100u);
        sk_surf_link_sysex(note_off, sizeof note_off);
        bad += (uint32_t)check("link: note 38 off -> cable 1, CIN 8, 80 26 00, clip 2 dark",
            host_out_n == 4u && host_out[3] == um(1u, 8u, 0x80u, 38u, 0u) && s->clip_led[2] == 0u);
    }

    /* ---- the plugin link, MCU side -------------------------------------- */
    {
        static const uint8_t fader[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x11, 3, 77, 0xF7};
        static const uint8_t note[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x12, 0x5E, 127, 0xF7};

        clear();
        smk_remote = 0u;
        sk_surf_link_sysex(fader, sizeof fader);
        bad += (uint32_t)check("link: MCU strip 3 fader 77 -> cable 2 bend E3 33 4C, not in MCU: no state",
            host_out_n == 1u && host_out[0] == um(2u, 14u, 0xE3u, 51u, 76u) && h->fader[3] == 100u);
        clear();
        smk_remote = 2u;
        sk_surf_link_sysex(fader, sizeof fader);
        sk_surf_link_sysex(note, sizeof note);
        bad += (uint32_t)check("link: in MCU, the note 0x5E goes out on cable 2 and the strip updates",
            host_out_n == 2u && host_out[1] == um(2u, 9u, 0x90u, 0x5Eu, 127u) &&
            h->fader[3] == 77u);
        smk_remote = 0u;
    }

    /* ---- refused frames -------------------------------------------------- */
    {
        static const uint8_t no_end[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x01, 38, 100};
        static const uint8_t shortf[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0xF7};
        static const uint8_t other_mfr[] = {0xF0, 0x6B, 0x53, 0x4B, 0x53, 0x01, 38, 100, 0xF7};
        static const uint8_t other_cmd[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x05, 38, 100, 0xF7};

        clear();
        sk_surf_link_sysex(0, 0);
        sk_surf_link_sysex(no_end, sizeof no_end);
        sk_surf_link_sysex(shortf, sizeof shortf);
        sk_surf_link_sysex(other_mfr, sizeof other_mfr);
        sk_surf_link_sysex(other_cmd, sizeof other_cmd);
        bad += (uint32_t)check("link: null, unterminated, short, other maker id, other cmd: nothing",
            host_out_n == 0u);
    }

    printf("%s\n", bad ? "SURF DISPATCH TEST FAILED" : "surf dispatch test passed");
    return (int)bad;
}
