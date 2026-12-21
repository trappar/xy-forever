// One mechanism for an added firmware (src/firmware.ts, src/ldr.ts) and xyf dev (clients/python/src/xy_forever/dev_entry.py): the same
// limits, the same answer of the image check on small synthetic LDRs, and the same entry files byte for byte. Python
// runs over the shared cases, as package-manifest.spec.ts does.
import { spawnSync } from 'node:child_process';
import { expect, test } from 'vitest';
import {
  ALLOWED,
  ENTRY_POINT,
  LIBRARY_MAX,
  MAX_IMAGE,
  PROTECTED,
  firmwareFiles,
  firmwareRefusal,
} from '../src/firmware.ts';
import { PYTHON, REPO } from './simulators.ts';

function python<T>(code: string, input: unknown): T {
  const run = spawnSync(PYTHON, ['-c', 'import json,sys\nfrom xy_forever import dev_entry\n' + code], {
    cwd: REPO,
    input: JSON.stringify(input),
    encoding: 'utf8',
    maxBuffer: 1 << 26,
  });
  expect(run.status, run.stderr).toBe(0);
  return JSON.parse(run.stdout) as T;
}

/** A record header as an OP-XY image holds one: its 16 bytes XOR to 0 (byte 2), byte 3 0xad. */
function header(flags: number, target: number, count: number, argument = 0): Uint8Array {
  const raw = new Uint8Array(16);
  const view = new DataView(raw.buffer);
  view.setUint32(0, (0xad000000 | flags) >>> 0, true);
  view.setUint32(4, target, true);
  view.setUint32(8, count, true);
  view.setUint32(12, argument, true);
  raw[2] = raw.reduce((x, b) => x ^ b, 0); // byte 2 is 0 until now
  return raw;
}

type Data = [flags: number, target: number, count: number, payload: Uint8Array];

/** An LDR stream: the length-bound first record, the data records, FINAL at entry (test_ldr.py image). */
function ldr(records: Data[], entry = ENTRY_POINT): Uint8Array {
  const parts = records.flatMap(([flags, target, count, payload]) => [header(flags, target, count), payload]);
  parts.push(header(0x8004, entry, 0));
  const body = parts.reduce((n, p) => n + p.length, 0);
  const out = new Uint8Array(16 + body);
  out.set(header(0x5004, entry, 0, body));
  let at = 16;
  for (const part of parts) {
    out.set(part, at);
    at += part.length;
  }
  return out;
}

const code = (entry = ENTRY_POINT): Data => [4, entry, 4, new Uint8Array(4)];
const write = (target: number, size: number): Data => [4, target, size, new Uint8Array(size)];
const fits = MAX_IMAGE - 16 * 4 - 4; // a write that makes the image exactly MAX_IMAGE bytes

test('the limits are xyf dev’s', () => {
  const limits = python<unknown[]>(
    'print(json.dumps([dev_entry.MAX_IMAGE, dev_entry.LIBRARY_MAX, dev_entry.ENTRY_POINT, dev_entry.ALLOWED, ' +
      'dev_entry.PROTECTED]))',
    null,
  );
  expect(limits).toEqual([MAX_IMAGE, LIBRARY_MAX, ENTRY_POINT, ALLOWED, PROTECTED]);
});

test('the image check accepts and refuses what dev_entry.check_image does', () => {
  const good = ldr([code()]);
  const cut = good.slice(0, -1);
  const checksum = good.slice();
  checksum[21]! ^= 1;
  const cases: Record<string, Uint8Array> = {
    good,
    'exactly the largest': ldr([write(0x80000000, fits), code()]),
    'too big': ldr([write(0x80000000, fits + 1), code()]),
    'too small': good.slice(0, 31),
    'not an image': new TextEncoder().encode('PK\x03\x04 a zip, not an image....... '),
    cut,
    checksum,
    'wrong entry': ldr([code(0x11a10000)], 0x11a10000),
    'protected-range write': ldr([write(0x8a000000, 4), code()]),
    'outside allowed RAM': ldr([write(0x70000000, 4), code()]),
    'entry on a fill': ldr([[0x104, ENTRY_POINT, 4, new Uint8Array(0)]]),
  };
  const accepted = python<boolean[]>(
    'def ok(data):\n try: dev_entry.check_image(data); return True\n except dev_entry.Refused: return False\n' +
      'print(json.dumps([ok(bytes.fromhex(h)) for h in json.load(sys.stdin)]))',
    Object.values(cases).map((data) => Buffer.from(data).toString('hex')),
  );
  expect(
    Object.fromEntries(Object.entries(cases).map(([name, data]) => [name, firmwareRefusal(data) === null])),
  ).toEqual(Object.fromEntries(Object.keys(cases).map((name, i) => [name, accepted[i]])));
  expect(accepted.filter(Boolean)).toHaveLength(2); // good, and exactly the largest
});

test('the entry files are the ones xyf dev writes, byte for byte: one-shot, and a --persist slot', async () => {
  const data = ldr([code()]);
  const [shot, slot] = python<{ name: string; source: string; files: Record<string, string> }[]>(
    'data = bytes.fromhex(json.load(sys.stdin))\n' +
      'def entry(**kw):\n files = dev_entry.entry_files(data, {}, dev_entry.KIND_CUSTOM, **kw)\n' +
      ' fields = dev_entry.package_records.parse(files["manifest.json"])\n' +
      ' return dict(name=fields["name"], source=fields.get("source", ""), files={k: v.hex() for k, v in files.items()})\n' +
      'print(json.dumps([entry(), entry(slot="xyf-keep-b")]))',
    Buffer.from(data).toString('hex'),
  );
  expect(slot!.source).toBe('xyf-persist');
  for (const { name, source, files } of [shot!, slot!]) {
    const mine = await firmwareFiles(data, name, source);
    expect(Object.fromEntries([...mine].map(([path, bytes]) => [path, Buffer.from(bytes).toString('hex')]))).toEqual(
      files,
    );
  }
});
