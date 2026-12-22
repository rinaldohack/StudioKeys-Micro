/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion */
/* The patch that was playing, across power-off: one engine and one preset. The instrument runs a single
 * patch, so this is the whole of what survives a power cut. The patch's own parameters do not: they are
 * the power-on defaults, as they were before. A sound the owner saved to a user slot is in that slot
 * already (upreset.c), and a project holds its own sound (project.c).
 *
 * One 4K sector at FL_PATCH_BASE (0xD2000), the gap after FM6 copy B (0xD1000) and before OTA (0xE0000).
 * Bluetooth and trim (0xC0000..0xC1FFF) are not this sector. This is not persist_t: settings size checks
 * stay as they are, and st_save's A/B objects are not used.
 *
 * persist_boot runs before skm_init, and skm_init's track_defaults then replaces the one patch. A restore
 * from persist_boot would be overwritten. patch_keep_boot is the recall, and it runs after that loop. */
#if !SKM_FLASH
/* Must be called at the END of skm_init in main.c after the track_defaults block. */
void patch_keep_boot(void) {}
void patch_keep_save(void) {}
#else
#define PATCH_MAGIC 0x43544850u                       /* 'PTCH' */
#define PATCH_VER   1u

typedef struct {
    uint32_t magic;
    uint8_t eng;                                      /* trk[0].eng_req: the engine the UI asked for */
    uint8_t preset;                                   /* trk[0].preset */
    uint8_t ver;
    uint8_t sum;
} patch_keep_t;

_Static_assert(sizeof(patch_keep_t) == 8u, "patch record");
_Static_assert(FL_PATCH_BASE == 0x000D2000u, "patch sector");
_Static_assert(FL_PATCH_BASE >= 0x000C2000u, "patch sector stays out of Bluetooth and trim");
_Static_assert(FL_PATCH_BASE == FL_FM6_B + 0x1000u, "patch sector follows FM6 B");
_Static_assert(FL_PATCH_BASE + 0x1000u <= FL_OTA_LO, "patch sector stays out of OTA");

static patch_keep_t patch_shadow;
static uint8_t patch_have;

static uint8_t patch_csum(const patch_keep_t *r)
{
    uint32_t i;
    uint8_t s = 0;
    for (i = 0; i < sizeof *r - 1u; i++)
        s = (uint8_t)(s + ((const uint8_t *)r)[i]);
    return s;
}

static void patch_capture(patch_keep_t *r)
{
    r->magic = PATCH_MAGIC;
    r->ver = PATCH_VER;
    r->eng = trk[0].eng_req;
    r->preset = trk[0].preset;
    r->sum = patch_csum(r);
}

static int patch_sane(const patch_keep_t *r)
{
    return r->magic == PATCH_MAGIC && r->ver == PATCH_VER && r->sum == patch_csum(r) &&
           r->eng < NENGINES;
}

/* Must be called at the END of skm_init in main.c after the track_defaults block. */
void patch_keep_boot(void)
{
    patch_keep_t r;
    patch_have = 0;
    if (!flash_ok || st_read(FL_PATCH_BASE, &r, sizeof r) || !patch_sane(&r))
        return;                                         /* magic mismatch, or a bad record: factory patch stays */
    undo_depth++;                                       /* power-on recall takes no undo copy */
    set_engine_of(&trk[0], r.eng);
    apply_preset_to(&trk[0], r.preset);
    trk[0].engine = trk[0].eng_req;                     /* sounding engine, as skm_init snaps it */
    undo_depth--;
    patch_shadow = r;
    patch_have = 1;
}

/* Main loop. Returns without erasing when the RAM shadow already holds this record.
 * Returns without erasing while the transport runs: st_erase is fl_erase4k with the audio
 * buffer silenced and IRQs off. Call again once playback has stopped. */
void patch_keep_save(void)
{
    patch_keep_t rec, got;
    if (!flash_ok)
        return;
    patch_capture(&rec);
    if (patch_have && !memcmp(&rec, &patch_shadow, sizeof rec))
        return;
    if (transport_busy())
        return;
    if (st_erase(FL_PATCH_BASE) || st_prog(FL_PATCH_BASE, &rec, sizeof rec))
        return;
    if (st_read(FL_PATCH_BASE, &got, sizeof got) || memcmp(&got, &rec, sizeof rec))
        return;
    patch_shadow = rec;
    patch_have = 1;
}
#endif
