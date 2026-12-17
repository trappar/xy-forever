// Custom firmware (src/firmware.ts) without a device: the image check (the first block, as the OP-XY recognises an LDR
// image), names, ids, and the entry's files byte for byte as the Python twin writes them (xyf_entry.firmware_document).
// Adding and replacing on the simulator: files.spec.ts.
import { spawnSync } from 'node:child_process';
import { expect, test } from 'vitest';
import { firmwareFiles, firmwareRefusal, nameRefusal, userId } from '../src/firmware.ts';
import { PYTHON, REPO } from './simulators.ts';

/** A first block as an OP-XY image starts: flags 0x5004, count 0, the length word, the header XOR in byte 2. */
function ldrImage(size: number, fill = 0): Uint8Array {
  const data = new Uint8Array(size).fill(fill);
  data.set([0x04, 0x50, 0x00, 0xad, 0, 0, 0, 0, 0, 0, 0, 0]);
  new DataView(data.buffer).setUint32(12, size - 16, true);
  data[2] = data.subarray(0, 16).reduce((x, b) => x ^ b, 0);
  return data;
}

test('an image is refused only when its first block is not an OP-XY image', () => {
  expect(firmwareRefusal(ldrImage(4096))).toBeNull();
  expect(firmwareRefusal(ldrImage(31))).toMatch(/32 bytes to 16 MiB/);
  expect(firmwareRefusal(new TextEncoder().encode('PK\x03\x04 a zip, not an image....... '))).toMatch(/does not start/);
  const sum = ldrImage(4096);
  sum[5]! ^= 1; // the header XOR no longer 0
  expect(firmwareRefusal(sum)).toMatch(/does not start/);
  expect(firmwareRefusal(ldrImage(4096).slice(0, 4000))).toMatch(/cut/);
});

test('names as manifest.json holds them; ids from them, never one taken', () => {
  expect(nameRefusal('My firmware 2.0')).toBeNull();
  expect(nameRefusal('  ')).toMatch(/Give/);
  expect(nameRefusal('a'.repeat(48))).toMatch(/47/);
  expect(nameRefusal('a=b')).toMatch(/no =/);
  expect(nameRefusal('café')).toMatch(/plain/);
  expect(userId('My Firmware 2.0', ['opxy-121'])).toBe('user-my-firmware-2-0');
  expect(userId('My Firmware', ['user-my-firmware', 'user-my-firmware-2'])).toBe('user-my-firmware-3');
  expect(userId('!!!', [])).toBe('user-firmware');
  expect(userId('x'.repeat(47), []).length).toBeLessThanOrEqual(31);
});

test('the entry is the one the Python twin writes: manifest.json (kind user), os.ldr, files.sha256', async () => {
  const data = ldrImage(5000, 7);
  const files = await firmwareFiles(data, 'Mine');
  const python = spawnSync(
    PYTHON,
    [
      '-c',
      'import sys,hashlib; from xy_forever.xyf_entry import firmware_document; from xy_forever import package_store\n' +
        'data = sys.stdin.buffer.read(); manifest = firmware_document("Mine", "", "user", data)\n' +
        'files = {"manifest.json": manifest, "os.ldr": data}; files["files.sha256"] = package_store.list_text(files)\n' +
        'package_store.validate(files); sys.stdout.write(manifest.hex() + "\\n" + files["files.sha256"].hex())',
    ],
    { cwd: REPO, input: data, encoding: 'utf8' },
  );
  expect(python.status, python.stderr).toBe(0);
  const [manifest, list] = python.stdout.split('\n').map((h) => Buffer.from(h, 'hex'));
  expect(Buffer.from(files.get('manifest.json')!)).toEqual(manifest);
  expect(Buffer.from(files.get('files.sha256')!)).toEqual(list);
  expect(files.get('os.ldr')).toBe(data);
});
