/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion */
/* RATCH of a stored project (project.c: step_ratchet / step_set_ratchet, the legacy step_t), on the real
 * project sources (with the stubs of tests/ui_test.c). The step sequencer that played ratchets is gone with
 * the single-patch conversion; what remains and must stay true is the disk format:
 *   RECORDS    a project file written by an older firmware carries its steps' ratchet: FUN8 round trip of
 *              x1..x4 with their velocity, accent, chance and lane hits; x4 sits in bit 7 of the velocity and
 *              chance bytes; a record without ratchets keeps those bytes below 128, byte-identical to what
 *              firmware before RATCH wrote.
 *   MIGRATION  FUN7 (before and after RATCH wrote it) and FUN6 (10-byte steps: x1, stray flag bits dropped)
 *              load without losing or corrupting the rest of the record.
 *   SLOTS      a slot saved by an older firmware loads: its sound comes over and the stored steps keep their
 *              ratchet (loading rewrites nothing); saving the one patch today writes empty steps and no
 *              ratchet bits, as firmware before RATCH wrote.
 * The live parts (seq playback, the CHANCE page, user-preset patterns) are gone with NPART 1; the editor
 * wire protocol (INFO 52 01 04, the 14-byte step) is in tests/editor_test.c. Built and run by
 * tests/run_tests.sh. */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"

/* a step as a project of the sequencer era held it: one note, x`hits`, chance `ch`, vel 100 (+accent) */
static void mk_step(step_t *s, uint32_t note, uint32_t hits, uint32_t ch, uint8_t flags)
{
    memset(s, 0, sizeof *s);
    s->note[0] = (uint8_t)note;
    s->n = 1;
    s->time = ST_NOTE;
    s->flags = flags;
    s->vel = 100;
    s->probability = (uint8_t)ch;
    step_set_ratchet(s, hits);
}

/* one track record's start in a packed image, and its step i's velocity / chance bytes */
static uint32_t trk_pos(uint32_t k) { return 68u + k * (P_COUNT + 2u + NSTEP * 9u); }

static int records(void)
{
    int bad = 0, ok = 1;
    project_t before, after;
    project_store_t packed;
    uint32_t i, pos;
    ui_power_on();
    project_capture(&before);
    for (i = 0; i < 8u; i++) {
        mk_step(&before.t[0].step[i], 60u + i, 1u + i % 4u, i < 4u ? 100u : i == 4u ? 0u : 30u,
                (uint8_t)(i & 1u ? SF_ACCENT : 0u));
        if (i & 2u)
            before.t[0].step[i].vel = 127;
    }
    before.t[3].step[5] = (step_t){{53, 0, 0, 0}, 1, ST_NOTE, 0, 100, 0x81u, 0x01u, 0};   /* lane hits, as the old grid had them */
    step_set_ratchet(&before.t[3].step[5], 4);
    before.sum = proj_sum(&before);                  /* (captured before the steps were filled: re-sum) */
    ok = proj_pack(&packed, &before) && proj_import(&after, &packed, sizeof packed) && !memcmp(&before, &after, sizeof before);
    for (i = 0; ok && i < 8u; i++)
        ok &= step_ratchet(&after.t[0].step[i]) == 1u + i % 4u &&
              step_chance(&after.t[0].step[i]) == step_chance(&before.t[0].step[i]) &&
              after.t[0].step[i].vel == before.t[0].step[i].vel;
    bad += check("FUN8: x1..x4 round trip with their velocity, accent, chance (0 and 30 %) and lane hits", ok &&
                 step_ratchet(&after.t[3].step[5]) == 4u && after.t[3].step[5].hit == 0x81);
    pos = trk_pos(0) + P_COUNT + 2u + 3u * 9u;       /* step 3 of track 1: x4 -> bit 7 of its velocity and chance */
    bad += check("  x4 in a stored record is bit 7 of the velocity and the chance bytes",
                 (packed.raw[pos + 5] & 128u) && (packed.raw[pos + 8] & 128u) &&
                 (packed.raw[pos + 5] & 127u) == before.t[0].step[3].vel);

    project_capture(&before);                        /* the same record with every ratchet cleared: x1 */
    for (uint32_t k = 0; k < PROJ_DISK_TRKS; k++)
        for (i = 0; i < NSTEP; i++)
            before.t[k].step[i].flags &= (uint8_t)~SF_RATCH;
    ok = proj_pack(&packed, &before);
    for (uint32_t k = 0; k < PROJ_DISK_TRKS && ok; k++) {
        uint32_t base = trk_pos(k) + P_COUNT + 2u;
        for (i = 0; i < NSTEP && ok; i++)
            ok = packed.raw[base + i * 9u + 5u] < 128u && packed.raw[base + i * 9u + 8u] < 128u;
    }
    bad += check("  a record without ratchets: every velocity and chance byte below 128, as firmware before wrote", ok);
    return bad;
}

static int migration(void)
{
    int bad = 0, ok = 1, k;
    uint32_t i, sum;
    project_t src, fun7, after;
    project_store_t packed, old;
    uint32_t magic = PROJ_MAGIC_V7, size = PROJ_STORE_V7;
    ui_power_on();
    project_capture(&src);
    for (i = 0; i < 8u; i++)
        mk_step(&src.t[0].step[i], 60u + i, 1u + i % 4u, 100u, (uint8_t)(i & 1u ? SF_ACCENT : 0u));
    mk_step(&src.t[1].step[9], 48u, 3u, 30u, SF_SLIDE);
    proj_pack(&packed, &src);                        /* a FUN7 image, bytes as any firmware since 0.5 stores them */
    old = packed;
    memcpy(old.raw, &magic, 4); memcpy(old.raw + 4, &size, 4);
    memset(old.raw + PROJ_STORE_V7 - 4u - PROJ_NAME_LEN, 0, PROJ_NAME_LEN);
    sum = proj_hash(old.raw, PROJ_STORE_V7 - 4u); memcpy(old.raw + PROJ_STORE_V7 - 4u, &sum, 4);
    ok = proj_import(&fun7, &old, PROJ_STORE_V7);
    bad += check("FUN7 (no FM6 patches): the same steps and ratchets load, the name area ignored", ok &&
                 step_ratchet(&fun7.t[0].step[3]) == 4u && step_ratchet(&fun7.t[1].step[9]) == 3u &&
                 step_chance(&fun7.t[1].step[9]) == 30u && fun7.t[0].step[3].flags & SF_ACCENT);
    {   /* a FUN7 as the firmware of before RATCH wrote it: those bytes plain, every step x1 */
        project_store_t plain = old;
        for (uint32_t trk_i = 0; trk_i < PROJ_DISK_TRKS; trk_i++) {
            uint32_t base = trk_pos(trk_i) + P_COUNT + 2u;
            for (i = 0; i < NSTEP; i++) {
                plain.raw[base + i * 9u + 5] &= 127u;   /* vel bit 7 */
                plain.raw[base + i * 9u + 8] &= 127u;   /* chance bit 7 */
            }
        }
        sum = proj_hash(plain.raw, PROJ_STORE_V7 - 4u); memcpy(plain.raw + PROJ_STORE_V7 - 4u, &sum, 4);
        ok = proj_import(&fun7, &plain, PROJ_STORE_V7);
        for (uint32_t trk_i = 0; ok && trk_i < PROJ_DISK_TRKS; trk_i++)
            for (i = 0; i < NSTEP; i++)
                ok &= step_ratchet(&fun7.t[trk_i].step[i]) == 1u;
        bad += check("  FUN7 of before RATCH (plain bytes): every step x1, the accent flags kept", ok &&
                     fun7.t[0].step[1].flags == SF_ACCENT);
    }
    {   /* FUN6 (10-byte steps): only accent and slide come over, x1, chance the legacy 100 */
        project_v6_t v6;
        memset(&v6, 0, sizeof v6);
        v6.magic = PROJ_MAGIC_V6; v6.size = sizeof v6; v6.parts = PROJ_DISK_TRKS; v6.phys = PROJ_PHYS;
        project_capture(&src);
        memcpy(v6.g, src.g, sizeof v6.g);
        chain_defaults(&v6.chain);
        for (k = 0; (uint32_t)k < PROJ_DISK_TRKS; k++) {
            for (i = 0; i < 69u; i++) v6.t[k].p[i] = TP[i < 61u ? i : i - 61u + P_E0].def;
            v6.t[k].step[0] = (step10_t){{60}, 1, ST_NOTE, 0xFBu, 100, 0, 0};   /* (stray high bits) */
        }
        v6.sum = proj_hash(&v6, sizeof v6 - 4u);
        bad += check("  FUN6: x1, accent and slide kept, the stray flag bits dropped", proj_import(&after, &v6, sizeof v6) &&
                     step_ratchet(&after.t[0].step[0]) == 1u && after.t[0].step[0].flags == (SF_ACCENT | SF_SLIDE) &&
                     step_chance(&after.t[0].step[0]) == 100u);
    }
    return bad;
}

static int slots(void)
{
    int bad = 0, ok = 1;
    project_t q, after;
    project_store_t st;
    uint32_t i;
    ui_power_on();
    project_capture(&q);                             /* a slot as an older firmware saved it: a ratcheted step */
    mk_step(&q.t[0].step[3], 50u, 3u, 25u, 0u);
    q.t[0].step[3].vel = 95;
    q.t[0].p[P_REV] = 92;
    proj_pack(&st, &q);
    memcpy(&proj_slot[1], &st, sizeof st);
    trk[0].p[P_REV] = 5;
    project_load(1);
    bad += check("project_load of an old firmware's slot: its sound comes over, the patch is not corrupted",
                 trk[0].p[P_REV] == 92 && !strcmp(ui.msg, "LOADED"));
    bad += check("  loading rewrites nothing: the stored record keeps the step's x3 and its 25 % chance",
                 proj_import(&after, &proj_slot[1], sizeof proj_slot[1]) &&
                 step_ratchet(&after.t[0].step[3]) == 3u && step_chance(&after.t[0].step[3]) == 25u &&
                 after.t[0].step[3].vel == 95u && after.t[0].step[3].note[0] == 50u);
    {   /* saving the one patch today rewrites the slot from it: empty steps, no ratchet bits */
        uint32_t plain = 1;
        project_save(1);
        ok = proj_import(&after, &proj_slot[1], sizeof proj_slot[1]);
        for (uint32_t k = 0; k < PROJ_DISK_TRKS && ok; k++)
            for (i = 0; i < NSTEP && ok; i++) {
                plain = step_ratchet(&after.t[k].step[i]) == 1u && !after.t[k].step[i].n &&
                        proj_slot[1].raw[trk_pos(k) + P_COUNT + 2u + i * 9u + 5u] < 128u;
                ok = ok && plain;
            }
        bad += check("  a save of the single-patch instrument: the sound kept, every step empty and x1, no ratchet bits",
                     ok && after.t[0].p[P_REV] == trk[0].p[P_REV]);
    }
    return bad;
}

int main(void)
{
    int bad = records() + migration() + slots();
    printf("%s\n", bad ? "RATCHET TEST FAILED" : "ratchet (stored projects) tests passed");
    return bad != 0;
}
