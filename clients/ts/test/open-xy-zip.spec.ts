// Open-XY builder ZIP parsing (src/open-xy-zip.ts) and library entry generation (src/firmware.ts openXyFirmwareFiles),
// plus byte-for-byte parity with Python (clients/python/src/xy_forever/open_xy_zip.py).
import { spawnSync } from 'node:child_process';
import { expect, test } from 'vitest';
import { defaultOpenXyName, isZipData, nameRefusal, openXyFirmwareFiles, parseOpenXyZip } from '../src/node.ts';
import { userId } from '../src/firmware.ts';
import { ldrImage, makeZip, modSettings, openXyZip, utf8, xymod } from './open-xy-build.ts';
import { PYTHON, REPO } from './simulators.ts';

function python<T>(code: string, input: unknown): T {
  const run = spawnSync(PYTHON, ['-c', 'import json,sys\nfrom xy_forever import dev_entry, open_xy_zip\n' + code], {
    cwd: REPO,
    input: JSON.stringify(input),
    encoding: 'utf8',
    maxBuffer: 1 << 26,
  });
  expect(run.status, run.stderr).toBe(0);
  return JSON.parse(run.stdout) as T;
}

test('parses STORED and DEFLATE Open-XY ZIPs and extracts metadata, image and sorted content', async () => {
  for (const deflate of [false, true]) {
    const zip = openXyZip({ deflate });
    expect(isZipData(zip)).toBe(true);
    const bundle = await parseOpenXyZip(zip);
    expect(bundle.version).toBe('0.0.8');
    expect(bundle.machines).toEqual(['fm2op', 'conductor']);
    expect(bundle.extensions).toEqual(['capture']);
    expect([...bundle.content.keys()]).toEqual([
      'aux_presets/conductor/init.json',
      'display/fm2op.svg',
      'op1_factory.json',
    ]);
    expect(defaultOpenXyName(bundle)).toBe('Open-XY 0.0.8');
  }
  const noLayout = await parseOpenXyZip(openXyZip({ layout: null, version: null }));
  expect(noLayout.version).toBe('');
  expect(noLayout.machines).toEqual([]);
  expect(defaultOpenXyName(noLayout)).toBe('Open-XY');
});

const LOADER = {
  'modules/weave.xymod': xymod('weave'),
  'modules/karplus.xymod': xymod('karplus'),
  'settings.json': modSettings(['karplus', 'weave']),
};

test('a loader build: its mods by ID, none of them in the library entry', async () => {
  const bundle = await parseOpenXyZip(openXyZip({ loader: LOADER }));
  expect([...bundle.mods.keys()]).toEqual(['karplus', 'weave']);
  expect(bundle.mods.get('weave')).toEqual(LOADER['modules/weave.xymod']);
  const plain = await parseOpenXyZip(openXyZip());
  expect(plain.mods.size).toBe(0);
  // its mod files stay out of the library entry, whose record says that it loads them
  expect(await openXyFirmwareFiles({ ...bundle, loader: false }, 'A')).toEqual(await openXyFirmwareFiles(plain, 'A'));
  const loader = async (build: typeof bundle) =>
    JSON.parse(new TextDecoder().decode((await openXyFirmwareFiles(build, 'A')).get('manifest.json')!))['loader'];
  expect([await loader(bundle), await loader(plain)]).toEqual(['yes', 'no']);
});

test('refuses invalid Open-XY ZIPs with clear reasons, matching Python open_xy_zip.parse_zip_bytes', async () => {
  const badCrc = openXyZip();
  badCrc[45]! ^= 1; // flip a byte inside os.ldr payload
  const cases: Record<string, { zip: Uint8Array; match: RegExp }> = {
    'not a zip': { zip: utf8('just some text'), match: /not a ZIP/ },
    'missing build.json': { zip: makeZip([['os.ldr', ldrImage()]]), match: /missing build\.json/ },
    'wrong build format': { zip: openXyZip({ format: 'other/1' }), match: /unsupported Open-XY build format/ },
    'wrong stock sha': { zip: openXyZip({ sourceSha: '0'.repeat(64) }), match: /stock OP-XY OS 1\.2\.1/ },
    'missing catalog': {
      zip: openXyZip({ content: { 'display/fm2op.svg': '<svg/>' } }),
      match: /missing content\/op1_factory\.json/,
    },
    'hash mismatch': {
      zip: openXyZip({
        mutateBuild: (b) => {
          (b['files'] as Record<string, string>)['content/display/fm2op.svg'] = 'a'.repeat(64);
        },
      }),
      match: /does not match its SHA-256/,
    },
    'unexpected extra file': {
      zip: openXyZip({ extra: { 'notes.txt': 'hi' } }),
      match: /unexpected files: notes\.txt/,
    },
    'bad os.ldr': { zip: openXyZip({ osLdr: utf8('not an ldr image at all...................') }), match: /os\.ldr/ },
    'content under dlc': {
      zip: openXyZip({ content: { 'op1_factory.json': '{}', 'dlc/pack/a.wav': 'x' } }),
      match: /may not touch dlc\//,
    },
    'content under user': {
      zip: openXyZip({ content: { 'op1_factory.json': '{}', 'user/a.wav': 'x' } }),
      match: /may not touch user\//,
    },
    'content too deep': {
      zip: openXyZip({ content: { 'op1_factory.json': '{}', 'a/b/c/deep.json': '{}' } }),
      match: /too deep/,
    },
    'bootloader path': {
      zip: openXyZip({ content: { 'op1_factory.json': '{}', 'BootLoader.bin': 'x' } }),
      match: /not allowed/,
    },
    'wrong layout profile': {
      zip: openXyZip({ layout: { format: 'opxy-layout/1', profile: 'opxy-1.2.5', selected: [] } }),
      match: /targets opxy-1\.2\.5/,
    },
    'mod under another name': {
      zip: openXyZip({ loader: { 'modules/karplus.xymod': xymod('weave') } }),
      match: /karplus\.xymod can't be used: it holds the mod weave/,
    },
    'mod settings of a newer version': {
      zip: openXyZip({ loader: { 'settings.json': modSettings([], { schema_version: 2 }) } }),
      match: /settings\.json can't be used: its version/,
    },
    'other open-xy file': {
      zip: openXyZip({ loader: { 'state.json': utf8('{}') } }),
      match: /unsupported file: open-xy\/state\.json/,
    },
    'mod in a subfolder': {
      zip: openXyZip({ loader: { 'modules/a/karplus.xymod': xymod('karplus') } }),
      match: /unsupported file/,
    },
    'bad crc': { zip: badCrc, match: /CRC mismatch/ },
  };
  for (const [label, { zip, match }] of Object.entries(cases)) {
    await expect(parseOpenXyZip(zip), label).rejects.toThrow(match);
  }
  const pyAccepted = python<boolean[]>(
    'def ok(b):\n' +
      ' try: open_xy_zip.parse_zip_bytes(b); return True\n' +
      ' except dev_entry.Refused: return False\n' +
      'print(json.dumps([ok(bytes.fromhex(h)) for h in json.load(sys.stdin)]))',
    [
      openXyZip(),
      openXyZip({ deflate: true }),
      openXyZip({ loader: LOADER }),
      ...Object.values(cases).map((c) => c.zip),
    ].map((z) => Buffer.from(z).toString('hex')),
  );
  expect(pyAccepted).toEqual([true, true, true, ...Object.keys(cases).map(() => false)]);
});

test('openXyFirmwareFiles matches Python open_xy_zip.entry_files byte for byte (and name/id helpers match)', async () => {
  const zip = openXyZip({ deflate: true });
  const bundle = await parseOpenXyZip(zip);
  const tsFiles = await openXyFirmwareFiles(bundle, 'Open-XY 0.0.8', 'xyf-persist');
  const pyFiles = python<Record<string, string>>(
    'b = open_xy_zip.parse_zip_bytes(bytes.fromhex(json.load(sys.stdin)))\n' +
      'f = open_xy_zip.entry_files(b, "Open-XY 0.0.8", "xyf-persist")\n' +
      'print(json.dumps({k: v.hex() for k, v in f.items()}))',
    Buffer.from(zip).toString('hex'),
  );
  expect(Object.fromEntries([...tsFiles].map(([k, v]) => [k, Buffer.from(v).toString('hex')]))).toEqual(pyFiles);
  const manifest = JSON.parse(new TextDecoder().decode(tsFiles.get('manifest.json')!)) as Record<string, unknown>;
  expect(manifest).toMatchObject({
    type: 'firmware',
    name: 'Open-XY 0.0.8',
    kind: 'open-xy',
    content: 'open-xy',
    machines: 2,
    loader: 'no',
    source: 'xyf-persist',
  });
  expect(manifest['version']).toBe('0.0.8');

  // The version, channel and interface that build.json names, and the name a build gets, as Python reads them
  const long = '1.2.3-rc.1+build.20261226.42';
  const builds: [Record<string, unknown>, boolean, string[]][] = [
    [{}, true, []],
    [{}, true, ['open-xy']],
    [{}, false, []],
    [{ channel: 'stable', interface: '1.1' }, true, []],
    [{ channel: 'beta', interface: '1.12' }, true, ['Open-XY']],
    [{ channel: 'beta', version: '0.3.0-beta.2' }, true, ['Open-XY']],
    [{ channel: 'beta', version: undefined }, true, ['Open-XY']],
    [{ channel: 'beta', version: long }, false, []],
    [{ channel: 7, interface: 'v1' }, true, []],
  ];
  const zips = builds.map(([more, loader]) =>
    openXyZip({ ...(loader && { loader: LOADER }), mutateBuild: (build) => void Object.assign(build, more) }),
  );
  const mine = await Promise.all(
    zips.map(async (data, i) => {
      const read = await parseOpenXyZip(data);
      const record = (await openXyFirmwareFiles(read, 'A')).get('manifest.json')!;
      return [read.version, read.interface, defaultOpenXyName(read, builds[i]![2]), new TextDecoder().decode(record)];
    }),
  );
  expect(mine.map((row) => row.slice(0, 3))).toEqual([
    ['0.0.8', '', 'Open-XY'],
    ['0.0.8', '', 'Open-XY 0.0.8'],
    ['0.0.8', '', 'Open-XY 0.0.8'],
    ['0.0.8', '1.1', 'Open-XY'],
    ['0.0.8 beta', '1.12', 'Open-XY 0.0.8 beta'],
    ['0.3.0-beta.2', '', 'Open-XY 0.3.0-beta.2'],
    ['beta', '', 'Open-XY beta'],
    [long, '', `Open-XY ${long}`],
    ['0.0.8', '', 'Open-XY'],
  ]);
  const theirs = python<string[][]>(
    'def row(z, taken):\n' +
      ' b = open_xy_zip.parse_zip_bytes(bytes.fromhex(z))\n' +
      ' record = open_xy_zip.entry_files(b, "A")["manifest.json"].decode()\n' +
      ' return [b.version, b.interface, open_xy_zip.default_name(b, taken), record]\n' +
      'print(json.dumps([row(*r) for r in json.load(sys.stdin)]))',
    zips.map((data, i) => [Buffer.from(data).toString('hex'), builds[i]![2]]),
  );
  expect(theirs).toEqual(mine);

  const names = ['Open-XY 0.0.8', '  ', 'a=b', 'Development A', 'x'.repeat(48), 'My Build'];
  const pyHelpers = python<{ refusals: (string | null)[]; ids: string[] }>(
    'names = json.load(sys.stdin)\n' +
      'print(json.dumps(dict(\n' +
      '  refusals=[open_xy_zip.name_refusal(n) for n in names],\n' +
      '  ids=[open_xy_zip.user_id(n, ["user-open-xy-0-0-8"]) for n in names],\n' +
      ')))',
    names,
  );
  expect(names.map((n) => nameRefusal(n))).toEqual(pyHelpers.refusals);
  expect(names.map((n) => userId(n, ['user-open-xy-0-0-8']))).toEqual(pyHelpers.ids);
});
