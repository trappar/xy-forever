// Web Serial: connecting without asking the owner to choose. Chrome listed two entries for one OP-XY at the
// install's "Connect and finish"; here the fake navigator.serial (fake-serial.ts) adds a stale entry with XY
// Forever's USB ids that opens and never answers, next to the simulator's live port.
import { afterEach, beforeEach, describe, expect, inject, test, vi } from 'vitest';
import { USB_FILTERS, connectWebSerial } from '../src/index.ts';
import { CHOOSE_TEXT, RELEASE_FILTERS } from '../src/serial-connect.ts';
import type { Client } from '../src/index.ts';
import { advanceWhile, fakeTime } from './clock.ts';
import { FakeSerial } from './fake-serial.ts';
import { fromClick } from './gesture.ts';
import { countSim } from './cpu-setup.ts';

const sims = inject('sims');
const sim = countSim(sims.chooser);

describe.skipIf(!sim)(`choosing the port${sim ? '' : ` (skipped: ${sims.why})`}`, () => {
  const stock = USB_FILTERS[1];
  let client: Client | null = null;
  beforeEach(fakeTime);
  afterEach(async () => {
    vi.useRealTimers();
    await client?.close();
    client = null;
  });

  test('two granted entries: the stale one is passed over, the live one used, no chooser', async () => {
    const serial = new FakeSerial(sim!.relay, { identity: stock, stale: 'granted' });
    expect((await serial.getPorts()).filter((p) => p.getInfo().usbVendorId === stock.usbVendorId)).toHaveLength(2);
    // A timer already queued during getPorts() must not run out the handshake before the stale port opens.
    const unrelated = vi.fn();
    const timer = setTimeout(unrelated, 10_000);
    try {
      const connecting = connectWebSerial({ serial, filters: RELEASE_FILTERS, probeMs: 800 }); // no click
      client = await advanceWhile(connecting, () => serial.stale!.isOpen);
    } finally {
      clearTimeout(timer);
    }
    expect(unrelated).not.toHaveBeenCalled();
    expect(client.info.proto).toMatch(/^1\./);
    expect(serial.chooser).toBe(0);
    expect(serial.stale!.opens).toBe(1); // probed once, then passed over
    expect(serial.stale!.isOpen).toBe(false);
    expect(serial.xyfPorts.at(-1)!.isOpen).toBe(true);
  });

  test('found among granted entries, then a restart: reconnect finds it again (probing ends with the first connect)', async () => {
    const serial = new FakeSerial(sim!.relay, { identity: stock, stale: 'granted' });
    const connecting = connectWebSerial({ serial, filters: RELEASE_FILTERS, probeMs: 800 });
    client = await advanceWhile(connecting, () => serial.stale!.isOpen);
    expect(serial.stale!.opens).toBe(1);
    expect(serial.stale!.isOpen).toBe(false);
    const before = serial.xyfPorts.at(-1)!;
    await client.reboot('menu');
    expect(client.connected).toBe(false);
    const back = client.reconnect({ timeoutMs: 20_000 });
    // A stale probe during restart must wait for the simulator to return before using up its fake time.
    const info = await advanceWhile(back, () => serial.stale!.isOpen && serial.attached());
    expect(info.proto).toMatch(/^1\./);
    expect(serial.xyfPorts.at(-1)).not.toBe(before);
    expect(serial.xyfPorts.at(-1)!.isOpen).toBe(true);
    expect(serial.chooser).toBe(0);
  });

  test('nothing granted: one chooser, filtered to the stock pair alone; the live port answers', async () => {
    const serial = new FakeSerial(sim!.relay, { identity: stock, stale: 'attached' });
    client = await fromClick(() => connectWebSerial({ serial, filters: RELEASE_FILTERS }));
    expect(serial.chooser).toBe(1);
    expect(serial.filtersShown).toEqual([[{ usbVendorId: 0x2367, usbProductId: 0x0021 }]]);
    expect(serial.stale!.opens).toBe(0);
  });

  test('open in another tab: in_use, granted before or just chosen, and no chooser for the port it cannot have', async () => {
    const serial = new FakeSerial(sim!.relay, { identity: stock });
    serial.takenElsewhere = true;
    const connect = () =>
      advanceWhile(
        fromClick(() => connectWebSerial({ serial, filters: RELEASE_FILTERS })),
        () => true, // nothing opens: the only wait is the second try's
      );
    await expect(connect()).rejects.toMatchObject({ code: 'in_use' });
    expect(serial.chooser).toBe(1);
    await expect(connect()).rejects.toMatchObject({ code: 'in_use', message: expect.stringContaining('another tab') });
    expect(serial.chooser).toBe(1);
    serial.takenElsewhere = false; // closed there
    vi.useRealTimers();
    client = await connectWebSerial({ serial, filters: RELEASE_FILTERS, choose: false });
    expect(client.connected).toBe(true);
  });

  test('the stale entry chosen: it says what to choose', async () => {
    const serial = new FakeSerial(sim!.relay, { identity: stock, stale: 'attached', pick: 'stale' });
    const error = await advanceWhile(
      fromClick(() => connectWebSerial({ serial, filters: RELEASE_FILTERS, timeoutMs: 1500, probeMs: 500 })),
      () => serial.stale!.isOpen,
    ).catch((e: unknown) => e as Error);
    expect(error).toMatchObject({ code: 'timeout' });
    expect((error as Error).message).toContain(CHOOSE_TEXT);
    expect(serial.chooser).toBe(1);
  });
});
