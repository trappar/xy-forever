import { expect, it, vi } from 'vitest';
import { XyfError, protocol } from 'xy-forever';
import type { Client, RestoreChoice } from 'xy-forever';
import { NOT_CHECKED, leavesNothing, stockVisible, uninstallWarning, uninstallXyf } from '@/manage/uninstall.ts';

const status = (phase: number, detail: string, code = 0) => ({
  phase,
  job: 15,
  done: 1,
  total: 4,
  error: code ? 2 : 0,
  code,
  detail: new TextEncoder().encode(detail),
});
const UPGRADE = '/yaffs2/upgrade/firmware/blackfin/bin';
const entry = (id: string): string => `/yaffs2/xy-forever/firmware/${id}`;
const receipt = { job: 15, serial: new TextEncoder().encode('testunit\0\0') };
/** folders: each folder holding an os.ldr; manifests: the library entries' name and version. */
function fixture(folders: string[] = [], manifests: Record<string, Record<string, string>> = {}) {
  const call = vi.fn(),
    step = vi.fn();
  const notFound = () => new XyfError('not_found', 'no such file');
  const listDir = vi.fn(async (path: string) => {
    if (!folders.includes(path)) throw notFound();
    return [{ name: 'os.ldr', kind: 'file', size: 1 }];
  });
  const libraryEntry = vi.fn(async (id: string) => {
    const manifest = manifests[id];
    if (!manifest) throw notFound();
    return manifest;
  });
  const run = (choice: RestoreChoice | null = null) => {
    const client = { call, pause: vi.fn(), listDir, libraryEntry, info: { hello: { answers: () => choice !== null } } };
    return uninstallXyf(client as unknown as Client, step, choice);
  };
  return { call, step, run };
}

it('starts one device job, displays its progress and waits for stock boot confirmation', async () => {
  const { call, step, run } = fixture();
  call
    .mockResolvedValueOnce(receipt)
    .mockResolvedValueOnce(status(1, 'Checking stock recovery'))
    .mockResolvedValueOnce(status(8, 'Complete'));
  await expect(run()).resolves.toEqual({ serial: 'testunit', completed: true, os: null });
  expect(call.mock.calls.map(([name]) => name)).toEqual(['boot.uninstall_start', 'job.status', 'job.status']);
  expect(call.mock.calls[0]?.[1]).toEqual({ confirm: 1 });
  expect(call.mock.calls[1]?.[1]).toEqual({ job: 15 });
  expect(step).toHaveBeenCalledWith('Checking stock recovery', expect.closeTo((400 + 32_500 / 4) / 181_000, 5));
});

it("fills one bar over the whole job by each stage's time, never back", async () => {
  const { call, step, run } = fixture();
  call.mockResolvedValueOnce(receipt);
  const at = (phase: number, detail: string, done: number, total: number) =>
    call.mockResolvedValueOnce({ ...status(phase, detail), done, total });
  at(1, 'Checking stock recovery', 1, 2);
  at(1, 'Checking OP-XY 1.2.1', 0, 0);
  at(4, 'Restoring OP-XY 1.2.1 content', 0, 0);
  at(4, 'Restoring OP-XY 1.2.1 content', 1, 2);
  at(4, 'Restoring OP-XY 1.2.1 content', 0, 0);
  at(7, 'Removing XY Forever files', 0, 0);
  call.mockResolvedValueOnce(status(8, 'Complete'));
  await run();
  const bar = step.mock.calls.slice(1, -1).map(([, fraction]) => fraction as number);
  const share = (ms: number) => ms / 181_000;
  expect(bar).toEqual([16_650, 32_900, 33_900, 85_100, 85_100, 151_000].map((ms) => expect.closeTo(share(ms), 5)));
});

it('names OS 1.2.1 from the library when no other OS could be restored', async () => {
  const { call, step, run } = fixture([UPGRADE, entry('opxy-121')], {
    'opxy-121': { name: 'OP-XY', version: '1.2.1' },
  });
  call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(8, 'Restarting into OP-XY 1.2.1'));
  await expect(run()).resolves.toEqual({ serial: 'testunit', completed: true, os: 'OP-XY 1.2.1' });
  expect(step).toHaveBeenLastCalledWith('Waiting for your OP-XY to start OP-XY 1.2.1…', 1);
});

it('names the one other OS in full when there is no copy of OS 1.2.1, never from the cut device line', async () => {
  const name = 'My long custom firmware build for the XY';
  const { call, step, run } = fixture([entry('previous')], { previous: { name, version: '0.0.8' } });
  call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(8, 'Restarting into My long custom f'));
  await expect(run()).resolves.toEqual({ serial: 'testunit', completed: true, os: `${name} 0.0.8` });
  expect(step).toHaveBeenLastCalledWith(`Waiting for your OP-XY to start ${name} 0.0.8…`, 1);
});

it('names no OS when the device may restore either (it takes the first copy that checks)', async () => {
  const { call, step, run } = fixture([entry('opxy-121'), entry('previous')], {
    'opxy-121': { name: 'OP-XY', version: '1.2.1' },
    previous: { name: 'Open-XY', version: '0.0.8' },
  });
  call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(8, 'Restarting into Open-XY 0.0.8'));
  await expect(run()).resolves.toEqual({ serial: 'testunit', completed: true, os: null });
  expect(step).toHaveBeenLastCalledWith('Waiting for your OP-XY to restart…', 1);
});

it("says a failure in the page's own words, with the OS when certain; else the device's line", async () => {
  const name = 'My long custom firmware build for the XY 0.0.8';
  const named = fixture([entry('previous')], {
    previous: { name: 'My long custom firmware build for the XY', version: '0.0.8' },
  });
  named.call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(9, 'My long custom firmware build f', 11));
  await expect(named.run()).rejects.toThrow(`Uninstall failed: ${name}: boot partition check failed.`);
  const unsure = fixture([UPGRADE, entry('previous')], { previous: { name: 'Open-XY', version: '0.0.8' } });
  unsure.call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(9, 'Storage close failed', 7));
  await expect(unsure.run()).rejects.toThrow('Uninstall failed: Your OP-XY could not read or write its storage.');
  const full = fixture([entry('opxy-121')], { 'opxy-121': { name: 'OP-XY', version: '1.2.1' } });
  const tooLarge = protocol.STATUS.too_large;
  full.call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(9, 'Free 62.4 MiB for stock files', tooLarge));
  await expect(full.run()).rejects.toThrow(
    'Uninstall failed: Not enough free space. Free 62.4 MiB for stock files, then choose Uninstall again.',
  );
  const late = fixture([entry('opxy-121')], { 'opxy-121': { name: 'OP-XY', version: '1.2.1' } });
  const again = protocol.STATUS.uninstall_again;
  // by the code: 0.7.0's line and today's differ
  for (const line of ['Do not turn off. Uninstall agai', 'Do not turn off, uninstall agai']) {
    late.call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(9, line, again));
    await expect(late.run()).rejects.toThrow(NOT_CHECKED);
  }
  const unknown = fixture();
  unknown.call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(9, 'Something new', 99));
  await expect(unknown.run()).rejects.toThrow('Uninstall failed: Something new.');
});

it('says the OS is installed when only the clean-up after it failed, whatever the line shows of a long name', async () => {
  const stock = fixture([entry('opxy-121')], { 'opxy-121': { name: 'OP-XY', version: '1.2.1' } });
  const { storage, link } = protocol.STATUS;
  const ends = async (detail: string, code: number) => {
    stock.call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(9, detail, code));
    return stock.run().catch((e: Error) => e.message);
  };
  const next = 'left. Switch your OP-XY off and on to start it.';
  expect(await ends('OP-XY 1.2.1 written; cleanup fa', storage)).toBe(
    `OP-XY 1.2.1 is installed, but some XY Forever files are ${next}`,
  );
  expect(await ends('OP-XY 1.2.1 written; link lost', link)).toContain('files are left');
  expect(await ends('OP-XY 1.2.1 written; close fail', storage)).toContain('files may be left');
  const long = fixture([entry('previous')], { previous: { name: 'My long custom firmware build', version: '2' } });
  long.call
    .mockResolvedValueOnce(receipt)
    .mockResolvedValueOnce(status(7, 'Removing XY Forever files'))
    .mockResolvedValueOnce(status(9, 'My long custom firmware build 2', storage));
  await expect(long.run()).rejects.toThrow(
    `My long custom firmware build 2 is installed, but some XY Forever files are`,
  );
});

it('surfaces a refusal or job failure without retrying the uninstall', async () => {
  const { call, run } = fixture();
  call.mockRejectedValueOnce(new XyfError('busy', 'Device is busy'));
  await expect(run()).rejects.toThrow('Device is busy');
  expect(call).toHaveBeenCalledTimes(1);
  call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(9, 'Invalid stock image'));
  await expect(run()).rejects.toThrow('Invalid stock image');
});

it('sends no second start when the acknowledgement is lost', async () => {
  const { call, run } = fixture();
  call.mockRejectedValueOnce(new XyfError('timeout', 'reply lost'));
  await expect(run()).rejects.toThrow('before your OP-XY acknowledged');
  expect(call).toHaveBeenCalledTimes(1);
});

it('does not treat losing USB while the job runs as a successful uninstall', async () => {
  const { call, run } = fixture();
  call.mockResolvedValueOnce(receipt).mockRejectedValueOnce(new XyfError('disconnected', 'gone'));
  await expect(run()).resolves.toEqual({ serial: 'testunit', completed: false, os: null });
  expect(call).toHaveBeenCalledTimes(2);
});

it('matches the stock OS USB identity and serial of the unit that accepted the uninstall', async () => {
  const seen = { vendorId: protocol.TRANSPORT.usbVendorId.value, productId: 0x8021, serialNumber: 'unit-one' };
  const usb = { getDevices: vi.fn().mockResolvedValue([seen]) };
  expect(await stockVisible('unit-one', usb)).toBe(true);
  expect(await stockVisible('unit-two', usb)).toBe(false);
  expect(await stockVisible('', usb)).toBe(false);
  usb.getDevices.mockResolvedValue([{ ...seen, productId: 0x0021 }]);
  expect(await stockVisible('unit-one', usb)).toBe(false);
  expect(await stockVisible('unit-one', undefined)).toBe(false);
});

it('uses the exact choice and its token, with no fallback or automatic retry on a stale confirmation', async () => {
  const choice: RestoreChoice = { target: 'upgrade', label: 'Custom OS', os: false, content: true, token: 42 };
  expect(uninstallWarning(choice)).toContain('upgrade folder, Custom OS');
  expect(uninstallWarning(choice)).toContain('won’t return it to stock');
  expect(uninstallWarning({ ...choice, os: true, content: false })).toContain('needs its factory files');
  expect(uninstallWarning(null)).toContain('can’t preview');
  expect(uninstallWarning(choice)).toContain('developer menu setting stays the same');
  expect(uninstallWarning(choice)).not.toContain('mods');
  const stock = { ...choice, target: 'stock', os: true, content: true } as const;
  expect(uninstallWarning(stock)).toContain('developer menu is switched off');
  expect(uninstallWarning(stock)).toContain('mods and their settings, and the logs');
  expect(uninstallWarning({ ...stock, content: false })).toContain('developer menu setting stays the same');
  expect(uninstallWarning(stock, leavesNothing('1.56'))).not.toContain('mods');
  const { call, run } = fixture([entry('opxy-121')]);
  call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(8, 'Complete'));
  await expect(run(choice)).resolves.toMatchObject({ os: 'Custom OS' });
  expect(call.mock.calls[0]).toEqual(['boot.uninstall_start', { confirm: 1, token: 42 }]);
  call.mockRejectedValueOnce(new XyfError('refused', 'stale token')).mockResolvedValueOnce({ checked: 1, token: 43 });
  await expect(run(choice)).rejects.toThrow('Choose Uninstall again');
  call.mockResolvedValueOnce(receipt).mockResolvedValueOnce(status(9, 'Restore changed', protocol.STATUS.refused));
  await expect(run(choice)).rejects.toThrow('Choose Uninstall again');
  expect(call.mock.calls.filter(([name]) => name === 'boot.uninstall_start')).toHaveLength(3);
});

it('says that Bluetooth 1.0.1 comes first when the OP-XY refuses a check that still holds', async () => {
  const { call, run } = fixture();
  call
    .mockRejectedValueOnce(new XyfError('refused', 'boot.uninstall_start'))
    .mockRejectedValueOnce(new XyfError('busy', 'after the question'))
    .mockResolvedValueOnce({ checked: 1, token: 42 });
  const choice = { target: 'stock', label: 'OP-XY 1.2.1', os: true, content: true, token: 42 } as const;
  await expect(run(choice)).rejects.toThrow('needs Bluetooth 1.0.1. On your OP-XY, open Settings, then uninstall');
});
