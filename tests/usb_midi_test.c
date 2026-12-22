/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion */
/* Host test of the USB-MIDI cable routing in firmware/src/usb.c, four cables (SK_MIDI_PORTS=4: 0 performance,
 * 1 Live, 2 MCU, 3 the plugin link). usb_desc_test.c already checks the descriptors and the update path through
 * EP1 OUT; sk_surf_test.c already checks the dispatcher that drains the surface ring. Here, what is between
 * them: midi_in_event as ep1_take feeds it the wire packets.
 *   ROUTING  cable 0 -> the MIDI ring (source USB), cables 1 and 2 -> the surface ring, cable 3 notes and
 *            cables above 3 dropped, the events of one packet routed one by one.
 *   SYSEX    cable 3 assembly across CIN 4..7 packets, a channel message aborting an unfinished frame
 *            (a split soft key is not seen), realtime not aborting it.
 *   FILTER   the cable-0 packet checks: a CIN/status mismatch, a data byte with bit 7, system common.
 *   PRESSURE EP1 ROOM: 8 slots stay free for TRS, a 16-event packet is NAKed with 23 free and retried. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#define HALF_FRAMES 128
#define SKM_OTA 0                                   /* the loader's frame ring is usb_desc_test's */
#define SKM_CDC 0
#define SKM_UAC 0
#define SKM_USB_LAYOUT 0
#define SKM_CDC_DEFAULT 0
#define SK_MIDI_PORTS 4
static void fm1_delay_ms(uint32_t ms) { (void)ms; }
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"   /* SIE register macros (never touched here) */
#include "../firmware/src/usb.c"

static int fails;
static void check(const char *what, int ok)
{
    printf("%-72s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok)
        fails++;
}

/* one USB-MIDI event as the wire spells it: cable nibble, CIN, then the three bytes */
static uint32_t ev(uint32_t cable, uint32_t cin, uint32_t b0, uint32_t b1, uint32_t b2)
{
    return (cable << 4) | cin | (b0 << 8) | (b1 << 16) | (b2 << 24);
}

/* one packet through ep1_take, as usb_poll hands it the EP1 OUT data */
static int feed(uint32_t pkt)
{
    uint8_t b[4];
    b[0] = (uint8_t)pkt;
    b[1] = (uint8_t)(pkt >> 8);
    b[2] = (uint8_t)(pkt >> 16);
    b[3] = (uint8_t)(pkt >> 24);
    return ep1_take(b, 4);
}

static uint32_t used(void) { return mi_w - mi_r; }

int main(void)
{
    uint32_t p, before, i;
    static const uint8_t LINK[9] = {0xF0, 0x7D, 0x53, 0x4B, 0x53, 0x01, 38, 100, 0xF7};
    uint8_t burst[64];

    /* ---- ROUTING --------------------------------------------------------- */
    feed(ev(0u, 9u, 0x90u, 36u, 100u));
    check("cable 0 note on -> the MIDI ring, source USB",
          used() == 1u && midi_in_q[mi_r % MQ] == ev(0u, 9u, 0x90u, 36u, 100u) &&
          midi_in_source[mi_r % MQ] == 1u);
    check("cable 1 -> the surface ring, not the MIDI ring",
          feed(ev(1u, 11u, 0xB0u, 7u, 100u)) && used() == 1u && usb_surf_pop(&p) &&
          p == ev(1u, 11u, 0xB0u, 7u, 100u));
    check("cable 2 -> the surface ring",
          feed(ev(2u, 14u, 0xE2u, 0u, 64u)) && used() == 1u && usb_surf_pop(&p) &&
          p == ev(2u, 14u, 0xE2u, 0u, 64u));
    check("cable 3: a note is dropped (the link is SysEx only)",
          feed(ev(3u, 9u, 0x90u, 38u, 100u)) && used() == 1u && !usb_surf_pop(&p));
    check("cable 4: above the four cables, dropped",
          feed(ev(4u, 9u, 0x90u, 39u, 100u)) && used() == 1u);

    /* one packet, two events: each routed by its own cable nibble */
    {
        uint8_t two[8] = {0x09u, 0x90u, 40u, 1u, 0x1Bu, 0xB1u, 8u, 2u};   /* cable 0 note, cable 1 CC */
        check("a packet routes event by event (cable 0 note, cable 1 CC)",
              ep1_take(two, sizeof two) && used() == 2u && usb_surf_pop(&p) &&
              p == ev(1u, 11u, 0xB1u, 8u, 2u));
    }

    /* ---- SYSEX ----------------------------------------------------------- */
    feed(ev(3u, 4u, LINK[0], LINK[1], LINK[2]));
    feed(ev(3u, 4u, LINK[3], LINK[4], LINK[5]));
    feed(ev(3u, 7u, LINK[6], LINK[7], LINK[8]));
    check("cable 3 SysEx assembled across CIN 4, 4, 7 packets",
          usb.sx_len == 9u && !memcmp(usb.sysex, LINK, 9u) && !usb.sx_on && used() == 2u);

    feed(ev(3u, 4u, 0xF0u, 0x22u, 0x24u));
    feed(ev(0u, 9u, 0x90u, 41u, 1u));                 /* a channel message ends SysEx */
    check("a channel message aborts the unfinished frame", !usb.sx_on);
    feed(ev(3u, 7u, 0x35u, 0x7Du, 0xF7u));
    check("the aborted frame's tail is ignored: the split soft key is not seen", !usb.uboot_req);

    feed(ev(3u, 4u, 0xF0u, 0x22u, 0x24u));
    feed(ev(0u, 15u, 0xF8u, 0u, 0u));                 /* realtime may occur anywhere in SysEx */
    feed(ev(3u, 7u, 0x35u, 0x7Du, 0xF7u));
    check("realtime mid-SysEx does not abort: the soft key is seen", usb.uboot_req == 1u);

    /* ---- FILTER: the cable-0 packet checks -------------------------------- */
    before = used();
    feed(ev(0u, 9u, 0x80u, 36u, 100u));               /* CIN 9 with a note-off status */
    feed(ev(0u, 9u, 0x90u, 36u, 0x80u));              /* a data byte with bit 7 set */
    feed(ev(0u, 3u, 0xF2u, 0u, 0u));                  /* system common: not for the synth ring */
    check("malformed / system-common cable-0 packets are dropped", used() == before);
    before = used();
    feed(ev(0u, 12u, 0xC0u, 5u, 99u));                /* program change: d2 is don't-care */
    check("CIN C program change is taken (its second data byte is ignored)",
          used() == before + 1u && midi_in_q[(mi_w - 1u) % MQ] == ev(0u, 12u, 0xC0u, 5u, 99u));
    feed(ev(0u, 15u, 0xF8u, 0u, 0u));
    check("realtime -> 0F F8 in the ring", midi_in_q[(mi_w - 1u) % MQ] == (0xFu | 0xF8u << 8));

    /* ---- PRESSURE: EP1 ROOM ----------------------------------------------- */
    mi_r = mi_w = 0;
    for (i = 0; i < 16u; i++) {                       /* a full 16-event packet */
        burst[4u * i] = 0x09u;
        burst[4u * i + 1u] = 0x90u;
        burst[4u * i + 2u] = (uint8_t)i;
        burst[4u * i + 3u] = 64u;
    }
    for (i = 0; i < 41u; i++)                         /* 41 events: 23 slots left */
        feed(ev(0u, 9u, 0x90u, i & 127u, 1u));
    check("the ring takes events up to 41 used (8 slots stay for TRS)", used() == 41u);
    check("a 16-event packet is NAKed with 23 free: nothing lands, it stays",
          !ep1_take(burst, 64u) && mi_w == 41u);
    mi_r++;                                          /* the audio ISR drains one */
    check("one slot drained: the same packet is taken, 16 in",
          ep1_take(burst, 64u) && mi_w == 57u && used() == 56u);
    mi_r = mi_w;

    /* ---- the surface ring drops at 64, never over the reader --------------- */
    usb_surf_r = usb_surf_w;
    for (i = 0; i < 64u; i++)
        feed(ev(1u, 9u, 0x90u, i, 1u));
    feed(ev(1u, 9u, 0x90u, 100u, 1u));
    check("the surface ring holds 64, the 65th is dropped",
          usb_surf_w - usb_surf_r == 64u && usb_surf_pop(&p) && p == ev(1u, 9u, 0x90u, 0u, 1u));

    /* ---- OUTBOUND: cable nibbles on midi_out_event ------------------------ */
    usb.config = 1;
    mo_r = mo_w = 0;
    midi_out_event(ev(0u, 9u, 0x90u, 60u, 100u));
    midi_out_event(ev(1u, 11u, 0xB0u, 41u, 64u));
    midi_out_event(ev(2u, 14u, 0xE0u, 0u, 64u));
    midi_out_event(ev(3u, 4u, 0xF0u, 0x7Du, 0x53u));
    check("outbound: midi_out_event preserves cable nibbles 0/1/2/3",
          mo_w - mo_r == 4u &&
          ((midi_out_q[(mo_r + 0u) % MQ] >> 4) & 0xFu) == 0u &&
          ((midi_out_q[(mo_r + 1u) % MQ] >> 4) & 0xFu) == 1u &&
          ((midi_out_q[(mo_r + 2u) % MQ] >> 4) & 0xFu) == 2u &&
          ((midi_out_q[(mo_r + 3u) % MQ] >> 4) & 0xFu) == 3u);

    printf(fails ? "USB MIDI TEST FAILED (%d)\n" : "usb_midi: all ok\n", fails);
    return fails != 0;
}
