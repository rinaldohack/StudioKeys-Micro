/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
/* Shared PER5 layout: each feature updates only its own fields, preserving
 * the other feature's saved preferences when either is built independently.
 * PER1/PER2 are upstream; PER3 added bold; PER4 added favorites; PER5 widened the user presets' favorites to
 * 128 bits (100 user slots) from PER4's 32 (migrated on import: word 0 kept, the rest clear).
 * palette: UI_PAL_TAG + index; an old id (below 20, earlier firmware) is migrated on import.
 * bold: no longer used (one font weight); kept as it was saved, unless it holds the HOLD setting (panel.c).
 * zoom: no longer used (the large readout); kept as it was saved, unless it holds the LEDS setting (panel.c).
 * favorites.factory[15][28]: 1 after settings_init has seen this device (0 migrates a saved GREY to ICE once).
 * favorites.factory[15][24..25]: the key split (P13): [24] = split note, 0 = off; [25] = low | high << 4.
 * favorites.factory[15][17..18] / [19..20]: FLAPPY's / TETRIS' best score, little endian (game.c); 0 = never played.
 * favorites.factory[15][23]: saved remote mode smk_remote (0 synth, 1 Live, 2 MCU; moved off [19] which collided with TETRIS).
 * favorites.factory[15][22]: saved fader takeover mode settings_fader_mode (0 PICKUP, 1 RAMP, 2 JUMP).
 * favorites.factory[15][29..31]: STYLE, MENU's flags, the layers seen (bytes no engine uses; 0 in older settings).
 * MENU's flags (ui.c PREF_*) are append-only bits whose 0 is the default: BPM SYNC (16) is clear in every older setting
 * = unlocked, LARGE (32) = OFF, read as saved (nothing to migrate, so importing twice changes nothing). */
typedef struct {
    uint32_t magic, palette, lowcut, zoom;
    panel_t panel;
    uint32_t bold;
    struct { uint8_t factory[16][32]; uint32_t user[UP_FAV_WORDS], filter; } favorites;
} persist_t;
#define PERSIST_MAGIC 0x50455235u
#define PERSIST_MAGIC4 0x50455234u                /* the 32-bit user presets' favorites */
#define PERSIST_SIZE4 (sizeof(persist_t) - (UP_FAV_WORDS - 1u) * 4u)
#ifndef SKM_FADER_CONTRACT
/* Standalone tests (e.g. tests/settings_test.c) include settings_persist.c without core.h. */
static uint8_t settings_fader_mode;
#endif

/* Normalize in place; 1 = current, 2 = migrated, 0 = invalid. */
static int settings_import(persist_t *p, int n)
{
    int current = n == (int)sizeof *p && p->magic == PERSIST_MAGIC;
    int old4 = n == (int)PERSIST_SIZE4 && p->magic == PERSIST_MAGIC4;
    int old3 = n == (int)(sizeof *p - sizeof p->favorites) && p->magic == 0x50455233u;
    int old2 = n == (int)(sizeof *p - sizeof p->favorites - sizeof p->bold) && p->magic == 0x50455232u;
    int old1 = n == (int)(8u + sizeof(panel_t)) && p->magic == 0x50455231u;
    if (!(current || old4 || old3 || old2 || old1)) return 0;
    if (old1) {
        panel_t old;
        memcpy(&old, (uint8_t *)p + 8, sizeof old);
        p->panel = old;
        p->lowcut = p->zoom = 0;
    }
    if (old1 || old2) p->bold = 0;
    if (old4) {                                   /* PER4: factory[512], user (4), filter (4) */
        uint8_t *f = (uint8_t *)&p->favorites, *keep = f + 512;
        uint32_t u0, filter;
        memcpy(&u0, keep, 4u);
        memcpy(&filter, keep + 4u, 4u);           /* (before the clear: it sits at the new user[1]) */
        memset(&p->favorites, 0, sizeof p->favorites);
        p->favorites.user[0] = u0;
        p->favorites.filter = filter;
    }
    if (old1 || old2 || old3) memset(&p->favorites, 0, sizeof p->favorites);
    if (p->favorites.factory[15][29] > 1u)        /* STYLE (ui.c ui_style): 2, the retired PIXEL = LINE; unknown = FLAT */
        p->favorites.factory[15][29] = p->favorites.factory[15][29] == 2u ? 1u : 0u;
    p->magic = PERSIST_MAGIC;
    p->palette = palette_to_stored(palette_from_stored(p->palette));
    settings.magic = SETTINGS_MAGIC;
    settings.palette = palette_from_stored(p->palette);
    settings.lowcut = p->lowcut;
    settings.zoom = p->zoom;
    settings_hold = (uint8_t)hold_from_stored(p->bold);
    settings_leds = (uint8_t)leds_from_stored(p->zoom);
#ifdef SKM_FAVORITES
    memcpy(&favorites, &p->favorites, sizeof favorites);
    favorites.filter = favorites.filter == 1u;
#if defined(FM4_NPRESETS) && !SKM_FM4
    {   /* DIGITAL's starred presets (engine 1, retired) -> the FM6 presets that cover them (fm4_convert.c) */
        uint32_t k;
        for (k = 0; k < FM4_NPRESETS; k++)
            if ((favorites.factory[ENGI_DIGITAL][0] >> k) & 1u)
                favorites.factory[ENGI_FM6][FM4_TO_FM6[k] / 8u] |= (uint8_t)(1u << (FM4_TO_FM6[k] % 8u));
        memset(favorites.factory[ENGI_DIGITAL], 0, sizeof favorites.factory[ENGI_DIGITAL]);
    }
#endif
#ifdef SMP_SET_PERC
    if ((favorites.factory[ENGI_SAMPLE][0] >> SMP_SET_PERC) & 1u) {   /* SAMPLE's PERC (preset 4, retired): the */
        favorites.factory[ENGI_SAMPLE][0] &= (uint8_t)~(1u << SMP_SET_PERC);   /* first set (was DRUM's kit) */
        favorites.factory[ENGI_SAMPLE][0] |= 1u;
    }
#endif
#endif
    if (p->panel.magic == PANEL_MAGIC) panel = p->panel;
    /* P13 key split removed in single-patch mode; scratch bytes [24..25] remain reserved. */
    /* P14: the metronome (0 in every older record = off) and the count-in switch, in the next free byte */
    settings_metro = (uint8_t)((p->favorites.factory[15][26] & 7u) % 5u);
    settings_countin = (uint8_t)((p->favorites.factory[15][26] >> 4) & 1u);
    metro_set(settings_metro, settings_countin);
    /* Fader takeover mode: 0 = PICKUP (default in older records), 1 = RAMP, 2 = JUMP. */
    settings_fader_mode = (uint8_t)(p->favorites.factory[15][22] % 3u);
    return current ? 1 : 2;
}

/* Start with the last imported/saved object, including fields owned by a
 * feature absent from this build. No save-on-boot or extra flash writes. */
static void settings_export(persist_t *p)
{
    p->magic = PERSIST_MAGIC;
    p->palette = palette_to_stored(settings.palette);
    p->lowcut = settings.lowcut;
    p->zoom = settings.zoom = leds_to_stored(settings.zoom, settings_leds);
    p->panel = panel;
    p->bold = hold_to_stored(p->bold, settings_hold);
#ifdef SKM_FAVORITES
    memcpy(&p->favorites, &favorites, sizeof favorites);
#endif
    /* P13 key split removed in single-patch mode; scratch bytes [24..25] stay preserved. */
    /* P14: the metronome's level and the count-in switch, from the live settings */
    p->favorites.factory[15][26] = favorites.factory[15][26] =
        (uint8_t)((settings_metro % 5u) | (settings_countin << 4));
    p->favorites.factory[15][22] = favorites.factory[15][22] = (uint8_t)(settings_fader_mode % 3u);
}
