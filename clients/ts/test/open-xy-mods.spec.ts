// The mod package check and the settings.json merge (src/open-xy-mods.ts), with the same answers and bytes from Python
// (clients/python/src/xy_forever/open_xy_mods.py). Writing them to the OP-XY: files.spec.ts.
import { spawnSync } from 'node:child_process';
import { expect, test } from 'vitest';
import { crc32, readXymod } from '../src/index.ts';
import {
  changeSettings,
  layoutNumbers,
  mergeSettings,
  olderSettings,
  readSettings,
  seedState,
  xymodRefusal,
} from '../src/open-xy-mods.ts';
import { modSettings, utf8, xymod } from './open-xy-build.ts';
import { PYTHON, REPO } from './simulators.ts';

const toHex = (data: Uint8Array): string => Buffer.from(data).toString('hex');

function python<T>(code: string, input: unknown): T {
  const run = spawnSync(PYTHON, ['-c', 'import json,sys\nfrom xy_forever import open_xy_mods as m\n' + code], {
    cwd: REPO,
    input: JSON.stringify(input),
    encoding: 'utf8',
    maxBuffer: 1 << 26,
  });
  expect(run.status, run.stderr).toBe(0);
  return JSON.parse(run.stdout) as T;
}

/** A package with its bytes changed, and its checksum made right again. */
function edited(change: (view: DataView) => void): Uint8Array {
  const data = xymod('karplus');
  const view = new DataView(data.buffer);
  change(view);
  view.setUint32(12, 0, true);
  view.setUint32(12, crc32(data) >>> 0, true);
  return data;
}

test('a package in a Node Buffer or a byte array keeps its checksum, valid or damaged', () => {
  const data = xymod('karplus');
  for (const storage of [Buffer.alloc(data.length + 2), new Uint8Array(data.length + 2)]) {
    const view = storage.subarray(1, -1);
    view.set(data);
    expect(readXymod(view)).toEqual({ id: 'karplus' });
    expect(toHex(view)).toBe(toHex(data));
    view[12]! ^= 1;
    const damaged = toHex(view);
    expect(readXymod(view)).toEqual({ why: 'it is damaged (wrong checksum)' });
    expect(toHex(view)).toBe(damaged);
  }
});

test('a package: magic, format, size, checksum, manifest, and the ID its file is named after', () => {
  const flipped = xymod('karplus');
  flipped[40]! ^= 1;
  const cases: [string, Uint8Array, string | null][] = [
    ['karplus', xymod('karplus'), null],
    ['a23456789012345', xymod('a23456789012345'), null],
    ['a234567890123456', xymod('a234567890123456'), 'its mod ID is not valid'],
    ['a234567890123456789', xymod('a234567890123456789', { kind: 'extension' }), null],
    ['a2345678901234567890', xymod('a2345678901234567890', { kind: 'extension' }), 'its mod ID is not valid'],
    ['Karplus', xymod('Karplus'), 'its mod ID is not valid'],
    ['weave', xymod('karplus'), 'it holds the mod karplus'],
    ['karplus', utf8('XYMD'), 'it is not a mod package'],
    ['karplus', new Uint8Array(64), 'it is not a mod package'],
    ['karplus', xymod('karplus').slice(0, -16), 'it is damaged (wrong size)'],
    ['karplus', flipped, 'it is damaged (wrong checksum)'],
    [
      'karplus',
      edited((v) => v.setUint16(4, 5, true)),
      'it was made for another version of Open-XY (package format 5, not 4)',
    ],
    ['karplus', edited((v) => v.setUint32(20, 0xfffffff0, true)), 'it is damaged (unreadable manifest)'],
    ['karplus', xymod('karplus', { schema: 'other' }), 'it is damaged (unreadable manifest)'],
    // what the loader refuses on any OP-XY
    ['karplus', edited((v) => v.setUint16(6, 36, true)), 'it is damaged (unreadable manifest)'],
    ['karplus', edited((v) => v.setUint16(16, 33, true)), 'it is damaged (unreadable manifest)'],
    ['karplus', edited((v) => v.setUint16(16, 1, true)), 'it is damaged (unreadable manifest)'],
    ['karplus', xymod('karplus', { schema_version: 2 }), 'it is damaged (unreadable manifest)'],
    ['karplus', xymod('karplus', { device: 'op-1' }), 'it was not made for the OP-XY'],
    ['karplus', edited((v) => v.setUint32(28, 3, true)), 'it is damaged (its header names another kind)'],
    ['karplus', edited((v) => v.setUint32(28, 16, true)), null],
    ['core', xymod('core', { kind: 'core' }), null],
  ];
  const mine = cases.map(([id, data]) => xymodRefusal(data, id));
  expect(mine).toEqual(cases.map(([, , why]) => why));
  const theirs = python(
    'print(json.dumps([m.package_refusal(bytes.fromhex(d), i) for i, d in json.load(sys.stdin)]))',
    cases.map(([id, data]) => [id, toHex(data)]),
  );
  expect(theirs).toEqual(mine);
});

test('settings.json: the mods on, everything else kept; a newer version left alone; an unreadable one afresh', () => {
  const doc = (more: Record<string, unknown>) =>
    utf8(JSON.stringify({ schema: 'open-xy.settings', schema_version: 1, ...more }));
  const fresh = modSettings(['karplus', 'weave']);
  const owned = doc({
    note: { a: [1, null] },
    modules: { zed: { enabled: true }, weave: { enabled: false, x: 1 }, old: 3 },
    options: { karplus: { tone: 4 } },
  });
  const cases: [Uint8Array | null, Uint8Array | null][] = [
    [null, fresh],
    [utf8('not json'), fresh],
    [utf8('[]'), fresh],
    [doc({ modules: [] }), fresh],
    [doc({ schema: 'other', schema_version: 2 }), fresh],
    [doc({ schema_version: 0 }), fresh],
    [doc({}), fresh],
    [fresh, fresh],
    [doc({ schema_version: 2, modules: [] }), null],
    [
      owned,
      utf8(
        `${JSON.stringify(
          {
            schema: 'open-xy.settings',
            schema_version: 1,
            note: { a: [1, null] },
            modules: { zed: { enabled: true }, weave: { enabled: true, x: 1 }, old: 3, karplus: { enabled: true } },
            options: { karplus: { tone: 4 } },
          },
          null,
          1,
        )}\n`,
      ),
    ],
  ];
  const ids = ['weave', 'karplus'];
  const text = (data: Uint8Array | null) => data && new TextDecoder().decode(data);
  const mine = cases.map(([existing]) => text(mergeSettings(existing, ids)));
  expect(mine).toEqual(cases.map(([, want]) => text(want)));

  // More than the loader reads: IDs on, JSON values, bytes, nesting
  let deep: unknown = 0;
  for (let i = 0; i < 16; i++) deep = [deep];
  const over = [
    modSettings(Array.from({ length: 255 }, (_, i) => `m${i}`)),
    doc({ options: { list: Array.from({ length: 2048 }, () => 0) } }),
    doc({ options: { text: 'x'.repeat(32 * 1024) } }),
    doc({ options: { deep } }),
  ];
  for (const existing of over) expect(() => mergeSettings(existing, ids)).toThrow(/Too many mods/);

  // turning mods off always works, the way back under those limits
  const off = changeSettings(over[0]!, new Map([['m0', false]]))!;
  expect(readSettings(off).on.size).toBe(254);

  const theirs = python(
    'def merge(h):\n' +
      ' try: d = m.merge_settings(None if h is None else bytes.fromhex(h), ["weave", "karplus"])\n' +
      ' except m.Refused: return "refused"\n' +
      ' return d and d.decode()\n' +
      'print(json.dumps([merge(h) for h in json.load(sys.stdin)]))',
    [...cases.map(([existing]) => existing), ...over].map((data) => data && toHex(data)),
  );
  expect(theirs).toEqual([...mine, ...over.map(() => 'refused')]);
});

test('settings.json from a newer version: afresh, with what it says plainly of each mod', () => {
  const newer = (modules: unknown) =>
    utf8(JSON.stringify({ schema: 'open-xy.settings', schema_version: 3, modules, options: { zed: { tone: 1 } } }));
  const cases = [
    newer({
      zed: { enabled: true, why: 'new' },
      weave: { enabled: false },
      off: { enabled: false },
      odd: { enabled: 1 },
      list: [true],
      'Not an ID': { enabled: true },
    }),
    newer(['zed']),
    newer(undefined),
  ];
  const text = (data: Uint8Array) => new TextDecoder().decode(data);
  const mine = cases.map((data) => text(olderSettings(data, ['weave', 'karplus'])));
  expect(mine.map((written) => (JSON.parse(written) as { modules: unknown }).modules)).toEqual([
    { karplus: { enabled: true }, off: { enabled: false }, weave: { enabled: true }, zed: { enabled: true } },
    { karplus: { enabled: true }, weave: { enabled: true } },
    { karplus: { enabled: true }, weave: { enabled: true } },
  ]);
  const theirs = python(
    'print(json.dumps([m.older_settings(bytes.fromhex(h), ["weave", "karplus"]).decode() for h in json.load(sys.stdin)]))',
    cases.map(toHex),
  );
  expect(theirs).toEqual(mine);
});

test('state.json: numbers from the layout only for mods without any, in the text the loader writes', () => {
  const machines = {
    karplus: { engine: 191, page: 251 },
    sift: { engine: 255, page: 84 },
    chords: { player: 20, page: 172 },
    halo: { effect: 61, page: 21 }, // on a page of the OS: its file gets one of its own
    pingpong: { effect: 8, page: 21 },
    zed: { engine: 70, page: 186 }, // where pingpong's search for a page begins
    grit: { effect: 191, page: 90 }, // karplus's number
    odd: { engine: 256, page: 91 },
    both: { engine: 9, effect: 9, page: 92 },
    absent: { engine: 10, page: 93 },
  };
  const ids = ['sift', 'karplus', 'chords', 'halo', 'pingpong', 'zed', 'grit', 'odd', 'both'];
  const state = (numbers: string, skipped = '') =>
    utf8(`{"schema": "open-xy.state", "schema_version": 1,\n"numbers": {\n${numbers}},\n"skipped": {\n${skipped}}}\n`);
  const chords = '  "chords": {"player": 20, "page": 172}';
  const grit = '  "grit": {"effect": 191, "page": 90}';
  const halo = '  "halo": {"effect": 61, "page": 200}';
  const pingpong = '  "pingpong": {"effect": 8, "page": 187}';
  const zed = '  "zed": {"engine": 70, "page": 186}';
  const every = Array.from({ length: 119 }, (_, i) => `  "m${i}": {"player": ${i + 1}, "page": ${84 + i}}`).join(',\n');
  const skip = '  "moth": {"crc32": "0012abcd", "reason": "too-old"}\n';
  const cases: [Uint8Array | null, Uint8Array | null][] = [
    [null, state(`${chords},\n${grit},\n${halo},\n${pingpong},\n  "sift": {"engine": 255, "page": 84},\n${zed}\n`)],
    // held numbers stay, a mod whose page another has gets a free one, and skipped ones are kept
    [
      state('  "karplus": {"engine": 7, "page": 84}\n', skip),
      state(
        `  "karplus": {"engine": 7, "page": 84},\n${chords},\n${grit},\n${halo},\n${pingpong},\n` +
          `  "sift": {"engine": 255, "page": 158},\n${zed}\n`,
        skip,
      ),
    ],
    // every number held already, by the mod itself or (8, pingpong's) by another
    [
      state(
        `${chords},\n${grit},\n${halo},\n  "karplus": {"engine": 1, "page": 1},\n` +
          `  "sift": {"engine": 2, "page": 2},\n  "weave": {"engine": 8, "page": 85},\n${zed}\n`,
      ),
      null,
    ],
    // no page left to give
    [state(`  "karplus": {"engine": 191, "page": 251},\n${every}\n`), null],
    // damaged or newer: the loader's to repair
    [utf8('{'), null],
    [utf8('{"schema":"open-xy.state","schema_version":2}'), null],
    [state('  "a": {"engine": 7, "page": 84},\n  "b": {"effect": 7, "page": 85}\n'), null],
    [state('  "a": {"engine": 0, "page": 84}\n'), null],
    [state('', '  "a": {"crc32": "xyz", "reason": "old"}\n'), null],
  ];
  const text = (data: Uint8Array | null) => data && new TextDecoder().decode(data);
  const mine = cases.map(([existing]) => text(seedState(existing, layoutNumbers(machines, ids))));
  expect(mine).toEqual(cases.map(([, want]) => text(want)));
  // After an update: the mods skipped after a crash are not, every number stays
  const again = cases.map(([existing]) => text(seedState(existing, new Map(), true)));
  const unskipped = state('  "karplus": {"engine": 7, "page": 84}\n');
  expect(again).toEqual(cases.map((_, i) => (i === 1 ? text(unskipped) : null)));
  const theirs = python(
    'd = json.load(sys.stdin)\n' +
      'def seed(h):\n' +
      ' s = m.seed_state(None if h is None else bytes.fromhex(h), m.layout_numbers(d["machines"], d["ids"]))\n' +
      ' return s and s.decode()\n' +
      'print(json.dumps([seed(h) for h in d["cases"]]))',
    { machines, ids, cases: cases.map(([existing]) => existing && toHex(existing)) },
  );
  expect(theirs).toEqual(mine);
  const unskip = python(
    'print(json.dumps([(s := m.seed_state(h and bytes.fromhex(h), {}, True)) and s.decode() for h in json.load(sys.stdin)]))',
    cases.map(([existing]) => existing && toHex(existing)),
  );
  expect(unskip).toEqual(again);
});

test('state.json with what a later Open-XY may add: written back as it stands, its numbers given to no mod', () => {
  const machines = {
    ape: { engine: 30, page: 100 }, // there, of another form
    bat: { engine: 31, page: 101 },
    cat: { engine: 90, page: 102 }, // a number of an entry of another form
    dog: { player: 91, page: 103 }, // of a field that is not known
    eel: { effect: 32, page: 92 }, // its page is: a free one
  };
  const ids = Object.keys(machines);
  const held =
    '{ "ape" : {"bank": [90, {"x": 92}]},\n "karplus": {"engine": 7, "page": 84, "later": {"n": 91, "s": "}\\", 31"}},' +
    '"Not an ID": 1.50, "two": {"engine": 8, "effect": 9, "page": 85}, "bare": {"player": 3}';
  const skips = '"mine": "always", "part": {"reason": "old", "z": 1e2}';
  const file = (numbers: string, skipped: string) =>
    `{"note": 12345678901234567890, "schema_version": 1, "schema": "open-xy.state",\t"numbers": ${numbers} },\n` +
    `"skipped": {${skipped}} , "more": {"numbers": {"bat": 1}, "list": [ 1.0,2 ]}}\n\n`;
  const crash = '"moth": {"crc32": "0012abcd", "reason": "too-old", "at": 5}, ';
  const added = ',\n  "bat": {"engine": 31, "page": 101},\n  "eel": {"effect": 32, "page": 103}';
  const plain = (rest: string) => `{"schema": "open-xy.state", "schema_version": 1${rest}}`;
  const wide = `, "numbers": {}, "text": "${'x'.repeat(32 * 1024 - 240)}"`;
  const cases: [string, string | null, string | null][] = [
    [file(held, crash + skips), file(held + added, crash + skips), file(held, `\n  ${skips.replace(', ', ',\n  ')}\n`)],
    [file(held + added, skips), null, null],
    [plain(''), plain(`,\n"numbers": {\n${added.slice(2)}\n}`), null],
    // more than Open-XY reads: no number is added, and what it skips can still go
    [plain(wide), null, null],
    [plain(`${wide}, "skipped": {${crash.slice(0, -2)}}`), null, plain(`${wide}, "skipped": {\n}`)],
    // a value that a known field can't have is damage
    ...['{"engine": 0, "later": 1}', '{"page": "84"}', '{"engine": 7, "player": 256, "page": 84}'].map(
      (entry): [string, null, null] => [plain(`, "numbers": {"a": ${entry}}`), null, null],
    ),
    [plain(', "skipped": {"a": {"crc32": 5}}'), null, null],
    [plain(', "numbers": {"a": {"x": 1}, "a": {"x": 2}}'), null, null],
  ];
  // (cat and dog get no number: the loader gives them theirs; the third case has nothing in the way)
  cases[2]![1] = plain(
    `,\n"numbers": {\n${Object.entries(machines)
      .map(([id, n]) => `  "${id}": ${JSON.stringify(n).replaceAll(':', ': ').replaceAll(',', ', ')}`)
      .join(',\n')}\n}`,
  );
  const text = (data: Uint8Array | null) => data && new TextDecoder().decode(data);
  const numbers = layoutNumbers(machines, ids);
  const mine = cases.map(([was]) => [text(seedState(utf8(was), numbers)), text(seedState(utf8(was), new Map(), true))]);
  expect(mine).toEqual(cases.map(([, seeded, unskipped]) => [seeded, unskipped]));
  const theirs = python(
    'd = json.load(sys.stdin)\n' +
      'n = m.layout_numbers(d["machines"], d["ids"])\n' +
      'text = lambda s: s and s.decode()\n' +
      'print(json.dumps([[text(m.seed_state(c.encode(), n)), text(m.seed_state(c.encode(), {}, True))] for c in d["cases"]]))',
    { machines, ids, cases: cases.map(([was]) => was) },
  );
  expect(theirs).toEqual(mine);
});

test('settings.json read: the mods on; missing, damaged, newer', () => {
  const read = (data: Uint8Array | null) => {
    const { state, on } = readSettings(data);
    return [state, [...on]];
  };
  expect(read(modSettings(['karplus', 'weave']))).toEqual(['ok', ['karplus', 'weave']]);
  expect(read(null)).toEqual(['ok', []]);
  expect(read(utf8('{"schema":'))).toEqual(['damaged', []]);
  expect(read(modSettings(['karplus'], { options: null }))).toEqual(['damaged', []]);
  expect(read(modSettings(['karplus'], { schema_version: 2 }))).toEqual(['newer', ['karplus']]);
});
