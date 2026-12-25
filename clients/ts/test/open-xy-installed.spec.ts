// What the website's Mods page says of the mods on the OP-XY (src/open-xy-installed.ts): a package by its first bytes,
// and why one that is on did not load, left out once it is out of date. Reading them from the OP-XY: files.spec.ts.
import { expect, test } from 'vitest';
import { loaderMissing, modFile, modProblems, modStatus, modsHeld, onAtLastStart } from '../src/open-xy-installed.ts';
import type { InstalledMods } from '../src/open-xy-installed.ts';
import { readSettings } from '../src/open-xy-mods.ts';
import { modSettings, modStatusFile, utf8, xymod, xymodCrc } from './open-xy-build.ts';

type Rows = Parameters<typeof modStatusFile>[0];

test('a package by its first bytes: name, kind, version; damaged, misnamed and of another format', () => {
  const file = (id: string, data: Uint8Array, head = data) => modFile(id, data.length, head);
  const manifest = { name: 'Dust', version: 'v1.2', kind: 'effect', imports: { 'open-xy': '1.1' } };
  const dust = xymod('dust', manifest, 5000);
  const read = { id: 'dust', name: 'Dust', kind: 'effect', version: 'v1.2', needs: '1.1', crc32: xymodCrc(dust) };
  expect(file('dust', dust, dust.slice(0, 1024))).toEqual({ ...read, problem: null });
  expect(file('dust', xymod('dust', { version: '0.0.0' }))).toMatchObject({ name: 'dust', version: '' });
  const long = { kind: 'extension', name: 'tape_wobble_mas', title: 'Tape Wobble Master' };
  expect(file('tape_wobble_master', xymod('tape_wobble_master', long)).name).toBe('Tape Wobble Master');
  expect(file('dust (1)', dust).problem).toBe('Its file has to be named dust.xymod.');
  const damaged = { id: 'dust', name: 'dust', problem: 'The file is damaged.' };
  for (const [data, head] of [
    [utf8('not a package'), undefined],
    [dust.slice(0, 2000), undefined], // cut short: its header says more
    [dust, dust.slice(0, 40)],
    [xymod('dust', { schema: 'other' }), undefined],
  ] as const)
    expect(file('dust', data, head)).toMatchObject(damaged);
  // a format this app doesn't know: a newer Open-XY may read it
  const newer = dust.slice();
  newer[4] = 5;
  expect(file('dust', newer)).toMatchObject({ name: 'dust', kind: '', problem: null });
});

/** The mods a, b and c installed; on: those turned on now; audio and gui: what the last start said of them. */
function mods(on: string[], audio: Rows | null, gui: Rows | null = audio, more: Partial<InstalledMods> = {}) {
  const files = ['a', 'b', 'c'].map((id) => {
    const data = xymod(id, { name: id.toUpperCase(), imports: { 'open-xy': '1.1' } });
    return modFile(id, data.length, data);
  });
  return {
    files,
    settings: readSettings(modSettings(on)),
    audio: modStatus(audio && modStatusFile(audio)),
    gui: modStatus(gui && modStatusFile(gui)),
    skipped: new Map<string, string>(),
    held: null,
    ...more,
  };
}
const crc = (id: string) => xymodCrc(xymod(id, { name: id.toUpperCase(), imports: { 'open-xy': '1.1' } }));
const said = (installed: InstalledMods) => Object.fromEntries(modProblems(installed));

test('why a mod did not load, in plain words; resting, loaded and off ones say nothing', () => {
  const ok: [number, string, string] = [0, '', crc('b')];
  const why = (reason: number, text = '', other: Rows[string] = [reason, text, crc('a')]) =>
    said(mods(['a', 'b'], { a: [reason, text, crc('a')], b: ok }, { a: other, b: ok }))['a'];
  expect(said(mods(['a', 'b'], { a: [0, '', crc('a')], b: ok, c: [22, 'not-enabled'] }))).toEqual({});
  expect(said(mods(['a', 'b'], { a: [25, 'no-modules'], b: [26, 'no-number'], c: [25, 'no-modules'] }))).toEqual({
    a: 'Open-XY started without mods.',
    b: "Open-XY's mod numbers are damaged.",
  });
  expect(why(12, 'damaged')).toBe('The file is damaged.');
  expect(why(21, 'missing-capability:service.x')).toBe('It needs a newer Open-XY.');
  expect(why(28, 'heap-budget')).toBe('There was not enough memory beside the other mods.');
  expect(why(29, 'conflict:b')).toBe("It can't run together with B.");
  expect(why(99, 'new-reason')).toBe("It didn't load.");
  // the other processor's own reason, before "processors disagree"
  expect(why(23, 'processors-disagree', [28, 'heap-budget', crc('a')])).toContain('memory');
  expect(why(23, 'processors-disagree', [0, '', crc('a')])).toBe('It loaded on only one of the two processors.');
  // its interface against the one Open-XY offered
  const offered = (offers: string, reason = 6) => {
    const status = modStatus(modStatusFile({ a: [reason, 'interface-differs', crc('a')] }, offers));
    return said(mods(['a'], null, null, { audio: status, gui: status }))['a'];
  };
  expect(offered('0.10')).toBe('It needs a newer Open-XY.');
  expect(offered('2.0')).toBe('It was made for an older Open-XY.');
  // a minor that differs: 0.x takes only its own
  expect(offered('1.0', 7)).toBe('It needs a newer Open-XY.');
  expect(offered('1.10', 7)).toBe('It was made for an older Open-XY.');
  expect(offered('', 7)).toBe('It was made for another version of Open-XY.');
});

test('a reason from before a change is left out', () => {
  const full: Rows = { a: [28, 'heap-budget', crc('a')], b: [0, '', crc('b')], c: [22, 'not-enabled'] };
  expect(Object.keys(said(mods(['a', 'b'], full)))).toEqual(['a']);
  expect(said(mods(['b'], full))).toEqual({}); // turned off
  expect(said(mods(['a'], full))).toEqual({}); // another mod turned off: there may be room now
  expect(said(mods(['a', 'b', 'c'], full))).toEqual({});
  expect(said(mods(['a', 'b'], { ...full, b: [0, '', '12345678'] }))).toEqual({}); // another mod replaced
  // the file itself replaced; one the loader found missing or damaged past its header, there now
  expect(said(mods(['a'], { a: [13, 'damaged', '12345678'] }))).toEqual({});
  expect(said(mods(['a'], { a: [1, 'not-installed'] }))).toEqual({});
  expect(said(mods(['a'], { a: [2, 'damaged'] }))).toEqual({});
  // a reason of the file's own stays, whatever the other mods do
  expect(said(mods(['a', 'c'], { a: [13, 'damaged', crc('a')], b: [0, '', crc('b')] }))).toHaveProperty('a');
  // skipped after a crash: the package state.json names, until it is replaced
  const crashed: Rows = { a: [24, 'crashed'] };
  const skipped = (value: string) => ({ skipped: new Map([['a', value]]) });
  expect(said(mods(['a'], crashed, crashed, skipped(crc('a'))))).toEqual({ a: 'It was skipped after a crash.' });
  expect(said(mods(['a'], crashed, crashed, skipped('12345678')))).toEqual({});
});

test('the mods on at the last start; no status, or one from a newer Open-XY, is no start', () => {
  expect(onAtLastStart(mods([], { a: [0], b: [28], c: [22] }))).toEqual(new Set(['a', 'b']));
  expect(onAtLastStart(mods([], null))).toBeNull();
  expect(modStatus(utf8('{"schema":"open-xy.status","schema_version":2,"modules":{}}'))).toBeNull();
  expect(modStatus(utf8('{"schema":'))).toBeNull();
});

test('no build that loads mods: said until one is known to, or has started', () => {
  const builds = (...loaders: string[]) => loaders.map((loader) => ({ kind: 'open-xy', loader }));
  const official = { kind: 'official', loader: '' };
  expect(loaderMissing([official], false)).toBe(true);
  expect(loaderMissing([official], true)).toBe(false); // a bare os.ldr that started
  expect(loaderMissing(builds('no', 'yes'), false)).toBe(false);
  expect(loaderMissing(builds('no'), true)).toBe(true); // it replaced the one that started
  expect(loaderMissing(builds('no', ''), true)).toBe(false);
  expect(loaderMissing(builds(''), false)).toBe(true);
});

test('every mod kept off: two unfinished starts, a damaged record of them, or two crashes', () => {
  const starting = (more: object) =>
    utf8(JSON.stringify({ schema: 'open-xy.starting', schema_version: 1, attempts: 2, ...more }));
  const crash = (count: number) =>
    utf8(JSON.stringify({ schema: 'open-xy.crash', schema_version: 1, unattributed_in_a_row: count }));
  expect(modsHeld([null, null], null)).toBeNull();
  expect(modsHeld([starting({ attempts: 1 }), null], crash(1))).toBeNull(); // one of each: the next start loads mods
  expect(modsHeld([starting({}), null], crash(2))).toBe('starts');
  expect(modsHeld([starting({ attempts: 3 }), null], null)).toBe('marker');
  expect(modsHeld([utf8('{"schema":'), null], null)).toBe('marker');
  expect(modsHeld([starting({ schema_version: 2 }), null], null)).toBeNull(); // a newer Open-XY's
  expect(modsHeld([null, null], crash(2))).toBe('crashes');
  // the screen's processor keeps a record of its own
  expect(modsHeld([null, starting({})], null)).toBe('starts');
  expect(modsHeld([starting({ attempts: 1 }), utf8('')], null)).toBe('marker');
  expect(modsHeld([utf8(''), starting({})], null)).toBe('starts');
});
