// Custom firmware (src/firmware.ts) without a device: the image check's reasons, names, ids and which entries can be
// replaced. The rules shared with xyf dev, byte for byte: firmware-parity.spec.ts. Adding and replacing on the
// simulator: files.spec.ts.
import { expect, test } from 'vitest';
import {
  firmwareFiles,
  firmwareRefusal,
  nameRefusal,
  relisted,
  renamedManifest,
  replaceable,
  userId,
} from '../src/firmware.ts';
import { firmwareTfw, firmwareInboxSupported } from '../src/firmware-tfw.ts';
import type { Client } from '../src/client.ts';
import { firmwareName } from '../src/library.ts';
import type { BaseEntry } from '../src/library.ts';

/** The smallest image XY Forever boots: one instruction at the entry 0x11a00000. */
function ldrImage(): Uint8Array {
  const data = new Uint8Array(52);
  const view = new DataView(data.buffer);
  const header = (at: number, flags: number, target: number, count: number, argument: number) => {
    view.setUint32(at, (0xad000000 | flags) >>> 0, true);
    view.setUint32(at + 4, target, true);
    view.setUint32(at + 8, count, true);
    view.setUint32(at + 12, argument, true);
    data[at + 2] = data.subarray(at, at + 16).reduce((x, b) => x ^ b, 0);
  };
  header(0, 0x5004, 0x11a00000, 0, 36);
  header(16, 4, 0x11a00000, 4, 0);
  header(36, 0x8004, 0x11a00000, 0, 0);
  return data;
}

test('an image is refused with the reason the OP-XY would refuse it', () => {
  expect(firmwareRefusal(ldrImage())).toBeNull();
  expect(firmwareRefusal(ldrImage().slice(0, 31))).toBe(
    'it is 31 bytes: XY Forever starts one of 32 to 7,340,032 bytes.',
  );
  expect(firmwareRefusal(new Uint8Array(8_257_025))).toMatch(/is 8,257,025 bytes/);
  expect(firmwareRefusal(new TextEncoder().encode('PK\x03\x04 a zip, not an image....... '))).toMatch(
    /^it is not an OS image \(Invalid header\/checksum at 0x0\)\.$/,
  );
  expect(firmwareRefusal(ldrImage().slice(0, 48))).toMatch(/not an OS image \(Expected length-bound/);
});

test('names as manifest.json holds them, never one xyf dev --persist gives; ids from them, never one taken', () => {
  expect(nameRefusal('My firmware 2.0')).toBeNull();
  expect(nameRefusal('  ')).toMatch(/Give/);
  expect(nameRefusal('a'.repeat(48))).toMatch(/47/);
  expect(nameRefusal('a=b')).toMatch(/no =/);
  expect(nameRefusal('café')).toMatch(/plain/);
  expect(nameRefusal('development B')).toBe('development B is kept for xyf dev --persist: choose another name.');
  expect(nameRefusal('Development D')).toBeNull();
  expect(userId('My Firmware 2.0', ['opxy-121'])).toBe('user-my-firmware-2-0');
  expect(userId('My Firmware', ['user-my-firmware', 'user-my-firmware-2'])).toBe('user-my-firmware-3');
  expect(userId('!!!', [])).toBe('user-firmware');
  expect(userId('x'.repeat(47), []).length).toBeLessThanOrEqual(31);
});

test('every added entry can be replaced, from the website or xyf dev --persist, never the one-shot xyf-dev', () => {
  const entry = (id: string, kind: string): BaseEntry => ({ id, name: id, contentList: false, kind, source: '' });
  expect(
    [
      entry('user-mine', 'custom'),
      entry('xyf-keep-a', 'open-xy'),
      entry('xyf-keep-b', 'custom'),
      entry('xyf-dev', 'open-xy'),
      entry('xyf-dev', 'custom'),
      entry('opxy-121', 'official'),
      entry('previous-os', 'unverified'),
      entry('old', ''),
    ]
      .filter(replaceable)
      .map((e) => e.id),
  ).toEqual(['user-mine', 'xyf-keep-a', 'xyf-keep-b']);
});

test('a rename rewrites the manifest’s name alone and its files.sha256 line, every other line as it was', async () => {
  const files = await firmwareFiles(ldrImage(), 'Old name', 'xyf-persist');
  const manifest = renamedManifest(files.get('manifest.json')!, 'New name');
  const before = JSON.parse(new TextDecoder().decode(files.get('manifest.json')!)) as Record<string, unknown>;
  const after = JSON.parse(new TextDecoder().decode(manifest)) as Record<string, unknown>;
  expect(Object.keys(after)).toEqual(Object.keys(before));
  expect(after).toEqual({ ...before, name: 'New name' });
  expect(() => renamedManifest(files.get('manifest.json')!, 'x'.repeat(48))).toThrow();
  const list = new TextDecoder().decode(files.get('files.sha256')!).split('\n');
  expect(new TextDecoder().decode(relisted(files.get('files.sha256')!, 'manifest.json', 'f'.repeat(64)))).toBe(
    [`${'f'.repeat(64)}  manifest.json`, list[1], ''].join('\n'),
  );
  expect(() => relisted(files.get('files.sha256')!, 'content.sha256', 'f'.repeat(64))).toThrow(/does not list/);
});

test('a firmware is named as the menu names it: its name and version, an added one by its name alone', () => {
  const named = (name: string, kind: string, version = '') => firmwareName({ name, kind, version });
  expect(named('OP-XY', 'official', '1.2.1')).toBe('OP-XY 1.2.1'); // the adopted stock OS
  expect(named('OP-XY 1.2.1', 'official', '1.2.1')).toBe('OP-XY 1.2.1');
  expect(named('Open-XY', 'open-xy', '0.0.7')).toBe('Open-XY 0.0.7');
  expect(named('Previous OS', 'unverified', '')).toBe('Previous OS');
  expect(named('My build', 'custom', 'd28b760830b6')).toBe('My build');
  expect(named('Old', '')).toBe('Old');
});

test('firmware inbox uses the package version, including the build number, and needs 1.49', () => {
  const header = new Uint8Array(410).subarray(10);
  header.set([0xba, 0xbe, 0xca, 0xfe]);
  header.set([0xbe, 0xef, 0xca, 0xfe, 1], 64);
  header.set([1, 0, 1, 0, 33, 0, 1], 8);
  expect(firmwareTfw(header)).toEqual({ id: 'opxy-1-1-33-1', name: 'OP-XY 1.1.33+1', version: '1.1.33+1' });
  header[68] = 6;
  expect(firmwareTfw(header)).toBeNull();
  expect(firmwareInboxSupported('1.48')).toBe(false);
  expect(firmwareInboxSupported('1.49')).toBe(true);
  expect(firmwareInboxSupported({ info: { proto: '1.48' } } as Client)).toBe(false);
  expect(firmwareInboxSupported({ info: { proto: '1.49' } } as Client)).toBe(true);
});
