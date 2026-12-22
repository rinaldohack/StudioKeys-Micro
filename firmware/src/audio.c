/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion */
/* I2S output (ALNK0 -> external codec) and the
 * audio ISR: per half buffer, blocks of CTL samples: mix_block (fx.c: events ->
 * each synth part -> dist -> level / pan -> sends -> buses -> master) -> 24-bit stereo. */
/* registers: hal/fm1_audio.h */
#define HALF_WORDS (HALF_FRAMES * 2u)
#define DAC_TICKS 544u            /* TIMER4 ticks per I2S frame: 24 MHz / 544 = 44,117.6 Hz, not 44,100 -
                                   * audio.c measures what it really is (skm_rate.h, pitch lock) */
#define CPU_AVG (4096u / HALF_FRAMES)   /* halves the load meter averages: ~93 ms whatever the half */
#define OUT_SHIFT 7               /* Q15 -> 24-bit, -6 dBFS ceiling (M0f ran clean at -18 dBFS) */

static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));

/* diagnostics, kept across resets and UBOOT entry: read with `fm1t memr` */
#define DBG_MAGIC 0x44424731u                       /* "DBG1" */
struct skm_dbg {
    uint32_t magic, halves, max_us, nested, in_audio, late, timer_irqs, ui_frames;
    uint32_t last_us, cpu_q8, boots;
    uint32_t stage, page, home;           /* where the main loop is (breadcrumbs) */
    uint32_t prev_stage, prev_page, prev_home, prev_rst, prev_frames;   /* as found at boot */
} skm_dbg __attribute__((section(".noinit")));
static volatile uint32_t audio_halves, audio_max_us;
static volatile uint32_t t5_nested_ticks;              /* TIMER4 ticks TIMER5 spent nested in this ISR (main.c) */
static uint32_t audio_cpu_rem;                         /* keep the fractional IIR step: no low-load bias */

/* Output rate (skm_rate.h): the I2S frame clock is an integer divider of the audio clock - 24 MHz / 544
 * = 44,117.647 Hz as this board runs it (the same number as the SDK's PLL 192 MHz / 17 / 256), not the
 * tables' 44,100. Measure the halves the DMA really delivers against TIMER4 (the same crystal, so the
 * ratio holds whatever the crystal's own tolerance) and scale the pitch increments by FS / measured
 * (dsp.c tuned_inc): the hardware then plays the frequencies the VST plays instead of 0.69 cent sharp.
 *
 * Why marks and not a window: one half is HALF_FRAMES (128) frames = 2.9 ms, so counting halves over a
 * few seconds quantizes the rate by (one half / window) - 725 ppm over 4 s, twice the error being
 * corrected. The ISR instead stamps every RATE_MARK_H-th half (and the TIMER4 tick at its entry), and
 * the main loop takes two stamps: the frame count between them is exact (the same number of halves) and
 * the span is ~6 s, so only ISR-entry jitter remains (tens of us -> tens of ppm, below the trim's own
 * 15 ppm step). A span in which the ISR fell behind (skm_dbg.late) reads low: it is dropped, as is
 * anything outside 40..48 kHz. */
#define RATE_MARK_H 2048u           /* stamps every 2048 halves: 128 * 2048 frames = 5.94 s */
#define RATE_MARK_MASK (RATE_MARK_H - 1u)
static struct { uint32_t mhz, trim, wins; int32_t ppm; } skm_rate = {0, SKM_TRIM_UNITY, 0, 0};
static volatile struct { uint32_t gen, halves, ticks; } rate_mark;
static uint32_t rate_gen, rate_ph, rate_pt, rate_late;
static uint8_t rate_have;

static void skm_rate_mark(uint32_t ticks)              /* audio ISR: one stamp every RATE_MARK_H halves */
{
    if (skm_dbg.halves & RATE_MARK_MASK)
        return;
    rate_mark.halves = skm_dbg.halves;
    rate_mark.ticks = ticks;
    rate_mark.gen++;                                   /* last: the main loop sees a complete stamp */
}

static void skm_rate_service(void)                     /* main loop */
{
    uint32_t g1, g2, h, t, late, fr, tk, mhz;
    g1 = rate_mark.gen;
    if (!g1 || g1 == rate_gen)
        return;
    h = rate_mark.halves;
    t = rate_mark.ticks;
    g2 = rate_mark.gen;
    if (g1 != g2)                                      /* a stamp landed while we read: next pass */
        return;
    rate_gen = g1;
    late = skm_dbg.late;
    if (rate_have) {
        fr = (h - rate_ph) * HALF_FRAMES;              /* exact: the stamps are an exact half count apart */
        tk = t - rate_pt;
        mhz = skm_rate_milli_hz(fr, tk, FM1_TICKS_PER_US);
        if (late == rate_late && skm_rate_valid(mhz)) {
            skm_rate.mhz = mhz;
            skm_rate.trim = skm_trim_q16(mhz);
            skm_rate.ppm = (int32_t)(((int64_t)mhz - (int64_t)SKM_FS_NOMINAL * 1000) * 1000000
                                     / ((int64_t)SKM_FS_NOMINAL * 1000));
            skm_pitch_trim = skm_rate.trim;            /* 65536 when the clock really is 44.1 kHz */
            skm_rate.wins++;
        }
    }
    rate_ph = h;
    rate_pt = t;
    rate_late = late;
    rate_have = 1;
}

/* DIAG (ui_diag.c): one snapshot of the rate lock, the render's health and the last boot's breadcrumbs.
 * Static and in this TU, so a build that leaves audio.c out (tests/ui_test.c) takes ui_diag.c's zeros. */
#define SKM_DIAG_SRC 1
static void skm_diag_read(skm_diag_t *d)
{
    d->rate_mhz = skm_rate.mhz;
    d->ppm = skm_rate.ppm;
    d->trim_q16 = skm_rate.trim;
    d->wins = skm_rate.wins;
    d->cpu_q8 = song.cpu_q8;
    d->max_us = skm_dbg.max_us;
    d->late = skm_dbg.late;
    d->halves = skm_dbg.halves;
    d->boots = skm_dbg.boots;
    d->boot_failed = bootguard.failed;
    d->prev_stage = skm_dbg.prev_stage;
    d->prev_page = skm_dbg.prev_page;
    d->prev_home = skm_dbg.prev_home;
    d->prev_rst = skm_dbg.prev_rst;
}

#define SCOPE_N 512u
static int16_t scope_buf[SCOPE_N];
static volatile uint32_t scope_w;                       /* the ISR advances it, the frame loop reads it */

extern uint8_t smk_out_mute;                            /* ui.c: Live / MCU, unless REMOTE OUT is ON */
uint8_t sk_game_mute(void);                             /* game.c: 1 while an easter egg is open */
static void audio_block(int32_t *out, uint32_t n)       /* mix (fx.c), then Q15 -> 24 bit */
{
    uint32_t i;
    mix_block(out, n);
    if (smk_out_mute || sk_game_mute()) {               /* Live / MCU, or an easter egg is open:
                                                         * the jack and the USB tap are silent */
        uint32_t z;
        for (z = 0; z < n * 2u; z++)
            out[z] = 0;
    }
#if SKM_UAC
    uac_tap(out, n);                                    /* the USB audio input: the same master output */
#endif
#if SKM_AUDIO_IN
    skm_in_mix(out, n);                                 /* the USB playback stream (DAW -> jack): after the
                                                         * tap, so the host never records its own output */
#endif
    if (fx_usb_fixed)                                   /* USB LEVEL FIXED: USB took the full level, the DAC */
        usb_fixed_dac(out, n);                          /* (speaker, headphones) gets MASTER's (fx.c) */
    for (i = 0; i < n; i++) {
        if (i & 1u)
            scope_buf[scope_w++ & (SCOPE_N - 1u)] = (int16_t)out[2u * i];
        out[2u * i] *= 1 << OUT_SHIFT;
        out[2u * i + 1u] *= 1 << OUT_SHIFT;
    }
}

/* Overload: the first half above 85 % (the render plus TIMER5 nested in it) takes the pot down at once, so
 * the next note waits instead of arriving into an overrun; two in a row also fade one voice over the next
 * block, and one more each half while it lasts. Every half also reports its load and render time to the
 * budget (voice_budget_observe), which prices a voice on this clock instead of the host's. Keep each part's
 * lowest POLY note and MONO / LEGATO / UNISON lead, as the shared budget does. */
static volatile uint8_t shed_req;
static uint8_t shed_over;                              /* bit k: the half k halves ago was over 85 % */
#define SHED_TICKS ((HALF_FRAMES * 1000000u / FS) * 85u / 100u * FM1_TICKS_PER_US)   /* 85 % of a half */
#define SHED_BUDGET_US ((HALF_FRAMES * 1000000u / FS) * 65u / 100u)  /* the render's share: the rest is TIMER5 nested */
static uint32_t shed_count;

/* end of a half: all = its ticks, TIMER5 nested in it included -> the render alone in us. The deadline sees
 * both; shed after the first overloaded half (out of line: keeps the ISR's render loops as they were).
 * The voice POT moves first: it is what a new note is measured against, so the next notes come in fewer
 * instead of being taken away after they sound. */
static __attribute__((noinline)) uint32_t shed_check(uint32_t all)
{
    shed_over = (uint8_t)(shed_over << 1 | (all > SHED_TICKS));
    if (shed_over & 1u) {
        voice_budget_shed();                           /* -1/8 of the pot, until it fits this clock */
        if ((shed_over & 3u) == 3u)
            shed_req = 1;                              /* two in a row: a sounding voice goes too */
    } else if (all < SHED_TICKS * 7u / 10u) {
        voice_budget_rest();                           /* a light half: creep back up */
    }
    return (all - t5_nested_ticks) / FM1_TICKS_PER_US;
}

static void shed_voice(void)
{
    uint32_t i;
    voice_t *best = 0;
    for (i = 0; i < VOICE_POOL; i++) {
        voice_t *v = &vpool[i];
        if (v->part != VOICE_FREE && v->active && !v->gate && v->stage != 4u && (!best || v->env < best->env))
            best = v;
    }
    if (best) {
        const uint8_t pt = best->part;
        if (pt != VOICE_FREE && ENGINES[trk[pt].engine]->shed1)
            ENGINES[trk[pt].engine]->shed1(&trk[pt]);       /* engine-owned voices (INFECT) */
        voice_kill(best);
        shed_count++;
    }
    /* Held notes stay. A late half is counted in skm_dbg.late. */
}

void fm1_alnk0_irq(void)                       /* via isr_alnk0 (hal/fm1_isr.S) */
{
    uint8_t p;
    uint32_t t0;
    skm_dbg.in_audio = 1;                   /* first: TIMER5 nests from here on (main.c) */
    p = fm1_audio_pending();
    t0 = fm1_ticks();
    t5_nested_ticks = 0;
    fm1_audio_ack_aux(p);
    if (p & FM1_AUDIO_HALF) {
        uint32_t half = fm1_audio_free_half(), b, us;
        int32_t *o = &abuf[half * HALF_WORDS];
        if (shed_req) {
            shed_req = 0;
            shed_voice();
        }
#if SKM_UAC
        uac_render_start();
#endif
        for (b = 0; b < HALF_FRAMES; b += CTL) {
#ifdef FM1_INPUT_LAT
            kb_out_tick = t0 + (HALF_FRAMES + b) * DAC_TICKS;   /* when this block plays (seq.c kb_lat) */
#endif
            audio_block(o + 2u * b, CTL);
        }
        fm1_audio_ack_half();
        audio_halves++;
        us = shed_check(fm1_ticks() - t0);
        voice_budget_observe(voice_budget_load(), us, SHED_BUDGET_US);
        if (us > audio_max_us)
            audio_max_us = us;
        {
            uint32_t load = song.cpu_q8 * (CPU_AVG - 1u) + (us * 256u) / (HALF_FRAMES * 1000000u / FS) + audio_cpu_rem;
            song.cpu_q8 = load / CPU_AVG;
            audio_cpu_rem = load % CPU_AVG;
        }
        if (fm1_audio_free_half() != half) {
            skm_dbg.late++;                         /* the DMA moved on while we rendered */
            voice_budget_shed();
        }
        skm_dbg.halves++;
        skm_rate_mark(t0);                          /* the output clock's stamp (skm_rate.h) */
        skm_dbg.last_us = us;
        if (us > skm_dbg.max_us)
            skm_dbg.max_us = us;
        skm_dbg.cpu_q8 = song.cpu_q8;
    }
    skm_dbg.in_audio = 0;
}
extern void isr_alnk0(void);

static void audio_init(void)                   /* codec and ALNK0 bring-up (fm1_audio.h) */
{
    uint32_t i;
    for (i = 0; i < 2u * HALF_WORDS; i++)
        abuf[i] = 0;
    fm1_audio_init(abuf, HALF_WORDS, isr_alnk0, 3);
}
