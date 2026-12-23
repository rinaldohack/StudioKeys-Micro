/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion */
/* Host test of the Ableton Live surface, firmware/src/sk_live.c with sk_surf.c:
 *   SESSION / MIXER  the pad map of each face: Session pads are notes 36..43 (a second row 8..15 repeats
 *                    them), Mixer pads are mute / solo / arm / select notes 48 / 52 / 56 / 60 in four banks.
 *   BUTTONS          PARA flips the face, SCALE the pad face, GLOBE the key routing (the exported
 *                    sk_live_keys_daw), and each is sent once per press, released once.
 *   DAW IN           notes, CCs and SysEx on cable 1: clip / mute / solo / arm / sel / transport LEDs,
 *                    the bank step of 4 (clamped at 0 and 124), the faders, the two state SysEx, a name
 *                    SysEx, and what is refused (another manuf id, a short body, another cmd).
 *   FADERS / KNOBS   the analog faders on their mux map (SMK_FADER1..4 = 3, 0, 1, 2) and the 8 knobs as
 *                    CC 21..28, 64 + the steps, clamped to 1..127.
 *   LINK             sk_surf_link_sysex (F0 7D 53 4B 53 ..): a note and a CC out on cable 1, an MCU
 *                    fader bend and note on cable 2, and the Live card LEDs kept in step while Live. */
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

/* ---- the HAL / UI stubs sk_live.c and sk_surf.c ask for ------------------ */
static int32_t host_enc[8];
static int32_t fm1_enc_take(uint32_t e);
static int32_t fm1_enc_take(uint32_t e) { int32_t s = host_enc[e % 8u]; host_enc[e % 8u] = 0; return s; }
/* panel.c carries the settings record; the surface test never inits it, so the palette / flash it
 * names there are stubs (only settings_init, never called here, reads them) */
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

/* usb.c: the surface ring (filled by midi_in_event, drained by sk_surf_dispatch) and the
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
static void frame(uint32_t pressed)
{
    fm1_in.buttons = pressed;
    sk_live_poll(pressed);
}

/* one cable-1 USB-MIDI packet, as midi_in_event receives it */
static uint32_t pkt1(uint32_t cin, uint32_t st, uint32_t d1, uint32_t d2)
{
    return (1u << 4) | cin | (st << 8) | ((d1 & 127u) << 16) | ((d2 & 127u) << 24);
}

/* a SysEx on cable 1, 3 bytes per CIN 4 packet, the tail CIN 5/6/7 (as sk_live_usb_msg reads it:
 * the bytes raw, F0 and F7 included) */
static void sysex1(const uint8_t *d, uint32_t n)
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
        usb_surf_q[usb_surf_w++ % 64u] = (1u << 4) | cin | (b0 << 8) | (b1 << 16) | (b2 << 24);
    }
}

int main(void)
{
    uint32_t bad = 0;
    const sk_live_t *s = sk_live_state();

    sk_live_enter();
    sk_live_ack_dirty();
    panel_init();                             /* .noinit is zero here: the default label table */
    bad += (uint32_t)check("reset: Session face, Clips pads, faders 100, names ----, clean",
        s->face == SKL_FACE_SESSION && s->pad_face == SKL_PAD_CLIPS && !s->keys_to_daw &&
        s->fader[0] == 100 && !strcmp(s->name[0], "----") && !s->dirty);

    /* ---- Session face: the pad map --------------------------------------- */
    frame(0);
    clear();
    skl_pad_down[0] = 1;
    skl_pad_p[0] = 5;                          /* at most 8: the fixed velocity 100 */
    frame(0);
    skl_pad_down[0] = 0;
    frame(0);
    bad += (uint32_t)check("Session: pad 0 -> note 36 on at vel 100, off on release",
        host_out_n == 2u && host_out[0] == skl_pkt(0x90u, 36u, 100u) &&
        host_out[1] == skl_pkt(0x80u, 36u, 0u));
    clear();
    skl_pad_down[9] = 1;                       /* pad 1 of the upper row: the same pad */
    skl_pad_p[1] = 90;                         /* (the velocity comes from the lower row 0..7) */
    frame(0);
    skl_pad_down[9] = 0;
    frame(0);
    bad += (uint32_t)check("Session: the upper row repeats the 8 pads (9 -> note 37, vel 90)",
        host_out_n == 2u && host_out[0] == skl_pkt(0x90u, 37u, 90u) &&
        host_out[1] == skl_pkt(0x80u, 37u, 0u));

    /* ---- Mixer face: the pad map ----------------------------------------- */
    frame(1u << panel.btn[B_EDIT]);            /* PARA: Session -> Mixer */
    frame(0);
    bad += (uint32_t)check("PARA: the face flips to Mixer", s->face == SKL_FACE_MIXER);
    clear();
    skl_pad_down[0] = 1;
    frame(0);
    skl_pad_down[0] = 0;
    frame(0);
    bad += (uint32_t)check("Mixer: pad 0 -> mute note 48 on, then off",
        host_out_n == 2u && host_out[0] == skl_pkt(0x90u, 48u, 127u) &&
        host_out[1] == skl_pkt(0x80u, 48u, 0u));
    clear();
    skl_pad_down[4] = 1;
    frame(0);
    skl_pad_down[4] = 0;
    frame(0);
    bad += (uint32_t)check("Mixer: pad 4 -> solo note 52", host_out_n == 2u && host_out[0] == skl_pkt(0x90u, 52u, 127u));
    clear();
    skl_pad_down[8] = 1;
    frame(0);
    skl_pad_down[8] = 0;
    frame(0);
    bad += (uint32_t)check("Mixer: pad 8 -> arm note 56", host_out_n == 2u && host_out[0] == skl_pkt(0x90u, 56u, 127u));
    clear();
    skl_pad_down[15] = 1;
    frame(0);
    skl_pad_down[15] = 0;
    frame(0);
    bad += (uint32_t)check("Mixer: pad 15 -> select note 63", host_out_n == 2u && host_out[0] == skl_pkt(0x90u, 63u, 127u));

    /* ---- the buttons ------------------------------------------------------ */
    frame(1u << panel.btn[B_SCL]);             /* SCALE: Clips -> Drums */
    frame(0);
    bad += (uint32_t)check("SCALE: the pad face flips to Drums", s->pad_face == SKL_PAD_DRUMS);
    frame(1u << panel.btn[B_GLO]);             /* GLOBE: keys -> Live */
    frame(0);
    bad += (uint32_t)check("GLOBE: keys to the DAW, and the exported routing follows",
        s->keys_to_daw == 1u && sk_live_keys_daw == 1u);
    clear();
    frame(1u << panel.btn[B_GLO]);
    frame(0);
    bad += (uint32_t)check("GLOBE again: keys back to the synth", !s->keys_to_daw && !sk_live_keys_daw);
    bad += (uint32_t)check("GLOBE off: an All Notes Off (CC 123, cable 0) goes out for the held keys",
        host_out_n >= 2u &&
        host_out[host_out_n - 2u] == ((0u << 4) | 0xBu | (0xB0u << 8) | (123u << 16)));
    frame(1u << panel.btn[B_EDIT]);
    frame(0);
    bad += (uint32_t)check("PARA again: back to Session", s->face == SKL_FACE_SESSION);

    /* ---- DAW input: the LED state ---------------------------------------- */
    clear();
    put(pkt1(9u, 0x90u, 36u, 99u));            /* clip 0 lit at 99 */
    put(pkt1(8u, 0x80u, 36u, 0u));             /* then released: off */
    put(pkt1(9u, 0x90u, 37u, 5u));             /* clip 1: a velocity under 127 is kept */
    put(pkt1(9u, 0x90u, 48u, 1u));             /* mute 0 */
    put(pkt1(9u, 0x90u, 53u, 1u));             /* solo 1 */
    put(pkt1(9u, 0x90u, 58u, 1u));             /* arm 2 */
    put(pkt1(9u, 0x90u, 63u, 1u));             /* sel 3 */
    put(pkt1(9u, 0x90u, 80u, 1u));             /* play */
    put(pkt1(9u, 0x90u, 81u, 1u));             /* stop: not a LED of the Live card */
    put(pkt1(9u, 0x90u, 82u, 1u));             /* record */
    put(pkt1(9u, 0x90u, 83u, 1u));             /* metro */
    put(pkt1(11u, 0xB0u, 41u, 42u));           /* fader 0, CC 41 */
    put(pkt1(11u, 0xB0u, 44u, 200u));          /* fader 3, a value over 127 masked */
    frame(0);
    bad += (uint32_t)check("DAW in: clip LEDs (0 off after its release), mute / solo / arm / sel, transport",
        s->clip_led[0] == 0 && s->clip_led[1] == 5u && s->mute[0] == 1u && s->solo[1] == 1u &&
        s->arm[2] == 1u && s->sel[3] == 1u && s->playing && s->recording && s->metro);
    bad += (uint32_t)check("DAW in: CC 41 / 44 set faders 0 / 3 (the second masked to 72)",
        s->fader[0] == 42u && s->fader[3] == 72u);

    /* ---- DAW input: the bank, in steps of 4 -------------------------------- */
    clear();
    put(pkt1(9u, 0x90u, 46u, 1u));             /* bank -: already 0 */
    frame(0);
    put(pkt1(9u, 0x90u, 47u, 1u));             /* bank + */
    put(pkt1(9u, 0x80u, 47u, 0u));             /* (its release is no step) */
    put(pkt1(9u, 0x90u, 47u, 1u));             /* bank + again */
    frame(0);
    bad += (uint32_t)check("DAW in: bank - at 0 stays, each + is 4 (two: 8)", s->bank == 8u);

    /* ---- DAW input: the state SysEx --------------------------------------- */
    {
        static const uint8_t st[] = {0xF0, 0x7D, 0x53, 0x4B, 0x4D, 0x01, 1, 1, 12, 1, 1, 1, 0, 0xF7};
        sysex1(st, sizeof st);
        frame(0);
        bad += (uint32_t)check("SysEx 01: face Mixer, Drums pads, bank 12, keys live, play / rec, no metro",
            s->face == SKL_FACE_MIXER && s->pad_face == SKL_PAD_DRUMS && s->bank == 12u &&
            s->keys_to_daw && sk_live_keys_daw && s->playing && s->recording && !s->metro);
    }
    {
        static const uint8_t nm[] = {0xF0, 0x7D, 0x53, 0x4B, 0x4D, 0x02, 2, 'T', 'r', 'k', ' ', 'A', 1, '!', 0xF7};
        sysex1(nm, sizeof nm);
        frame(0);
        bad += (uint32_t)check("SysEx 02: track 3's name, a control byte as a space",
            !strcmp(s->name[2], "Trk A !"));
    }
    {
        static const uint8_t other[] = {0xF0, 0x7D, 0x53, 0x4B, 0x58, 0x01, 0, 0, 0, 0, 0, 0, 0, 0xF7};
        static const uint8_t cmd[] = {0xF0, 0x7D, 0x53, 0x4B, 0x4D, 0x03, 0, 0, 0, 0, 0, 0, 0, 0xF7};
        static const uint8_t cut[] = {0xF0, 0x7D, 0x53, 0x4B, 0x4D, 0x01, 0, 0xF7};
        uint32_t f0 = s->face, b0 = s->bank;
        sysex1(other, sizeof other);
        sysex1(cmd, sizeof cmd);
        sysex1(cut, sizeof cut);
        frame(0);
        bad += (uint32_t)check("SysEx: another manufacturer id, another cmd or a short body is ignored",
            s->face == f0 && s->bank == b0);
    }

    /* ---- the faders and the knobs ---------------------------------------- */
    smk_an[3] = 400;                          /* FADER1 is mux 3 */
    smk_an[0] = 800;                          /* FADER2 is mux 0 */
    smk_an[1] = 4000;                         /* FADER3 is mux 1: over 127 -> 127 */
    smk_an[2] = -1;                           /* FADER4: not read */
    clear();
    frame(0);
    bad += (uint32_t)check("faders: mux 3, 0, 1 -> CC 41 = 50, CC 42 = 100, CC 43 = 127, no CC 44",
        host_out_n == 3u && host_out[0] == skl_pkt(0xB0u, 41u, 50u) &&
        host_out[1] == skl_pkt(0xB0u, 42u, 100u) && host_out[2] == skl_pkt(0xB0u, 43u, 127u));
    frame(0);                                 /* nothing moved: nothing sent */
    bad += (uint32_t)check("faders: an unchanged level is not sent again", host_out_n == 3u);

    host_enc[0] = 10;                         /* KNOB 1 -> CC 21 = 74 */
    host_enc[7] = -100;                       /* KNOB 8 -> CC 28 clamped to 1 */
    clear();
    frame(0);
    bad += (uint32_t)check("knobs: CC 21 = 64 + steps, CC 28 clamped to 1",
        host_out_n == 2u && host_out[0] == skl_pkt(0xB0u, 21u, 74u) &&
        host_out[1] == skl_pkt(0xB0u, 28u, 1u));

    /* ---- the plugin link -------------------------------------------------- */
    {
        static const uint8_t note[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x01, 38, 77, 0xF7};
        static const uint8_t cc[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x02, 41, 33, 0xF7};
        static const uint8_t pb[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x11, 2, 127, 0xF7};
        static const uint8_t hn[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x12, 0x2E, 127, 0xF7};
        static const uint8_t no[] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x01, 38, 0, 0xF7};
        clear();
        smk_remote = 1u;
        sk_surf_link_sysex(note, sizeof note);
        sk_surf_link_sysex(cc, sizeof cc);
        bad += (uint32_t)check("link: a Live note and CC out on cable 1, and their card LEDs",
            host_out_n == 2u && host_out[0] == ((1u << 4) | 9u | (0x90u << 8) | (38u << 16) | (77u << 24)) &&
            host_out[1] == ((1u << 4) | 11u | (0xB0u << 8) | (41u << 16) | (33u << 24)) &&
            s->clip_led[2] == 1u && s->fader[0] == 33u);
        sk_surf_link_sysex(no, sizeof no);
        bad += (uint32_t)check("link: the note's release clears its clip LED", s->clip_led[2] == 0u);
        host_out_n = 0;
        sk_surf_link_sysex(pb, sizeof pb);
        /* val 127 -> 14-bit 0x3F01: low 7 bits 0x01, high 0x7E */
        bad += (uint32_t)check("link: an MCU fader (strip 2, 127) -> pitch bend on channel 3, cable 2",
            host_out_n == 1u && host_out[0] == ((2u << 4) | 14u | (0xE2u << 8) | (0x01u << 16) | (0x7Eu << 24)));
        sk_surf_link_sysex(hn, sizeof hn);
        bad += (uint32_t)check("link: an MCU note -> cable 2, note 0x2E on",
            host_out_n == 2u && host_out[1] == ((2u << 4) | 9u | (0x90u << 8) | (0x2Eu << 16) | (127u << 24)));
        smk_remote = 0u;
    }

    /* ---- entering while the hold key is still down: no bank note on entry --- */
    {
        sk_host_extra = 1u << SKL_X_RIGHT;      /* the > key that switched the panel to Live */
        sk_live_enter();
        clear();
        frame(0);
        bad += (uint32_t)check("enter while > is held: no bank+ note is sent",
            host_out_n == 0u);
        sk_host_extra = 0;
        frame(0);                               /* a note-off on release is harmless */
        clear();
    }

    /* ---- leaving the surface releases held notes --------------------------- */
    {
        sk_live.keys_to_daw = 0;                 /* the SysEx 01 above left key routing on */
        sk_live_keys_daw = 0;
        sk_live.face = SKL_FACE_SESSION;        /* clips: pads send notes 36..43 */
        clear();
        skl_pad_down[2] = 1;
        frame(0);
        skl_pad_down[2] = 0;
        host_out_n = 0;                          /* the pad's off is already sent; press another */
        skl_pad_down[3] = 1;
        frame(0);
        clear();
        sk_live_leave();
        bad += (uint32_t)check("leave: a held clip pad's note-off is sent on leaving Live",
            host_out_n == 1u && host_out[0] == skl_pkt(0x80u, SKL_N_PAD0 + 3u, 0u));
        skl_pad_down[3] = 0;
        clear();
        sk_live_leave();
        bad += (uint32_t)check("leave: a second leave sends nothing (trackers cleared)", host_out_n == 0u);
        /* a held transport button too */
        skl_pad_down[3] = 0;
        frame(1u << panel.btn[B_PLAY]);
        clear();
        sk_live_leave();
        bad += (uint32_t)check("leave: a held PLAY sends its note-off",
            host_out_n == 1u && host_out[0] == skl_pkt(0x80u, SKL_N_PLAY, 0u));
        frame(0);                               /* release the button */
        /* keys routed to the DAW: leaving sends All Notes Off on cable 0 */
        sk_live.keys_to_daw = 1;
        sk_live_keys_daw = 1;
        clear();
        sk_live_leave();
        bad += (uint32_t)check("leave with keys->Live: All Notes Off (CC 123) on cable 0",
            host_out_n == 1u && host_out[0] == ((0u << 4) | 0xBu | (0xB0u << 8) | (123u << 16)));
        sk_live.keys_to_daw = 0;
        sk_live_keys_daw = 0;
    }

    printf("%s\n", bad ? "LIVE SURFACE TEST FAILED" : "live surface test passed");
    return (int)bad;
}
