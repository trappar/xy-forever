// End to end against the simulator (test/simulators.ts): the public call layer over TCP, as an app
// uses it. Files are seeded and checked through the simulator's /yaffs2 folder on the Mac; faults
// come from its control port. Runs in order (one client at a time).
import { randomBytes } from 'node:crypto';
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { afterAll, beforeAll, describe, expect, inject, test } from 'vitest';
import {
  Client,
  SETTINGS,
  VERSION,
  decodeScreen,
  freeSpace,
  isXyfError,
  readBattery,
  setStartup,
  settingsGet,
  settingsSet,
} from '../src/node.ts';
import { control, simOpener } from './simulators.ts';
import { countSim } from './cpu-setup.ts';

const sims = inject('sims');
const sim = countSim(sims.e2e);

function seed(path: string, data: Uint8Array): void {
  const host = join(sim!.root, path.slice('/yaffs2/'.length));
  mkdirSync(dirname(host), { recursive: true });
  writeFileSync(host, data);
}
function onMac(path: string): Uint8Array {
  return new Uint8Array(readFileSync(join(sim!.root, path.slice('/yaffs2/'.length))));
}
describe.skipIf(!sim)(`end to end against the simulator${sim ? '' : ` (skipped: ${sims.why})`}`, () => {
  let client: Client;
  beforeAll(async () => {
    client = await Client.connect(simOpener(sim!), { timeoutMs: 5000 });
  });
  afterAll(async () => {
    await client?.close();
  });

  test('connect and hello', async () => {
    expect(client.info).toMatchObject({
      proto: VERSION,
      mode: 'product',
      limits: { read: 1024, payload: 4160, stage: 7340032 },
    });
    expect(client.info.version).toMatch(/^\d+\.\d+\.\d+$/);
    expect(client.info.image).toMatch(/^([0-9a-f]{8}|unknown)$/);
    expect((await client.status()).proto).toBe(VERSION);
  });

  test('free space on both storages: system (/yaffs2) and user (/fat32, the 8 GiB volume)', async () => {
    expect(await freeSpace(client)).toBeGreaterThan(0);
    const user = await freeSpace(client, 'user');
    expect(user).toBeGreaterThan(0);
    expect(user).toBeLessThan(8 * 2 ** 30);
  });

  test('the battery, as the simulator reports it', async () => {
    expect(await readBattery(client)).toMatchObject({ percent: 82, currentMa: 640, powersComputer: false });
  });

  test('settings: read, one changed as its knob would (in effect at once, then saved), put back', async () => {
    const before = await settingsGet(client);
    expect(before).toMatchObject({ newer: false, values: { power_on: 0, usb: 0, confirm: 0, workspaces: 1 } }); // the seed: confirm off
    await settingsSet(client, 'saver', 4);
    expect((await settingsGet(client)).values.saver).toBe(4);
    let now = await settingsGet(client);
    while (now.write === 'writing') {
      await client.pause(100);
      now = await settingsGet(client);
    }
    expect(now.write).toBe('saved');
    expect(JSON.parse(new TextDecoder().decode(onMac('/yaffs2/xy-forever/settings.json')))).toMatchObject({
      saver: 'off',
    });
    await settingsSet(client, 'saver', before.values.saver);
    await expect(settingsSet(client, 'saver', 5)).rejects.toThrow(TypeError); // no such value: nothing sent
    expect(SETTINGS.map((s) => s.name)).toEqual(['power_on', 'usb', 'confirm', 'saver', 'workspaces']);
  });

  test('read files and compare with what was written', async () => {
    expect(new TextDecoder().decode(await client.readFile('/yaffs2/firmware.version'))).toBe('1.2.1+0\n');
    const data = new Uint8Array(randomBytes(5000));
    seed('/yaffs2/xy-forever/log/web/read.bin', data);
    const progress: number[] = [];
    expect(
      await client.readFile('/yaffs2/xy-forever/log/web/read.bin', { onProgress: (done) => progress.push(done) }),
    ).toEqual(data);
    expect(progress).toEqual([4096, 5000]); // file.read_stream: MAX_DATA pieces
    expect(await client.readRange('/yaffs2/xy-forever/log/web/read.bin', 4990, 1024)).toEqual(data.subarray(4990));
    await expect(client.readFile('/yaffs2/xy-forever/log/web/none.bin')).rejects.toMatchObject({ code: 'not_found' });
  });

  test('staged write, then read back', async () => {
    const path = '/yaffs2/xy-forever/log/web/written.bin';
    const data = new Uint8Array(randomBytes(3000));
    const staged: number[] = [];
    expect(await client.writeFile(path, data, { onProgress: (done) => staged.push(done) })).toMatchObject({
      written: 3000,
    });
    expect(staged).toEqual([3000]); // file.write_data: MAX_DATA pieces
    expect(await client.readFile(path)).toEqual(data);
    expect(onMac(path)).toEqual(data);
    await expect(client.writeFile('/yaffs2/upgrade/elsewhere.bin', data)).rejects.toMatchObject({
      code: 'refused',
      command: 'file.write_staged',
    });
  });

  test('a screenshot decoded to pixels', async () => {
    let calls = 0;
    const raw = await client.screenshot({ onProgress: () => calls++ });
    expect(calls).toBe(240);
    const { width, height, rgba } = decodeScreen(raw);
    const pixel = (x: number, y: number): number[] => [...rgba.subarray((y * width + x) * 4, (y * width + x) * 4 + 4)];
    expect([width, height]).toEqual([480, 216]);
    // The simulator's test pattern: 40-pixel squares of 0x2104 and black, stored right to left.
    expect(pixel(0, 0)).toEqual([33, 32, 33, 255]);
    expect(pixel(40, 0)).toEqual([0, 0, 0, 255]);
    expect(pixel(0, 40)).toEqual([0, 0, 0, 255]);
    expect(pixel(40, 40)).toEqual([33, 32, 33, 255]);
  });

  test('library and state queries, a prepared pick makes the default', async () => {
    expect(await client.readState()).toMatchObject({ default: 'opxy-121' });
    expect(await client.libraryEntry('opxy-121')).toMatchObject({
      name: 'OP-XY 1.2.1',
      version: '1.2.1',
      kind: 'official',
    });
    await setStartup(client, 'opxy-121-stock', { prepare: true });
    expect(await client.readState()).toMatchObject({ default: 'opxy-121-stock' });
    await setStartup(client, 'opxy-121', { prepare: true });
    expect(await client.readState()).toMatchObject({ default: 'opxy-121' });
    expect(await client.tfwCheck('/yaffs2/firmware.version')).toMatchObject({ pass: false, reason: 2 });
    await client.hold(true);
    await client.hold(false);
  });

  /** request() with the clock held: device time moves 1 ms at a time until it ends, as B may need it to answer (a
   * wait on device time), as the Python tests' PackSetup.held. */
  async function held<T>(request: () => Promise<T>): Promise<T> {
    let pending = true;
    const out = request().finally(() => (pending = false));
    out.catch(() => {}); // awaited below
    while (pending) await control(sim!.control, 'advance 1');
    return await out;
  }

  /** A startup pick, as the Firmware page's radio sends it, with the clock held and A's answers 50 ms late (a_slow_ms),
   * until the OP-XY's own job that saves it (at its quiet moment) runs: then a command the busy rule refuses answers
   * busy, for the job's many A requests, far longer than held's steps take to bring the next request's answer. */
  async function picked(id: string): Promise<void> {
    const job = async () => await held(() => client.call('job.status', { job: 0 }));
    await control(sim!.control, 'set a_slow_ms 50');
    await control(sim!.control, 'set hold_clock 1');
    const before = (await job()).job;
    await held(() => setStartup(client, id));
    let now = await job();
    for (; now.job === before; now = await job()) await control(sim!.control, 'advance 20');
    expect(now.phase).toBeLessThan(8); // running
    const check = held(() => client.call('tfw.check', { path: '/yaffs2/firmware.version' }));
    await expect(check).rejects.toMatchObject({ code: 'busy' });
  }

  /** The clock and A as they were. */
  async function unheld(): Promise<void> {
    await control(sim!.control, 'set a_slow_ms 0');
    await control(sim!.control, 'set hold_clock 0');
  }

  test('right after a startup pick, a check, a hold, a staging and a file write wait for its save', async () => {
    try {
      await picked('opxy-121-stock');
      expect(await held(() => client.tfwCheck('/yaffs2/firmware.version'))).toMatchObject({
        pass: false,
        reason: 2,
      });
      await picked('opxy-121');
      await held(() => client.hold(true));
      await held(() => client.hold(false));
      await picked('opxy-121-stock');
      expect(await held(() => client.stage(new Uint8Array(512)))).toMatchObject({ size: 512 });
      await picked('opxy-121');
      const data = new Uint8Array(randomBytes(64));
      expect(await held(() => client.writeFile('/yaffs2/xy-forever/log/web/after-pick.bin', data))).toMatchObject({
        written: 64,
      });
      expect(onMac('/yaffs2/xy-forever/log/web/after-pick.bin')).toEqual(data);
    } finally {
      await unheld();
    }
  });

  test('an install waits for a save that begins once its image is staged', async () => {
    try {
      const staged = await client.stage(new Uint8Array(512));
      await picked('opxy-121-stock');
      // no XY Forever build, so refused as that: `busy` here is what an update said now and then
      await expect(held(() => client.bootInstall(staged.sha256))).rejects.toMatchObject({ code: 'image' });
    } finally {
      await unheld();
    }
  });

  test('reboot and reconnect, right after a startup pick (the restart after an update)', async () => {
    try {
      await picked('opxy-121');
      await held(() => client.reboot('menu'));
    } finally {
      await unheld();
    }
    expect(client.connected).toBe(false);
    await expect(client.readFile('/yaffs2/firmware.version')).rejects.toMatchObject({ code: 'disconnected' });
    const info = await client.reconnect({ timeoutMs: 15_000 });
    expect(info.proto).toBe(VERSION);
    expect(new TextDecoder().decode(await client.readFile('/yaffs2/firmware.version'))).toBe('1.2.1+0\n');
  });

  test('cable pulled mid-read: disconnected at once, then reconnect', async () => {
    seed('/yaffs2/xy-forever/log/web/pull.bin', new Uint8Array(randomBytes(8000)));
    await client.readRange('/yaffs2/xy-forever/log/web/pull.bin', 0, 16);
    await control(sim!.control, 'set cable_pull 10'); // 10 bytes of the next reply, then the cable goes
    const error = await client.readFile('/yaffs2/xy-forever/log/web/pull.bin').catch((e: unknown) => e);
    expect(isXyfError(error, 'disconnected')).toBe(true); // at once: the link closed, no time-out ran ('timeout')
    await client.reconnect({ timeoutMs: 15_000 });
    expect((await client.readFile('/yaffs2/xy-forever/log/web/pull.bin')).length).toBe(8000);
  });

  test('processor A silent: the device gives up on A on its own clock and answers link', async () => {
    const path = '/yaffs2/firmware.version';
    await client.readFile(path);
    // B closes the file after its reply: at rest first, so a_silent keeps only the next request from A.
    await control(sim!.control, 'settle');
    // The clock held until the read's request is out: B's keepalive echo (every 250 ms of device time) would
    // otherwise go first whenever a control command ran the clock past it, A would drop it too, and the read would
    // end on that echo's 500 ms bound (the link lost), not the request's own.
    await control(sim!.control, 'set hold_clock 1');
    await control(sim!.control, 'set a_silent 1');
    try {
      const silenced = (await control(sim!.control, 'status'))['a_silenced'] as number;
      const link = client.readRange(path, 0, 64).catch((e: unknown) => e);
      let status = await control(sim!.control, 'status');
      while (status['a_silenced'] === silenced) status = await control(sim!.control, 'status');
      // B gives up on A after 5 s of its own clock. B waiting on A runs that clock on, in no host time
      // (host/sim/clock.cpp): device time, never the host's, measures it.
      const before = status['clock_ms'] as number;
      await control(sim!.control, 'set hold_clock 0');
      expect(isXyfError(await link, 'link')).toBe(true);
      const spent = ((await control(sim!.control, 'status'))['clock_ms'] as number) - before;
      expect(spent).toBeGreaterThan(4900); // about 5 s (status and B's clock count from different starts)
      expect(spent).toBeLessThan(6000);
    } finally {
      await control(sim!.control, 'set hold_clock 0');
      await control(sim!.control, 'set a_silent 0');
      await control(sim!.control, 'advance 6000');
    }
    await control(sim!.control, 'power'); // a clean link again: power cycle (PLAY held)
    await client.reconnect({ timeoutMs: 15_000, goneMs: 5000 });
    expect(new TextDecoder().decode(await client.readFile(path))).toBe('1.2.1+0\n');
  });
});
