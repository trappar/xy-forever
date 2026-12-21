// Open-XY builder ZIP parsing (src/open-xy-zip.ts) and library entry generation (src/firmware.ts openXyFirmwareFiles),
// plus byte-for-byte parity with Python (clients/python/src/xy_forever/open_xy_zip.py).
import { createHash } from 'node:crypto';
import { spawnSync } from 'node:child_process';
import { deflateRawSync } from 'node:zlib';
import { expect, test } from 'vitest';
import {
  STOCK_SHA256,
  crc32,
  defaultOpenXyName,
  isZipData,
  nameRefusal,
  openXyFirmwareFiles,
  parseOpenXyZip,
} from '../src/node.ts';
import { ENTRY_POINT, userId } from '../src/firmware.ts';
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

/** Minimal valid OP-XY LDR image (one instruction at ENTRY_POINT). */
function ldrImage(word = 0): Uint8Array {
  const data = new Uint8Array(52);
  const view = new DataView(data.buffer);
  const header = (at: number, flags: number, target: number, count: number, argument: number) => {
    view.setUint32(at, (0xad000000 | flags) >>> 0, true);
    view.setUint32(at + 4, target, true);
    view.setUint32(at + 8, count, true);
    view.setUint32(at + 12, argument, true);
    data[at + 2] = data.subarray(at, at + 16).reduce((x, b) => x ^ b, 0);
  };
  header(0, 0x5004, ENTRY_POINT, 0, 36);
  header(16, 4, ENTRY_POINT, 4, 0);
  view.setUint32(32, word, true);
  header(36, 0x8004, ENTRY_POINT, 0, 0);
  return data;
}

/** Builds a STORED (method 0) or DEFLATE (method 8) ZIP archive. */
function makeZip(entries: [string, Uint8Array][], deflate = false): Uint8Array {
  const enc = new TextEncoder();
  const locals: Uint8Array[] = [];
  const centrals: Uint8Array[] = [];
  let offset = 0;
  for (const [name, body] of entries) {
    const path = enc.encode(name);
    const method = deflate ? 8 : 0;
    const payload = deflate ? new Uint8Array(deflateRawSync(body)) : body;
    const crc = crc32(body) >>> 0;
    const local = new Uint8Array(30 + path.length);
    const lv = new DataView(local.buffer);
    lv.setUint32(0, 0x04034b50, true);
    lv.setUint16(4, 20, true);
    lv.setUint16(8, method, true);
    lv.setUint32(14, crc, true);
    lv.setUint32(18, payload.length, true);
    lv.setUint32(22, body.length, true);
    lv.setUint16(26, path.length, true);
    local.set(path, 30);
    const cd = new Uint8Array(46 + path.length);
    const cv = new DataView(cd.buffer);
    cv.setUint32(0, 0x02014b50, true);
    cv.setUint16(4, 20, true);
    cv.setUint16(6, 20, true);
    cv.setUint16(10, method, true);
    cv.setUint32(16, crc, true);
    cv.setUint32(20, payload.length, true);
    cv.setUint32(24, body.length, true);
    cv.setUint16(28, path.length, true);
    cv.setUint32(42, offset, true);
    cd.set(path, 46);
    locals.push(local, payload);
    centrals.push(cd);
    offset += local.length + payload.length;
  }
  const cdSize = centrals.reduce((n, b) => n + b.length, 0);
  const eocd = new Uint8Array(22);
  const ev = new DataView(eocd.buffer);
  ev.setUint32(0, 0x06054b50, true);
  ev.setUint16(8, centrals.length, true);
  ev.setUint16(10, centrals.length, true);
  ev.setUint32(12, cdSize, true);
  ev.setUint32(16, offset, true);
  const total = offset + cdSize + eocd.length;
  const out = new Uint8Array(total);
  let at = 0;
  for (const part of [...locals, ...centrals, eocd]) {
    out.set(part, at);
    at += part.length;
  }
  return out;
}

const shaHex = (b: Uint8Array): string => createHash('sha256').update(b).digest('hex');
const utf8 = (s: string): Uint8Array => new TextEncoder().encode(s);

interface BundleSpec {
  osLdr?: Uint8Array;
  content?: Record<string, string>;
  version?: string | null;
  sourceSha?: string;
  format?: string;
  layout?: Record<string, unknown> | null;
  extra?: Record<string, string>;
  deflate?: boolean;
  mutateBuild?: (build: Record<string, unknown>) => void;
}

function openXyZip(spec: BundleSpec = {}): Uint8Array {
  const osLdr = spec.osLdr ?? ldrImage(1);
  const content = spec.content ?? {
    'op1_factory.json': '{"machines":["fm2op"]}\n',
    'display/fm2op.svg': '<svg/>',
    'aux_presets/conductor/init.json': '{}\n',
  };
  const files: Record<string, string> = { 'os.ldr': shaHex(osLdr) };
  const entries: [string, Uint8Array][] = [['os.ldr', osLdr]];
  for (const [rel, text] of Object.entries(content)) {
    const bytes = utf8(text);
    files[`content/${rel}`] = shaHex(bytes);
    entries.push([`content/${rel}`, bytes]);
  }
  const build: Record<string, unknown> = {
    format: spec.format ?? 'opxy-kit-build/1',
    source_sha256: spec.sourceSha ?? STOCK_SHA256,
    files,
  };
  if (spec.version !== null) build['version'] = spec.version ?? '0.0.8';
  spec.mutateBuild?.(build);
  entries.push(['build.json', utf8(JSON.stringify(build))]);
  if (spec.layout !== null) {
    const layout = spec.layout ?? {
      format: 'opxy-layout/1',
      profile: 'opxy-1.2.1',
      selected: ['fm2op', 'conductor'],
      extensions: ['capture'],
    };
    entries.push(['layout.json', utf8(JSON.stringify(layout))]);
  }
  for (const [name, text] of Object.entries(spec.extra ?? {})) entries.push([name, utf8(text)]);
  return makeZip(entries, spec.deflate ?? false);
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
    [openXyZip(), openXyZip({ deflate: true }), ...Object.values(cases).map((c) => c.zip)].map((z) =>
      Buffer.from(z).toString('hex'),
    ),
  );
  expect(pyAccepted).toEqual([true, true, ...Object.keys(cases).map(() => false)]);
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
    source: 'xyf-persist',
  });
  expect(manifest['version']).toBeUndefined();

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
