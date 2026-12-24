/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion */
/* StudioKEYS Micro UI input: LEDs, knobs and buttons, SEQ step entry, panel setup. */
/* SKM_TEST_MODE=0 (the default) compiles the panel's QA screen out (see the test-mode section below).
 * core.h carries the same default for every other file; this one is here so the declaration below
 * does not depend on the include order. */
#ifndef SKM_TEST_MODE
#define SKM_TEST_MODE 0
#endif
#include "ui_name.c"                                    /* NAME: naming user presets and projects */
#include "wheel_cal.h"                                  /* MENU > SYSTEM > the two wheels' calibration */
/* ui_pads.c (P4/P4b) is included below, after the device/host input stubs it calls. */
static void smk_pads_run(void);
static void smk_pads_flush(void);
#ifdef SKM_ON_DEVICE
#if SKM_TEST_MODE
static void sk_test_mode(void);                        /* MENU > TEST: the panel's QA screen (never returns) */
#endif
#endif

/* ----------------------------------------------------------- LEDs --- */
/* The LED picture is built off-line and copied one byte per column: clearing
 * and relighting would let the 10 kHz scan catch the dark gap and flicker. */
static uint8_t led_pos[41];                        /* (col << 3) | row bit, 0xFF = none */

static void led_pos_init(void)
{
    uint32_t id;
    /* The SMK button lamps are not the legacy column LEDs. Nothing maps yet. */
    for (id = 0; id < 41u; id++)
        led_pos[id] = 0xFF;
}

static void led_put(uint8_t *nl, uint32_t id, int on)
{
    uint8_t q = led_pos[id];
    if (q != 0xFF && on)
        nl[q >> 3] |= (uint8_t)(1u << (q & 7u));
}

/* PLAY's second, green LED: not in the key matrix (no key there), found on the hardware at column 8, row PA9 (bit 1) */
#define LED_PLAY_GREEN ((8u << 3) | 1u)
static void led_clear(uint8_t *nl, uint32_t id)
{
    uint8_t q = led_pos[id];
    if (q != 0xFF)
        nl[q >> 3] &= (uint8_t)~(1u << (q & 7u));
}

static const uint8_t FAM_BTN[FAM_COUNT] = {B_HOME, B_EDIT, B_EDIT, B_FX, B_SCL, B_EDIT, B_GLO, B_SAVE,
                                           B_ARP, B_SEQ};   /* GLO: the global settings; REC is transport.
                                                                   * P6b: ENV and LFO are not printed buttons any
                                                                   * more: their pages stay reachable and their LED
                                                                   * lands on PARA (the family navigation) */

/* P6b: is a panel label held? ids below PANEL_X are the matrix cells (fm1_in.buttons bits), the rest
 * are the six extra matrix keys (`<` `>` FADER BANK CHORD NOTE REPEAT BT, smk_extra_down bits). */
static uint32_t smk_extra_down(void);
static uint32_t panel_down(uint32_t label)
{
    uint32_t id = panel.btn[label];
    return id < PANEL_X ? (fm1_in.buttons >> id) & 1u : (smk_extra_down() >> (id - PANEL_X)) & 1u;
}

static uint32_t cur_fam(void) { return ui.home ? FAM_HOME : cur_page()->fam; }

static int layer_set_open(void);                       /* (ui_layer.c) */
/* the OCT LEDs, bit 0 OCT- lit, bit 1 OCT+ lit, OCT_BREATH OCT+ breathing (can be pressed: dark .. ~60 %,
 * hal/fm1_input.h fm1_led_breath, #119). In the dialogs and on action pages OCT- (back) is lit and OCT+ breathes
 * while it would do something; the menu: on a value row OCT- and OCT+ both breathe while that way has a value to go to,
 * on CALIBRATION / ABOUT OCT+ breathing alone (opens), in ABOUT OCT- lit (back); elsewhere the octave shift */
#define OCT_BREATH 4u
#define OCT_BREATH_DN 8u                                /* OCT- breathing (the menu: the previous value) */
static uint32_t oct_leds(void)
{
    if (name_on() && !ui.confirm && !ui.menu)           /* NAME: OCT- cancels, OCT+ (breathing) writes */
        return 1u | OCT_BREATH;
    if (layer_set_open())                               /* a SET layer: OCT- puts back (UNDO), OCT+ nothing */
        return 1u;
    if (ui.menu && !ui.confirm)
        return ui.menu >= 2u ? 1u :                    /* (ABOUT: OCT- back, lit) */
               ui.menu_sel >= MI_VALUES ? OCT_BREATH :  /* CALIBRATION / ABOUT: OCT+ opens */
               (menu_step(ui.menu_sel, -1) != menu_get(ui.menu_sel) ? OCT_BREATH_DN : 0u) |   /* a value: each */
               (menu_step(ui.menu_sel, 1) != menu_get(ui.menu_sel) ? OCT_BREATH : 0u);         /* way it can go */
    if (ui.confirm || act_cols())
        return 1u | (ui.confirm || act_ready() ? OCT_BREATH : 0u);
    return (song.octave < 0 ? 1u : 0u) | (song.octave > 0 ? 2u : 0u);
}

static uint32_t grid_leds(void) { return 0; }
static uint32_t grid_glow(void) { return 0; }

/* an ARP playing on any part flashes the ARP button on the beat, the bar's first beat longer: 1 lit, 0 dark,
 * 2 no ARP playing */
static uint32_t arp_led(void)
{
    uint32_t k, on = 0, b = beat_samples();
    for (k = 0; k < NPART; k++)
        on |= trk[k].p[P_AMODE] && trk[k].nheld;
    return !on ? 2u : beat_pos < (beat_n ? b / 6u : b / 2u);
}

/* Discussion #81: the keys of the notes MIDI IN (USB and TRS, routed by ROUT) holds on track t, bit k = key k: as
 * play_leds, where the keys play that note at the octave now, the lowest key that gives it; a note no key plays is
 * not shown. Read from midi_control.c's own state (midi_note_held: the notes each channel holds for the track, the
 * pedal's too, and the tones of MIDI chords): no state here; nothing to do while MIDI holds none of the track's */
static uint32_t midi_leds(const track_t *t)
{
    uint32_t k, note, m = 0, seen[4] = {0, 0, 0, 0};
    if (!midi_owners[trk_index(t)])
        return 0;
    for (k = 0; k < 27u; k++) {
        note = kb_map(t, k);
        if (note > 127u || ((seen[note >> 5] >> (note & 31u)) & 1u))
            continue;                                   /* (silent, or a lower key gives it) */
        seen[note >> 5] |= 1u << (note & 31u);
        m |= (uint32_t)midi_note_held(t, note) << k;
    }
    return m;
}

static uint32_t play_leds(void)
{
    const track_t *t = TSEL;
    uint32_t k, m = 0;
    if (t->arp_note) {
        for (k = 0; k < 27u; k++)
            if (kb_map(t, k) == t->arp_note) {
                m |= 1u << k;
                break;
            }
    }
    return m | midi_leds(t);
}

static uint32_t step_leds(void) { return 0; }

/* 1: the keys show a map of their own (NAME, a layer's map: SCL's scale, FX; the DRUM grid), lit or
 * dark; 0: the keys held and the notes playing, over the idle glow */
static int keys_own(void)
{
    return (name_on() && !ui.menu) || ui.layer || grid_on();
}

/* the key LEDs, bit k = key k: NAME's keys, the layer's map, the DRUM grid, else the keys held and the notes
 * the selected track's sequencer, ARP and MIDI IN play, on STEP while stopped the cursor step's notes (#89) */
static uint32_t key_leds(uint32_t *br)                 /* (*br: a layer's keys that breathe, layer_leds) */
{
    uint32_t c;
    if (br)
        *br = 0;
    c = name_on() && !ui.menu ? name_leds() : ui.layer ? layer_leds(br) : grid_on() ? grid_leds() :
                 (fm1_in.notes & ~kb_layer) | play_leds() | step_leds();
    return c;
}

/* The LEDs: lit = active (the page's family, PLAY / REC running, the keys held or playing, a map's keys), the ARP
 * beat flashes, the ones that can be pressed breathe (#119: the open layer's button, OCT+ when it would act, a
 * layer's keys; dark .. ~60 % of lit and back, hal/fm1_input.h fm1_led_breath, in every mode: never a hard blink in
 * a dark room; DIM LO up to ~30 %, DIM HI OFF INV ~60 %; with LEDS OFF it is the only glow; INV leaves it as it is,
 * between the dark active ones and the lit idle ones), every other button and key glows dim (#35: the
 * buttons can be found in the dark; hal/fm1_input.h fm1_led_dim, a short pulse each frame).
 * MENU > LEDS: DIM HI (default) that glow, DIM LO a darker one (fm1_led_dim_level), OFF no glow (as 1.0); INV
 * turns it around, as the stock firmware: the idle ones fully lit, the active ones dark, no glow (the ARP beat:
 * lit / dark). The keys' own maps (keys_own) stay lit or dark in every mode: their dark keys read as dark; only the
 * DRUM grid's keys that do something (grid_glow) glow under it, so STEP on a DRUM track is never a dark
 * keyboard (the steps of an empty pattern). Each picture is built off-line and copied one byte per column, the
 * glow first: an LED going from lit to dim never has a dark frame */
static void ui_leds(void)
{
    uint8_t nl[FM1_NCOL] = {0}, nd[FM1_NCOL] = {0}, own[FM1_NCOL] = {0}, og[FM1_NCOL] = {0}, nb[FM1_NCOL] = {0};
    uint32_t k, c, g, br;
    uint32_t fam = cur_fam(), mode = settings_leds;
    int keys_map = keys_own();
    static uint8_t ready;
    if (!ready) {
        led_pos_init();
        ready = 1;
    }
    if (!ui.layer || FAM_BTN[fam] != layer_btn())
        led_put(nl, panel.btn[FAM_BTN[fam]], 1);
    if ((k = arp_led()) != 2u && (!ui.layer || layer_btn() != B_ARP))
        led_put(nl, panel.btn[B_ARP], FAM_BTN[fam] == B_ARP ? !k : (int)k);   /* (on ARP's page: dark flashes) */
    if (!ui.layer && (perf_latched || perf_k[0] || perf_k[1] || perf_k[2] || perf_k[3]))
        led_put(nl, panel.btn[B_FX], 1);                /* FX LATCH: lit while an effect or a macro is on */
    if (ui.layer)                                       /* the layer's button breathes while its map is up */
        led_put(nb, panel.btn[layer_btn()], 1);
    led_put(nl, panel.btn[B_REC], 0);
    k = oct_leds();
    led_put(nl, panel.btn[B_OCTDN], (int)(k & 1u));
    led_put(nl, panel.btn[B_OCTUP], (int)((k >> 1) & 1u));
    led_put(nb, panel.btn[B_OCTUP], (int)(k & OCT_BREATH));
    led_put(nb, panel.btn[B_OCTDN], (k & OCT_BREATH_DN) != 0u);
    c = key_leds(&br);
    g = !keys_map ? 0u : grid_on() && !ui.layer && !name_on() ? grid_glow() : 0u;   /* (key_leds: the grid's map) */
    for (k = 0; k < 27u; k++) {
        led_put(keys_map ? own : nl, 14u + k, (int)((c >> k) & 1u));
        led_put(keys_map ? og : nd, 14u + k, !keys_map || ((g >> k) & 1u));
        led_put(nb, 14u + k, (int)((br >> k) & 1u));
    }
    for (k = 0; k < NB; k++)
        if (panel.btn[k] < PANEL_X)                      /* (P6b: the six extra keys have no lamp map yet) */
            led_put(nd, panel.btn[k], 1);
    if (song.playing)                                   /* playing: PLAY's green, its own LED dark in every mode */
        led_clear(nd, panel.btn[B_PLAY]);
    for (c = 0; c < FM1_NCOL; c++) {
        if (mode == LEDS_INV)                           /* INV: the active ones dark, the rest lit */
            nl[c] = (uint8_t)(nd[c] & ~nl[c]);
        nd[c] = mode == LEDS_DIM || mode == LEDS_DIM_LO ? (uint8_t)(nd[c] | og[c]) : 0u;   /* OFF, INV: no glow */
        nl[c] |= own[c];
        nl[c] &= (uint8_t)~nb[c];                       /* breathing: neither lit (INV's idle) nor the glow */
        nd[c] &= (uint8_t)~nb[c];
    }
    if (song.playing)
        nl[LED_PLAY_GREEN >> 3] |= (uint8_t)(1u << (LED_PLAY_GREEN & 7u));
    fm1_led_dim_level(mode == LEDS_DIM_LO);
    for (c = 0; c < FM1_NCOL; c++) {
        fm1_led_dim[c] = nd[c];
        fm1_led_breath[c] = nb[c];
    }
    for (c = 0; c < FM1_NCOL; c++)
        fm1_led[c] = nl[c];
    smk_pads_flush();                                   /* P4: the WS2812 pad chain follows the same frame */
}

/* ---------------------------------------------------------- input --- */
/* Predictable hardware response (#23): each decoded detent is one value step; a fast turn keeps its full signed
 * detent count. MENU > KNOB ACCEL ON (#52, OFF by default) multiplies a fast turn of a wide value (range > 32, not a
 * list of names) by 2..4. The main loop reads the knobs many times a frame (main.c), so a read holds one detent
 * as a rule: the speed is the time per detent, ACC_RATE / ms -> about 2 detents per 3 UI frames (25 ms each) x2,
 * 16 ms x3, 12 ms or less x4. Only the longer of this read's and the previous read's time counts, and only while the
 * turn goes on (both under ACC_GAP ms) in one direction: a slow turn, the first two detents of a turn, a single quick
 * detent (a bounce) and a reversal are one step per detent, and the sign is always the detents'.
 * ui.enc_t[role]: bits 0..23 the ms of its last read, bit 24 its direction (+1), 25..31 its ms per detent (127 slow) */
#define ACC_GAP 40u
#define ACC_RATE 50u
static int32_t accel(uint32_t role, int32_t s, int32_t range)
{
    /* a caller may name an 8th knob (the EDIT page's 8 slots) while only NE timestamps exist:
     * the last one stands in rather than reading past the array */
    if (role >= NE)
        role = NE - 1u;
    uint32_t now = fm1_ms & 0xFFFFFFu, st = ui.enc_t[role], up = s > 0, pi = st >> 25, a, i, m = 1;
    if (!(ui_prefs & PREF_ACCEL) || range <= 32 || !s)
        return s;
    a = (uint32_t)(s < 0 ? -s : s);
    i = ((now - st) & 0xFFFFFFu) / a;                   /* ms per detent of this read */
    if (!st || ((st >> 24) & 1u) != up || i >= ACC_GAP)
        i = 127u;                                       /* a new turn, or reversed */
    else if (pi < ACC_GAP) {
        m = ACC_RATE / (i > pi ? i : pi ? pi : 1u);
        m = m < 1u ? 1u : m > 4u ? 4u : m;
    }
    ui.enc_t[role] = now | up << 24 | (i ? i : 1u) << 25;
    return s * (int32_t)m;
}

static void rec_tap(void)
{
    static const char *const PADM_MSG[PADM_COUNT] = {
        "PADS: SNAP", "PADS: PUNCH FX", "PADS: ENGINE"
    };
    smk_pad_mode = (uint8_t)((smk_pad_mode + 1u) % PADM_COUNT);
    ui_message(PADM_MSG[smk_pad_mode]);
    ui.force = 1;
}

/* the OCT- / OCT+ dialog (ui_draw.c draws it); trk: the track or the slot it is about */
static void confirm_open(uint32_t kind, uint32_t trk)
{
    ui.confirm = (uint8_t)kind;
    ui.confirm_trk = (uint8_t)trk;
    ui.act = 0;
    ui.force = 1;
}

static int rec_hold_page(void) { return 0; }
static void rec_hold_clear(void) {}
static void grid_keys(uint32_t pressed) { (void)pressed; }

static int32_t smk_home_accel(uint32_t enc, int32_t s, int32_t range);   /* (below): per-knob accel, 0..7 */

static void edit_param(uint32_t slot, int32_t steps)
{
    int16_t *vp;
    const page_t *pg = cur_page();
    const param_desc_t *d;
    int32_t v;
    if (pg->graph == GR_BROWSE) {                         /* KNOB 1: one preset, KNOB 2: the next / previous engine */
        if (slot == 0u) {
            preset_step(steps);
        } else if (slot == 1u) {
            select_engine(eng_step(TSEL->eng_req, steps));
            patch_keep_save();
        } else if (slot == 2u) {
            preset_mark(steps > 0);
        } else if (slot == 3u && favorites.filter != (uint32_t)(steps > 0)) {
            favorites.filter = steps > 0;
            ui.force = 1;
            settings_save();
        }
        return;
    }
    if ((act_cols() >> slot) & 1u) {                      /* an action's knob picks it (right) or drops it (left); */
        ui.act = steps > 0 ? (uint8_t)(slot + 1u) : ui.act == slot + 1u ? 0u : ui.act;
        return;
    }
    if (pg->graph == GR_USER) {                           /* KNOB 1 the slot */
        if (slot == 0u)
            ui.uslot = (uint8_t)clamp((int32_t)ui.uslot + steps, 0, UP_SLOTS - 1);
        return;
    }
    if (pg->graph == GR_MOD && slot == 0u) {             /* MOD: KNOB 1 the slot, 2..4 its SRC DST AMT */
        mod_ui_slot = (uint8_t)clamp((int32_t)mod_ui_slot + (steps > 0 ? 1 : -1), 0, 3);
        return;
    }
    d = page_desc(pg, slot, &vp);
    if (!d || !vp || d->max == d->min)
        return;
    if (pg->scope == SC_GLOBAL && pg->id[slot] == G_BPM && (ui_prefs & PREF_BPM_SYNC)) {
        /* #58: with BPM SYNC the tempo is the DAW's. The GLOBAL page's first card is the only place a knob
         * reaches it now (P5h: the row is the cards), so that card refuses and says why, once per burst. */
        static uint32_t said;
        if (!said || fm1_ms - said > 1000u) {
            ui_message("BPM SYNCED");
            said = fm1_ms | 1u;
        }
        return;
    }
    /* accel per physical knob: 0..3 the card knobs' own state, 4..7 the bank's (smk_home_accel, 8 wide) */
    v = param_turn(d, *vp, slot < 4u ? accel(slot, steps, d->fmt == F_ENUM ? 0 : d->max - d->min)
                                     : smk_home_accel(slot, steps, d->fmt == F_ENUM ? 0 : d->max - d->min));
    *vp = (int16_t)v;
}

/* OCT+ on an action page: the picked action. A load stays picked (browse and load again); the others
 * are dropped once done. Flash writes only while stopped; over the user's data: the dialog */
static void act_do(void)
{
    uint32_t c = act_col(), id, k = (uint32_t)song.g[G_SLOT] - 1u;
    if (!c--)
        return;
    if (cur_page()->graph == GR_TOOLS) {
        confirm_open(CF_INIT_SOUND, song.sel);
        return;
    }
    if (cur_page()->graph == GR_USER) {                   /* 1 LOAD, 2 ERASE, 3 SAVE (the NAME screen first) */
        if (c > 1u)
            ui.act = 0;
        if (c == 2u && up_used(ui.uslot) && !transport_busy())
            confirm_open(CF_ERASE_USER, ui.uslot);        /* ERASE: the dialog first */
        else if (c != 3u)
            up_ui(c - 1u, ui.uslot);
        else if (transport_busy())
            ui_message("STOP TO SAVE");
        else if (up_used(ui.uslot))
            confirm_open(CF_OVR_USER, ui.uslot);
        else
            name_open(NK_USER_SAVE, ui.uslot);
        return;
    }
    id = cur_page()->id[c & 3u];
    if (id != G_LOAD)
        ui.act = 0;
    switch (id) {
    case G_LOAD:
        project_load(k);
        break;
    case G_SAVE:                                          /* the NAME screen writes it */
        if (transport_busy())
            ui_message("STOP TO SAVE");
        else if (project_used(k))
            confirm_open(CF_OVR_PROJ, k);
        else
            name_open(NK_PROJ_SAVE, k);
        break;
    case G_INFO:                                          /* DIAGNOSTICS: its own read-only page (ui_diag.c) */
        ui.menu = 3;
        ui.force = 1;
        break;
    default:                                              /* G_INITSND */
        set_engine(TSEL->eng_req);                        /* engine defaults + its first preset (the steps stay) */
        ui_message("SOUND INIT");
        ui.force = 1;
        break;
    }
}

/* OCT- / OCT+ where they answer (the dialogs, the menu, action pages): on release, and only a press
 * that began there; both down together (UPDATE MODE, main.c) is no tap. Bit 0 OCT-, bit 1 OCT+ */
static uint32_t oct_taps(uint32_t pressed, int here)
{
    static uint8_t down, chord;
    uint32_t dn = panel.btn[B_OCTDN], up = panel.btn[B_OCTUP];
    uint32_t now = ((fm1_in.buttons >> dn) & 1u) | ((fm1_in.buttons >> up) & 1u) << 1, tap;
    if (here)
        down |= (uint8_t)(((pressed >> dn) & 1u) | ((pressed >> up) & 1u) << 1);
    if (now == 3u)
        chord = 1;
    tap = down & ~now;
    down &= (uint8_t)now;
    if (chord) {
        tap = 0;
        chord = now != 0u;
    }
    return tap;
}

static void presets_turn(int32_t s)
{
    const page_t *pg = cur_page();
    uint32_t g = pg->graph;
    if (ui.home || g == GR_BROWSE) {
        preset_step(s);
    } else if (g == GR_USER || g == GR_SLOTS) {
        edit_param(0, s);
        ui.hot_col = 0;
        ui.hot_t = 40;
    } else if (g != GR_TOOLS) {
        preset_step(s);
    }
}

/* HOME / REC / SAVE: tap on release, hold 0.7 s fires once. t0 = press time | 1,
 * bit 1 = fired (or swallowed: then the release is no tap either) */
enum { BT_NONE, BT_TAP, BT_HOLD };
static uint32_t btn_hold(uint32_t *t0, uint32_t label, uint32_t now, int hold_ok)
{
    uint32_t tap;
    if (panel_down(label)) {
        if (!*t0)
            *t0 = (now | 1u) & ~2u;
        else if (hold_ok && !(*t0 & 2u) && now - (*t0 & ~3u) > 700u * 1000u * FM1_TICKS_PER_US) {
            *t0 |= 2u;
            return BT_HOLD;
        }
        return BT_NONE;
    }
    tap = *t0 && !(*t0 & 2u);
    *t0 = 0;
    return tap ? BT_TAP : BT_NONE;
}

/* the quick layers: ui_layer.c (included after this file) */
static void layer_masks(void);
static void layer_arm(uint32_t pressed, uint32_t now);
static uint32_t layer_held(void);
static int layer_knobs_quiet(void);
static uint32_t layer_gesture(uint32_t now, uint32_t combo);
static void layer_show(void);
static void layer_tap(uint32_t l);
static void layer_keys(uint32_t keys);
static void layer_knob(uint32_t k, int32_t s);
static int layer_play(void);
static int layer_set_open(void);
static uint32_t layer_oct(uint32_t pressed, uint32_t oct);
static void layer_oct_open(uint32_t pressed);
static int layer_allowed(void);
static uint32_t ly_bit(uint32_t l);
static void layer_lock_input(uint32_t pressed);

/* a page button let go (they act on release; a layer's own button: layer_gesture). 1: it acted (EDIT on STEP, USER,
 * PROJECT) instead of opening a page */
static int page_tap(uint32_t b)
{
    uint32_t f;
    if (b == B_GLO) {
        open_global();                                  /* GLOBAL <-> SYSTEM */
        return 0;
    }
    if (b == B_EDIT && !ui.home && (cur_page()->graph == GR_USER || cur_page()->graph == GR_SLOTS)) {
        name_rename();                                  /* SAVE > USER / PROJECT: EDIT renames the slot */
        return 1;
    }
    if (b == B_EDIT) {
        /* P6b: ENV and LFO have no printed button any more, so PARA's taps walk the editor families:
         * EDIT's own pages first, then ENV's and LFO's, wrapping back to EDIT's first. */
        static const uint8_t EF[3] = {FAM_EDIT, FAM_ENV, FAM_LFO};
        uint32_t cur = ui.home ? FAM_HOME : cur_page()->fam, f, n, cnt = 0, at = NPAGES, i;
        uint8_t walk[NPAGES];
        for (f = 0; f < 3u; f++)
            for (n = 0; n < NPAGES; n++)
                if (PAGES[n].fam == EF[f] && page_visible(n)) {
                    if (EF[f] == cur && n == ui.page)
                        at = cnt;
                    walk[cnt++] = (uint8_t)n;
                }
        if (!cnt)
            return 0;
        if (at >= cnt) {                                /* another page or HOME: EDIT's last page, as open_family did */
            uint32_t last = ui.fam_last[FAM_EDIT];
            i = walk[0];
            for (n = 0; last && n < cnt; n++)           /* (0: no page yet, as open_family's own guard) */
                if (walk[n] == last)
                    i = last;
            ui.page = (uint8_t)i;
            ui.fam_last[PAGES[i].fam] = ui.page;
            ui.home = 0;
            page_entered();
            return 0;
        }
        i = walk[(at + 1u) % cnt];
        ui.page = (uint8_t)i;
        ui.fam_last[PAGES[i].fam] = ui.page;
        ui.home = 0;
        page_entered();
        return 0;
    }
    for (f = FAM_HOME + 1u; f < FAM_COUNT; f++)
        if (FAM_BTN[f] == b) {
            open_family(f);
            return 0;
        }
    return 0;
}

/* a track whose sound's sample is missing (engines.c snd_missing: an empty user slot, a built-in set this build lacks;
 * it plays a sine): the no-file icon and NO SAMPLE (ui.c MSG_NO_SAMPLE). Once per track and source: at power-on, a sound
 * or project load, SRC / SET turned, a slot erased; again after another source or a project load. One a frame; after
 * a message already showing (LOADED) as the second message. Not on notes: nothing in the audio path */
static void sample_notice(void)
{
    uint32_t k, code;
    for (k = 0; k < NTRK; k++) {
        code = 0;
        if (!snd_missing(&trk[k], &code)) {
            snd_said[k] = 0;
            continue;
        }
        if (snd_said[k] == code)
            continue;
        snd_said[k] = (uint8_t)code;
        if (ui.msg_t)
            str_cpy(ui.msg2, MSG_NO_SAMPLE, sizeof ui.msg2);
        else
            ui_message(MSG_NO_SAMPLE);
        return;
    }
}

/* messages of things that happened elsewhere (a load, the editor, MIDI in): after this frame's own */
static void ui_notices(void)
{
    static uint32_t midi_t, midi_last;
    sample_notice();
    if (midi_hint) {                                    /* MIDI notes into a track that is not selected */
        uint32_t h = midi_hint;
        midi_hint = 0;
        if (!ui.msg_t && (h != midi_last || fm1_ms - midi_t > 4000u)) {
            char b[4] = {'T', (char)('0' + h), 0, 0};
            ui_say("MIDI IN -> ", b);
            midi_last = h;
            midi_t = fm1_ms;
        }
    }
}

enum { SMK_X_LEFT, SMK_X_RIGHT, SMK_X_FADER, SMK_X_CHORD, SMK_X_REPEAT, SMK_X_BT };
#ifndef SKM_ON_DEVICE
/* Host tests drive the panel stub. The SMK scan is not linked. */
static uint8_t smk_ctrl;
static uint8_t smk_fbank;                 /* P6g: FADER BANK's two fixed fader CC banks (0: 41..44, 1: 45..48) */
static volatile int8_t smk_oct;
static volatile uint8_t smk_part;
#ifndef SK_LIVE_SURFACE
#ifndef SK_HOST_SMK_EXTRA
static volatile int16_t smk_an[8];
uint32_t sk_host_extra;                   /* P6g: the host test's extra-key level (bits SMK_X_*), edges derived */
static uint32_t sk_host_extra_prev;
static uint32_t smk_extra_down(void) { return sk_host_extra; }
static uint32_t smk_extra_edges(void)
{
    uint32_t e = sk_host_extra & ~sk_host_extra_prev;
    sk_host_extra_prev = sk_host_extra;
    return e;
}
#endif
#endif
static uint32_t smk_btn_edge;
/* P6g: controller mode's fixed map, recorded for the host tests (tests/ui_test.c). */
uint32_t sk_host_ctrl[96][3];
uint32_t sk_host_ctrl_n;
static void smk_ctrl_send(uint32_t ch, uint32_t cc, uint32_t val)
{
    if (sk_host_ctrl_n < 96u) {
        sk_host_ctrl[sk_host_ctrl_n][0] = ch;
        sk_host_ctrl[sk_host_ctrl_n][1] = cc;
        sk_host_ctrl[sk_host_ctrl_n][2] = val;
        sk_host_ctrl_n++;
    }
}
#ifdef SK_HOST_PADS
/* The companion's 16 pads (SkPadControl): a press injects the edge the WS2812 chain's scan makes,
 * so the same page-aware map (ui_pads.c) runs from the plug-in. Held pads are a level, as on the
 * device (the AUTOMATION page's blink and the PERFORM long press read it). */
static uint32_t sk_host_pad_lvl, sk_host_pad_edge, sk_host_pad_rel;
static void sk_host_pad_press(uint32_t pad, int down)
{
    uint32_t bit = 1u << (pad & 15u);
    if (down) {
        if (!(sk_host_pad_lvl & bit)) {
            sk_host_pad_lvl |= bit;
            sk_host_pad_edge |= bit;
        }
    } else if (sk_host_pad_lvl & bit) {
        sk_host_pad_lvl &= ~bit;
        sk_host_pad_rel |= bit;
    }
}
static uint32_t smk_pad_edges(uint32_t *released)
{
    uint32_t e = sk_host_pad_edge;
    if (released)
        *released = sk_host_pad_rel;
    sk_host_pad_edge = sk_host_pad_rel = 0;
    return e;
}
static uint32_t smk_pad_down_mask(void) { return sk_host_pad_lvl; }
#else
static uint32_t smk_pad_edges(uint32_t *released) { if (released) *released = 0; return 0; }
static uint32_t smk_pad_down_mask(void) { return 0; }
#endif
enum { SMK_FADER1 = 3, SMK_FADER2 = 0, SMK_FADER3 = 1, SMK_FADER4 = 2 };
#endif

#include "ui_pads.c"                                    /* P4/P4b: the 16 pads as page-aware RGB actions */

/* Knob Bank tap: the other musician bank. Encoders stay where they are. */
static void smk_knob_bank(void)
{
    smk_kbank ^= 1u;
    ui_message(smk_kbank ? "MORE" : "SOUND");
    ui.force = 1;
}

static uint8_t smk_kb_chord;                 /* Knob Bank is in the Live-remote chord: swallow its tap and hold */

static void smk_remote_chord(uint8_t mode)
{
    uint8_t next = (uint8_t)(smk_remote == mode ? 0u : mode);
    if (smk_remote == 1u)
        sk_live_leave();                        /* release any note the surface still holds */
    else if (smk_remote == 2u)
        sk_hui_leave();
    smk_remote = next;
    favorites.factory[15][23] = next;           /* persisted with the settings: the mode survives a power cycle */
    if (next == 1u)
        sk_live_enter();
    else if (next == 2u)
        sk_hui_enter();
    ui.force = 1;
}

/* HOME knobs accelerate on their own eight slots (ui.enc_t is the seven panel roles). */
static int32_t smk_home_accel(uint32_t enc, int32_t s, int32_t range)
{
    static uint32_t st[8];
    uint32_t saved = ui.enc_t[0];
    int32_t out;
    ui.enc_t[0] = st[enc & 7u];
    out = accel(0, s, range);
    st[enc & 7u] = ui.enc_t[0];
    ui.enc_t[0] = saved;
    return out;
}

static void smk_set_raw(track_t *t, uint32_t id, int raw)
{
    const param_desc_t *d = track_desc(t, id);
    int32_t span = d->max - d->min, v;
    if (raw < 0)
        return;
    v = d->min + (span > 0 ? raw * span / 1023 : 0);
    v = clamp(v, d->min, d->max);
    if (t->p[id] == v)
        return;
    t->p[id] = (int16_t)v;
    ui.force = 1;
}

static void smk_ctrl_surface(void)
{
    static uint8_t fader_cc[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    static const uint8_t addr[4] = {SMK_FADER1, SMK_FADER2, SMK_FADER3, SMK_FADER4};
    static uint32_t btn_last;
    uint32_t e, i;
    if (!smk_ctrl)
        return;
    /* P6g: the dumb controller sends the whole panel as-is on fixed CCs. All 18 printed labels are
     * CC 51..68 in B_NAME order (P6b: panel.btn maps a label to its id, panel_down reads the matrix
     * cell or one of the six extra keys). Press is 127, release 0. Read from the live level, so the
     * UI's edge read is not consumed. */
    {
        uint32_t now = 0, lab;
        for (lab = 0; lab < NB; lab++)
            now |= panel_down(lab) << lab;
        for (i = 0; i < NB; i++)
            if (((now ^ btn_last) >> i) & 1u)
                smk_ctrl_send(0, 51u + i, (now >> i) & 1u ? 127u : 0u);
        btn_last = now;
    }
    for (e = 0; e < 8u; e++) {
        int32_t s = fm1_enc_take(e);
        int v;
        if (!s)
            continue;
        v = 64 + (int)s;
        if (v < 1)
            v = 1;
        if (v > 127)
            v = 127;
        smk_ctrl_send(0, 21u + e, (uint32_t)v);   /* relative: 65 clockwise, 63 the other way */
    }
    for (i = 0; i < 4u; i++) {
        int raw = smk_an[addr[i]];
        uint32_t v;
        if (raw < 0)
            continue;
        v = (uint32_t)raw >> 3;
        if (v > 127u)
            v = 127u;
        if (v == fader_cc[i])
            continue;
        fader_cc[i] = (uint8_t)v;
        smk_ctrl_send(0, 41u + (smk_fbank ? 4u : 0u) + i, v);   /* P6g: bank A 41..44, bank B 45..48 */
    }
}

/* P6g: controller mode's read-only map (the cards and the panel legend draw from these). */
static uint8_t smk_ctrl_on(void) { return smk_ctrl; }
static uint8_t smk_cc_bank(void) { return smk_fbank; }

/* Native cutoff/resonance parameter mapping verified against eng_*.c edit[] tables:
 *   ANALOG/INFECT (0): CUT = P_E4, RES = P_E5
 *   SAMPLE        (4): CUT = P_E4, RES = shared SVF (no native res param)
 *   TRIO          (6): CUT = P_E5, RES = P_E6
 *   NOISE        (11): CUT = P_E2 (FREQ), RES = P_E3
 *   WTABLE       (13): CUT = shared SVF (no native cut param in P_E0..11), RES = P_E6
 *   All others (FM6, PHASE, LOFI, VOICE, WHEEL, GRAIN, PHYS): shared SVF (perf_cut / perf_res). */
static int smk_native_cut_id(const track_t *t)
{
    switch (t->eng_req) {
    case 0u:  return P_E4;
    case 4u:  return P_E4;
    case 6u:  return P_E5;
    case 11u: return P_E2;
    default:  return -1;
    }
}

static int smk_native_res_id(const track_t *t)
{
    switch (t->eng_req) {
    case 0u:  return P_E5;
    case 6u:  return P_E6;
    case 11u: return P_E3;
    case 13u: return P_E6;
    default:  return -1;
    }
}

static uint32_t smk_isqrt_u32(uint32_t x)
{
    uint32_t r = 0u, bit = 1u << 30;
    while (bit > x)
        bit >>= 2;
    while (bit) {
        if (x >= r + bit) {
            x -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

static uint8_t smk_fader_read(uint32_t i)
{
    track_t *t = &trk[0];
    int id;
    int32_t v;
    switch (i) {
    case 0u:
        id = smk_native_cut_id(t);
        v = id >= 0 ? t->p[id] : (int32_t)perf_cut;
        break;
    case 1u:
        id = smk_native_res_id(t);
        v = id >= 0 ? t->p[id] : (int32_t)perf_res;
        break;
    case 2u:
        v = t->p[P_REV];
        break;
    case 3u:
        if (song.master_q12 == 0u)
            v = 0;
        else if (song.master_q12 >= 4096u)
            v = 127;
        else
            v = (int32_t)((smk_isqrt_u32(song.master_q12 << 8) * 127u + 511u) / 1023u);
        break;
    default:
        v = 0;
        break;
    }
    return (uint8_t)clamp(v, 0, 127);
}

static void smk_fader_write(uint32_t i, uint8_t v)
{
    track_t *t = &trk[0];
    int id;
    v = (uint8_t)clamp((int32_t)v, 0, 127);
    switch (i) {
    case 0u:
        id = smk_native_cut_id(t);
        if (id >= 0) {
            t->p[id] = (int16_t)v;
        } else {
            perf_cut = v;
        }
        ui.force = 1;
        break;
    case 1u:
        id = smk_native_res_id(t);
        if (id >= 0) {
            t->p[id] = (int16_t)v;
        } else {
            perf_res = v;
        }
        ui.force = 1;
        break;
    case 2u:
        t->p[P_REV] = (int16_t)v;
        t->p[P_DLY] = (int16_t)((uint32_t)v * 3u / 4u);
        ui.force = 1;
        break;
    case 3u: {
        uint32_t adc = ((uint32_t)v * 1023u + 63u) / 127u;
        uint32_t idx = ((uint32_t)v * (MASTER_STEPS - 1u) + 63u) / 127u;
        MASTER_BYTE = (uint8_t)master_to_stored(idx);
#if defined(SKM_WEB) || defined(SKM_SMK_PANEL)
        web_master(adc);
#endif
        song.master_q12 = (adc * adc) >> 8;
        ui.force = 1;
        break;
    }
    default:
        break;
    }
}

static void smk_fader_hud(fader_hud_t out[4])
{
    static const char *const LBL[4] = {"CUT", "RES", "FX", "MST"};
    uint32_t i;
    for (i = 0; i < 4u; i++) {
        uint8_t cur = smk_fader_read(i);
        uint8_t phys = smk_fader_raw[i] >= 0
            ? (uint8_t)clamp((smk_fader_raw[i] * 127 + 511) / 1023, 0, 127)
            : cur;
        out[i].lbl = LBL[i];
        out[i].val = cur;
        out[i].latched = smk_fader_latched[i];
        out[i].target = smk_fader_latched[i] ? cur : phys;
    }
}

static void smk_faders(void)
{
    static const uint8_t addr[4] = {SMK_FADER1, SMK_FADER2, SMK_FADER3, SMK_FADER4};
    uint32_t i, mode = settings_fader_mode % FADER_MODE_COUNT;
    if (smk_ctrl)
        return;
    for (i = 0; i < 4u; i++) {
        int raw = smk_an[addr[i]];
        int32_t phys, prev_phys, cur, gap, diff;
        if (raw < 0)
            continue;
        if (raw > 1023)
            raw = 1023;
        phys = (raw * 127 + 511) / 1023;
        cur = (int32_t)smk_fader_read(i);
        if (smk_fader_raw[i] < 0) {
            smk_fader_raw[i] = (int16_t)raw;
            smk_fader_val[i] = (uint8_t)cur;
            smk_fader_tgt[i] = (uint8_t)phys;
            diff = phys > cur ? phys - cur : cur - phys;
            smk_fader_latched[i] = (diff <= 2) ? 1u : 0u;
            continue;
        }
        diff = raw > smk_fader_raw[i] ? raw - smk_fader_raw[i] : smk_fader_raw[i] - raw;
        if (diff < 12)
            continue;
        prev_phys = (smk_fader_raw[i] * 127 + 511) / 1023;
        smk_fader_raw[i] = (int16_t)raw;
        smk_fader_tgt[i] = (uint8_t)phys;
        if (mode == FADER_MODE_JUMP || smk_fader_latched[i]) {
            smk_fader_latched[i] = 1u;
            smk_fader_write(i, (uint8_t)phys);
            smk_fader_val[i] = (uint8_t)phys;
            smk_fader_tgt[i] = (uint8_t)phys;
            continue;
        }
        gap = phys - cur;
        if (gap < 0 ? -gap <= 2 : gap <= 2) {
            smk_fader_latched[i] = 1u;
            smk_fader_write(i, (uint8_t)phys);
            smk_fader_val[i] = (uint8_t)phys;
            smk_fader_tgt[i] = (uint8_t)phys;
            continue;
        }
        if (mode == FADER_MODE_PICKUP) {
            int crossed = (prev_phys < cur && phys >= cur) || (prev_phys > cur && phys <= cur);
            if (crossed) {
                smk_fader_latched[i] = 1u;
                smk_fader_write(i, (uint8_t)phys);
                smk_fader_val[i] = (uint8_t)phys;
                smk_fader_tgt[i] = (uint8_t)phys;
            }
        } else {
            /* FADER_MODE_RAMP: proportional catch-up toward physical fader position. */
            int32_t step = gap / 4;
            int32_t next;
            if (!step)
                step = gap > 0 ? 1 : -1;
            next = clamp(cur + step, 0, 127);
            if ((phys > next ? phys - next : next - phys) <= 2) {
                next = phys;
                smk_fader_latched[i] = 1u;
                smk_fader_tgt[i] = (uint8_t)phys;
            }
            smk_fader_write(i, (uint8_t)next);
            smk_fader_val[i] = (uint8_t)next;
        }
    }
}

/* P3: retired — the physical faders never change bank in synth mode. */
uint8_t smk_fader_mode;

static void smk_side_buttons(void)
{
    uint32_t e = smk_extra_edges();
    uint32_t down = smk_extra_down();
    static uint8_t bt_arm;
    static uint32_t bt_t0;
    int left_e = (e & (1u << SMK_X_LEFT)) != 0;
    int right_dn = (down & (1u << SMK_X_RIGHT)) != 0;
    int fader_dn = (down & (1u << SMK_X_FADER)) != 0;
    static uint8_t fader_hold, right_hold;
    static uint32_t fader_t0, right_t0;
    smk_oct = song.octave;
    smk_part = song.sel;
    /* Fader Bank and > are matrix keys, not the analog mux. Hold 0.5 s toggles a
     * remote cable. A short press keeps the old job: fader bank, or the next track. */
    if (fader_dn) {
        if (!fader_t0)
            fader_t0 = fm1_ms | 1u;
        else if (!fader_hold && (uint32_t)(fm1_ms - fader_t0) >= 500u) {
            fader_hold = 1;
            smk_remote_chord(2);
            ui_message(smk_remote == 2u ? "MACKIE MCU" : "SYNTH");
        }
    } else if (fader_t0) {
        if (!fader_hold && !smk_remote) {
            if (smk_ctrl) {
                /* P6g: in controller mode FADER BANK flips the two fixed fader CC banks (dumb, no assignment). */
                smk_fbank ^= 1u;
                ui_message(smk_fbank ? "FADERS CC 45-48" : "FADERS CC 41-44");
            } else {
                static const char *const FM_MSG[FADER_MODE_COUNT] = {
                    "FADERS: PICKUP", "FADERS: RAMP", "FADERS: JUMP"
                };
                settings_fader_mode = (uint8_t)((settings_fader_mode + 1u) % FADER_MODE_COUNT);
                favorites.factory[15][22] = settings_fader_mode;
                settings_save();
                ui_message(FM_MSG[settings_fader_mode]);
            }
            ui.force = 1;
        }
        fader_t0 = 0;
        fader_hold = 0;
    }
    if (right_dn) {
        if (!right_t0)
            right_t0 = fm1_ms | 1u;
        else if (!right_hold && (uint32_t)(fm1_ms - right_t0) >= 500u) {
            right_hold = 1;
            smk_remote_chord(1);
            ui_message(smk_remote == 1u ? "ABLETON LIVE" : "SYNTH");
        }
    } else if (right_t0) {
        /* a layer's button held: the keys and the buttons are its, so the page stays */
        if (!right_hold && !smk_remote && !ui.ly && !ui.lock && !ui.home && cur_page()->graph == GR_PERF) {
            if (perf_page_idx + 1u < PERF_PAGES)        /* P5d: > pages the recall surface */
                perf_page_set(perf_page_idx + 1u);
        }
        right_t0 = 0;
        right_hold = 0;
    }
    if (!smk_remote && !ui.ly && !ui.lock && left_e && !ui.home && cur_page()->graph == GR_PERF) {
        if (perf_page_idx > 0u)                         /* P5d: < pages the recall surface */
            perf_page_set(perf_page_idx - 1u);
    }
    smk_part = song.sel;
    smk_out_mute = smk_remote && !favorites.factory[15][27];
    if (!smk_remote && (e & (1u << SMK_X_CHORD))) {
        int32_t c = TSEL->p[P_CHRD] + 1;
        if (c > TP[P_CHRD].max)
            c = 0;
        TSEL->p[P_CHRD] = (int16_t)c;
        ui_message(N_CHRD[c]);
        ui.force = 1;
    }
    if (!smk_remote && (e & (1u << SMK_X_REPEAT))) {
        int on = TSEL->p[P_AMODE] != 6;
        TSEL->p[P_AMODE] = (int16_t)(on ? 6 : 0);
        ui_message(on ? "NOTE REPEAT" : "REPEAT OFF");
        ui.force = 1;
    }
    if (!smk_remote && (smk_extra_down() & (1u << SMK_X_BT))) {
        if (!bt_t0)
            bt_t0 = fm1_ms | 1u;
        else if (!bt_arm && (uint32_t)(fm1_ms - bt_t0) >= 500u) {
            bt_arm = 1;
            smk_ctrl ^= 1u;
            ui_message(smk_ctrl ? "MIDI CTRL" : "SYNTH");
        }
    } else if (!smk_remote && bt_t0) {
        if (!bt_arm)
            ui_message("BT: NO RADIO YET");   /* P6e phase G: the radio stack is not in this build */
        bt_t0 = 0;
        bt_arm = 0;
    }
    if (!smk_remote)
        smk_faders();
}

/* P5d: PATCH held from anywhere but the SAVE pages jumps to Performance (a one-way jump: a tap on
 * PATCH cycles the pages from there). The SAVE pages keep PATCH held = undo. */
static void open_perf(void)
{
    uint32_t i;
    for (i = 0; i < NPAGES && PAGES[i].graph != GR_PERF; i++)
        ;
    if (i >= NPAGES)
        return;
    ui.home = 0;
    ui.page = (uint8_t)i;
    page_entered();
    ui.force = 1;
}

static void ui_input(void)
{
    uint32_t pressed, notes, now, id, b, k;
    smk_ctrl_surface();
    smk_side_buttons();
    smk_pads_run();                                     /* P4: pad edges -> page-aware actions */
    pressed = fm1_input_edges(0);
    notes = fm1_input_note_edges();
    if ((pressed || notes) && pad_arm_slot != 0xFF)
        pad_perf_cancel();                              /* P5d: a button or a key cancels the pending save */
    now = fm1_ticks();
    uint32_t home = btn_hold(&ui.home_t0, B_HOME, now, 1);
    if (ui.game) {                                      /* P19/P20: the easter egg reads the panel */
        uint32_t oct = oct_taps(pressed, 1), i;
        if (home != BT_NONE || (oct & 1u)) {            /* HOME or OCT- leaves */
            sk_game_close();
            enc_drop();
            ui.pg_down = 0;
            return;
        }
        if (ui.game == SK_GAME_TETRIS) {
            /* KNOB 1: one detent = a quarter turn (left = the other way); KNOB 2: one detent = a
             * column left / right; KNOB 3: one detent = a row down */
            int32_t rot = panel_knob(0), mv = panel_knob(1), drop = panel_knob(2);
            for (i = 0; i < 27u; i++)
                if ((notes >> i) & 1u)
                    sk_game_input(i < 9u ? SK_GIN_LEFT : i < 18u ? SK_GIN_RIGHT : SK_GIN_ROT);
            if (rot > 4)
                rot = 4;
            if (rot < -4)
                rot = -4;
            for (; rot > 0; rot--)
                sk_game_input(SK_GIN_ROT);
            for (; rot < 0; rot++)
                sk_game_input(SK_GIN_ROTL);
            if (mv > 4)
                mv = 4;
            if (mv < -4)
                mv = -4;
            for (; mv > 0; mv--)
                sk_game_input(SK_GIN_RIGHT);
            for (; mv < 0; mv++)
                sk_game_input(SK_GIN_LEFT);
            if (drop < 0)
                drop = -drop;
            if (drop > 4)
                drop = 4;
            while (drop-- > 0)
                sk_game_input(SK_GIN_DROP);
            if (oct & 2u)
                sk_game_input(SK_GIN_DROP);
        } else if (notes || pressed) {
            sk_game_input(SK_GIN_FLAP);
        }
        enc_drop();
        ui.pg_down = 0;
        return;
    }
    if (smk_remote) {
        /* Knob Bank still opens settings; everything else is the surface card. */
        if (home == BT_TAP) {
            ui.menu = 1;
            ui.home = 0;
            ui.force = 1;
            enc_drop();
        }
        if (ui.menu) {
            /* Same OCT± OPEN/BACK taps as synth mode (UBOOT roast / ABOUT / CALIBRATION). */
            uint32_t oct = oct_taps(pressed, 1);
            if (!ui.home_t0)
                menu_input(oct);
            else
                enc_drop();
            return;
        }
#ifdef SKM_ON_DEVICE
        if (smk_remote == 1u)
            sk_live_poll(pressed);
        else if (smk_remote == 2u)
            sk_hui_poll(pressed);
#endif
        return;
    }
    if (smk_kb_chord) {                                 /* Knob Bank + Fader Bank: no bank flip, no menu */
        if (ui.home_t0)
            ui.home_t0 |= 2u;
        if (!((fm1_in.buttons >> 8) & 1u))
            smk_kb_chord = 0;
        home = BT_NONE;
    }
    uint32_t rec = btn_hold(&ui.rec_t0, B_REC, now, rec_hold_page());
    uint32_t seq = btn_hold(&ui.seq_t0, B_SEQ, now, !ui.menu && !ui.confirm);
    uint32_t save = btn_hold(&ui.save_t0, B_SAVE, now, !ui.menu && !ui.confirm);   /* held: UNDO (ui.c undo_swap) */
    uint32_t oct;
    uint32_t lay, combo = 0, lytap, lkeys, kq = 0;
    int32_t s, ks[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    {
        uint32_t fm6_chg;
        fm1_irq_off();
        fm6_chg = fm6_poll();                           /* FM6: SLOT turned -> its patch */
        for (k = 0; k < NTRK; k++)
            if (fm6_chg & (1u << k))
                patch_kill_now(&trk[k]);                /* kill sounding voices & FX tails immediately */
        fm1_irq_on();
    }
#if !SKM_FM4
    for (k = 0; k < NTRK; k++)                          /* a DIGITAL sound any other way (the paths convert it */
        if (trk[k].eng_req == ENGI_DIGITAL)             /* already): FM6 (fm4_convert.c) */
            fm4_track(&trk[k]);
#endif
    perf_latch_on = fx_latch & 1u;                      /* (MENU > FX LATCH; a settings load sets it too) */
    fx_usb_fixed = (ui_prefs & PREF_USB_FIXED) != 0u;   /* (MENU > USB LEVEL: fx.c, audio.c) */
    if (!ui.menu)
        usb_serial_apply();                             /* (MENU > USB SERIAL: when the menu has closed) */
    layer_lock_input(pressed);                          /* (#83: a button closes a locked layer) */
    layer_arm(pressed, now);
    layer_oct_open(pressed);                            /* (OCT± with a SET layer's button down: it opens now) */
    oct = oct_taps(pressed, ui.menu || ui.confirm || act_cols() || name_on() || layer_set_open());
    oct = layer_oct(pressed, oct);                      /* (a SET layer's OCT-: put back) */
    layer_masks();                                      /* seq.c: keys pressed with a layer's button are its own */
    lay = layer_held();
    if (!layer_allowed()) {
        perf_kill = 1;                                  /* (effects off until their keys are let go) */
        perf_latched = 0;                               /* (FX LATCH: the latched ones and the macros off) */
        perf_k[0] = perf_k[1] = perf_k[2] = perf_k[3] = 0;
    }
    else if (!kb_layer)
        perf_kill = 0;
    {   /* a key pressed with the button: a combo (its edge, or the ISR already took it); then not the grid's or a step's */
        static uint32_t kb_seen;
        lkeys = kb_layer & ~kb_seen;
        combo = lay && (notes || lkeys);
        kb_seen = kb_layer;
    }
    if (lay)
        lkeys |= notes & ~fm1_in.notes;                 /* (tapped and let go already) */
    notes &= ~kb_layer;
    if (lay) {                                          /* a layer's button held: keys, knobs and buttons are combos */
        combo |= (pressed & ~ly_bit(ui.ly)) != 0u;
        notes = 0;                                      /* (the keys are the layer's, not the grid's or a step's) */
        if (pressed & (1u << panel.btn[B_SAVE]))       /* no UNDO, no page */
            ui.save_t0 |= 2u;
        if (pressed & (1u << panel.btn[B_HOME]))       /* no menu, no HOME */
            ui.home_t0 |= 2u;
        if (pressed & (1u << panel.btn[B_SEQ]))
            ui.seq_t0 |= 2u;
        /* P5h: one knob, one card, on both builds and every page — so with a layer held all eight are
         * its combos: the first four are the layer's own (ui_layer.c layer_knob), the rest swallowed
         * here (a stray turn while a button is down still edits nothing) */
        for (k = 0; k < 8u; k++)
            if ((ks[k] = panel_knob(k)) != 0)
                combo = 1;
    } else if ((kq = (uint32_t)layer_knobs_quiet()) != 0) {   /* a layer letting go: the card knobs are nobody's */
        for (k = 0; k < 8u; k++)
            if (panel_knob(k) != 0)
                combo = 1;                              /* (with the button let go this frame: no tap) */
    }
    lytap = layer_gesture(now, combo);
    layer_show();
    layer_keys(lkeys);
    for (k = 0; k < 4u; k++)
        if (ks[k]) {
            layer_knob(k, ks[k]);
            ui.hot_col = (uint8_t)k;
            ui.hot_t = 40;
        }
    song.grid = (uint8_t)keys_mode();                 /* (the menu, a dialog: the keys play again; NAME: silent) */
    if (home == BT_TAP && ui.menu) {                    /* HOME (pressed, or held) closes the menu, from ABOUT too; */
        menu_close();                                   /* the release of the hold that opened it is no tap */
        home = BT_NONE;                                 /* (menu_close went HOME already) */
    } else if (home == BT_HOLD) {                       /* HOME held: open the menu, or leave it */
        if (ui.menu) {
            menu_close();
        } else {
            ui.menu = 1;                                /* (at the tab and row it was left at) */
            ui.home = 0;                                /* MENU owns knobs; HOME bank sleeps */
            ui.confirm = 0;                             /* (a clear dialog is cancelled, NAME too) */
            name_close();
            ui.force = 1;
            enc_drop();                                 /* drop detents from the hold that opened MENU */
        }
    }
    if (ui.menu || ui.confirm || name_on()) {
        /* REC does nothing in the menu, a dialog or NAME */
    } else if (rec == BT_HOLD) {
        rec_hold_clear();
    } else if (rec == BT_TAP) {
        rec_tap();
    }
    if (ui.menu) {                                      /* SAVE / REC taps do nothing here (HOME: above) */
        if (ui.save_t0)
            ui.save_t0 |= 2u;
        ui.pg_down = 0;
        /* Don't let HOME-bank / layer reads steal MENU knobs. */
        if (!ui.home_t0)
            menu_input(oct);
        else
            enc_drop();
        return;
    }
    if (name_on() && !ui.confirm) {                     /* NAME: the keys type, KNOB 1 / 2, OCT+ / OCT- (ui_name.c); */
        if (ui.save_t0)                                 /* SAVE does nothing */
            ui.save_t0 |= 2u;
        if (((pressed >> panel.btn[B_PLAY]) & 1u) && song.playing)
            transport_req = 2;                          /* PLAY stops a transport started meanwhile */
        ui.pg_down = 0;
        name_input(notes, oct);
        return;
    }
    if (save == BT_HOLD && !ui.home && cur_page()->fam == FAM_SAVE)
        undo_swap();                                    /* on the SAVE pages PATCH held is still the undo */
    else if (save == BT_HOLD)                           /* P5d: everywhere else it jumps to Performance */
        open_perf();
    else if (save == BT_TAP && !ui.confirm)             /* SAVE acts on release (a hold is the undo) */
        open_family(FAM_SAVE);
    if (ui.confirm) {                                   /* OCT- cancels, OCT+ does it; nothing else reacts */
        if (oct & 2u) {
            uint32_t kind = ui.confirm;
            ui.confirm = 0;
            ui.force = 1;
            if (kind == CF_OVR_PROJ) {                  /* overwrite: the NAME screen writes it */
                name_open(NK_PROJ_SAVE, ui.confirm_trk & 3u);
            } else if (kind == CF_OVR_USER) {
                name_open(NK_USER_SAVE, ui.confirm_trk);
            } else if (kind == CF_ERASE_USER) {
                up_ui(1u, ui.confirm_trk);
            } else if (kind == CF_INIT_SOUND) {
                set_engine(TSEL->eng_req);
                ui_message("SOUND INIT");
            } else if (kind == CF_TEST) {
                sk_test_start();
            } else if (kind == CF_UBOOT) {
                menu_uboot_enter();
            } else {
                set_engine(TSEL->eng_req);
                ui_message("SOUND INIT");
            }
        } else if (oct & 1u) {
            if (ui.confirm == CF_TEST) {             /* the TEST dialog opened from the menu: back to that row
                                                      * (sk_test_enter cleared ui.menu for the dialog) */
                ui.menu = 1;
                ui.menu_sel = MI_TEST;
                ui.home = 0;
            } else if (ui.confirm == CF_UBOOT) {
                if (ui.confirm_trk) {                /* asked from the list: back to that row */
                    ui.menu = 1;
                    ui.home = 0;
                }
                ui_message("UBOOT CANCELLED");
            }
            ui.confirm = 0;
            ui.force = 1;
        }
        ui.pg_down = 0;
        enc_drop();
        return;
    }
    if (lytap)                                          /* a layer's button acts on release (held: the layer) */
        layer_tap(lytap);
    if (seq == BT_HOLD) {
        for (k = 0; k < NPAGES; k++) if (PAGES[k].graph == GR_USER) break;
        if (k < NPAGES) { ui.home = 0; ui.page = (uint8_t)k; page_entered(); }
    } else if (seq == BT_TAP) {
        open_perf();
    }
    if (home == BT_TAP) {                               /* on HOME: the other musician bank */
        if (!ui.home || ui.lock)                        /* a page or a locked layer: HOME, as before */
            go_home();
        else
            smk_knob_bank();
    }
    cursor_fix();                                       /* LEN may have changed (knob, editor, load) */
    for (id = 0; id < 14u; id++) {
        if (!((pressed >> id) & 1u))
            continue;
        b = panel_btn_of(id);
        switch (b) {
        case B_PLAY:
            if (layer_play())                           /* (GLO held: RESTART) */
                break;
            transport_req = song.playing ? 2 : 1;
            break;
        case B_SEQ:
        case B_REC:                                     /* tap / hold: above */
        case B_SAVE:
        case B_FX:                                      /* the layers' buttons: ui_layer.c */
        case B_GLO:
        case B_SCL:
        case B_EDIT:
        case B_HOME:
            break;
        case B_OCTDN:
        case B_OCTUP: {
            uint32_t both = (1u << panel.btn[B_OCTDN]) | (1u << panel.btn[B_OCTUP]);
            if (act_cols() || layer_set_open())         /* action pages: enter / back (below); SET layers: OCT- */
                break;
            if ((fm1_in.buttons & both) == both)
                song.octave = 0;
            else
                song.octave += b == B_OCTDN ? (song.octave > -3 ? -1 : 0) : (song.octave < 3 ? 1 : 0);
            break;
        }
        default:                                        /* page buttons (GLO SCL ENV LFO EDIT ARP): when let go */
            if (!lay)                                   /* (with FX held: swallowed) */
                ui.pg_down |= (uint16_t)(1u << id);
            break;
        }
    }
    b = ui.pg_down & ~fm1_in.buttons;
    ui.pg_down &= (uint16_t)~b;
    for (id = 0; b; id++, b >>= 1)
        if (b & 1u)
            page_tap(panel_btn_of(id));
    if (act_cols() && (oct & 2u)) {                     /* action pages: OCT+ does the picked action, */
        act_do();
    } else if (act_cols() && (oct & 1u)) {              /* OCT- drops it, or (none picked) goes HOME */
        if (ui.act)
            ui.act = 0;
        else
            go_home();
    }
    song.grid = (uint8_t)keys_mode();
    if (song.grid)
        grid_keys(notes);

    /* #102: the knobs a layer took above are not read again here. The TIMER5 scan (10 kHz) counts detents while this
     * pass runs, so one landing after the layer's read went to the page as well: KNOB 1..4 edited the layer's control
     * and the page under it (HOME's sound, motion recorded), PRESETS could load a sound. They stay for the next pass */
    kq |= lay;
    if (ui.home && !kq) {                               /* encoders 0..7: bank knobs 1..8. Not the panel roles. */
        for (k = 0; k < 8u; k++) {
            int16_t *vp;
            const param_desc_t *d;
            uint32_t id = smk_bank_param(k);
            s = fm1_enc_take(k);
            if (!s)
                continue;
            if (id == P_VREG_REG) {                 /* P5: WHEEL's REG knob: one click = one registration */
                int32_t r = wheel_reg_match(&TSEL->p[P_E0]);
                if (r < 0) r = s > 0 ? 0 : 15;      /* custom bars: the first click picks the nearest end */
                else r = (int32_t)((r + s) % 16);
                if (r < 0) r += 16;
                wheel_reg_apply(&TSEL->p[P_E0], r);
                ui.hot_col = (uint8_t)k;
                ui.hot_t = 40;
                ui_message(wheel_reg_name(r));
                ui.force = 1;
                continue;
            }
            if (id == 0xFFFFu)                       /* P5c: tier 2's disabled knob does nothing */
                continue;
            d = track_desc(TSEL, id);
            vp = &TSEL->p[id];
            if (k < 4u) {
                ui.hot_col = (uint8_t)k;
                ui.hot_t = 40;
            }
            *vp = (int16_t)param_turn(d, *vp, smk_home_accel(k, s, d->fmt == F_ENUM ? 0 : d->max - d->min));
        }
    }
    /* P5h: the printed knobs ARE the page, left to right — KNOB 1..8 = card 1..8, every page, every
     * engine, both builds. The jobs the FM-1 map kept on the row have their own doors: the tempo on
     * the GLOBAL page's first card (GLO opens it), the presets on PATCH, the track on < and >, the
     * menu on HOME. That is what keeps a knob from reading one label and turning another. */
    if (!ui.home && !lay && !kq) {
        const page_t *pg = cur_page();
        for (k = 0; k < 8u; k++) {
            int16_t *hv;
            if ((s = panel_knob(k)) == 0)
                continue;
            if (page_desc(pg, k, &hv) ||
                ((pg->graph == GR_USER || pg->graph == GR_MOD) && k == 0u)) {
                ui.hot_col = (uint8_t)k;
                ui.hot_t = 40;
            }
            edit_param(k, s);
        }
    }
    ui_notices();
}

/* ---------------------------------------------------- panel setup --- */
/* 30 s without input: give up and keep the old table (a stuck key cannot hang the boot). A piano key cancels at
 * any time: the keys are not part of what is taught, so one works whatever the buttons' table says */
#define SETUP_IDLE_MS 30000u
#define SETUP_GIVE_UP(t0) (fm1_ms - (t0) > SETUP_IDLE_MS || fm1_in.notes != 0u)
static void setup_title(void)
{
    lcd_fill(0, 0, 240, 240, T_BG);
    {   /* the title with its icon (the menu row's), centred together; M from y 8 as before */
        const char *t = "HARDWARE CALIBRATION";
        int32_t x = (240 - (16 + 6 + text_w(&AF_M, t))) / 2;
        cv_begin(240, 24, T_BG);
        GFX_HOOK_ALIGN(0, 0, 240, 0, AL_H | AL_N(2), "calibration title centred");
        GFX_HOOK_ALIGN(0, HEAD_MY + AF_M_CAP_Y, 0, HEAD_MY + AF_M_CAP_Y + AF_M_CAP_H, AL_V | AL_PASS,
                       "header icon on its title's line");
        cv_icon_mid(x, 12, 16, ICON_X_DOCTOR, T_THEME, T_BG);
        cv_text(x + 22, HEAD_MY, &AF_M, t, T_TEXT);
        cv_blit(0, 5);
    }
    draw_text_box(0, 32, 240, &AF_S, "TEACH EACH BUTTON AND KNOB", T_MID, 1);
    lcd_fill(16, 56, 208, 1, T_LINE);
    draw_text_box(0, 206, 240, &AF_S, "ANY KEY: CANCEL", T_DIM, 1);
}
static void setup_show(const char *what, const char *name)     /* "PRESS" / "TURN RIGHT", the control */
{
    draw_text_box(0, 80, 240, &AF_S, what, T_MID, 1);
    draw_text_box(0, 100, 240, &AF_L, name, T_THEME, 1);
}
static void panel_setup(void)
{
    uint32_t i, used = 0, used_x = 0, t0 = fm1_ms;
    const panel_t old = panel;
    setup_title();
    while (panel_down(B_OCTDN) || panel_down(B_OCTUP)) {   /* wait for OCT-/OCT+ release */
        fm1_wdt_feed();
        if (SETUP_GIVE_UP(t0))
            goto timeout;
    }
    fm1_input_edges(0);
    smk_extra_edges();
    for (i = 0; i < NB; i++) {
        /* P6b: twelve labels are matrix cells (fm1_input_edges) and six are the extra keys
         * (`<` `>` FADER BANK CHORD NOTE REPEAT BT, smk_extra_edges): teach each from its own mask. */
        int extra = PANEL_DEFAULT.btn[i] >= PANEL_X;
        uint32_t p = 0, id, span = extra ? 6u : 14u;
        setup_show("PRESS", B_NAME[i]);
        t0 = fm1_ms;
        while (!(p & ~(extra ? used_x : used))) {
            fm1_wdt_feed();
            p |= extra ? smk_extra_edges() : fm1_input_edges(0);
            if (SETUP_GIVE_UP(t0))
                goto timeout;
        }
        for (id = 0; id < span; id++)
            if ((((p & ~(extra ? used_x : used)) >> id) & 1u))
                break;
        id += extra ? PANEL_X : 0u;
        panel.btn[i] = (uint8_t)id;
        if (extra) used_x |= 1u << (id - PANEL_X);
        else       used |= 1u << id;
    }
    used = 0;
    for (i = 0; i < NE; i++) {
        uint32_t e;
        int32_t st = 0;
        setup_show("TURN RIGHT", E_NAME[i]);
        for (e = 0; e < 7u; e++)
            fm1_enc_take(e);
        t0 = fm1_ms;
        for (;;) {
            fm1_wdt_feed();
            if (SETUP_GIVE_UP(t0))
                goto timeout;
            for (e = 0; e < 7u; e++)
                if (!((used >> e) & 1u) && (st = fm1_enc_take(e)) != 0)
                    break;
            if (e < 7u)
                break;
        }
        panel.enc[i] = (uint8_t)e;
        panel.dir[i] = (int8_t)(st > 0 ? 1 : -1);
        used |= 1u << e;
        fm1_delay_ms(300);
        fm1_enc_take(e);
    }
    panel.magic = PANEL_MAGIC;
    lcd_fill(0, 0, 240, 240, T_BG);
    ui.force = 1;
    return;
timeout:
    panel = old;
    lcd_fill(0, 0, 240, 240, T_BG);
    ui.force = 1;
    ui_message("SETUP CANCELLED");
}

/* --------------------------------------------- the wheels' calibration --- */
/* MENU > SYSTEM > CALIBRATE PITCH BEND / CALIBRATE MOD WHEEL (wheel_cal.h has the record, wheel_cal.c the
 * flash object). A wizard in panel_setup's manner: `>` records the step shown, `<` (or OCT-) gives up and
 * the calibration already in flash stays. The pitch wheel has a spring, so its released count is the bend's
 * centre and the two ends of its travel the bend's ends; the mod wheel has none (no rubber to return it), so
 * only its bottom (CC1 0) and its top (CC1 127) are taught.
 *
 * Ask the pot, do not force it: its own end is where the wiper stops, not where the plastic does. What it
 * reports past a learned end is not extrapolated either: the scan clamps (hal/fm1_input.h smk_pitch /
 * smk_mod), so a pot that drifts further later still bends by exactly one wheel's travel. */
#define WCAL_IDLE_MS 60000u                     /* a step left alone this long gives up (a stuck button) */

#if defined(SKM_SMK_PANEL)
/* The companion has no pots: menu_input's call raises the request the plug-in turns into a roast
 * (SettingsDesk.h ModalOverlay Kind::WcalRoast). 1 = pitch, 2 = mod. */
static uint32_t wcal_req;
static void wheel_cal_pitch(void) { wcal_req = 1u; }
static void wheel_cal_mod(void) { wcal_req = 2u; }
/* M5: same cross-thread drain as sk_test_take (menu_items.c) — atomic exchange, not load-then-store. */
int sk_host_wheel_cal_take(void)
{
    return (int)__atomic_exchange_n(&wcal_req, 0u, __ATOMIC_ACQ_REL);
}
#else
/* this unit's wheel counts (0..1023). On the keyboard the 10 kHz scan (hal/fm1_input.h smk_wheel) keeps
 * them live while the wizard blocks; a build with no panel to measure scripts them (the UI tests) */
#ifdef SMK_WCAL_SCAN
#define WCAL_RAW(w) ((int32_t)smk_wheel[(w)])
#else
static int32_t wcal_sim[3];                     /* ui_test.c: the count each step sees (< 0: the user's `<`) */
#define WCAL_RAW(w) (wcal_sim[(w)])
#endif

static int32_t wcal_now(uint32_t w)
{
    int32_t v = WCAL_RAW(w);
    return v < 0 ? 0 : v > 1023 ? 1023 : v;
}
/* the pot over 16 ms: one sample is its noise, the mean the position the user meant */
static int32_t wcal_take(uint32_t w)
{
    int32_t sum = 0;
    uint32_t i;
    for (i = 0; i < 16u; i++) {
        fm1_wdt_feed();
        sum += wcal_now(w);
        fm1_delay_ms(1);
    }
    return sum / 16;
}
/* one step's screen: the title, what to do, the pot live, what the earlier steps recorded. Two 240 x 120
 * bands, like sk_test_mode: the canvas holds at most 124 rows (gfx.c CV_MAX) */
static void wcal_draw(const char *title, const char *step, const char *note, int32_t raw,
                      const char *const *lab, const int32_t *got, uint32_t n)
{
    char b[8];
    uint32_t i;
    cv_begin(240, 120, T_BG);
    cv_text_in(0, 4, 240, &AF_M, title, T_ACCENT, T_BG);
    cv_text_in(0, 26, 240, &AF_M, step, T_TEXT, T_BG);
    cv_text_in(0, 46, 240, &AF_S, note, T_MID, T_BG);
    cv_rule(16, 66, 208, 1);
    fmt_int(b, raw);
    cv_text_on(24, 78, &AF_S, "RAW", T_MID, T_BG);
    cv_text_r(216, 72, &AF_L, b, T_THEME, T_BG);
    cv_rect(24, 108, 192, 10, T_SURF);                        /* the travel in one strip */
    cv_rect(24, 108, (int32_t)(raw * 192 / 1023), 10, T_THEME);
    cv_blit(0, 0);
    cv_begin(240, 120, T_BG);
    cv_oy = -120;
    for (i = 0; i < n; i++) {
        fmt_int(b, got[i]);
        cv_text_on(40, 132 + (int32_t)i * 18, &AF_S, lab[i], T_TEXT, T_BG);
        cv_text_r(200, 132 + (int32_t)i * 18, &AF_S, b, T_THEME, T_BG);
    }
    cv_text_in(0, 212, 240, &AF_S, lang_str("> SET    < CANCEL"), T_DIM, T_BG);
    cv_oy = 0;
    cv_blit(0, 120);
}
/* one step: the pot live, `>` records it, `<` / OCT- / WCAL_IDLE_MS give up. 1 recorded, 0 given up */
static int wcal_step(uint32_t w, uint32_t idx, const char *title, const char *step, const char *note,
                     const char *const *lab, const int32_t *got, uint32_t n, int32_t *out)
{
#ifdef SMK_WCAL_SCAN
    uint32_t t0 = fm1_ms;
    int32_t shown = -1, raw;
    int held = 1;                               /* (`>` from before the step: its release comes first) */
    (void)idx;
    for (;;) {
        fm1_wdt_feed();
        raw = wcal_now(w);
        if (panel_down(B_RIGHT)) {
            if (!held) {
                *out = wcal_take(w);
                return 1;
            }
            held = 1;
        } else {
            held = 0;
        }
        if (panel_down(B_LEFT) || panel_down(B_OCTDN))
            return 0;
        if ((int32_t)(fm1_ms - t0) > (int32_t)WCAL_IDLE_MS)
            return 0;
        if (raw != shown) {                     /* (only when the pot moves: no flicker, no cost) */
            shown = raw;
            wcal_draw(title, step, note, raw, lab, got, n);
        }
        fm1_delay_ms(4);
    }
#else
    (void)w; (void)title; (void)step; (void)note; (void)lab; (void)got; (void)n;
    /* no pot to watch: the scripted count is this step's answer (< 0: the user's `<`) */
    if (wcal_sim[idx] < 0)
        return 0;
    *out = wcal_sim[idx];
    return 1;
#endif
}
/* the last step's verdict, then the flash write (wheel_cal.c: now, or at the first stop while playing) */
static void wcal_done(uint32_t rc, const char *ok, const char *no)
{
    ui_message(rc == 0u ? ok : rc == 1u ? lang_str("SAVED WHEN STOPPED") : no);
    lcd_fill(0, 0, 240, 240, T_BG);
}
static void wheel_cal_pitch(void)
{
    const char *lab[3];
    int32_t got[3] = {0, 0, 0};
    uint32_t rc = 2u;
    while (panel_down(B_OCTDN) || panel_down(B_OCTUP))     /* (the row was opened with OCT+) */
        fm1_wdt_feed();
    lab[0] = lang_str("CENTRE");
    lab[1] = lang_str("TOP");
    lab[2] = lang_str("BOTTOM");
    if (!wcal_step(0u, 0u, lang_str("CALIBRATE PITCH BEND"), lang_str("LET THE WHEEL GO"),
                   lang_str("HANDS OFF"), lab, got, 0u, &got[0]))
        goto cancel;
    if (!wcal_step(0u, 1u, lang_str("CALIBRATE PITCH BEND"), lang_str("PUSH IT TO THE TOP"),
                   lang_str("DON'T FORCE IT"), lab, got, 1u, &got[1]))
        goto cancel;
    if (!wcal_step(0u, 2u, lang_str("CALIBRATE PITCH BEND"), lang_str("PULL IT TO THE BOTTOM"),
                   lang_str("DON'T FORCE IT"), lab, got, 2u, &got[2]))
        goto cancel;
    /* a centre with travel either side of it: wheel_cal.h wcal_pitch_ok asks the record the same */
    if (got[0] <= 0 || got[0] >= 1023 || got[1] - got[0] < SMK_WCAL_MIN || got[0] - got[2] < SMK_WCAL_MIN) {
        ui_message(lang_str("NOT ENOUGH TRAVEL"));
        lcd_fill(0, 0, 240, 240, T_BG);
        return;
    }
    wcal_set_pitch(got[0], got[1], got[2]);
    rc = (uint32_t)wcal_save();
    wcal_done(rc, lang_str("PITCH BEND CALIBRATED"), lang_str("CALIBRATION NOT SAVED"));
    return;
cancel:
    ui_message(lang_str("CALIBRATION CANCELLED"));
    lcd_fill(0, 0, 240, 240, T_BG);
}
static void wheel_cal_mod(void)
{
    const char *lab[2];
    int32_t got[2] = {0, 0};
    uint32_t rc = 2u;
    while (panel_down(B_OCTDN) || panel_down(B_OCTUP))
        fm1_wdt_feed();
    lab[0] = lang_str("BOTTOM");
    lab[1] = lang_str("TOP");
    if (!wcal_step(1u, 0u, lang_str("CALIBRATE MOD WHEEL"), lang_str("WHEEL ALL THE WAY DOWN"),
                   lang_str("DON'T FORCE IT"), lab, got, 0u, &got[0]))
        goto cancel;
    if (!wcal_step(1u, 1u, lang_str("CALIBRATE MOD WHEEL"), lang_str("WHEEL ALL THE WAY UP"),
                   lang_str("DON'T FORCE IT"), lab, got, 1u, &got[1]))
        goto cancel;
    if (got[0] <= 0 || got[1] < 0 || got[0] - got[1] < SMK_WCAL_MIN) {
        ui_message(lang_str("NOT ENOUGH TRAVEL"));
        lcd_fill(0, 0, 240, 240, T_BG);
        return;
    }
    wcal_set_mod(got[0], got[1]);
    rc = (uint32_t)wcal_save();
    wcal_done(rc, lang_str("MOD WHEEL CALIBRATED"), lang_str("CALIBRATION NOT SAVED"));
    return;
cancel:
    ui_message(lang_str("CALIBRATION CANCELLED"));
    lcd_fill(0, 0, 240, 240, T_BG);
}
#endif                                                  /* (SKM_SMK_PANEL: the roast instead) */

/* ------------------------------------------------------------ test mode --- */
/* SKM_TEST_MODE=0 (the default, set at the top of this file and in core.h) compiles the QA screen out:
 * it is the largest single feature that is only ever used on the bench, and the app slot has no room
 * for it in a release image. The MENU row stays where it is when the flag is clear — MI_TEST's index
 * cannot move without shifting MI_ABOUT, the plugin's kMi sync (tests/menu_sync_test.py) and SYSTEM's
 * row height (ui_menu.c mr_h), so with the flag clear the row is inert: sk_test_enter (menu_items.c)
 * returns without raising the dialog. */
#if defined(SKM_ON_DEVICE) && SKM_TEST_MODE
/* MENU > TEST > TEST MODE, the panel's QA page (ui_menu.c menu_input, after the START TEST MODE? dialog).
 * Every input on one screen: the 37 keys, the 8 knobs, the 4 faders, pitch / mod / sustain, the 18 printed
 * buttons and the 16 pads. Each lights while it moves, a control once used stays tinted, and each section
 * counts what has been touched (a QA pass is complete when every count is full). Nothing is stored.
 *
 * There is no exit but a power cycle: this loop never returns, so nothing the main loop serves (the OCT- +
 * OCT+ UBOOT hold, USB requests, the editor, settings saves) can run. The watchdog is fed here, so the board
 * does not reset on its own. The 10 kHz TIMER5 scan still fills the encoders / keys / pads and the audio ISR
 * still plays, which is what makes the keys and pads audible while testing.
 * Two 240 x 120 bands: the display is drawn in strips of at most 124 rows (gfx.c CV_MAX). */
#define TM_KEYS  SMK_NKEYS
#define TM_FADER 4u
#define TM_WHL   3u
#define TM_AN    (TM_FADER + TM_WHL)
#define TM_KW    10                                       /* a key cell */
#define TM_KH    9
#define TM_KP    11                                       /* its pitch (1 px between) */
#define TM_KX    16
#define TM_KC1   19u                                      /* keys 1..19 on the first row, 20..37 on the second */
static const uint8_t TM_FAD[TM_FADER] = {SMK_FADER1, SMK_FADER2, SMK_FADER3, SMK_FADER4};
static const char *const TM_TXT[2][3] = {                 /* EN / ID (MENU > LANG): the instruction, verbatim */
    {"Testing Mode - touch any button, faders,", "keys, or drumpads.", "Restart keyboard to exit."},
    {"Mode testing - pencet tombol, fader, key,", "atau pad yang mana aja.", "Restart keyboard buat keluar."},
};
static struct {
    uint8_t k_lvl[TM_KEYS];                             /* 0 up, 1 first contact only, 2 down */
    uint8_t k_seen[TM_KEYS];
    uint8_t e_seen, a_seen;                             /* a bit per knob / per fader, wheel */
    uint32_t b_lvl, b_seen;                             /* the 18 buttons (the taught map, panel_down) */
    uint32_t p_lvl, p_seen;                             /* the 16 pads */
    uint32_t e_t[8], a_t[TM_AN];                        /* when each last moved (its cell stays lit a moment) */
    uint32_t hot;                                       /* knobs 0..7, then the analog controls */
    uint8_t e_dir[8];
    uint8_t nk, ne, na, nb, np;
    int16_t an[TM_AN];                                  /* the last raw (0..1023) */
    int16_t praw[8];                                    /* the back row's last raw >> 2 (0..255), for the redraw */
} tm;

static void tm_tally(char *b, const char *name, uint32_t n, uint32_t all)   /* "KEYS 12/37" */
{
    uint32_t l = 0, i;
    for (i = 0; name[i] && l < 16u; i++)
        b[l++] = name[i];
    b[l++] = ' ';
    if (n >= 10u)
        b[l++] = (char)('0' + (n / 10u) % 10u);
    b[l++] = (char)('0' + n % 10u);
    b[l++] = '/';
    if (all >= 10u)
        b[l++] = (char)('0' + (all / 10u) % 10u);
    b[l++] = (char)('0' + all % 10u);
    b[l] = 0;
}
static uint32_t tm_analog(uint32_t i)                     /* a fader / wheel's live raw, 0..1023 */
{
    int32_t v = i < TM_FADER ? smk_an[TM_FAD[i]] : smk_wheel[i - TM_FADER];
    if (v < 0)
        v = 0;
    return v > 1023 ? 1023u : (uint32_t)v;
}
static int tm_poll(void)                                  /* read everything; 1 when the screen must redraw */
{
    int ch = 0;
    uint32_t i, hot = 0;
    for (i = 0; i < TM_KEYS; i++) {
        uint8_t l = smk_key_st[i] == 2u ? 2u : smk_key_st[i] ? 1u : 0u;
        if (l != tm.k_lvl[i]) {
            tm.k_lvl[i] = l;
            ch = 1;
        }
        if (l && !tm.k_seen[i]) {
            tm.k_seen[i] = 1;
            tm.nk++;
            ch = 1;
        }
    }
    for (i = 0; i < 8u; i++) {                            /* the printed knobs, left to right (raw encoders) */
        int32_t s = fm1_enc_take(i);
        if (!s)
            continue;
        tm.e_t[i] = fm1_ms;
        tm.e_dir[i] = (uint8_t)(s > 0 ? 1u : 0u);
        if (!(tm.e_seen & (1u << i))) {
            tm.e_seen |= (uint8_t)(1u << i);
            tm.ne++;
        }
        ch = 1;
    }
    for (i = 0; i < NB; i++) {                            /* the 18 printed buttons, as panel_down reads them */
        uint32_t on = panel_down(i);
        if (on != ((tm.b_lvl >> i) & 1u)) {
            tm.b_lvl = (tm.b_lvl & ~(1u << i)) | (on << i);
            ch = 1;
        }
        if (on && !(tm.b_seen & (1u << i))) {
            tm.b_seen |= 1u << i;
            tm.nb++;
            ch = 1;
        }
    }
    for (i = 0; i < SMK_NPADS; i++) {
        uint32_t on = smk_pad_down[i];
        if (on != ((tm.p_lvl >> i) & 1u)) {
            tm.p_lvl = (tm.p_lvl & ~(1u << i)) | (on << i);
            ch = 1;
        }
        if (on && !(tm.p_seen & (1u << i))) {
            tm.p_seen |= 1u << i;
            tm.np++;
            ch = 1;
        }
    }
    for (i = 8u; i < 16u; i++) {                          /* the back row's raw: redraw while a hit moves it */
        int32_t v = smk_pad_raw[i];
        v = v < 0 ? -1 : v >> 2;
        if (v < tm.praw[i - 8u] - 1 || v > tm.praw[i - 8u] + 1) {   /* a count either way is noise */
            tm.praw[i - 8u] = (int16_t)v;
            ch = 1;
        }
    }
    for (i = 0; i < TM_AN; i++) {                         /* faders, pitch, mod, sustain: the raw ADC */
        int32_t v = (int32_t)tm_analog(i);
        if (v > tm.an[i] + 4 || v < tm.an[i] - 4) {        /* (a fader's noise is a count or two) */
            tm.an[i] = (int16_t)v;
            tm.a_t[i] = fm1_ms;
            if (!(tm.a_seen & (uint8_t)(1u << i))) {
                tm.a_seen |= (uint8_t)(1u << i);
                tm.na++;
            }
            ch = 1;
        }
    }
    for (i = 0; i < 8u; i++)                              /* a knob's cell stays lit 150 ms after a click */
        if (tm.e_t[i] && fm1_ms - tm.e_t[i] < 150u)
            hot |= 1u << i;
    for (i = 0; i < TM_AN; i++)
        if (tm.a_t[i] && fm1_ms - tm.a_t[i] < 200u)
            hot |= 1u << (8u + i);
    if (hot != tm.hot) {
        tm.hot = hot;
        ch = 1;
    }
    return ch;
}
static uint16_t tm_cell(uint32_t on, uint32_t seen, uint32_t hot)   /* a control's fill */
{
    return hot ? T_ACCENT : on ? T_THEME : seen ? T_SEL : T_RAISE;
}
static void tm_key_grid(void)
{
    uint32_t i;
    for (i = 0; i < TM_KEYS; i++) {
        uint32_t row = i < TM_KC1 ? 0u : 1u, col = i < TM_KC1 ? i : i - TM_KC1;
        cv_rect((int32_t)(TM_KX + col * TM_KP), (int32_t)(80u + row * 10u), TM_KW, TM_KH,
                tm.k_lvl[i] == 2u ? T_ACCENT : tm.k_lvl[i] ? T_REC : tm.k_seen[i] ? T_SEL : T_RAISE);
    }
}
static void tm_knobs(void)
{
    uint32_t i;
    char b[2] = {0, 0};
    for (i = 0; i < 8u; i++) {
        int32_t x = 17 + (int32_t)i * 26, y = 134, w = 24, h = 13;
        int hot = (int)((tm.hot >> i) & 1u);
        uint16_t bg = tm_cell(0, (tm.e_seen >> i) & 1u, (uint32_t)hot);
        cv_rrect(x, y, w, h, -3, bg, T_BG);
        b[0] = (char)('1' + i);
        cv_text_in(x, y + CAP_IN(S, h), w, &AF_S, b, hot ? T_INK : T_TEXT, bg);
    }
}
static void tm_faders(void)
{
    static const char *const L[TM_AN] = {"1", "2", "3", "4", "P", "M", "S"};
    uint32_t i;
    char b[2] = {0, 0};
    for (i = 0; i < TM_AN; i++) {
        int32_t x = 9 + (int32_t)i * 32, y = 163, w = 30, h = 15;
        int32_t v = tm.an[i];
        int hot = (int)((tm.hot >> (8u + i)) & 1u);
        int32_t bx = x + 2, bw = w - 4, fill = 0;
        uint16_t bg = tm_cell(0, (tm.a_seen >> i) & 1u, (uint32_t)hot);
        cv_rrect(x, y, w, h, -3, bg, T_BG);
        b[0] = L[i][0];
        cv_text_in(x, y + CAP_IN(S, h), w, &AF_S, b, hot ? T_INK : T_TEXT, bg);
        if (i < TM_FADER) {                               /* a fader: the level from the left */
            fill = v * bw / 1023;
        } else if (i == TM_FADER) {                       /* pitch: from the middle, either way */
            int32_t d = v - (int32_t)SMK_PITCH_MID;
            /* the hardware's half-travel is SMK_PITCH_MID..SMK_PITCH_HI (124 counts), not 512: the old
             * divisor filled ~3 px of the 13 px half-bar at full deflection */
            fill = (d < 0 ? -d : d) * (bw / 2) / (int32_t)(SMK_PITCH_HI - SMK_PITCH_MID);
            if (d < 0)
                bx += bw / 2 - fill;
            else
                bx += bw / 2;
        } else if (i == TM_FADER + 2u) {                  /* sustain: a switch */
            fill = v < 256 ? bw : 0;
        } else {                                          /* mod: the level from the left */
            fill = v * bw / 1023;
        }
        if (fill > 0)
            cv_rect(bx, y + h - 4, fill, 2, hot ? T_INK : T_THEME);
    }
}
static void tm_buttons(void)
{
    uint32_t i;
    for (i = 0; i < NB; i++) {
        int32_t x = 8 + (int32_t)(i % 9u) * 25, y = 192 + (int32_t)(i / 9u) * 10;
        cv_rect(x, y, 23, 9, tm_cell((tm.b_lvl >> i) & 1u, (tm.b_seen >> i) & 1u, 0));
    }
}
static void tm_pads(void)
{
    uint32_t i;
    for (i = 0; i < SMK_NPADS; i++) {
        int32_t x = 8 + (int32_t)i * 14;
        /* the two pad text lines above span y 214..237, so the cells go below them (band rows
         * 114..119); they used to sit at y 224 and were overpainted by the "DN" line */
        cv_rect(x, 234, 13, 5, tm_cell((tm.p_lvl >> i) & 1u, (tm.p_seen >> i) & 1u, 0));
    }
}
/* "B 000 000 ...": the back row's live raw sample, scaled to 0..255. A dead row reads the same three
 * digits at every pad whatever is pressed; a row that is sampled moves on a hit. (The console's `pad`
 * command carries the unscaled numbers and the mux-B completion count.) */
static void tm_pads_b(char *d)
{
    uint32_t i, l = 0;
    d[l++] = 'B';
    for (i = 8u; i < 16u; i++) {
        int32_t v = smk_pad_raw[i];
        d[l++] = ' ';
        if (v < 0) {
            d[l++] = '-';
            d[l++] = '-';
            d[l++] = '-';
            continue;
        }
        v >>= 2;
        d[l++] = (char)('0' + (v / 100) % 10);
        d[l++] = (char)('0' + (v / 10) % 10);
        d[l++] = (char)('0' + v % 10);
    }
    d[l] = 0;
}
static void tm_u32(char *d, uint32_t *l, uint32_t v)
{
    char t[10];
    uint32_t n = 0;
    do
        t[n++] = (char)('0' + v % 10u);
    while ((v /= 10u) != 0);
    while (n)
        d[(*l)++] = t[--n];
}
/* the mux-B conversions that completed / ran out of ticks: a live ADC with a dead row points at the
 * pad logic, a frozen count points at the PC9 path itself. Prefixed with the back row's down state -
 * one character per pad, '#' held - so a press that never reaches the map is visible here. */
static void tm_pads_cnt(char *d)
{
    uint32_t l = 0, i;
    d[l++] = 'D';
    d[l++] = 'N';
    d[l++] = ' ';
    for (i = 8u; i < 16u; i++)
        d[l++] = smk_pad_down[i] ? '#' : '.';
    d[l++] = ' ';
    d[l++] = 'B';
    d[l++] = ' ';
    d[l++] = 'o';
    d[l++] = 'k';
    d[l++] = ' ';
    tm_u32(d, &l, smk_b_ok);
    d[l++] = ' ';
    d[l++] = 'm';
    d[l++] = 'i';
    d[l++] = 's';
    d[l++] = 's';
    d[l++] = ' ';
    tm_u32(d, &l, smk_b_miss);
    d[l] = 0;
}
static void tm_draw(void)
{
    char b[24];
    char bp[40];
    uint32_t id = (ui_prefs & PREF_LANG) != 0u ? 1u : 0u;
    /* band 1: the title, the instruction (the menu's language), the keys */
    cv_begin(240, 120, T_BG);
    cv_text_in(0, 2, 240, &AF_M, lang_str("TEST MODE"), T_ACCENT, T_BG);
    cv_text_in(0, 23, 240, &AF_S, TM_TXT[id][0], T_TEXT, T_BG);
    cv_text_in(0, 36, 240, &AF_S, TM_TXT[id][1], T_TEXT, T_BG);
    cv_text_in(0, 49, 240, &AF_S, TM_TXT[id][2], T_THEME, T_BG);
    cv_rule(8, 66, 224, 1);
    tm_tally(b, "KEYS", tm.nk, TM_KEYS);
    cv_text_in(8, 70, 120, &AF_S, b, T_MID, T_BG);
    tm_key_grid();
    cv_blit(0, 0);
    /* band 2: the knobs, the faders and wheels, the buttons, the pads */
    cv_begin(240, 120, T_BG);
    cv_oy = -120;
    tm_tally(b, "KNOBS", tm.ne, 8u);
    cv_text_in(8, 122, 120, &AF_S, b, T_MID, T_BG);
    tm_knobs();
    tm_tally(b, "FADERS + WHEELS", tm.na, TM_AN);
    cv_text_in(8, 151, 150, &AF_S, b, T_MID, T_BG);
    tm_faders();
    tm_tally(b, "BUTTONS", tm.nb, NB);
    cv_text_in(8, 182, 120, &AF_S, b, T_MID, T_BG);
    tm_buttons();
    tm_pads_b(bp);                                        /* the back row's live raw, not a tally */
    cv_text_in(0, 214, 240, &AF_S, bp, T_MID, T_BG);
    tm_pads_cnt(bp);
    cv_text_in(0, 226, 240, &AF_S, bp, T_TEXT, T_BG);
    cv_oy = 0;
    cv_blit(0, 120);
}
static void sk_test_mode(void)
{
    uint32_t i, rel, ed;
    memset(&tm, 0, sizeof tm);
    bootguard.pending = 0;                                /* H1: the trap never returns to the main loop,
                                                           * so without this each QA session looks like a hang
                                                           * and failed >= 2 lands the next boot in UBOOT */
    bootguard.failed = 0;
    for (i = 0; i < TM_AN; i++)                           /* the resting position is not "tested" */
        tm.an[i] = (int16_t)tm_analog(i);
    for (i = 0; i < NB; i++)
        tm.b_lvl |= panel_down(i) << i;
    for (i = 0; i < SMK_NPADS; i++)
        tm.p_lvl |= (uint32_t)smk_pad_down[i] << i;
    for (i = 0; i < SMK_NPADS; i++)                       /* M2: a pad struck before HOME opened the MENU
                                                           * loses its note-off once the trap owns the pads */
        if (pad_held_note[i]) {
            input_off(TSEL, pad_held_note[i]);
            pad_held_note[i] = 0;
        }
    lcd_fill(0, 0, 240, 240, T_BG);
    ui.menu = 0;                                          /* (the dialog was the way in) */
    ui.confirm = 0;
    ui.force = 0;
    ui.home = 0;
    tm_draw();
    for (;;) {
        fm1_wdt_feed();                                   /* (nothing else feeds it: the main loop is here) */
        /* M2: the pads' scan only emits MIDI when smk_ctrl is on, so in synth mode the QA page would
         * count and light them silently. Drain the edges here and play only the playable actions
         * (PAD_HIT / PAD_LANE) - deliberately not the page-navigation / FX / drawbar ones. */
        ed = smk_pad_edges(&rel);
        for (i = 0; i < SMK_NPADS; i++) {
            const pad_action_t *a = pad_get(i);
            if (((rel >> i) & 1u) && pad_held_note[i]) {
                input_off(TSEL, pad_held_note[i]);
                pad_held_note[i] = 0;
            }
            if (((ed >> i) & 1u) && a->act == PAD_HIT)
                pad_strike(i, TSEL, a->param);
        }
        if (tm_poll())
            tm_draw();
        fm1_delay_ms(4);
    }
}
#else
/* The host / companion has no panel to test: MENU > TEST raises the roast the plug-in shows (menu_items.c
 * sk_test_start, SettingsDesk.h ModalOverlay Kind::TestRoast). A device build with SKM_TEST_MODE=0 has
 * neither the screen nor the roast: its row is inert (menu_items.c sk_test_enter). */
#endif
