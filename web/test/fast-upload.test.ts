// Which uploads go over MTP (WebUSB) and when the browser's USB permission is asked for.
import { afterEach, beforeEach, describe, expect, test, vi } from 'vitest';
import { FakeUsb } from './fake-devices.ts';

vi.mock('@/app/routing.ts', () => ({ simPort: () => null }));

const MAC = 'MacIntel';
let usb: FakeUsb;

async function load(platform = MAC) {
  vi.resetModules(); // the "closed once, not asked again" flag is per page load
  vi.stubGlobal('isSecureContext', true);
  vi.stubGlobal('navigator', { usb, platform });
  return import('@/link/fast-upload.ts');
}

describe('uploads over MTP', () => {
  beforeEach(() => {
    usb = new FakeUsb({}, 64 * 1024 * 1024);
    usb.interfaceClass = 6; // XY Forever's own MTP, beside its serial interfaces
  });
  afterEach(() => {
    vi.unstubAllGlobals();
  });

  test('granted on a Mac: the file goes to its /yaffs2 path over MTP, no chooser', async () => {
    usb.granted = true;
    const { uploadSender } = await load();
    const sender = await uploadSender(true);
    const fractions: number[] = [];
    await sender!.send('/yaffs2/xy-forever/tmp/pkg-mtp-1/os.ldr', new Uint8Array([1, 2, 3]), (f) => fractions.push(f));
    expect(usb.find('xy-forever/tmp/pkg-mtp-1/os.ldr')?.data).toEqual(new Uint8Array([1, 2, 3]));
    expect(fractions.at(-1)).toBe(1);
    expect(usb.requested).toBe(0);
  });

  test('not granted: serial, unless the click asks; the chooser offers XY Forever’s MTP; closed once, never again', async () => {
    const { uploadSender } = await load();
    expect(await uploadSender()).toBeUndefined(); // a drop: no click to ask in
    expect(usb.requested).toBe(0);
    usb.closesChooser = true;
    expect(await uploadSender(true)).toBeUndefined();
    expect(usb.filters).toEqual([{ vendorId: 0x2367, classCode: 6 }]);
    usb.closesChooser = false;
    expect(await uploadSender(true)).toBeUndefined();
    expect(usb.requested).toBe(1);
  });

  test('asked in the click and granted: this upload goes over MTP', async () => {
    const { uploadSender } = await load();
    expect(await uploadSender(true)).toBeDefined();
    expect(usb.requested).toBe(1);
  });

  test('a failed MTP send throws (the client then sends over serial); not a Mac: never MTP', async () => {
    usb.granted = true;
    usb.held = true; // another app holds the interface
    const { uploadSender } = await load();
    await expect((await uploadSender())!.send('/yaffs2/xy-forever/inbox/a.tfw', new Uint8Array(4))).rejects.toThrow();
    const windows = await load('Win32');
    expect(await windows.uploadSender(true)).toBeUndefined();
    expect(windows.fastUploads()).toBe(false);
  });
});
