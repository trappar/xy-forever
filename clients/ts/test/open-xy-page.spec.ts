// docs/open-xy.mjs, the example of an Open-XY installer page, from Connect to a started Open-XY, as its page runs it:
// Web Serial (fake-serial.ts) to the simulator, every device call through the package's public entry. The build it sends
// is made here (open-xy-build.ts). Runs in order.
import { readdirSync, renameSync } from 'node:fs';
import { join } from 'node:path';
import { afterAll, beforeAll, describe, expect, inject, test } from 'vitest';
import { connect, errorText, install, readDevice, start, update } from '../docs/open-xy.mjs';
import { STOCK_ID, STOCK_SHA256, hex, renameFirmware, setStartup, sha256 } from '../src/index.ts';
import type { Client } from '../src/index.ts';
import { countSim } from './cpu-setup.ts';
import { FakeSerial } from './fake-serial.ts';
import { makeDefault } from '../src/library.ts';
import { fromClick, simRead } from './gesture.ts';
import { ldrImage, modSettings, openXyZip, xymod } from './open-xy-build.ts';
import { advance, control } from './simulators.ts';

const sims = inject('sims');
const sim = countSim(sims.page);
const asked = (asking: boolean): void => void asking;

describe.skipIf(!sim)(`an Open-XY installer page${sim ? '' : ` (skipped: ${sims.why})`}`, () => {
  const serial = new FakeSerial(sim?.relay ?? '');
  let uninstall = (): void => undefined;
  let client: Client;
  /** The page's waits take the simulator's time. */
  const connected = (found: Client | null): Client => {
    Object.assign(found!.link.transport, { pause: (ms: number) => advance(sim!.control, ms) });
    return found!;
  };
  beforeAll(() => {
    uninstall = serial.install();
  });
  afterAll(async () => {
    await client?.close();
    uninstall();
  });

  /** Open-XY's builder: the firmware of a version, and the mods chosen, as a ZIP. Its stages go to stages. */
  const put = async (firmware: number, mods: Record<string, Uint8Array>, chosen: string[] = []) => {
    const stages: string[] = [];
    const device = await readDevice(client);
    const build = async (stockOs: Uint8Array) => {
      expect(hex(await sha256(stockOs))).toBe(STOCK_SHA256);
      const files = Object.entries(mods).map(([id, data]): [string, Uint8Array] => [`modules/${id}.xymod`, data]);
      const loader = { ...Object.fromEntries(files), 'settings.json': modSettings(Object.keys(mods)) };
      const machines = Object.fromEntries(
        Object.keys(mods).map((id) => [id, { engine: id.charCodeAt(0), page: id.charCodeAt(0) }]),
      );
      const layout = { format: 'opxy-layout/1', profile: 'opxy-1.2.1', selected: Object.keys(mods), machines };
      return openXyZip({ osLdr: ldrImage(firmware), loader, layout });
    };
    const onStage = ({ kind }: { kind: string }) => void (stages.at(-1) !== kind && stages.push(kind));
    expect(await install(client, device, build, onStage, chosen)).toBe(true);
    return stages;
  };
  const versions = (mods: { files: readonly { id: string; version: string }[] }) =>
    Object.fromEntries(mods.files.map(({ id, version }) => [id, version]));
  const v = (id: string, version: string) => xymod(id, { version });

  test('the first install: Connect, the OS read from the OP-XY, firmware and mods sent', async () => {
    expect(await connect(false, asked)).toBeNull(); // the page opens: nothing allowed yet, no chooser
    expect(serial.chooser).toBe(0);
    client = connected(await fromClick(() => connect(true, asked)));

    expect(await readDevice(client)).toMatchObject({ openXy: undefined, numbers: null, mods: { files: [] } });
    expect(await put(1, { dust: v('dust', '1.0'), halo: v('halo', '1.0') })).toEqual(['mods', 'upload']);
  });

  test('coming back: found without a click, one mod updated and one off, the firmware left', async () => {
    await client.close();
    client = connected(await connect(false, asked));
    expect(serial.chooser).toBe(1);
    const device = await readDevice(client);
    expect(device).toMatchObject({
      openXy: { id: 'user-open-xy', name: 'Open-XY', loader: 'yes' },
      startup: 'user-open-xy',
      mods: { settings: { state: 'ok', on: new Set(['dust', 'halo']) }, held: null },
    });
    expect([...device.problems]).toEqual([]);

    expect(await put(1, { dust: v('dust', '1.1') })).toEqual(['mods']); // the same firmware: only the mod
    await update(client, { on: { halo: false } });
    const { mods } = await readDevice(client);
    expect(versions(mods)).toEqual({ dust: '1.1', halo: '1.0' });
    expect([...mods.settings.on]).toEqual(['dust']);

    // halo's new file goes on, and it stays off until it is chosen on the page
    const on = async () => [...(await readDevice(client)).mods.settings.on].sort();
    const both = { dust: v('dust', '1.1'), halo: v('halo', '1.1') };
    expect(await put(1, both)).toEqual(['mods']);
    expect(versions((await readDevice(client)).mods)).toEqual({ dust: '1.1', halo: '1.1' });
    expect(await on()).toEqual(['dust']);
    expect(await put(1, both, ['halo'])).toEqual(['mods']);
    expect(await on()).toEqual(['dust', 'halo']);

    // a new mod: no firmware sent for it, and its number is the build's; those held stay
    const state = async () =>
      (JSON.parse(new TextDecoder().decode((await readDevice(client)).numbers!)) as { numbers: object }).numbers;
    const held = await state();
    expect(await put(1, { ...both, moth: v('moth', '1.0') })).toEqual(['mods']);
    expect(await state()).toEqual({ ...held, moth: { engine: 109, page: 109 } });
    await update(client, { on: { moth: false } });
    await update(client, { on: { halo: false } });
  });

  test('a new Open-XY takes the place of the one there: name, startup, numbers and mods stay', async () => {
    await renameFirmware(client, 'user-open-xy', 'Mine');
    await makeDefault(client, 'user-open-xy', {}); // its content in place, as after a start
    await setStartup(client, STOCK_ID);
    const before = await readDevice(client);
    expect(await put(2, { dust: v('dust', '2.0'), silt: v('silt', '1.0') })).toEqual([
      'mods',
      'restore-official',
      'upload',
    ]);

    const after = await readDevice(client);
    expect(after.library.map(({ id }) => id)).toEqual(before.library.map(({ id }) => id));
    expect(after).toMatchObject({ openXy: { id: 'user-open-xy', name: 'Mine' }, startup: STOCK_ID });
    expect(simRead(sim!.root, '/yaffs2/xy-forever/firmware/user-open-xy/os.ldr')).toEqual(ldrImage(2));
    expect(versions(after.mods)).toEqual({ dust: '2.0', halo: '1.1', moth: '1.0', silt: '1.0' });
    expect([...after.mods.settings.on].sort()).toEqual(['dust', 'silt']);
    const numbers = (data: Uint8Array | null) =>
      (JSON.parse(new TextDecoder().decode(data!)) as { numbers: Record<string, unknown> }).numbers;
    expect(numbers(after.numbers)).toMatchObject(numbers(before.numbers));
    await setStartup(client, 'user-open-xy');
  });

  test('a cut update of the same firmware is finished, not taken for one that only mods differ from', async () => {
    const state = '/yaffs2/open-xy/state.json';
    const all = { dust: v('dust', '2.0'), silt: v('silt', '1.0') };
    expect(await put(2, all)).toEqual(['mods']);
    const held = JSON.parse(new TextDecoder().decode((await readDevice(client)).numbers!)) as Record<string, unknown>;
    // cut before its last steps: a mod still skipped after the old build's crash
    const skipped = { dust: { crc32: '1234abcd', reason: 'crashed' } };
    await client.writeFile(state, new TextEncoder().encode(JSON.stringify({ ...held, skipped })));
    expect(await put(2, all)).toEqual(['mods', 'upload']);
    expect(JSON.parse(new TextDecoder().decode((await readDevice(client)).numbers!))).toEqual({ ...held, skipped: {} });
    expect((await readDevice(client)).startup).toBe('user-open-xy');
  });

  test("cut while the new firmware takes the old one's place: found again under its id, and updated", async () => {
    const library = join(sim!.root, 'xy-forever/firmware');
    renameSync(join(library, 'user-open-xy'), join(library, 'user-open-xy.old'));
    expect(await readDevice(client)).toMatchObject({ openXy: { id: 'user-open-xy', name: 'Mine' } });
    renameSync(join(library, 'user-open-xy'), join(library, 'user-open-xy.old'));
    expect(await put(3, { dust: v('dust', '2.0'), silt: v('silt', '1.0') })).toContain('upload');
    expect(readdirSync(library).filter((name) => name.startsWith('user-'))).toEqual(['user-open-xy']);
    expect((await readDevice(client)).startup).toBe('user-open-xy');
  });

  test('Start: its content put in place, then the OP-XY leaves the menu', async () => {
    await start(client);
    expect(client.connected).toBe(false);
    expect(await control(sim!.control, 'status')).toMatchObject({ b: 'os' });
    const gone = await client.readFile('/yaffs2/firmware.version').catch((error: unknown) => error);
    expect(errorText(gone)).toMatch(/^Connection lost/);
  });
});
