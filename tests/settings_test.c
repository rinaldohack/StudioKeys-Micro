/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#define __attribute__(x)
#define NENGINES 9u
#define UP_SLOTS 32u
#define UP_FAV_WORDS ((UP_SLOTS + 31u) / 32u)
#define ENGI_SAMPLE 4u                           /* (core.h: SAMPLE, DRUM, the retired PERC set) */
#define ENGI_DRUM 10u
#define ENGI_SLICE 13u                           /* (core.h: 13, the WAVETABLE now; was SLICE) */
#define SMP_SET_PERC 4u
static uint8_t fx_lowcut;
static void fm1_led_key(unsigned k, int on) { (void)k; (void)on; }
static int fm1_enc_take(unsigned k) { (void)k; return 0; }
static void lcd_sync(void) {}
static void lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *p)
{ (void)x; (void)y; (void)w; (void)h; (void)p; }
#include "../firmware/src/gfx.c"
#include "../firmware/src/panel.c"
static void settings_save(void) {}
/* P14: settings_persist hands the restored metronome to the audio side (fx.c: not built here) */
static void metro_set(uint32_t level, uint32_t countin) { (void)level; (void)countin; }
/* P13: settings_persist stores the live key split (owned by seq.c) in two scratch bytes; this test
 * builds the settings code alone, so stand in for the sequencer's three variables and setter. */
static uint8_t split_note, split_lo, split_hi = 1;
static void split_set(uint32_t note, uint32_t lo, uint32_t hi)
{
    split_note = (uint8_t)(note > 127u ? 0u : note);
    split_lo = (uint8_t)(lo % 4u);
    split_hi = (uint8_t)(hi % 4u);
}
#if __has_include("../firmware/src/favorites.c")
#include "../firmware/src/favorites.c"
#endif
#include "../firmware/src/settings_persist.c"
static uint8_t *palette_ice_mark(void) { return &favorites.factory[15][28]; }
int main(void)
{
    persist_t original = {0}, p;
    original.magic = PERSIST_MAGIC;
    original.palette = 4; original.bold = original.lowcut = original.zoom = 1;   /* old id 4: MONO, now GREY */
    original.panel = PANEL_DEFAULT; original.panel.enc[0] = 3;
    original.favorites.factory[8][0] = 1;
    original.favorites.user[0] = 1u << 31; original.favorites.filter = 1;
    p = original;
    assert(settings_import(&p, sizeof p) == 1); settings_init();
    assert(settings.palette == UI_ICE_INDEX && fx_lowcut && settings.zoom && panel.enc[0] == 3);
    assert(favorites.factory[15][28] == 1);                       /* first saved GREY moves to ICE once */
    assert(p.palette == palette_to_stored(UI_GREY_INDEX));        /* the import still mapped old MONO onto GREY */
    {   /* every old id maps to a palette; tagged ids round trip; anything else is GREY */
        persist_t q = original;
        for (uint32_t i = 0; i < 20u; i++) assert(palette_from_stored(i) < NPALETTES);
        assert(palette_from_stored(13) == 6u && palette_from_stored(11) == 7u && palette_from_stored(19) == 7u);
        for (uint32_t i = 0; i < NPALETTES; i++) assert(palette_from_stored(palette_to_stored(i)) == i);
        assert(palette_from_stored(40) == UI_GREY_INDEX && !palette_stored_ok(40) && palette_stored_ok(3));
        /* 1.0.2: the old MONO keeps its id as GREY (a saved MONO looks the same); the new black and white MONO is
         * appended, a new id */
        assert(palette_from_stored(UI_PAL_TAG + 0u) == UI_GREY_INDEX && !strcmp(UI_PALETTES[UI_GREY_INDEX].name, "GREYSCALE"));
        assert(UI_BW_INDEX == 8u && !strcmp(UI_PALETTES[UI_BW_INDEX].name, "MONO") &&
               palette_from_stored(UI_PAL_TAG + UI_BW_INDEX) == UI_BW_INDEX && palette_stored_ok(UI_PAL_TAG + UI_BW_INDEX));
        q.palette = palette_to_stored(5);
        assert(settings_import(&q, sizeof q) == 1 && settings.palette == 5u);
        settings.magic = SETTINGS_MAGIC_OLD; settings.palette = 13; settings_init();   /* retained SET3 */
        assert(settings.magic == SETTINGS_MAGIC && settings.palette == 6u);
        p = original; assert(settings_import(&p, sizeof p) == 1); settings_init();
    }
#ifdef SKM_FAVORITES
    {   /* a SLICE favourite (engine 13, retired) stays in its byte: a stored number, not a sound to load */
        persist_t q = original;
        q.favorites.factory[ENGI_SLICE][1] = 1u << 3;
        assert(settings_import(&q, sizeof q) == 1 && (favorites.factory[ENGI_SLICE][1] & (1u << 3)));
        p = original; assert(settings_import(&p, sizeof p) == 1);
    }
    assert(favorite_has(8, 0) && favorite_has(NENGINES, 31) && favorites.filter);
    {   /* the remote mode rides the settings (ui_input.c smk_remote_chord; main.c skm_init reads it) */
        persist_t q = original;
        q.favorites.factory[15][23] = 2;
        assert(settings_import(&q, sizeof q) == 1 && favorites.factory[15][23] == 2);
        p = original; assert(settings_import(&p, sizeof p) == 1);
    }
    {   /* SAMPLE's PERC starred (preset 4, retired): DRUM's kit (preset 0) instead; SAMPLE's others kept; twice the same */
        persist_t q = original;
        q.favorites.factory[ENGI_SAMPLE][0] = 1u << SMP_SET_PERC | 1u << 2;
        /* (DRUM retired in Stage 3: the PERC star becomes SAMPLE set 0's, beside the one it had) */
        assert(settings_import(&q, sizeof q) == 1 && favorites.factory[ENGI_SAMPLE][0] == (1u << 2 | 1u));
        settings_export(&q);
        assert(settings_import(&q, sizeof q) == 1 && favorites.factory[ENGI_SAMPLE][0] == (1u << 2 | 1u));
        p = original; assert(settings_import(&p, sizeof p) == 1);
    }
#endif
    {   /* P14: the METRO level and COUNT-IN switch ride in factory[15][26]; 0 in an older record is both off */
        p = original;
        p.favorites.factory[15][26] = 0;
        assert(settings_import(&p, sizeof p) == 1 && settings_metro == 0u && settings_countin == 0u);
        settings_metro = 3; settings_countin = 1;
        settings_export(&p);
        assert(p.favorites.factory[15][26] == (3u | 1u << 4));
        settings_metro = settings_countin = 0;
        assert(settings_import(&p, sizeof p) == 1 && settings_metro == 3u && settings_countin == 1u);
        p.favorites.factory[15][26] = 0xFF;             /* a corrupt byte: the level clamps */
        assert(settings_import(&p, sizeof p) == 1 && settings_metro < 5u && settings_countin == 1u);
        settings_metro = settings_countin = 0;
        p = original; assert(settings_import(&p, sizeof p) == 1);
    }
    {   /* FADER MODE rides in factory[15][22]; 0 in older records = PICKUP, 1 = RAMP, 2 = JUMP */
        uint32_t m;
        p = original;
        p.favorites.factory[15][22] = 0;
        p.favorites.factory[15][23] = 2;                /* remote mode neighbor stays intact */
        assert(settings_import(&p, sizeof p) == 1 && settings_fader_mode == 0u && favorites.factory[15][23] == 2u);
        for (m = 0; m < 3u; m++) {
            settings_fader_mode = (uint8_t)m;
            settings_export(&p);
            assert(p.favorites.factory[15][22] == m && p.favorites.factory[15][23] == 2u);
            settings_fader_mode = 0u;
            assert(settings_import(&p, sizeof p) == 1 && settings_fader_mode == m && favorites.factory[15][23] == 2u);
        }
        p.favorites.factory[15][22] = 0xFF;             /* corrupt byte clamps % 3 */
        assert(settings_import(&p, sizeof p) == 1 && settings_fader_mode == (0xFFu % 3u));
        settings_fader_mode = 0u;
        p = original; assert(settings_import(&p, sizeof p) == 1);
    }
    settings.lowcut = 0;
    settings_export(&p);
    assert(!p.lowcut && p.bold == 1 && p.favorites.user[0] == (1u << 31));   /* bold: kept as saved */
    assert(p.favorites.factory[8][0] == 1 && p.favorites.filter == 1);
    assert(p.panel.enc[0] == 3); /* saving one feature preserves the other */
    p = original; p.magic = PERSIST_MAGIC4;               /* PER4: the 32-bit user presets' favorites */
    assert(settings_import(&p, (int)PERSIST_SIZE4) == 2 && p.magic == PERSIST_MAGIC &&
           p.favorites.user[0] == (1u << 31) && p.favorites.filter == 1);
    p = original; p.magic = 0x50455233u;
    assert(settings_import(&p, sizeof p - sizeof p.favorites) == 2);
    assert(p.bold == 1 && !p.favorites.user[0] && !p.favorites.filter);
    settings_export(&p); assert(p.bold == 1); /* favorites-only preserves PER3 font */
    p = original; p.magic = 0x50455232u;
    assert(settings_import(&p, sizeof p - sizeof p.favorites - sizeof p.bold) == 2);
    assert(!p.bold && !p.favorites.user[0] && settings.zoom && panel.enc[0] == 3);
    p = original; p.magic = 0x50455231u;
    memcpy((uint8_t *)&p + 8, &PANEL_DEFAULT, sizeof(panel_t));
    assert(settings_import(&p, 8 + sizeof(panel_t)) == 2);
    assert(!p.bold && !p.zoom && !p.lowcut && !p.favorites.user[0] && panel.magic == PANEL_MAGIC);
    {   /* HOLD: in the retired bold field; older records (bold 0 / 1) are 0.4 s, and stay as saved */
        p = original; p.bold = 0;
        assert(settings_import(&p, sizeof p) == 1 && settings_hold == HOLD_DEF && HOLD_MS[settings_hold] == 400u);
        p = original;
        assert(settings_import(&p, sizeof p) == 1 && settings_hold == HOLD_DEF);
        settings_hold = 3;
        settings_export(&p);
        assert(hold_stored_ok(p.bold) && p.bold != 1u);
        settings_hold = 0;
        assert(settings_import(&p, sizeof p) == 1 && settings_hold == 3u && HOLD_MS[settings_hold] == 600u);
        settings_hold = HOLD_DEF;
        settings_export(&p);
        assert(p.bold == 0u && settings_import(&p, sizeof p) == 1 && settings_hold == HOLD_DEF);
        assert(!hold_stored_ok(2u) && !hold_stored_ok(HOLD_TAG + 4u) && hold_stored_ok(HOLD_TAG | 2u));
        p = original; p.magic = 0x50455231u;
        memcpy((uint8_t *)&p + 8, &PANEL_DEFAULT, sizeof(panel_t));
        settings_hold = 2;
        assert(settings_import(&p, 8 + sizeof(panel_t)) == 2 && settings_hold == HOLD_DEF);
    }
    {   /* LEDS: in the retired zoom field; older records (zoom 0 / 1) are DIM, and stay as saved; idempotent */
        persist_t q;
        p = original;                                   /* zoom 1: an older record's large readout */
        assert(settings_import(&p, sizeof p) == 1 && settings_leds == LEDS_DIM);
        q = p; settings_export(&q); assert(q.zoom == 1u);                  /* DIM: kept as saved */
        settings_leds = LEDS_INV;
        settings_export(&p);
        assert(p.zoom == (LEDS_TAG | LEDS_INV) && leds_stored_ok(p.zoom));
        q = p; settings_export(&q); assert(!memcmp(&q, &p, sizeof q));   /* a second save: the same record */
        settings_leds = LEDS_DIM;
        assert(settings_import(&p, sizeof p) == 1 && settings_leds == LEDS_INV);
        q = p; assert(settings_import(&q, sizeof q) == 1 && !memcmp(&q, &p, sizeof q));   /* import twice: the same */
        settings_leds = LEDS_DIM;
        settings_export(&p);
        assert(p.zoom == 0u && settings_import(&p, sizeof p) == 1 && settings_leds == LEDS_DIM);
        assert(leds_stored_ok(0u) && leds_stored_ok(1u) && !leds_stored_ok(2u) && leds_stored_ok(LEDS_TAG | 2u) &&
               leds_stored_ok(LEDS_TAG | 3u) && !leds_stored_ok(LEDS_TAG + 4u) && leds_from_stored(LEDS_TAG + 4u) == LEDS_DIM &&
               leds_from_stored(7u) == LEDS_DIM && leds_from_stored(2u) == LEDS_DIM);
        /* the modes appended (append-only: DIM 0, INV 1 as before): OFF 2, DIM LO 3, each saved and read back,
         * twice the same */
        {
            uint32_t m;
            static const uint32_t ADDED[2] = {LEDS_OFF, LEDS_DIM_LO};
            assert(LEDS_DIM == 0 && LEDS_INV == 1 && LEDS_OFF == 2 && LEDS_DIM_LO == 3 && LEDS_COUNT == 4);
            for (m = 0; m < 2u; m++) {
                settings_leds = (uint8_t)ADDED[m];
                settings_export(&p);
                assert(p.zoom == (LEDS_TAG | ADDED[m]) && leds_stored_ok(p.zoom));
                q = p; settings_export(&q); assert(!memcmp(&q, &p, sizeof q));
                settings_leds = LEDS_DIM;
                assert(settings_import(&p, sizeof p) == 1 && settings_leds == ADDED[m]);
            }
            settings_leds = LEDS_DIM;
            settings_export(&p);
            assert(p.zoom == 0u);
        }
        p = original; p.magic = 0x50455231u;           /* PER1: no zoom field, DIM */
        memcpy((uint8_t *)&p + 8, &PANEL_DEFAULT, sizeof(panel_t));
        settings_leds = LEDS_INV;
        assert(settings_import(&p, 8 + sizeof(panel_t)) == 2 && settings_leds == LEDS_DIM);
    }
    assert(settings_import(&p, 3) == 0 && settings_import(&p, -1) == 0);
    assert(settings_import(&p, sizeof p - 1) == 0);
    puts("Settings: PER1/PER2/PER3 migration, palette ids, calibration, HOLD, LEDS and independent feature preservation passed.");
}
