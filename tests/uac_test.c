/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion */
/* Host test of the USB audio input in src/usb.c (SKM_UAC):
 *   descriptors  the configuration parsed as a host does: lengths, interface and endpoint counts,
 *                class codes, the UAC1 chain (AC header collection, terminals, AS general, type I
 *                format: 44100 and 48000 Hz, the isochronous endpoint), the IADs; with and without
 *                CDC (-DT_CDC=0/1)
 *   rate         48 kHz (SKM_UAC_48K): SET_CUR picks 44100 / 48000 (the nearer), a change re-primes
 *   resampler    uac_tap48 (uac_fir.h): a 1 kHz tone keeps its amplitude and its frequency
 *                through the 44.1 -> 48 kHz polyphase FIR
 *   ring         uac_render_start / uac_tap (the audio ISR) against uac_packet (TIMER5): renders of 256
 *                frames at the I2S rate, as late as the load makes them, packets at 1 kHz: sizes 43..46,
 *                44.1 on average, every frame delivered in order, then an underrun (repeats), an
 *                overrun (drops, the ring never overfills) and a restart.
 * The SIE is never touched (uac_service and usb_poll are not called). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifndef HALF_FRAMES
#error "-DHALF_FRAMES=n (src/core.h; run_tests.sh passes it)"
#endif
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#define SKM_OTA 0
#define SKM_CDC T_CDC
#define SKM_UAC 1
#ifndef T_PLAY
#define T_PLAY 0
#endif
#define SKM_UAC_PLAY T_PLAY
#define SKM_AUDIO_IN T_PLAY          /* the input mixer the playback stream feeds (audio_in.c) */
static void fm1_delay_ms(uint32_t ms) { (void)ms; }
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"   /* SIE register macros (never touched here) */
#include "../firmware/src/audio_in.c"
#include "../firmware/src/usb.c"

static int fails;
static int check(const char *what, int ok)
{
    printf("%-64s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok)
        fails++;
    return ok;
}

static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }

/* ------------------------------------------------------------------ descriptors --- */
static void test_descriptors(void)
{
    const uint8_t *c = CFG_DESC;
    uint32_t total = le16(c + 2), n = sizeof CFG_DESC, off, nif = 0, i;
    int lens_ok = 1, eps_ok = 1, ac_ok = 0, it_ok = 0, ot_ok = 0, asg_ok = 0, fmt_ok = 0, iso_ok = 0, csep_ok = 0;
    int it2_ok = 0, ot2_ok = 0, asg2_ok = 0, iso_out_ok = 0;
    int alt0_ok = 0, iad_ok = 1, midi_ok = 0, dup_ok = 1, coll_ok = 0;
    uint8_t seen_if[16] = {0}, if_class[16] = {0}, if_sub[16] = {0};
    int cur_if = -1, cur_alt = -1, cur_neps = 0, got_eps = 0, ac_len_left = -1, ac_total = 0, ac_wt = -1;
    uint8_t coll[8], ncoll = 0, iad_n = 0;
    uint32_t ep_seen[32] = {0};
    char name[96];

    check("device descriptor: 18 bytes, type 1, EP0 64", DEV_DESC[0] == 18 && DEV_DESC[1] == 1 && DEV_DESC[7] == 64);
    check("bcdDevice bumped for the audio input, 48 kHz and the MIDI-last order (x.1x)",
          (DEV_DESC[12] & 0xF0u) == 0x10u && DEV_DESC[12] == (uint8_t)(0x1C + (T_PLAY ? 2 : 0) + (T_CDC ? 1 : 0)) &&
              DEV_DESC[13] == 3);
    check(T_CDC ? "device class misc / IAD (EF 02 01)" : "device class 0 (per interface)",
          T_CDC ? DEV_DESC[4] == 0xEF && DEV_DESC[5] == 2 && DEV_DESC[6] == 1 : DEV_DESC[4] == 0);
    check("configuration: type 2, wTotalLength = the bytes sent", c[1] == 2 && total == n);

    for (off = 0; off < n;) {
        const uint8_t *d = c + off;
        if (d[0] < 2 || off + d[0] > n) {
            lens_ok = 0;
            break;
        }
        if (ac_len_left > 0 && d[1] == 0x24) {
            ac_total += d[0];
            ac_len_left -= d[0];
        } else if (ac_len_left > 0) {
            ac_len_left = -2;                          /* the CS AC block ended early */
        }
        switch (d[1]) {
        case 0x0B:                                     /* IAD */
            iad_n++;
            if (d[0] != 8 || d[2] + d[3] > 16)
                iad_ok = 0;
            if (iad_n == 1 && !(d[2] == 0 && d[3] == (T_PLAY ? 4 : 3) && d[4] == 1))
                iad_ok = 0;                            /* audio: IF 0..2 (0..3 with playback) */
            if (iad_n == 2 && !(d[2] == (T_PLAY ? 4 : 3) && d[3] == 2 && d[4] == 2))
                iad_ok = 0;                            /* CDC: IF 3..4 (4..5 with playback) */
            break;
        case 4:
            if (cur_if >= 0 && got_eps != cur_neps)
                eps_ok = 0;
            cur_if = d[2];
            cur_alt = d[3];
            cur_neps = d[4];
            got_eps = 0;
            if (cur_if < 16) {
                if (!seen_if[cur_if])
                    nif++;
                seen_if[cur_if] = 1;
                if_class[cur_if] = d[5];
                if_sub[cur_if] = d[6];
            }
            if (d[5] == 1 && d[6] == 2 && cur_alt == 0 && d[4] == 0)
                alt0_ok = 1;
            break;
        case 5:
            got_eps++;
            if (d[2] == 0x84) {
                iso_ok = d[0] == 9 && d[3] == 0x05 && le16(d + 4) == UA_MAXF * 4u && le16(d + 4) <= 1023u &&
                         d[6] == 1 && cur_alt == 1 && if_sub[cur_if] == 2;
            }
            if (d[2] == 0x04) {
                iso_out_ok = d[0] == 9 && d[3] == 0x05 && le16(d + 4) == UA_MAXF * 4u && le16(d + 4) <= 1023u &&
                             d[6] == 1 && cur_alt == 1 && if_sub[cur_if] == 2;
            }
            if ((d[2] == 0x01 || d[2] == 0x81) && d[3] == 2 && if_sub[cur_if] == 3)
                midi_ok++;
            if (ep_seen[(d[2] & 15u) + (d[2] >> 7) * 16u]++)
                dup_ok = 0;                            /* each address once (no alt shares one here) */
            break;
        case 0x24:
            if (if_class[cur_if] == 1 && if_sub[cur_if] == 1) {      /* audio control */
                if (d[2] == 1) {
                    ac_ok = d[0] == 8u + d[7] && le16(d + 3) == 0x0100u;
                    ac_len_left = ac_wt = (int)le16(d + 5);
                    ac_total = 0;
                    ac_len_left -= d[0];
                    ac_total += d[0];
                    ncoll = d[7];
                    for (i = 0; i < ncoll && i < sizeof coll; i++)
                        coll[i] = d[8 + i];
                } else if (d[2] == 2) {
                    if (d[3] == 1)
                        it_ok = d[0] == 12 && d[7] == 2 && le16(d + 8) == 3u && le16(d + 4) != 0x0101u;
                    else if (d[3] == 3)                        /* (playback: USB streaming in) */
                        it2_ok = d[0] == 12 && d[7] == 2 && le16(d + 8) == 3u && le16(d + 4) == 0x0101u;
                } else if (d[2] == 3) {
                    if (d[3] == 2)
                        ot_ok = d[0] == 9 && le16(d + 4) == 0x0101u && d[7] == 1;
                    else if (d[3] == 4)                        /* (playback: speaker, from 3) */
                        ot2_ok = d[0] == 9 && le16(d + 4) == 0x0103u && d[7] == 3;
                }
            } else if (if_class[cur_if] == 1 && if_sub[cur_if] == 2) {   /* audio streaming */
                if (d[2] == 1) {
                    if (d[3] == 2)
                        asg_ok = d[0] == 7 && d[3] == 2 && le16(d + 5) == 1u;
                    else if (d[3] == 3)
                        asg2_ok = d[0] == 7 && le16(d + 5) == 1u;
                } else if (d[2] == 2) {
                    const int ok = d[0] == 14 && d[3] == 1 && d[4] == 2 && d[5] == 2 && d[6] == 16 && d[7] == 2 &&
                                   (d[8] | d[9] << 8 | d[10] << 16) == 44100 &&
                                   (d[11] | d[12] << 8 | d[13] << 16) == 48000;
                    if (!ok)
                        fmt_ok = -1;                   /* one bad format fails the check below */
                    else
                        fmt_ok++;
                }
            }
            break;
        case 0x25:
            if (d[2] == 1 && if_sub[cur_if] == 2)
                csep_ok = d[0] == 7 && (d[3] & 1u);
            break;
        }
        off += d[0];
    }
    if (cur_if >= 0 && got_eps != cur_neps)
        eps_ok = 0;
    coll_ok = ncoll == (T_PLAY ? 3u : 2u);
    for (i = 0; i < ncoll && i < sizeof coll; i++) {
        if (coll[i] >= 16 || if_class[coll[i]] != 1 || (if_sub[coll[i]] != 2 && if_sub[coll[i]] != 3))
            coll_ok = 0;
        if (i + 1u == ncoll ? if_sub[coll[i]] != 3 : if_sub[coll[i]] != 2)   /* streaming first, MIDI last (#67) */
            coll_ok = 0;
    }

    check("descriptor lengths add up to wTotalLength", lens_ok && off == n);
    check("bNumInterfaces = the interfaces present",
          c[4] == nif && nif == (uint32_t)(T_CDC ? 5 : 3) + (T_PLAY ? 1u : 0u));
    check("each interface setting has bNumEndpoints endpoints", eps_ok);
    check("endpoint addresses unique", dup_ok);
    check("AC header: UAC 1.00, length 8 + collection", ac_ok);
    check("AC header wTotalLength = the class-specific AC descriptors", ac_len_left == 0 && ac_total == ac_wt);
    check("AC collection: the audio streaming interfaces then MIDI last (#67)", coll_ok);
    check("input terminal 1: 2 ch, L R, not USB streaming", it_ok);
    check("output terminal 2: USB streaming, source 1", ot_ok);
    if (T_PLAY) {
        check("playback: input terminal 3 is USB streaming, 2 ch L R", it2_ok);
        check("playback: output terminal 4 is the speaker, source 3", ot2_ok);
        check("playback: AS general, terminal 3, PCM", asg2_ok);
    }
    check("AS alt 0 has no endpoint", alt0_ok);
    check("AS general: terminal 2, PCM", asg_ok);
    check("type I format: 2 ch, 2-byte subframe, 16 bit, 44100 + 48000 Hz",
          fmt_ok == (T_PLAY ? 2 : 1));
    check("EP 0x84: isochronous async, 184 B (46 frames), every frame, alt 1", iso_ok);
    if (T_PLAY)
        check("EP 0x04: isochronous async OUT, 184 B (46 frames), every frame, alt 1", iso_out_ok);
    check("CS endpoint: sampling frequency control", csep_ok);
    check("MIDI bulk endpoints 0x01 / 0x81 unchanged", midi_ok == 2);
    snprintf(name, sizeof name, "IADs: %s", T_CDC ? "audio IF 0-2, CDC IF 3-4" : "none");
    check(name, iad_ok && iad_n == (T_CDC ? 2 : 0));
}

/* --------------------------------------------------------------------- the rate --- */
#if SKM_UAC_48K
static void test_rate(void)
{
    static const struct { uint32_t hz; uint8_t r48; } T[] = {
        {44100, 0}, {48000, 1}, {44100, 0}, {32000, 0}, {46049, 0}, {46050, 1}, {96000, 1}, {0, 0}};
    uint32_t i, ok = 1;
    memset(&uac, 0, sizeof uac);
    for (i = 0; i < sizeof T / sizeof T[0]; i++) {
        uac.go = 1;
        uac.pkts = 7;
        uac_rate_set(T[i].hz);
        ok &= uac.r48 == T[i].r48;
        if (i && T[i].r48 != T[i - 1].r48)
            ok &= !uac.go && !uac.pkts;                 /* a change restarts the stream */
        else if (i)
            ok &= uac.go && uac.pkts == 7;              /* the same rate again: nothing happens */
    }
    check("SET_CUR: 44100 / 48000, the nearer of the two; a change re-primes", ok);
}

/* --------------------------------------------------------------- the resampler --- */
/* uac_tap at 48 kHz with the ring primed for it: a 1 kHz sine goes in (44.1 kHz frames), the ring's
 * 48 kHz frames come out. The FIR is linear-phase, so the tone keeps its amplitude, and the output
 * must still be 1 kHz: that checks the 160/147 ratio and the phase accumulator, the parts of
 * uac_tap48 that a typo would break. The taps themselves come from tools/gen_uac_fir.py. */
static void rs_reset(void)
{
    memset(&uac, 0, sizeof uac);
    memset(&rs, 0, sizeof rs);
    usb.config = 1;
    uac.feed = 1;
    uac.ring48 = uac.r48 = 1;
    ua_w = ua_r = 0;
}

static void rs_block(const int32_t *in, uint32_t n)
{
    static int32_t in24[2 * 256];                       /* uac_tap takes 24-bit samples, as the I2S */
    uint32_t i;
    for (i = 0; i < 2u * n; i++)
        in24[i] = in[i] * 256;
    uac_tap(in24, n);
}

static void test_resampler(void)
{
    static int32_t in[2 * 128];
    uint32_t i, b, k = 0, cnt = 0, cross = 0;
    int32_t prev = 0;
    double s = 0;
    rs_reset();
    for (b = 0; b < 96u; b++) {
        for (i = 0; i < 128u; i++, k++) {
            int32_t v = (int32_t)(10000.0 * sin(2 * M_PI * 1000.0 * k / 44100.0));
            in[2u * i] = in[2u * i + 1u] = v;
        }
        rs_block(in, 128);
        while (ua_r != ua_w) {
            int16_t y = (int16_t)ua_ring[ua_r++ & (UA_N - 1u)];
            if (b > 8u) {                              /* skip the FIR's start-up transient */
                s += (double)y * y;
                if ((y >= 0) != (prev >= 0))
                    cross++;
                cnt++;
            }
            prev = y;
        }
    }
    /* mean square of a 10,000 sine: 5e7; +-10 % covers the 16-bit rounding and the phase mix */
    check("resampler: 1 kHz keeps its amplitude (44.1 -> 48 kHz)", s / cnt > 45e6 && s / cnt < 55e6);
    /* the zero crossings over `cnt` 48 kHz frames: 2 per 1 kHz period */
    check("resampler: the output is still 1 kHz (the 160/147 ratio)", cross >= cnt * 2e3 / 48000 * 0.97 &&
          cross <= cnt * 2e3 / 48000 * 1.03 + 1);
    /* leave the ring as a fresh stream finds it (test_ring asserts on ua_w) */
    ua_w = ua_r = 0;
    memset(&uac, 0, sizeof uac);
    memset(&rs, 0, sizeof rs);
}
#endif

/* --------------------------------------------------------------------- the ring --- */
/* time in ns. The producer renders HALF_FRAMES frames at FS_DEV, a render taking `rend` ns in
 * HALF_FRAMES / 32 blocks of 32 (the samples count up: L = n, R = ~n, so the order can be checked); the consumer
 * takes one packet per ms. */
#define FS_DEV 44117.6
static uint32_t prod_n, cons_n, cons_bad, cons_rep, cons_zero, sizes[64], npk;
static uint32_t last_frame;
static int32_t blk[64];

static void render_block(void)
{
    uint32_t i;
    for (i = 0; i < 32u; i++, prod_n++) {
        blk[2 * i] = (int16_t)prod_n;
        blk[2 * i + 1] = (int16_t)~prod_n;
    }
    uac_tap(blk, 32);
}

static void take_packet(void)
{
    uint32_t d[UA_MAXF + 2], n = uac_packet(d), i;
    sizes[n]++;
    npk++;
    for (i = 0; i < n; i++) {
        uint16_t l = (uint16_t)d[i], r = (uint16_t)(d[i] >> 16);
        if (d[i] == 0 && !uac.go) {
            cons_zero++;
            continue;
        }
        if ((uint16_t)~l != r) {
            if (d[i] == 0) {                           /* primed silence ahead of the first render */
                cons_zero++;
                continue;
            }
            cons_bad++;
            continue;
        }
        if (cons_n && l == (uint16_t)last_frame)
            cons_rep++;                                 /* a repeated frame (underrun) */
        else if (cons_n && l != (uint16_t)(last_frame + 1u))
            cons_bad++;
        last_frame = l;
        cons_n++;
    }
}

/* run for `ms`; renders take `rend_ns` (or vary with the load when 0); consumer / producer can be paused */
static uint64_t now_ns, next_half, next_pkt;
static uint32_t blocks_left;
static uint64_t next_block, rend_len;
static uint32_t lcg = 12345;
/* render times: 7 % .. 85 % of a half (the overload shedding starts above 85 %) */
#define REND_MIN ((uint64_t)(HALF_FRAMES * 1e9 / FS_DEV * 0.07))
#define REND_MAX ((uint64_t)(HALF_FRAMES * 1e9 / FS_DEV * 0.85))

static void run(uint32_t ms, uint64_t rend_ns, int produce, int consume)
{
    uint64_t end = now_ns + (uint64_t)ms * 1000000u;
    while (now_ns < end) {
        uint64_t t = end;
        if (next_half < t)
            t = next_half;
        if (blocks_left && next_block < t)
            t = next_block;
        if (next_pkt < t)
            t = next_pkt;
        now_ns = t;
        if (now_ns >= end)
            break;
        if (now_ns == next_half) {
            next_half += (uint64_t)((double)HALF_FRAMES / FS_DEV * 1e9);
            if (produce) {
                lcg = lcg * 1103515245u + 12345u;
                rend_len = rend_ns ? rend_ns : REND_MIN + (lcg >> 8) % (REND_MAX - REND_MIN);
                uac_render_start();
                blocks_left = HALF_FRAMES / 32u;
                next_block = now_ns + rend_len / blocks_left;
            }
        } else if (blocks_left && now_ns == next_block) {
            render_block();
            blocks_left--;
            next_block += rend_len / (HALF_FRAMES / 32u);
        } else if (now_ns == next_pkt) {
            lcg = lcg * 1103515245u + 12345u;
            next_pkt = (now_ns / 1000000u + 1u) * 1000000u + (lcg >> 8) % 500000u;   /* in the next frame */
            if (consume)
                take_packet();
        }
    }
}

static void test_ring(void)
{
    uint32_t i, sum, base_n, base_p;
    char s[120];
    usb.config = 1;
    memset(&uac, 0, sizeof uac);
    uac_stream(1);
    next_half = 300000;
    next_pkt = 1000000;
    run(3, 0, 1, 1);                                    /* alt 1 set: no IN token yet */
    check("not fed before the host reads (no overruns while it waits)", uac.overruns == 0 && ua_w == 0);
    uac.flowing = 1;                                    /* (uac_service: the first packet went) */
    run(2000, 0, 1, 1);
    memset(sizes, 0, sizeof sizes);
    npk = 0;
    base_n = cons_n;
    base_p = uac.underruns + uac.overruns;
    run(10000, 0, 1, 1);
    for (i = sum = 0; i < 64u; i++)
        sum += sizes[i] * i;
    snprintf(s, sizeof s, "10 s, random render times: sizes 43..46 (44:%u 45:%u 46:%u 43:%u)", sizes[44], sizes[45],
             sizes[46], sizes[43]);
    check(s, sizes[44] + sizes[45] + sizes[46] + sizes[43] == npk);
    snprintf(s, sizeof s, "  mean packet %.4f frames (I2S %.1f Hz)", (double)sum / npk, FS_DEV);
    check(s, (double)sum / npk > 44.05 && (double)sum / npk < 44.2);
    check("  every frame once, in order; no underrun / overrun", cons_bad == 0 && cons_rep == 0 &&
          uac.underruns + uac.overruns == base_p && cons_n - base_n == sum);
    snprintf(s, sizeof s, "  fill at render start stays %u..%u (band %u..%u)", uac.fill_lo, uac.fill_hi, UA_LO, UA_HI);
    check(s, uac.fill_lo >= 46u && uac.fill_hi + HALF_FRAMES <= UA_N);
    memset(sizes, 0, sizeof sizes);
    npk = 0;
    for (i = 0; i < 1000u; i++) {                      /* 1000 frames worst case: renders of 85 % */
        run(1, REND_MAX, 1, 1);
    }
    for (i = sum = 0; i < 64u; i++)
        sum += sizes[i] * i;
    snprintf(s, sizeof s, "1000 packets, %.1f ms renders: mean %.3f, no glitch", REND_MAX / 1e6, (double)sum / npk);
    check(s, (double)sum / npk > 44.0 && (double)sum / npk < 44.25 && cons_bad == 0 && cons_rep == 0 &&
          uac.underruns + uac.overruns == base_p);

    base_p = uac.underruns;
    run(30, 0, 0, 1);                                   /* the render stops (a crash would; a stuck ISR) */
    check("producer stopped 30 ms: underruns counted, packets keep their size", uac.underruns > base_p &&
          cons_bad == 0);
    check("  the empty ring repeats the last frame", cons_rep > 0);
    base_p = uac.overruns;
    run(40, 0, 1, 0);                                   /* the consumer stops (flowing still 1) */
    check("consumer stopped 40 ms: overruns counted, the ring never overfills", uac.overruns > base_p &&
          ua_w - ua_r <= UA_N);
    uac_stream(0);
    run(10, 0, 1, 1);
    check("alt 0: nothing fed, nothing taken", ua_w - ua_r <= UA_N && !uac.feed);
    uac_stream(1);
    uac.flowing = 1;
    cons_n = 0;
    cons_bad = cons_rep = 0;
    base_p = uac.underruns + uac.overruns;
    run(3000, 0, 1, 1);
    check("restart: primed again, in order, no glitch", cons_n > 3000u * 44u && cons_bad == 0 && cons_rep == 0 &&
          uac.underruns + uac.overruns == base_p);
}

#if SKM_UAC_PLAY
/* ------------------------------------------------------------- the input mix --- */
/* audio_in.c: what the playback endpoint delivers, summed into the master block at -6 dB, and the drift /
 * underrun behaviour the audio ISR relies on (no allocation, no wait, never a stall). */
static void test_input_mix(void)
{
    int32_t out[64];
    int16_t lr[32];
    uint32_t packed[32], i, k, base;
    int ok;

    skm_in_reset();
    for (i = 0; i < 64u; i++)
        out[i] = 0;
    skm_in_mix(out, 32);                               /* nothing written yet: silence, no touch */
    ok = 1;
    for (i = 0; i < 64u; i++)
        ok &= out[i] == 0;
    check("mix: nothing written leaves the block alone", ok);

    for (i = 0; i < 32u; i++) {                        /* +1000 L, -2000 R */
        lr[2u * i] = 1000;
        lr[2u * i + 1] = -2000;
    }
    check("put: 32 frames accepted", skm_in_put(lr, 32) == 1);
    for (i = 0; i < 64u; i++)
        out[i] = 100;
    skm_in_mix(out, 32);
    ok = 1;
    for (i = 0; i < 32u; i++)
        ok &= out[2u * i] == 100 + ((1000 * IN_GAIN) >> 15) &&
              out[2u * i + 1u] == 100 + ((-2000 * IN_GAIN) >> 15);
    check("mix: -6 dB of each frame, on top of the master", ok);
    check("  the gain is exactly -6 dB (0.5)", ((30000 * IN_GAIN) >> 15) == 15000);

    /* a short block: what the ring holds, then the last frame held (a slip of the codec clock) */
    skm_in_reset();
    for (i = 0; i < 20u; i++)
        packed[i] = (uint32_t)(i * 2u);                 /* frame i -> i after the -6 dB */
    skm_in_put_packed(packed, 20u);
    for (i = 0; i < 64u; i++)
        out[i] = 0;
    skm_in_mix(out, 32);
    ok = 1;
    for (i = 0; i < 20u; i++)
        ok &= out[2u * i] == (int32_t)i;
    for (; i < 32u; i++)
        ok &= out[2u * i] == 19;
    check("mix: a short block holds the last frame", ok && in_stat.underruns == 1);
    skm_in_reset();
    for (i = 0; i < 64u; i++)
        out[i] = 0;
    skm_in_mix(out, 32);
    check("reset: silence again", out[0] == 0 && out[63] == 0);

    for (i = 0; i < 32u; i++)                          /* the SIE's format: L | R << 16 */
        packed[i] = (uint32_t)(uint16_t)(int16_t)(i + 1) | (uint32_t)(uint16_t)(int16_t)(-(int16_t)(i + 1)) << 16;
    skm_in_reset();
    check("put_packed: the playback packets", skm_in_put_packed(packed, 32) == 1);
    for (i = 0; i < 64u; i++)
        out[i] = 0;
    skm_in_mix(out, 32);
    ok = 1;
    for (i = 0; i < 32u; i++)
        ok &= out[2u * i] == (((int32_t)(i + 1) * IN_GAIN) >> 15) &&
              out[2u * i + 1u] == ((-(int32_t)(i + 1) * IN_GAIN) >> 15);
    check("  unpacked L R in order", ok);

    /* drift: the host is ahead -> the oldest frames are dropped, then the mix stays in its band */
    skm_in_reset();
    base = in_r;
    for (i = 0; i < IN_N; i += 32u) {
        for (k = 0; k < 32u; k++)
            packed[k] = i + k;
        if (!skm_in_put_packed(packed, 32u))
            break;
    }
    for (i = 0; i < 64u; i++)
        out[i] = 0;
    skm_in_mix(out, 32);
    check("drift: a full ring is trimmed to the target, oldest first",
          in_r == base + IN_N - IN_TARGET + 32u && out[0] == (((int32_t)(IN_N - IN_TARGET)) * IN_GAIN) >> 15 &&
              out[2] == (((int32_t)(IN_N - IN_TARGET + 1u)) * IN_GAIN) >> 15);

    /* a stopped stream: the ring empties, the next mix is silence and the one after does not hold a DC frame */
    skm_in_reset();
    skm_in_put(lr, 32);
    skm_in_mix(out, 32);
    skm_in_mix(out, 32);                               /* empty: in_on cleared */
    for (i = 0; i < 64u; i++)
        out[i] = 0;
    skm_in_mix(out, 32);
    check("a stopped stream goes silent (no held DC frame)", out[0] == 0 && !in_on);
}
#endif

int main(void)
{
    printf("-- USB audio input, CDC %s, playback %s\n", T_CDC ? "on" : "off", T_PLAY ? "on" : "off");
    test_descriptors();
#if SKM_UAC_48K
    test_rate();
    test_resampler();
#endif
    test_ring();
#if SKM_UAC_PLAY
    test_input_mix();
#endif
    printf(fails ? "UAC TEST FAILED (%d)\n" : "uac: all ok\n", fails);
    return fails != 0;
}
