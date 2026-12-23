/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
 * StudioKEYS Mackie MCU surface (USB MIDI cable 2), the MCU protocol the owner chose on
 * 2026-12-22 (it replaced the earlier HUI spec; the entry points keep their sk_hui_ names).
 * MCU speaks on channel 0: notes for buttons/LEDs, CC 16-23 for the v-pots, CC 60 for the jog,
 * pitch bend for the faders, and SysEx F0 00 00 66 14 .. for the host handshake and the LCD.
 * Four faders bank by 4 inside the eight-strip window; bank L/R move that window in the DAW. */
static void sk_surf_dispatch(void); /* sk_surf.c (included after this file) */
enum {
    MCU_N_REC0 = 0x00,
    MCU_N_SOLO0 = 0x08,
    MCU_N_MUTE0 = 0x10,
    MCU_N_SEL0 = 0x18,
    MCU_N_BANK_L = 0x2E,
    MCU_N_BANK_R = 0x2F,
    MCU_N_CH_L = 0x30,
    MCU_N_CH_R = 0x31,
    MCU_N_UP = 0x60,
    MCU_N_DOWN = 0x61,
    MCU_N_LEFT = 0x62,
    MCU_N_RIGHT = 0x63,
    MCU_N_ZOOM = 0x64,
    MCU_N_REW = 0x5B,
    MCU_N_FF = 0x5C,
    MCU_N_STOP = 0x5D,
    MCU_N_PLAY = 0x5E,
    MCU_N_RECORD = 0x5F,
    MCU_N_TOUCH0 = 0x68
};
enum { MCU_TOUCH_IDLE_MS = 300u };
enum { MCU_CC_VPOT0 = 0x10, MCU_CC_VPOT_RING0 = 0x30, MCU_CC_JOG = 0x3C };
enum { MCU_X_LEFT = 0, MCU_X_RIGHT = 1, MCU_X_FADER = 2, MCU_X_CHORD = 3, MCU_X_REPEAT = 4 };

typedef struct {
    uint8_t nibble;              /* 0: strips 0-3 on faders, 1: strips 4-7 */
    uint8_t bank;                /* DAW window offset display (steps of 8 via bank L/R) */
    uint8_t mute[8], solo[8], rec[8], sel[8];
    uint8_t fader[8];
    uint8_t vpot_ring[8];       /* host CC 0x30..0x37: bit 6 center, bits 5..4 mode, bits 3..0 pos */
    uint8_t meter[8];           /* the host's meter levels (channel pressure ch 0, 0..0xC -> 0..127) */
    uint8_t clip[8];            /* meter overload/clip flags (0xE on, 0xF off) */
    char name[8][5];
    char tc[12];                /* lower LCD or CC 0x40..0x47 timecode "HH:MM:SS:FF" */
    char tc_ext[3];             /* CC 0x49 (left), 0x48 (right) extended timecode digits */
    char assign[3];             /* CC 0x4B (left), 0x4A (right) assignment display */
    uint16_t tc_dot;            /* bit (cc - 0x40) for CC 0x40..0x49 dot flag (bit 6) */
    uint8_t assign_dot;         /* bit 0 = right (0x4A), bit 1 = left (0x4B) dot flag */
    uint8_t playing, recording;
    uint8_t lcd_off;             /* the host's backlight-saver command (0x0B) asked for dark */
    uint8_t dirty;
} sk_hui_t;

static sk_hui_t sk_hui;
static uint8_t skh_tc_digit[8];
static int16_t skh_fader_was[4] = {-1, -1, -1, -1};
static uint8_t skh_touch_on[4], skh_touch_strip[4];
static uint32_t skh_touch_ms[4];
/* held-note trackers, file scope so leaving the surface releases what is still down */
static int skh_was_play, skh_was_stop, skh_was_rec, skh_was_rew, skh_was_ff;
static int skh_was_bank_l, skh_was_bank_r;
static int skh_was_mute[4], skh_was_solo[4], skh_was_recb[4], skh_was_sel[4];
static uint32_t skh_extra_prev;             /* extra-key level: its edges are derived from this */

static uint32_t skh_pkt(uint32_t st, uint32_t d1, uint32_t d2)
{
    return (2u << 4) | (st >> 4) | (st << 8) | ((d1 & 127u) << 16) | ((d2 & 127u) << 24);
}

static void skh_note(uint32_t note, uint32_t vel)
{
    midi_out_event(skh_pkt(vel ? 0x90u : 0x80u, note, vel));
}

static void skh_cc(uint32_t cc, uint32_t val)
{
    midi_out_event(skh_pkt(0xB0u, cc, val));
}

static void skh_pb(uint32_t ch, uint32_t v14)
{
    uint32_t st = 0xE0u | (ch & 7u);
    midi_out_event(skh_pkt(st, v14 & 127u, (v14 >> 7) & 127u));
}

static void skh_sysex_raw(const uint8_t *d, uint32_t n)
{
    uint32_t i = 0;
    while (i < n) {
        uint32_t left = n - i, cin, pkt;
        uint8_t b0 = 0, b1 = 0, b2 = 0;
        if (left >= 3u) {
            cin = (i + 3u >= n && d[n - 1u] == 0xF7u && left == 3u) ? 7u : 4u;
            b0 = d[i];
            b1 = d[i + 1];
            b2 = d[i + 2];
            i += 3u;
            if (b2 == 0xF7u && cin == 4u)
                cin = 7u;
        } else if (left == 2u) {
            cin = 6;
            b0 = d[i];
            b1 = d[i + 1];
            i += 2u;
        } else {
            cin = 5;
            b0 = d[i++];
        }
        pkt = (2u << 4) | cin | (uint32_t)b0 << 8 | (uint32_t)b1 << 16 | (uint32_t)b2 << 24;
        midi_out_event(pkt);
    }
}

/* F0 00 00 66 14 <cmd> <payload> F7 */
static void skh_sysex_cmd(uint32_t cmd, const uint8_t *p, uint32_t n)
{
    uint8_t d[40];
    uint32_t i;
    if (n + 7u > sizeof d)
        return;
    d[0] = 0xF0u;
    d[1] = 0x00u;
    d[2] = 0x00u;
    d[3] = 0x66u;
    d[4] = 0x14u;
    d[5] = (uint8_t)cmd;
    for (i = 0; i < n; i++)
        d[6u + i] = p[i];
    d[6u + n] = 0xF7u;
    skh_sysex_raw(d, n + 7u);
}

/* the serial number the host sees in our connection query (7 ASCII bytes) */
static const uint8_t skh_serial[7] = {'S', 'K', 'M', '3', '7', '0', '1'};

static void skh_hold(uint32_t note, int down, int *was)
{
    if (down && !*was)
        skh_note(note, 127u);
    else if (!down && *was)
        skh_note(note, 0);
    *was = down;
}

static void sk_hui_reset(void)
{
    uint32_t i;
    memset(&sk_hui, 0, sizeof sk_hui);
    memset(skh_tc_digit, 0, sizeof skh_tc_digit);
    for (i = 0; i < 4u; i++) {
        skh_fader_was[i] = -1;
        skh_touch_on[i] = 0;
        skh_touch_strip[i] = 0;
        skh_touch_ms[i] = 0;
    }
    for (i = 0; i < 8u; i++) {
        sk_hui.fader[i] = 100;
        str_cpy(sk_hui.name[i], "----", sizeof sk_hui.name[i]);
    }
    str_cpy(sk_hui.tc, "--:--:--:--", sizeof sk_hui.tc);
    str_cpy(sk_hui.tc_ext, "  ", sizeof sk_hui.tc_ext);
    str_cpy(sk_hui.assign, "--", sizeof sk_hui.assign);
    sk_hui.dirty = 1;
}

/* our host connection query (0x01): serial + a 4-byte challenge the host answers */
static void skh_conn_query(void)
{
    uint8_t q[11];
    uint32_t k;
    for (k = 0; k < 7u; k++)
        q[k] = skh_serial[k];
    q[7] = 0x10u;
    q[8] = 0x20u;
    q[9] = 0x30u;
    q[10] = 0x40u;
    skh_sysex_cmd(0x01u, q, 11u);
}

static void sk_hui_enter(void)
{
    sk_hui_reset();
    skh_extra_prev = smk_extra_down();           /* the key that switched here is not a fresh press */
    skh_conn_query();                            /* the MCU announces itself when the surface opens */
}

static void skh_touch_release_all(void)
{
    uint32_t i;
    for (i = 0; i < 4u; i++) {
        if (skh_touch_on[i]) {
            skh_note(MCU_N_TOUCH0 + skh_touch_strip[i], 0);
            skh_touch_on[i] = 0;
        }
    }
}

/* leaving MCU with a key or pad still down: release what the surface would have sent on key-up */
static void sk_hui_leave(void)
{
    uint32_t i;
    static const uint32_t notes[7] = {MCU_N_PLAY, MCU_N_STOP, MCU_N_RECORD, MCU_N_REW, MCU_N_FF,
                                      MCU_N_BANK_L, MCU_N_BANK_R};
    int *trackers[7] = {&skh_was_play, &skh_was_stop, &skh_was_rec, &skh_was_rew, &skh_was_ff,
                        &skh_was_bank_l, &skh_was_bank_r};
    for (i = 0; i < 7u; i++) {
        if (*trackers[i]) {
            skh_note(notes[i], 0);
            *trackers[i] = 0;
        }
    }
    for (i = 0; i < 4u; i++) {
        if (skh_was_sel[i]) {
            skh_note(MCU_N_SEL0 + i, 0);
            skh_was_sel[i] = 0;
        }
        if (skh_was_mute[i]) {
            skh_note(MCU_N_MUTE0 + i, 0);
            skh_was_mute[i] = 0;
        }
        if (skh_was_solo[i]) {
            skh_note(MCU_N_SOLO0 + i, 0);
            skh_was_solo[i] = 0;
        }
        if (skh_was_recb[i]) {
            skh_note(MCU_N_REC0 + i, 0);
            skh_was_recb[i] = 0;
        }
    }
    skh_touch_release_all();
}

/* the LCD: command 0x12, an offset then up to 112 chars, 55 per line (0x00-0x37 upper, 0x38-0x6F lower) */
static void sk_hui_sysex(const uint8_t *d, uint32_t n)
{
    uint32_t i, off, o;
    if (n < 6u || d[0] != 0xF0u || d[1] || d[2] || d[3] != 0x66u || d[4] != 0x14u)
        return;
    if (d[5] == 0x00u) {                              /* device query: our connection query */
        skh_conn_query();
        return;
    }
    if (d[5] == 0x02u && n >= 18u) {                  /* host connection reply: 7 serial + 4 response */
        /* The host has answered our challenge, so the connections are established: confirm it with
         * our serial (0x03). Its response bytes are not checked; a real MCU confirms or errors (0x04). */
        skh_sysex_cmd(0x03u, skh_serial, 7u);
        return;
    }
    if (d[5] == 0x0Bu && n >= 8u) {                   /* LCD backlight saver: 0 off, else minutes */
        sk_hui.lcd_off = d[6] == 0u;
        sk_hui.dirty = 1;
        return;
    }
    if (d[5] == 0x62u) {                              /* all LEDs off: the surface's lamp state clears */
        memset(sk_hui.mute, 0, sizeof sk_hui.mute);
        memset(sk_hui.solo, 0, sizeof sk_hui.solo);
        memset(sk_hui.rec, 0, sizeof sk_hui.rec);
        memset(sk_hui.sel, 0, sizeof sk_hui.sel);
        memset(sk_hui.vpot_ring, 0, sizeof sk_hui.vpot_ring);
        memset(sk_hui.clip, 0, sizeof sk_hui.clip);
        sk_hui.playing = sk_hui.recording = 0;
        sk_hui.dirty = 1;
        return;
    }
    if (d[5] == 0x13u) {                              /* firmware version request */
        char v[8];
        str_cpy(v, SKM_VERSION, sizeof v);
        v[0] = 'V';                                  /* "v1.1.1" -> "V1.1.1" for the MCU display */
        skh_sysex_cmd(0x14u, (const uint8_t *)v, str_len(v));
        return;
    }
    if (d[5] != 0x12u || n < 8u)
        return;
    off = d[6];
    o = (off >= 0x38u ? 55u : 0u) + (off >= 0x38u ? off - 0x38u : off);
    for (i = 7; i + 1u < n && d[i] != 0xF7u; i++, o++) {
        char c = (char)d[i];
        uint32_t line = o / 55u, col = o % 55u, strip = col / 7u, ccol = col % 7u;
        if (c < 32 || c >= 127)
            c = ' ';
        if (line == 0u && strip < 8u && ccol < 4u) {
            sk_hui.name[strip][ccol] = c;
            sk_hui.name[strip][4] = 0;
        } else if (line == 1u && col < 11u) {         /* the lower line's left corner: the timecode */
            sk_hui.tc[col] = c;
            sk_hui.tc[col + 1u < 12u ? col + 1u : 11u] = 0;
        }
    }
    sk_hui.dirty = 1;
}

/* MCU 6-bit 7-segment character set: 0x30..0x39 = '0'..'9', 0x01..0x1A = 'A'..'Z',
 * 0x20 = space, 0x2D = '-' (bit 6 is the dot flag, handled by the caller). */
static char skh_7seg_char(uint32_t v)
{
    uint32_t c = v & 0x3Fu;
    if (c >= 0x30u && c <= 0x39u)
        return (char)c;
    if (c >= 0x01u && c <= 0x1Au)
        return (char)('A' + (c - 0x01u));
    if (c == 0x2Du)
        return '-';
    return ' ';
}

static void sk_hui_usb_msg(uint32_t pkt)
{
    uint32_t cin = pkt & 15u, st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
    static uint8_t sx[96];
    static uint32_t sxn;
    if (cin >= 4u && cin <= 7u) {
        uint32_t k, nb = cin == 4u || cin == 7u ? 3u : cin == 6u ? 2u : 1u;
        for (k = 0; k < nb; k++) {
            uint8_t b = (uint8_t)(pkt >> (8u * (k + 1u)));
            if (b == 0xF0u) {
                sxn = 0;
                sx[sxn++] = b;
            } else if (sxn && sxn < sizeof sx) {
                sx[sxn++] = b;
                if (b == 0xF7u) {
                    sk_hui_sysex(sx, sxn);
                    sxn = 0;
                }
            }
        }
        return;
    }
    if ((st & 0xF0u) == 0xE0u) {
        uint32_t ch = st & 0x0Fu;
        if (ch < 8u) {                                /* ignore master fader (0xE8) and ch >= 8 */
            sk_hui.fader[ch] = (uint8_t)d2;
            sk_hui.dirty = 1;
        }
        return;
    }
    if ((st & 0xF0u) == 0xD0u) {                      /* channel pressure ch 0: (strip << 4) | level */
        if ((st & 0x0Fu) == 0u) {
            uint32_t strip = (d1 >> 4) & 0x0Fu;
            uint32_t lv = d1 & 0x0Fu;
            if (strip < 8u) {
                if (lv <= 0x0Cu) {
                    sk_hui.meter[strip] = (uint8_t)((lv * 127u + 6u) / 12u);
                    sk_hui.dirty = 1;
                } else if (lv == 0x0Eu) {
                    sk_hui.clip[strip] = 1u;
                    sk_hui.dirty = 1;
                } else if (lv == 0x0Fu) {
                    sk_hui.clip[strip] = 0u;
                    sk_hui.dirty = 1;
                }
            }
        }
        return;
    }
    if ((st & 0xF0u) == 0xB0u) {
        if ((st & 0x0Fu) != 0u)
            return;
        /* V-pot LED ring feedback: CC 0x30..0x37 (bit 6 center, bits 5..4 mode, bits 3..0 pos). */
        if (d1 >= MCU_CC_VPOT_RING0 && d1 < MCU_CC_VPOT_RING0 + 8u) {
            sk_hui.vpot_ring[d1 - MCU_CC_VPOT_RING0] = (uint8_t)(d2 & 0x7Fu);
            sk_hui.dirty = 1;
            return;
        }
        /* 7-segment display (MCU 6-bit charset + bit 6 dot):
         * CC 0x40..0x47 -> HH:MM:SS:FF (0x40 rightmost), 0x48..0x49 -> tc_ext,
         * 0x4A..0x4B -> 2-digit assignment (0x4B left, 0x4A right). */
        if (d1 >= 0x40u && d1 <= 0x49u) {
            uint32_t idx = d1 - 0x40u;
            char ch = skh_7seg_char(d2);
            if (d2 & 0x40u)
                sk_hui.tc_dot |= (uint16_t)(1u << idx);
            else
                sk_hui.tc_dot &= (uint16_t)~(1u << idx);
            if (idx < 8u) {
                uint32_t k, o = 0;                       /* HH:MM:SS:FF */
                skh_tc_digit[7u - idx] = (uint8_t)ch;
                for (k = 0; k < 8u; k++) {
                    sk_hui.tc[o++] = skh_tc_digit[k] ? (char)skh_tc_digit[k] : '0';  /* never written: 0 */
                    if (k == 1u || k == 3u || k == 5u)
                        sk_hui.tc[o++] = ':';
                }
                sk_hui.tc[o] = 0;
            } else {
                sk_hui.tc_ext[idx == 9u ? 0u : 1u] = ch;
                sk_hui.tc_ext[2] = 0;
            }
            sk_hui.dirty = 1;
        } else if (d1 == 0x4Au || d1 == 0x4Bu) {
            uint32_t bit = d1 - 0x4Au;                   /* 0: right (0x4A), 1: left (0x4B) */
            sk_hui.assign[1u - bit] = skh_7seg_char(d2);
            sk_hui.assign[2] = 0;
            if (d2 & 0x40u)
                sk_hui.assign_dot |= (uint8_t)(1u << bit);
            else
                sk_hui.assign_dot &= (uint8_t)~(1u << bit);
            sk_hui.dirty = 1;
        }
        return;
    }
    if ((st & 0xF0u) == 0x90u || (st & 0xF0u) == 0x80u) {
        uint32_t on = (st & 0xF0u) == 0x90u && d2;
        if (d1 < 8u) {
            sk_hui.rec[d1] = (uint8_t)on;
            sk_hui.dirty = 1;
        } else if (d1 < 0x10u) {
            sk_hui.solo[d1 - 8u] = (uint8_t)on;
            sk_hui.dirty = 1;
        } else if (d1 < 0x18u) {
            sk_hui.mute[d1 - 0x10u] = (uint8_t)on;
            sk_hui.dirty = 1;
        } else if (d1 < 0x20u) {
            sk_hui.sel[d1 - 0x18u] = (uint8_t)on;
            sk_hui.dirty = 1;
        } else if (d1 == MCU_N_PLAY) {
            sk_hui.playing = (uint8_t)on;
            sk_hui.dirty = 1;
        } else if (d1 == MCU_N_RECORD) {
            sk_hui.recording = (uint8_t)on;
            sk_hui.dirty = 1;
        } else if (d1 == MCU_N_BANK_L && on) {
            if (sk_hui.bank >= 8u)
                sk_hui.bank = (uint8_t)(sk_hui.bank - 8u);
            sk_hui.dirty = 1;
        } else if (d1 == MCU_N_BANK_R && on) {
            if (sk_hui.bank < 120u)
                sk_hui.bank = (uint8_t)(sk_hui.bank + 8u);
            sk_hui.dirty = 1;
        }
    }
}

static void sk_hui_poll(uint32_t pressed)
{
    static const uint8_t faddr[4] = {3, 0, 1, 2};
    /* ui_input's smk_side_buttons() consumes the hardware edge latch before this poll runs,
     * so derive the edges from the level: the FADER-bank nibble flip and the channel keys. */
    uint32_t i, e, base, down, xe;

    sk_surf_dispatch();
    base = sk_hui.nibble ? 4u : 0u;

    skh_hold(MCU_N_PLAY, (fm1_in.buttons >> panel.btn[B_PLAY]) & 1u, &skh_was_play);
    skh_hold(MCU_N_STOP, (fm1_in.buttons >> panel.btn[B_SAVE]) & 1u, &skh_was_stop);
    skh_hold(MCU_N_RECORD, (fm1_in.buttons >> panel.btn[B_REC]) & 1u, &skh_was_rec);
    skh_hold(MCU_N_REW, (fm1_in.buttons >> panel.btn[B_OCTDN]) & 1u, &skh_was_rew);
    skh_hold(MCU_N_FF, (fm1_in.buttons >> panel.btn[B_OCTUP]) & 1u, &skh_was_ff);

    down = smk_extra_down();
    xe = down & ~skh_extra_prev;
    skh_extra_prev = down;
    skh_hold(MCU_N_BANK_L, (down & (1u << MCU_X_LEFT)) != 0, &skh_was_bank_l);
    skh_hold(MCU_N_BANK_R, (down & (1u << MCU_X_RIGHT)) != 0, &skh_was_bank_r);

    if (xe & (1u << MCU_X_FADER)) {
        skh_touch_release_all();
        sk_hui.nibble ^= 1u;
        for (i = 0; i < 4u; i++)
            skh_fader_was[i] = -1;
        sk_hui.dirty = 1;
        ui_message(sk_hui.nibble ? "STRIPS 5-8" : "STRIPS 1-4");
    }
    if (xe & (1u << MCU_X_CHORD)) {
        skh_note(MCU_N_CH_L, 127u);
        skh_note(MCU_N_CH_L, 0);
    }
    if (xe & (1u << MCU_X_REPEAT)) {
        skh_note(MCU_N_CH_R, 127u);
        skh_note(MCU_N_CH_R, 0);
    }
    (void)pressed;

    for (i = 0; i < 4u; i++) {
        uint32_t s = base + i;
        skh_hold(MCU_N_SEL0 + s, smk_pad_down[i], &skh_was_sel[i]);
        skh_hold(MCU_N_MUTE0 + s, smk_pad_down[i + 4u], &skh_was_mute[i]);
        skh_hold(MCU_N_SOLO0 + s, smk_pad_down[i + 8u], &skh_was_solo[i]);
        skh_hold(MCU_N_REC0 + s, smk_pad_down[i + 12u], &skh_was_recb[i]);
    }

    for (e = 0; e < 8u; e++) {
        int32_t s = fm1_enc_take(e);
        uint32_t v;
        if (!s)
            continue;
        if (s > 0) {
            v = (uint32_t)(s > 63 ? 63 : s);
        } else {
            v = (uint32_t)(-s);
            if (v > 63u)
                v = 63u;
            v |= 0x40u;
        }
        skh_cc(MCU_CC_VPOT0 + e, v);
    }

    {
        static int16_t jog_prev = -1;
        int raw = smk_an[4];
        if (raw >= 0) {
            int d;
            if (jog_prev < 0)
                jog_prev = (int16_t)raw;
            d = raw - jog_prev;
            if (d > 8 || d < -8) {
                int step = d >> 3;
                uint32_t v;
                if (step > 63)
                    step = 63;
                if (step < -63)
                    step = -63;
                v = step >= 0 ? (uint32_t)step : (uint32_t)((-step) | 0x40u);
                skh_cc(MCU_CC_JOG, v);
                jog_prev = (int16_t)raw;
            }
        }
    }

    for (i = 0; i < 4u; i++) {
        int raw = smk_an[faddr[i]];
        uint32_t r10, v14, strip;
        if (raw < 0) {
            if (skh_touch_on[i] && (uint32_t)(fm1_ms - skh_touch_ms[i]) >= MCU_TOUCH_IDLE_MS) {
                skh_note(MCU_N_TOUCH0 + skh_touch_strip[i], 0);
                skh_touch_on[i] = 0;
            }
            continue;
        }
        r10 = raw > 1023 ? 1023u : (uint32_t)raw;
        if (skh_fader_was[i] >= 0) {
            int d = (int)r10 - (int)skh_fader_was[i];
            int db = skh_touch_on[i] ? 1 : 2;          /* ignore ±1 LSB jitter while idle; full 10-bit while moving */
            if (d < db && d > -db) {
                if (skh_touch_on[i] && (uint32_t)(fm1_ms - skh_touch_ms[i]) >= MCU_TOUCH_IDLE_MS) {
                    skh_note(MCU_N_TOUCH0 + skh_touch_strip[i], 0);
                    skh_touch_on[i] = 0;
                }
                continue;
            }
        }
        skh_fader_was[i] = (int16_t)r10;
        strip = base + i;
        if (!skh_touch_on[i]) {
            skh_touch_on[i] = 1;
            skh_touch_strip[i] = (uint8_t)strip;
            skh_note(MCU_N_TOUCH0 + strip, 127u);
        }
        skh_touch_ms[i] = fm1_ms;
        v14 = (r10 << 4) | (r10 >> 6);                 /* 10-bit ADC (0..1023) -> full 14-bit (0..16383) */
        sk_hui.fader[strip] = (uint8_t)(v14 >> 7);
        skh_pb(strip, v14);
        sk_hui.dirty = 1;
    }
}

static const sk_hui_t *sk_hui_state(void) { return &sk_hui; }
static void sk_hui_ack_dirty(void) { sk_hui.dirty = 0; }
