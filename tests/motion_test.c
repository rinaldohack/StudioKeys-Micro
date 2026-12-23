/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion
 * The MOTION runtime is gone with the single-patch conversion (no recorder, no per-step modulation); what
 * remains real is project.c: it keeps the LEGACY motion_store_t and validates it while loading. So this test
 * covers the disk side:
 *   RECORD     a FUN8 record carries its motion store and the steps' chance bytes, round trip intact;
 *              a project saved by today's firmware holds none (empty store, plain bytes).
 *   VALIDATION motion that fails validation (count, parameter ids) refuses the pack and, byte-in-place with a
 *              fixed hash, the import: a damaged record is refused, never half-loaded.
 *   MIGRATION  a real FUN6 image migrates (FM defaults, 100 % chance, no motion) and a FUN7 written by the
 *              89-parameter firmware maps its engine values and motion ids to today's; loading a saved slot
 *              restores the sound without rewriting the stored record.
 *   ARP REPEAT the one live behavior left from the old suite: the arpeggiator's REPEAT mode (seq.c).
 * Built on the real firmware sources through tests/ui_test.c; run by tests/run_tests.sh. */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"

/* the motion store's byte offset in a packed record */
static uint32_t motion_off(void)
{
    return 68u + PROJ_DISK_TRKS * (P_COUNT + 2u + NSTEP * 9u) + (uint32_t)sizeof(chain_config_t);
}

/* an old firmware's record: base value, a ratcheted step with a chance, and three motion events */
static void old_project(project_t *q)
{
    uint32_t i;
    project_capture(q);
    q->t[0].p[P_REV] = 23;
    q->t[0].p[P_ED_FLT] = -50;
    memset(&q->t[0].step[3], 0, sizeof q->t[0].step[3]);
    q->t[0].step[3] = (step_t){{60, 67, 0, 0}, 2, ST_NOTE, SF_ACCENT, 110, 0x81, 0x80, 25};
    step_set_ratchet(&q->t[0].step[3], 3);
    q->motion = (motion_store_t){0};
    q->motion.count = 3; q->motion.on = 1;
    q->motion.event[0] = (motion_event_t){3, P_REV, 90};
    q->motion.event[1] = (motion_event_t){5, P_E0, 40};
    q->motion.event[2] = (motion_event_t){6, P_FM1_ATK, 20};
    for (i = 0; i < 4u; i++)
        q->t[i].engine = (uint8_t)ENGI_FM6;
    q->sum = proj_sum(q);
}

static int record(void)
{
    int bad = 0;
    project_t before, after;
    project_store_t packed;
    ui_power_on();
    old_project(&before);
    bad += check("FUN8 fits the retained cache: four slots of 3584 bytes",
                 sizeof(proj_slot) == 4u * 3584u && sizeof(project_store_t) == 3584u);
    bad += check("an old firmware's record packs", proj_pack(&packed, &before));
    bad += check("FUN8 round trip preserves signed values, the ratcheted chance step and the motion store",
                 proj_import(&after, &packed, sizeof packed) && !memcmp(&before, &after, sizeof before) &&
                 after.motion.count == 3u && after.motion.on && after.motion.event[2].value == 20 &&
                 step_ratchet(&after.t[0].step[3]) == 3u && step_chance(&after.t[0].step[3]) == 25u &&
                 after.t[0].p[P_ED_FLT] == -50);
    ui_power_on();
    project_capture(&before);
    bad += check("a project saved by the single-patch firmware carries no motion and no ratchets",
                 !before.motion.count && !before.motion.on && proj_pack(&packed, &before) &&
                 proj_import(&after, &packed, sizeof packed) && !after.motion.count &&
                 ({ uint32_t x1 = 1; uint32_t k, i;
                    for (k = 0; k < PROJ_DISK_TRKS; k++)
                        for (i = 0; i < NSTEP; i++) x1 &= step_ratchet(&after.t[k].step[i]) == 1u;
                    x1; }));
    return bad;
}

static int validation(void)
{
    int bad = 0;
    project_t q, after;
    project_store_t packed, corrupt;
    uint32_t sum, mo = motion_off();
    ui_power_on();
    old_project(&q);
    bad += check("zero-initialized chance reads as the legacy 100 percent",
                 (q.t[0].step[4] = (step_t){{60}, 1, ST_NOTE, 0, 100, 0, 0, 0}, step_chance(&q.t[0].step[4]) == 100u) &&
                 step_ratchet(&q.t[0].step[4]) == 1u);
    q.motion.count = MOTION_MAX + 1u;
    bad += check("a motion store over its capacity is refused by the writer", !proj_pack(&packed, &q));
    q.motion = (motion_store_t){0};
    q.motion.count = 1; q.motion.event[0] = (motion_event_t){0, (uint8_t)(P_COUNT + 3u), 5};
    bad += check("a motion event naming a parameter id past the table is refused by the writer", !proj_pack(&packed, &q));
    old_project(&q);
    proj_pack(&packed, &q);
    corrupt = packed; corrupt.raw[112] ^= 1u;                        /* torn payload: the hash */
    bad += check("a torn payload is refused", !proj_import(&after, &corrupt, sizeof corrupt));
    corrupt = packed; corrupt.raw[mo] = MOTION_MAX + 1u;             /* damaged motion, hash fixed: refused */
    sum = proj_hash(corrupt.raw, sizeof corrupt - 4u); memcpy(corrupt.raw + sizeof corrupt - 4u, &sum, 4);
    bad += check("an over-full motion store is refused even with a correct hash", !proj_import(&after, &corrupt, sizeof corrupt));
    corrupt = packed; corrupt.raw[mo + 4u + 4u * 2u + 1u] = 200u;          /* event 2's parameter byte */
    sum = proj_hash(corrupt.raw, sizeof corrupt - 4u); memcpy(corrupt.raw + sizeof corrupt - 4u, &sum, 4);
    bad += check("a motion event on a past-the-table parameter is refused even with a correct hash",
                 !proj_import(&after, &corrupt, sizeof corrupt));
    {   /* a parameter byte out of the biased range, hash fixed */
        corrupt = packed; corrupt.raw[68] = 255;
        sum = proj_hash(corrupt.raw, sizeof corrupt - 4u); memcpy(corrupt.raw + sizeof corrupt - 4u, &sum, 4);
        bad += check("the compact parameter range is validated even with a correct hash", !proj_import(&after, &corrupt, sizeof corrupt));
    }
    {   /* a chance byte of 127: outside 0..101 */
        uint32_t prob = 68u + P_COUNT + 2u + 8u;
        corrupt = packed; corrupt.raw[prob] = 127u;
        sum = proj_hash(corrupt.raw, sizeof corrupt - 4u); memcpy(corrupt.raw + sizeof corrupt - 4u, &sum, 4);
        bad += check("an invalid probability byte is refused even with a correct hash", !proj_import(&after, &corrupt, sizeof corrupt));
    }
    return bad;
}

static int migration(void)
{
    int bad = 0;
    project_t before, after;
    project_store_t packed;
    ui_power_on();
    old_project(&before);
    {   /* a real FUN6 disk image (10-byte steps, 69 parameters) as that firmware stored it */
        project_v6_t old;
        uint32_t k, j;
        memset(&old, 0, sizeof old); old.magic = PROJ_MAGIC_V6; old.size = sizeof old;
        memcpy(old.g, before.g, sizeof old.g); old.parts = PROJ_DISK_TRKS; old.phys = PROJ_PHYS;
        for (k = 0; k < PROJ_DISK_TRKS; k++) {
            for (j = 0; j < 61u; j++) old.t[k].p[j] = before.t[k].p[j];
            for (j = 0; j < 8u; j++) old.t[k].p[61u + j] = before.t[k].p[P_E0 + j];
            old.t[k].engine = before.t[k].engine; old.t[k].preset = before.t[k].preset;
            for (j = 0; j < NSTEP; j++) memcpy(&old.t[k].step[j], &before.t[k].step[j], sizeof(step10_t));
        }
        old.chain = before.chain; old.sum = proj_hash(&old, sizeof old - 4u);
        bad += check("a real FUN6 image migrates: FM-era values, defaults since, 100 % chance, no motion, x1",
                     proj_import(&after, &old, sizeof old) &&
                     after.t[0].p[P_ED_FLT] == -50 && after.t[0].p[P_FM1_LEVEL] == TP[P_FM1_LEVEL].def &&
                     after.t[0].p[P_E0] == before.t[0].p[P_E0] && !after.motion.count &&
                     step_chance(&after.t[0].step[3]) == 100u && step_ratchet(&after.t[0].step[3]) == 1u);
        bad += check("the migrated FUN6 can be written as today's fixed-size FUN8", proj_pack(&packed, &after));
    }
    {   /* a slot as an older firmware saved it: the sound loads, the record is not rewritten */
        proj_pack(&packed, &before);
        memcpy(&proj_slot[1], &packed, sizeof packed);
        trk[0].p[P_REV] = 5;
        project_load(1);
        bad += check("project_load restores the sound of an old record with motion, and keeps that record intact",
                     trk[0].p[P_REV] == 23 && proj_import(&after, &proj_slot[1], sizeof proj_slot[1]) &&
                     after.motion.count == 3u && step_ratchet(&after.t[0].step[3]) == 3u);
    }
    return bad;
}

/* a FUN7 image as the firmware of 89 parameters (before the chord keys P_CHRD / P_VOIC) wrote it: the engine's
 * values at 81..88, motion ids from 81 on for E0..E7 (m: its events as that firmware numbered them) */
static void pack_fun7_89(project_store_t *out, const project_t *q, const motion_store_t *m)
{
    uint8_t *b = out->raw; uint32_t pos = 68u, t, i, magic = PROJ_MAGIC, size = PROJ_STORE_SIZE, sum;
    memset(out, 0, sizeof *out); memcpy(b, &magic, 4); memcpy(b + 4, &size, 4);
    memcpy(b + 8, q->g, sizeof q->g); b[62] = q->sel; b[63] = q->parts; b[64] = q->phys; b[66] = 89;
    for (t = 0; t < PROJ_DISK_TRKS; t++) {
        for (i = 0; i < 89u; i++) b[pos++] = (uint8_t)(q->t[t].p[i < 81u ? i : i + 2u] + 64);
        b[pos++] = q->t[t].engine; b[pos++] = q->t[t].preset;
        for (i = 0; i < NSTEP; i++) {
            const step_t *s = &q->t[t].step[i];
            memcpy(b + pos, s->note, 4); pos += 4;
            b[pos++] = (uint8_t)(s->n | s->time << 3 | s->flags << 5);
            b[pos++] = s->vel; b[pos++] = s->hit; b[pos++] = s->acc; b[pos++] = s->probability;
        }
    }
    memcpy(b + pos, &q->chain, sizeof q->chain); pos += sizeof q->chain;
    memcpy(b + pos, m, sizeof *m);
    sum = proj_hash(b, PROJ_STORE_SIZE - 4u); memcpy(b + PROJ_STORE_SIZE - 4u, &sum, 4);
}

static int fun7_89(void)
{
    int bad = 0, ok;
    uint32_t i, k;
    project_t before, after;
    project_store_t old;
    motion_store_t m;
    ui_power_on();
    track_t *t = &trk[0];
    for (i = 0; i < 8u; i++)
        t->p[P_E0 + i] = (int16_t)(ENGINES[t->eng_req]->edit[i].min + (int16_t)(7 + i) %
            (ENGINES[t->eng_req]->edit[i].max - ENGINES[t->eng_req]->edit[i].min + 1));
    t->p[P_FM1_ATK] = 33; t->p[P_REV] = 20;
    project_capture(&before);
    memset(&m, 0, sizeof m);                                       /* as the 89-parameter firmware numbered them */
    m.count = 3; m.on = 1;
    m.event[0] = (motion_event_t){3, P_REV, 90};
    m.event[1] = (motion_event_t){5, 81, 40};                      /* its P_E0 (81) */
    m.event[2] = (motion_event_t){6, 61, 20};                      /* FM OP1 ATK: 61 then and now */
    pack_fun7_89(&old, &before, &m);
    ok = proj_import(&after, &old, sizeof old);
    for (k = 0; ok && k < PROJ_DISK_TRKS; k++) {
        for (i = 0; i < 8u; i++) ok &= after.t[k].p[P_E0 + i] == before.t[k].p[P_E0 + i];
        for (i = 0; i < 81u; i++) ok &= after.t[k].p[i] == before.t[k].p[i];
        ok &= after.t[k].p[P_CHRD] == 0 && after.t[k].p[P_VOIC] == 0;
    }
    bad += check("FUN7 of 89 parameters: E0..E7 at today's ids, the chord keys OFF / CLOSE, the rest in place", ok &&
        after.t[0].p[P_FM1_ATK] == 33 && !memcmp(after.t[0].step, before.t[0].step, sizeof before.t[0].step));
    bad += check("  its motion: E0 (81) -> P_E0, REV and FM OP1 ATK (61) kept",
        after.motion.count == 3u && after.motion.event[0].param == P_REV && after.motion.event[1].param == P_E0 &&
        after.motion.event[1].value == 40 && after.motion.event[2].param == P_FM1_ATK);
    bad += check("  written again as today's FUN8: the same project", proj_pack(&old, &after) && old.raw[66] == P_COUNT &&
        proj_import(&before, &old, sizeof old) && !memcmp(&before, &after, sizeof before));
    m.event[1].param = 82;                                         /* (any id P_E0 .. P_E7 of then moves by 2) */
    pack_fun7_89(&old, &before, &m);
    bad += check("  E1 (82) -> P_E1", proj_import(&after, &old, sizeof old) && after.motion.event[1].param == P_E1);
    return bad;
}

static int repeat_mode(void)
{
    int bad = 0; ui_power_on(); track_t *t = &trk[0];
    t->p[P_AMODE] = 6; t->p[P_AOCT] = 4; t->p[P_APROB] = 127;
    arp_add(t, 72); arp_add(t, 60);
    arp_tick(t, CTL);
    bad += check("REPEAT retriggers the last played note without octave traversal", t->arp_note == 60);
    t->arp_pos = 0xFFFFFFF; arp_tick(t, CTL);
    bad += check("REPEAT remains on the same note on the next pulse", t->arp_note == 60);
    arp_remove(t, 60); arp_remove(t, 72); arp_tick(t, CTL);
    bad += check("REPEAT releases after the last held key is released", !t->nheld && !t->arp_note);
    t->p[P_AHOLD] = 1; arp_add(t, 65); arp_remove(t, 65); t->arp_pos = 0xFFFFFFF; arp_tick(t, CTL);
    bad += check("REPEAT supports ARP HOLD", t->nheld == 1u && t->arp_note == 65);
    return bad;
}

int main(void)
{
    int bad = record() + validation() + migration() + fun7_89() + repeat_mode();
    printf("%s\n", bad ? "MOTION TEST FAILED" : "motion record (disk) and ARP repeat tests passed");
    return bad != 0;
}
