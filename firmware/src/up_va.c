/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion */
/* The user presets' InfeKt (ANALOG) patches (Stage 4c): an ANALOG user preset carries its track's 256-byte
 * Virus patch, as an FM6 one carries its FM6 patch (up_fm6.c). One storage.c object (OBJ_UPVA, A/B at
 * FL_VA_BASE) holding VA_SLOTS entries (a 256-byte patch packed 7 bits to the byte = 224 B, plus its
 * tag), mirrored in RAM: per user preset slot the packed patch and a tag.
 *
 * The tag ties an entry to its record exactly as up_fm6's does: a hash of the user preset record
 * without its name, so a rename keeps the patch and any other change of the record leaves the record
 * without one (it loads as ANALOG's factory preset then). The record's write comes first, this
 * object's second: a cut between them never gives a record another record's patch.
 * Included by upreset.c. */
#define VA_SLOTS 16u                  /* ponytail: 16 of UP_SLOTS 90 - one flash sector (16 + 16 x 228 = 3,664 B,
                                      * under ST_PAYLOAD_MAX 3,840); more needs a second A/B pair */
#define VA_PACKED 224u                             /* 256 bytes x 7 bits, 8 to the byte */
typedef struct { uint8_t b[VA_PACKED]; } va_pack_t;
typedef struct {
    uint32_t magic;
    uint16_t ver, nslot;                           /* 1, VA_SLOTS */
    uint32_t used;                                 /* bit k: entry k holds a patch */
    struct { uint32_t tag; uint8_t b[VA_PACKED]; } e[VA_SLOTS];   /* up_fm6's hash, the packed patch */
} va_t;
#define VA_MAGIC 0x41565550u                       /* "PUVA" */
_Static_assert(sizeof(va_t) == 12u + VA_SLOTS * sizeof(((va_t *)0)->e[0]), "VA patch bank layout");

static va_t va_bank;
_Static_assert(sizeof(va_t) <= 3840u, "VA patches: one storage payload (ST_PAYLOAD_MAX)");
static int va_valid(const va_t *v)
{
    return v->magic == VA_MAGIC && v->ver == 1u && v->nslot == VA_SLOTS;
}

/* 256 bytes -> 7-bit packed, and back */
static void va_pack(va_pack_t *o, const uint8_t *p)
{
    uint32_t i, acc = 0, nb = 0, k = 0;
    for (i = 0; i < 256u; i++) {
        acc |= (p[i] & 0x7Fu) << nb;
        nb += 7;
        while (nb >= 8u) {
            o->b[k++] = (uint8_t)acc;
            acc >>= 8;
            nb -= 8u;
        }
    }
    if (k < VA_PACKED)
        o->b[k] = (uint8_t)acc;
}
static void va_unpack(uint8_t *p, const va_pack_t *i)
{
    uint32_t j, acc = 0, nb = 0, k = 0;
    for (j = 0; j < 256u; j++) {
        while (nb < 7u) {
            acc |= (uint32_t)i->b[k++] << nb;
            nb += 8u;
        }
        p[j] = (uint8_t)(acc & 0x7Fu);
        acc >>= 7;
        nb -= 7u;
    }
}

static uint32_t va_tag(const up_rec_t *r)         /* up_fm6's tag: FNV-1a of the record without its name */
{
    const uint8_t *b = (const uint8_t *)r;
    uint32_t h = 2166136261u, i;
    for (i = 0; i < sizeof *r; i++)
        if (i < 4u || i >= 16u)
            h = (h ^ b[i]) * 16777619u;
    return h;
}
static void va_empty(void)
{
    memset(&va_bank, 0, sizeof va_bank);
    va_bank.magic = VA_MAGIC;
    va_bank.ver = 1;
    va_bank.nslot = VA_SLOTS;
}
static int va_dirty;
/* flash save of the VA patch bank: 0 ok, 2 flash error (va_dirty kept), 3 no flash (kept in RAM) */
static int va_save(void)
{
#if SKM_FLASH
    if (!flash_ok)
        return 3;
    if (!va_dirty)
        return 0;
    if (st_save(OBJ_UPVA, &va_bank, sizeof va_bank) == 0) {
        va_dirty = 0;
        return 0;
    }
    return 2;
#else
    return 3;
#endif
}
/* the patch of user preset k, if its entry is the record's own; 1 = none (the caller loads the factory) */
static int va_bank_get(uint32_t k, uint8_t *p)
{
    const va_t *u = &va_bank;
    if (k >= VA_SLOTS || !va_valid(u) || !((u->used >> k) & 1u) || u->e[k].tag != va_tag(up_rec(k)))
        return 1;
    va_unpack(p, (const va_pack_t *)u->e[k].b);
    return 0;
}
static void va_set(uint32_t k, const uint8_t *p)
{
    if (k >= VA_SLOTS)                           /* the bank's entries, not UP_SLOTS: it holds 16 */
        return;
    if (!va_valid(&va_bank))
        va_empty();
    va_pack((va_pack_t *)va_bank.e[k].b, p);
    va_bank.used |= 1u << k;
    va_bank.e[k].tag = va_tag(up_rec(k));
    va_dirty = 1;
}
static void va_boot(void)                        /* up_boot, after the user preset banks */
{
#if SKM_FLASH
    va_dirty = 0;
    if (!(flash_ok && st_load(OBJ_UPVA, &va_bank, sizeof va_bank) == (int)sizeof va_bank && va_valid(&va_bank)))
        va_empty();
#else
    va_empty();
#endif
}
/* up_store: slot k (its record just written) gets the 256-byte patch p; va_save's result (0 ok, 2 error, 3 RAM-only) */
static int va_store_patch(uint32_t k, const uint8_t *p)
{
#if SKM_INFECT
    if (!p || k >= VA_SLOTS)
        return 2;
    va_set(k, p);
    return va_save();
#else
    (void)k; (void)p;
    return 0;                                      /* no InfeKt engine in this build: nothing to store */
#endif
}
/* up_store helper: slot k (its record just written from track tr) gets that track's patch; va_save's result */
static int va_store(uint32_t k, uint32_t tr)
{
#if SKM_INFECT
    uint8_t p[256];
    if (k >= VA_SLOTS || !infekt_patch_get(&trk[tr % NTRK], p))
        return 2;
    return va_store_patch(k, p);
#else
    (void)k; (void)tr;
    return 0;                                      /* no InfeKt engine in this build: nothing to store */
#endif
}
/* up_load: the preset's own patch into t, if the record is an ANALOG one (after the record's values) */
static void va_track_load(track_t *t, uint32_t k)
{
#if SKM_INFECT
    uint8_t p[256];
    if (t->eng_req % NENGINES != 0u || va_bank_get(k, p))
        return;
    infekt_patch_load(t, p);
#else
    (void)t; (void)k;
#endif
}
