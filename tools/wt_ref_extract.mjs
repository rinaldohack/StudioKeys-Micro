#!/usr/bin/env node
/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion
 *
 * Reference extractor for the WAVETABLE engine's ported content: reads a public web wavetable
 * synth's editor (its wasm, via its own JS API) and writes the engine's table and preset assets
 * to assets/wt_ref/. That editor and its firmware were built for the FM-1 (not the SMK-37);
 * both boards share the same JieLi AC791N/WL82 CPU, but the SMK-37's panel wiring differs, so
 * the SMK-37 build needs its own board/GUI work. See docs/WAVETABLE_REFERENCE.md.
 *
 * Only the editor's own exported API is read (preset list/encode, table build + tableFrame,
 * decode). Nothing in the editor is modified.
 *
 * Usage:  node tools/wt_ref_extract.mjs [--editor <dir: index.html/app.js/engine.js/params.js/*.wasm>]
 *                                      [--out <dir, default assets/wt_ref>] [--banks <dir>]
 * With no --editor the editor files are downloaded to a temp dir first.
 */
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

// The public editor this data comes from is not named in the repo. Point the tool at it with
// WT_REF_URL (the editor's base URL) and WT_REF_WASM (its module file name); the bank names are
// WT_REF_BANKS. An offline run also passes --editor / --banks with the files already on disk.
const BASE = process.env.WT_REF_URL || '';
const WASM = process.env.WT_REF_WASM || 'engine.wasm';
const FILES = ['engine.js', 'params.js', WASM];
if (!BASE && !process.argv.includes('--editor')) {
  console.error('wt_ref_extract: set WT_REF_URL (editor base URL) or pass --editor <dir>');
  process.exit(2);
}

function arg(name, def) {
  const i = process.argv.indexOf(name);
  return i >= 0 && process.argv[i + 1] ? process.argv[i + 1] : def;
}
const editorDir = arg('--editor', '');
const outDir = arg('--out', path.resolve(path.dirname(new URL(import.meta.url).pathname), '..', 'assets', 'wt_ref'));

async function ensureEditor() {
  if (editorDir) return path.resolve(editorDir);
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'wt-ref-'));
  for (const f of FILES) {
    const r = await fetch(BASE + f);
    if (!r.ok) throw new Error(`fetch ${f}: ${r.status}`);
    fs.writeFileSync(path.join(dir, f), Buffer.from(await r.arrayBuffer()));
  }
  console.log('editor files downloaded to', dir);
  return dir;
}

const dir = await ensureEditor();
const { Engine } = await import(pathToFileURL(path.join(dir, 'engine.js')).href);
const { P } = await import(pathToFileURL(path.join(dir, 'params.js')).href);
const module = await WebAssembly.compile(fs.readFileSync(path.join(dir, WASM)));

// ---- built-in tables: the engine builds a table frame by frame in its poll (ikft); setting A_TABLE
// and publishing (ef14) queues it, then poll until slotTable(0) reports the new table id.
function buildTable(k) {
  const e = new Engine(module);
  e.setStep(P.A_TABLE, k);
  e.x.ef14();
  const want = e.live().table[0];
  for (let i = 0; i < 5000 && e.slotTable(0) !== want; i++) e.x.ikft();
  if (e.slotTable(0) !== want) throw new Error(`table ${k} did not build`);
  return { e, tid: want };
}

const probe = new Engine(module);
const tableNames = probe.choices(P.A_TABLE);
const tables = [];
for (let k = 0; k < tableNames.length; k++) {
  const { e, tid } = buildTable(k);
  const nf = e.tableFrames(tid);
  const frames = [];
  for (let f = 0; f < nf; f++) {
    const fr = e.tableFrame(tid, f);
    frames.push(new Int8Array(fr.buffer, fr.byteOffset, 256));
  }
  tables.push({ k, name: tableNames[k], tid, frames: nf, scale: e.tableScale(tid), data: frames });
  console.log(`table ${String(k).padStart(2)} ${tableNames[k].padEnd(15)} frames ${nf}`);
}

fs.mkdirSync(outDir, { recursive: true });

// tables.bin: "SHTB" u16 ver=1 u16 count u32 rsv, then count * 24-byte entries
// (char name[20]; u8 frames; u8 rsv; u16 scale_q12), then each table's level-0 frames (frames * 256 int8).
{
  const total = tables.reduce((n, t) => n + t.frames * 256, 0);
  const buf = Buffer.alloc(12 + 24 * tables.length + total);
  buf.write('SHTB', 0, 'ascii');
  buf.writeUInt16LE(1, 4);
  buf.writeUInt16LE(tables.length, 6);
  let at = 12, dataAt = 12 + 24 * tables.length;
  for (const t of tables) {
    buf.write(t.name.slice(0, 19), at, 'ascii');
    buf[at + 20] = t.frames;
    buf.writeUInt16LE(Math.min(65535, Math.round(t.scale * 4096)), at + 22);
    at += 24;
    for (const fr of t.data) {
      for (let i = 0; i < 256; i++) buf[dataAt++] = fr[i] & 255;
    }
  }
  fs.writeFileSync(path.join(outDir, 'tables.bin'), buf);
  console.log('wrote tables.bin', buf.length, 'bytes');
}

// presets.json: the 100 factory presets, their raw patch records (the engine's patch_encode) and
// the values of the parameters our WTABLE engine can map, in the reference engine's own units where
// that helps (Hz for LFO rate/cutoff, seconds for envelope stages, dB for sustain).
const SNAP = ['A_TABLE', 'A_POS', 'A_WARP', 'A_AMT', 'A_LEVEL', 'A_UNISON', 'A_DETUNE', 'A_BLEND', 'A_WIDTH',
  'A_OCT', 'A_SEMI', 'A_FINE', 'A_PAN', 'A_RAND', 'B_TABLE', 'B_POS', 'B_WARP', 'B_AMT', 'B_LEVEL', 'B_UNISON',
  'B_DETUNE', 'B_OCT', 'B_SEMI', 'B_FINE', 'B_PAN', 'B_RAND', 'SUB_SHAPE', 'SUB_OCT', 'SUB_LEVEL',
  'NOISE_COLOR', 'NOISE_PITCH', 'NOISE_LEVEL', 'FILTER_MODE', 'CUTOFF', 'RES', 'DRIVE', 'FAT', 'FILTER_MIX',
  'KEYTRACK', 'ENV2_CUTOFF', 'FILTER_A', 'FILTER_B', 'FILTER_N', 'FILTER_S',
  'E1_ATTACK', 'E1_DECAY', 'E1_SUSTAIN', 'E1_RELEASE', 'E2_ATTACK', 'E2_DECAY', 'E2_SUSTAIN', 'E2_RELEASE',
  'L1_RATE', 'L1_SYNC', 'L1_MODE', 'L1_SKEW', 'L1_DEPTH', 'L2_RATE', 'L2_SYNC', 'L2_MODE', 'L2_SKEW', 'L2_DEPTH',
  'LEVEL', 'MONO', 'LEGATO', 'GLIDE', 'DIST_MIX', 'CHORUS_MIX', 'DELAY_MIX', 'REVERB_MIX'];
const MATRIX = [];
for (let s = 1; s <= 16; s++) MATRIX.push(`M${s}_SRC`, `M${s}_DEST`, `M${s}_AMT`);
const CHOICES = ['A_TABLE', 'B_TABLE', 'A_WARP', 'B_WARP', 'FILTER_MODE', 'SUB_SHAPE', 'NOISE_COLOR', 'L1_MODE', 'L2_MODE'];
// A param that carries a real unit (a rate in Hz, a time in s, a level in dB): its .plain is that value
// x 100 and .text repeats it, so the mapper can convert a curve rather than guess at a fraction.
const UNITS = ['L1_RATE', 'L2_RATE', 'CUTOFF'];
const choiceNames = {};
for (const k of CHOICES) choiceNames[k] = probe.choices(P[k]);
const srcNames = probe.choices(P.M1_SRC);
const destNames = probe.choices(P.M1_DEST);

function snapshot() {
  const vals = {};
  for (const k of [...SNAP, ...MATRIX]) {
    const q = P[k];
    const v = { value: probe.value(q), step: probe.step(q) };
    if (CHOICES.includes(k)) v.choice = choiceNames[k][v.step] ?? '';
    if (k.startsWith('M') && k.endsWith('_SRC')) v.choice = srcNames[v.step] ?? '';
    if (k.startsWith('M') && k.endsWith('_DEST')) v.choice = destNames[v.step] ?? '';
    if (UNITS.includes(k)) v.plain = probe.getPlain(q);
    vals[k] = v;
  }
  return vals;
}

const presets = [];
for (let i = 0; i < probe.presetCount; i++) {
  probe.loadPreset(i);
  presets.push({
    index: i,
    name: probe.presetName(i),
    category: probe.presetCategory(i),
    records: Buffer.from(probe.encode()).toString('hex'),
    vals: snapshot(),
  });
  console.log(`preset ${String(i).padStart(3)} ${JSON.stringify(probe.presetName(i))}`);
}
const out = {
  note: 'Reference wavetable data read through the editor wasm public API; docs/WAVETABLE_REFERENCE.md.',
  paramNames: Object.fromEntries(Object.entries(P).map(([k, v]) => [v, k])),
  tableNames,
  presets,
};
fs.writeFileSync(path.join(outDir, 'presets.json'), JSON.stringify(out));
console.log('wrote presets.json', fs.statSync(path.join(outDir, 'presets.json')).size, 'bytes,', presets.length, 'presets');

// ---- optional factory banks (editor banks, 128 slots each, some with SHWT tables) ----
const BANK_FILES = ['acid', 'ai-slop-beats', 'factory-rejects', 'fjordlead-1', 'fjordlead-2', 'general-midi',
  'mental-modulations', 'juneau', 'saif-sameer-sigil', 'vintage-tones', 'virtual-virtual-riot'];
const banksDir = arg('--banks', '');

function parseRecord(r) {
  if (!r || r.length < 18 || r[0] < 1 || r[0] > 5) return null;
  let name = '';
  for (let i = 0; i < 16 && r[2 + i]; i++) name += String.fromCharCode(r[2 + i]);
  const old = [0, 6, 3, 5];
  const category = r[0] >= 3 ? Math.min(r[1], 6) : old[r[1] & 3];
  if (r[0] === 1) return { name, category, patch: r.subarray(18) };
  if (r.length < 20) return null;
  const plen = Math.min(r[18] | (r[19] << 8), r.length - 20);
  return { name, category, patch: r.subarray(20, 20 + plen) };
}

function readShwt(img) {
  if (img.length < 512 || Buffer.from(img.subarray(0, 4)).toString('latin1') !== 'SHWT') return null;
  const dv = new DataView(img.buffer, img.byteOffset, img.byteLength);
  const tables = [];
  for (let i = 0; i < img[6]; i++) {
    const e = 32 + 12 * i;
    const name = String.fromCharCode(...img.subarray(e, e + 6)).replace(/\0.*$/, '');
    const frames = dv.getUint16(e + 6, true), off = dv.getUint32(e + 8, true);
    tables.push({ name, frames, data: Buffer.from(img.subarray(512 + off, 512 + off + frames * 544)) });
  }
  return tables;
}

const banksOut = [], bankTables = [];
for (const file of BANK_FILES) {
  let text;
  if (banksDir) {
    text = fs.readFileSync(path.join(banksDir, `bank-${file}.${process.env.WT_REF_BANK || 'bank'}`), 'utf8');
  } else {
    const r = await fetch(`${BASE}banks/${file}.${process.env.WT_REF_BANK || 'bank'}`);
    if (!r.ok) throw new Error(`fetch bank ${file}: ${r.status}`);
    text = await r.text();
  }
  const j = JSON.parse(text);
  const bp = [];
  let skipped = 0;
  (j.slots || []).forEach((s, slot) => {
    if (!s) return;
    const rec = parseRecord(Uint8Array.from(Buffer.from(s, 'base64')));
    if (!rec || probe.decode(rec.patch) !== 0) { skipped++; return; }
    bp.push({ slot, name: rec.name, category: rec.category, patch: Buffer.from(rec.patch).toString('hex'), vals: snapshot() });
  });
  const bt = (j.banks || []).filter(Boolean).flatMap((img) => readShwt(Uint8Array.from(Buffer.from(img, 'base64'))) || []);
  for (const t of bt) bankTables.push({ bank: file, ...t });
  banksOut.push({ file, name: j.name || file, slots: bp.length, skipped, presets: bp });
  console.log(`bank ${file.padEnd(22)} presets ${bp.length} (skipped ${skipped}) tables ${bt.length}`);
  if (!j.name && file === 'acid') banksOut[banksOut.length - 1].note = 'has drum patterns (j.drums), not extracted';
}
fs.writeFileSync(path.join(outDir, 'banks.json'), JSON.stringify({ note: out.note, banks: banksOut }));
console.log('wrote banks.json', fs.statSync(path.join(outDir, 'banks.json')).size, 'bytes,',
  banksOut.reduce((n, b) => n + b.presets.length, 0), 'presets,', bankTables.length, 'tables');

// bank_tables.bin: "SHSB" u16 ver=1 u16 count u32 rsv, then count * 40-byte entries
// (char name[20]; char bank[16]; u8 frames; u8 rsv; u16 rsv), then each table's 544 B frames as the
// reference bank stored them (level-major 6 levels, the same layout FSWT version 3 reads).
{
  const total = bankTables.reduce((n, t) => n + t.frames * 544, 0);
  const buf = Buffer.alloc(12 + 40 * bankTables.length + total);
  buf.write('SHSB', 0, 'ascii');
  buf.writeUInt16LE(1, 4);
  buf.writeUInt16LE(bankTables.length, 6);
  let at = 12, dataAt = 12 + 40 * bankTables.length;
  for (const t of bankTables) {
    buf.write(t.name.slice(0, 19), at, 'ascii');
    buf.write(t.bank.slice(0, 15), at + 20, 'ascii');
    buf[at + 36] = t.frames;
    at += 40;
    t.data.copy(buf, dataAt);
    dataAt += t.data.length;
  }
  fs.writeFileSync(path.join(outDir, 'bank_tables.bin'), buf);
  console.log('wrote bank_tables.bin', buf.length, 'bytes');
}
