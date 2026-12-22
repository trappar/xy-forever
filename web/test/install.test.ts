// Install from the web app: every refusal and guidance branch, the release pin, te-boot over a fake Web MIDI,
// the Mac copy over a fake WebUSB MTP device, and reading XY Forever's own setup over a fake client. The page never
// writes to upgrade/. It verifies a stock copy before deciding what to preserve.
import { readFileSync } from 'node:fs';
import { afterAll, beforeAll, describe, expect, it } from 'vitest';
import { OLDEST_PROTOCOL, STATUS, XyfError, connectWebSerial, nativeRecord } from 'xy-forever';
import type { Client } from 'xy-forever';
import { FOUND_SCHEMA, RELEASE_FILTERS } from 'xy-forever/app';
import {
  HEADROOM,
  OFFICIAL_121_TFW,
  PREVIOUS_PATH,
  STOCK_121,
  BACKUP_PATH,
  STOCK_PATH,
  bootVerdict,
  needBytes,
  sha256Hex,
  spaceVerdict,
} from '@/install/checks.ts';
import type { Verdict } from '@/install/checks.ts';
import {
  ADOPT_DETAIL,
  ENTRY,
  FOUND_FILE,
  PREVIOUS,
  PREVIOUS_DETAIL,
  SETUP_FILE,
  SETUP_SCHEMA,
  foundWords,
  installState,
  otherImage,
} from '@/install/finish.ts';
import { InstallStop, TeBoot, copyOverMtp } from '@/install/installer.ts';
import { channelOf, fetchCanary, fetchRelease, pinned, releaseName, releaseUrl, validPin } from '@/install/release.ts';
import type { ReleasePin } from '@/install/release.ts';
import { staticPaths } from '@/app/routing.ts';

const PAGES = staticPaths().filter((path) => !path.includes('/'));
import { FakeMidi, FakeUsb } from './fake-devices.ts';

const T = 'mode:bootloader;product:OP-XY;serial:X1';
const id = (bl: string, os?: string): Record<string, string> =>
  Object.fromEntries(
    `${T};bl_version:${bl}${os === undefined ? '' : `;os_version:${os}`}`
      .split(';')
      .map((kv) => kv.split(':') as [string, string]),
  );
const kinds = (v: Verdict): string => v.kind;

describe('te-boot identity', () => {
  it('accepts the 1.2.1 bootloader with OS 1.2.1', () => {
    expect(kinds(bootVerdict(id('1000.0.20+0', '1.2.1+0@483bb625')))).toBe('ok');
    expect(kinds(bootVerdict(id('1000.0.20', '1.2.1')))).toBe('ok');
  });
  it('refuses the 1.2.5 bootloader in plain words', () => {
    const v = bootVerdict(id('1000.0.23+0', '1.2.5+0'));
    expect(v.kind).toBe('refuse');
    expect(v.title).toContain('1.2.5 bootloader');
    expect(v.detail).toMatch(/cannot be taken back/);
  });
  it('refuses a newer or unknown bootloader', () => {
    expect(kinds(bootVerdict(id('1000.0.21+0', '1.2.1')))).toBe('refuse');
    expect(kinds(bootVerdict(id('2.0.0', '1.2.1')))).toBe('refuse');
    expect(bootVerdict({ product: 'OP-XY' }).title).toBe('Unknown bootloader');
  });
  it('guides an older OP-XY to official 1.2.1, never to 1.2.5', () => {
    for (const v of [bootVerdict(id('1000.0.20+0', '1.1.33+0')), bootVerdict(id('1000.0.15+0', '1.0.9'))]) {
      expect(v.kind).toBe('update');
      expect(v.detail).toContain('1.2.1');
      expect(v.detail).toMatch(/not the newest update.*1\.2\.5 cannot be undone/);
    }
    expect(OFFICIAL_121_TFW).toBe('https://teenage.engineering/_software/op-xy/opxy_firmware_1_2_1.tfw');
  });
  it('refuses unknown firmware on the 1.2.1 bootloader', () => {
    expect(bootVerdict(id('1000.0.20+0', '1.3.0')).title).toBe('Unknown firmware');
    expect(bootVerdict(id('1000.0.20+0')).title).toBe('Unknown firmware');
    expect(kinds(bootVerdict({ ...id('1000.0.20+0'), sw_version: '1.2.1+0' }))).toBe('ok'); // os_version absent: sw_version
  });
});

describe('the stock os.ldr and free storage', () => {
  it('refuses low storage with both numbers', () => {
    expect(needBytes(300_000)).toBe(300_000 + STOCK_121.bytes + HEADROOM);
    const v = spaceVerdict(1_000_000, needBytes(300_000));
    expect(v.kind).toBe('space');
    expect(v.detail).toMatch(/976\.6 KiB free.*needs 3\.5 MiB/);
    expect(kinds(spaceVerdict(needBytes(300_000), needBytes(300_000)))).toBe('ok');
  });
  it('shows the shortfall when both storage figures round to the same size', () => {
    const need = needBytes(300_000);
    expect(spaceVerdict(need - 1, need).detail).toContain('1 B more free space');
    expect(spaceVerdict(need, need).kind).toBe('ok');
  });
  it('pins the same stock hash as pins/stock.json', () => {
    const stock = JSON.parse(readFileSync(new URL('../../pins/stock.json', import.meta.url), 'utf8'));
    expect(STOCK_121.sha256).toBe(stock.stock['1.2.1']['os.ldr']);
  });
});

const IMAGE = Uint8Array.from({ length: 70_000 }, (_, i) => (i * 31 + 7) & 0xff);
const pinOf = async (data: Uint8Array): Promise<ReleasePin> => ({
  schema: 1,
  version: '0.1.0',
  image: (await sha256Hex(data)).slice(0, 8),
  sha256: await sha256Hex(data),
  bytes: data.length,
});

describe('the release pin', () => {
  it('serves only the pinned bytes', async () => {
    const pin = await pinOf(IMAGE);
    const get =
      (body: Uint8Array, status = 200) =>
      async () =>
        new Response(body as BlobPart, { status });
    expect(await fetchRelease(pin, get(IMAGE))).toEqual(IMAGE);
    const other = IMAGE.slice();
    other[5]! ^= 1;
    await expect(fetchRelease(pin, get(other))).rejects.toThrow(/not the pinned one\. Nothing was copied/);
    await expect(fetchRelease(pin, get(IMAGE.slice(1)))).rejects.toThrow(/not the pinned one/);
    await expect(fetchRelease(pin, get(IMAGE, 404))).rejects.toThrow(/HTTP 404/);
    const page = async () => new Response('<!doctype html>', { headers: { 'content-type': 'text/html' } });
    await expect(fetchRelease(pin, page)).rejects.toThrow('This site has no copy of XY Forever 0.1.0 to send.');
  });
  it('has no release without a valid pin, and refuses a newer pin format', () => {
    expect(pinned({ schema: 1, version: '', image: '', sha256: '', bytes: 0 })).toBeNull();
    expect(() => pinned({ schema: 2, version: '', image: '', sha256: '', bytes: 0 })).toThrow(/newer/);
  });
  it("reads the site's canary or preview pin, and none when it is missing or malformed", async () => {
    const stable = await pinOf(IMAGE);
    const canary = { ...stable, channel: 'canary', commit: 'c'.repeat(40), date: '2026-11-23T10:00:00Z' } as const;
    const preview = { ...stable, channel: 'preview', commit: 'd'.repeat(40), date: '2026-11-24T10:00:00Z' } as const;
    const answer =
      (body: unknown, status = 200) =>
      async (url: string) => {
        expect(url).toBe('/canary/release.json');
        return new Response(JSON.stringify(body), { status });
      };
    expect(await fetchCanary(answer(canary))).toEqual(canary);
    expect(await fetchCanary(answer(preview))).toEqual(preview);
    expect(await fetchCanary(answer(canary, 404))).toBeNull();
    expect(await fetchCanary(answer(stable))).toBeNull(); // not a canary or preview
    expect(await fetchCanary(answer({ ...canary, channel: 'other' }))).toBeNull();
    expect(await fetchCanary(answer({ ...canary, commit: 'c1' }))).toBeNull();
    expect(await fetchCanary(answer({ ...canary, image: 'ffffffff' }))).toBeNull();
    expect(await fetchCanary(async () => new Response('<!doctype html>'))).toBeNull(); // a dev server's fallback
    expect([channelOf(stable), channelOf(canary), channelOf(preview)]).toEqual(['stable', 'canary', 'preview']);
    expect([releaseUrl(stable), releaseUrl(canary), releaseUrl(preview)]).toEqual([
      '/release/os.ldr',
      '/canary/os.ldr',
      '/canary/os.ldr',
    ]);
    expect([releaseName(stable), releaseName(canary), releaseName(preview)]).toEqual([
      'XY Forever 0.1.0',
      'Canary 2026-11-23 (ccccccc)',
      'Preview 2026-11-24 (ddddddd)',
    ]);
    expect(validPin({ ...canary, date: 'today' })).toBeNull();
    expect(validPin({ ...preview, date: 'today' })).toBeNull();
  });
  it('the committed pin is well formed', () => {
    const pin = JSON.parse(readFileSync(new URL('../src/install/release.json', import.meta.url), 'utf8')) as ReleasePin;
    expect(pin.schema).toBe(1);
    if (pin.sha256)
      expect(pin).toMatchObject({
        image: pin.sha256.slice(0, 8),
        version: expect.stringMatching(/^\d+\.\d+\.\d+$/),
        protocol: expect.stringMatching(/^\d+\.\d+$/),
      });
  });
  it('manages the release it installs: OLDEST_PROTOCOL is no newer than the pinned protocol', () => {
    // The site installs and updates to the pinned release: a floor above it locks every owner out of Manage.
    const pin = JSON.parse(readFileSync(new URL('../src/install/release.json', import.meta.url), 'utf8')) as ReleasePin;
    if (!pin.sha256) return;
    const order = (proto: string) => proto.split('.').map(Number) as [number, number];
    const [major, minor] = order(pin.protocol ?? '0.0');
    const [floorMajor, floorMinor] = order(OLDEST_PROTOCOL);
    expect(
      floorMajor < major || (floorMajor === major && floorMinor <= minor),
      `${OLDEST_PROTOCOL} > ${pin.protocol}`,
    ).toBe(true);
  });
});

describe('te-boot over Web MIDI', () => {
  it('reads the identity and switches the dev menu on (never off)', async () => {
    const midi = new FakeMidi(id('1000.0.20+0', '1.2.1+0'));
    const te = new TeBoot(midi.requestMIDIAccess);
    const { verdict, identity } = await te.check();
    expect(verdict.kind).toBe('ok');
    expect(identity['serial']).toBe('X1');
    expect(midi.sent.map((f) => f.type)).toEqual([0x09]);
    await te.enableDevMenu();
    expect(midi.sent.map((f) => f.type)).toEqual([0x09, 0x09, 0x1f, 0xac]);
    const command = midi.sent.at(-1)!.payload;
    expect([...command.slice(-2)]).toEqual([0xba, 0xa7]); // the enable selector; 0x00 would switch it off
    te.close();
  });
  it("accepts exactly what a stock 1.2.1 OP-XY's te-boot reported", async () => {
    const reported = { mode: 'bootloader', os_version: '1.2.1', sw_version: '1.2.1', bl_version: '1000.0.20' };
    expect(bootVerdict(reported).kind).toBe('ok');
    const midi = new FakeMidi({ product: 'OP-XY', serial: 'X1', ...reported }); // Open-XY's ferret also checks these two
    const te = new TeBoot(midi.requestMIDIAccess);
    expect((await te.check()).verdict.kind).toBe('ok');
    te.close();
  });
  it('sends nothing but the identity request to a refused device', async () => {
    for (const fields of [id('1000.0.23+0', '1.2.5'), id('1000.0.20+0', '1.1.33'), id('1000.0.20+0', '9.9.9')]) {
      const midi = new FakeMidi(fields);
      const te = new TeBoot(midi.requestMIDIAccess);
      expect((await te.check()).verdict.kind).not.toBe('ok');
      await expect(te.enableDevMenu()).rejects.toBeInstanceOf(InstallStop);
      expect(midi.sent.every((f) => f.type === 0x09)).toBe(true);
    }
  });
  it('the README names only real routes', () => {
    const readme = readFileSync(new URL('../README.md', import.meta.url), 'utf8');
    const routes = [...readme.matchAll(/`\/([a-z]+)(?:\/([a-z]+))?\/?`/g)].map((m) => m[1]!);
    expect(routes.length).toBeGreaterThan(0);
    for (const route of routes) expect(PAGES).toContain(route);
  });
  it('ships no way to switch the dev menu off', () => {
    const source = readFileSync(new URL('../src/vendor/open-xy/ferret.mjs', import.meta.url), 'utf8');
    expect(source).not.toMatch(/function disablePayload|async disable\(|setDevMenu\(false\)/);
    expect(readFileSync(new URL('../src/install/installer.ts', import.meta.url), 'utf8')).not.toMatch(
      /\.disable\(|disablePayload/,
    );
  });
});

const STOCK = new Uint8Array(4096).fill(9); // the stand-in stock file
const ROOMY = 64 * 1024 * 1024;

const OLDER_XYF = new TextEncoder().encode('older XY Forever: /yaffs2/xy-forever/firmware'); // its library's path
const OTHER_OS = new TextEncoder().encode('OPEN 0.0.6-1.2.1'); // Open-XY, say

describe('the Mac copy over WebUSB MTP', () => {
  // The real stock file is 2.3 MB, copied and hashed on every pass through the fake device; the flow reads the pin's size.
  const { bytes } = STOCK_121;
  beforeAll(() => void Object.assign(STOCK_121, { bytes: STOCK.length }));
  afterAll(() => void Object.assign(STOCK_121, { bytes }));
  it('checks the stock bytes, copies os.ldr to the top level and reads it back', async () => {
    const usb = new FakeUsb({ [STOCK_PATH]: STOCK, 'os.ldr': OLDER_XYF }, ROOMY);
    const steps: [string, number | undefined][] = [];
    await copyOverMtp(usb, IMAGE, (text, fraction) => steps.push([text, fraction]));
    expect(usb.find('os.ldr')!.data).toEqual(IMAGE);
    expect(usb.find(STOCK_PATH)!.data).toBe(STOCK); // untouched (toEqual walks its 2.3 MB byte by byte)
    expect(usb.find(PREVIOUS_PATH)).toBeUndefined(); // an older XY Forever is not kept
    expect(usb.reads).toEqual(['os.ldr', 'os.ldr', 'os.ldr']); // root, upgrade, new root
    expect(steps[0]).toEqual(['Checking your OP-XY...', undefined]);
    expect(steps).toContainEqual(['Checking the copy...', 0]); // measured, as the copy
    expect(steps.at(-1)).toEqual(['Checking the copy...', 1]);
  });
  it('keeps another OS as previous-os.ldr (read back) before copying, even with no stock file', async () => {
    const usb = new FakeUsb({ 'os.ldr': OTHER_OS }, ROOMY);
    const steps: string[] = [];
    await copyOverMtp(usb, OLDER_XYF, (text) => steps.push(text)); // an XY Forever image (it holds the mark)
    expect(usb.find(PREVIOUS_PATH)!.data).toEqual(OTHER_OS);
    expect(usb.find('os.ldr')!.data).toEqual(OLDER_XYF);
    expect(usb.reads).toEqual(['os.ldr', PREVIOUS_PATH, 'os.ldr']);
    expect(steps).toContain('Keeping your current OS...');
    // installing again over our own os.ldr: the OS kept earlier stays, and still stands in for the stock file
    await copyOverMtp(usb, OLDER_XYF);
    expect(usb.find(PREVIOUS_PATH)!.data).toEqual(OTHER_OS);
  });
  it('continues without a verified stock OS, including a wrong file of the right size', async () => {
    for (const files of [{}, { [STOCK_PATH]: STOCK.subarray(1) }, { [STOCK_PATH]: STOCK }]) {
      const usb = new FakeUsb(files, ROOMY);
      expect(await copyOverMtp(usb, IMAGE)).toBe(false);
      expect(usb.find('os.ldr')!.data).toEqual(IMAGE);
    }
  });
  it('keeps the only stock copy and the previous OS even when upgrade holds a different OS of the same size', async () => {
    const original = STOCK_121.sha256;
    const digest = await sha256Hex(STOCK);
    Object.assign(STOCK_121, { sha256: digest }); // use synthetic bytes for the stock pin
    try {
      for (const root of [STOCK, OTHER_OS]) {
        const usb = new FakeUsb(
          {
            'os.ldr': root,
            [PREVIOUS_PATH]: root === STOCK ? OTHER_OS : STOCK,
            [STOCK_PATH]: new Uint8Array(STOCK.length),
          },
          ROOMY,
        );
        expect(await copyOverMtp(usb, IMAGE)).toBe(true);
        expect(usb.find(PREVIOUS_PATH)!.data).toEqual(OTHER_OS);
        expect(await sha256Hex(usb.find(BACKUP_PATH)!.data)).toBe(digest);
        expect(usb.reads.indexOf('backup.ldr')).toBeLessThan(usb.reads.lastIndexOf('os.ldr'));
      }
      const single = new FakeUsb({ 'os.ldr': STOCK }, ROOMY);
      expect(await copyOverMtp(single, IMAGE)).toBe(true);
      expect(await sha256Hex(single.find(PREVIOUS_PATH)!.data)).toBe(digest);
    } finally {
      Object.assign(STOCK_121, { sha256: original });
    }
  });
  it('leaves conflicting custom OS copies alone', async () => {
    const usb = new FakeUsb({ 'os.ldr': OTHER_OS, [PREVIOUS_PATH]: IMAGE }, ROOMY);
    await expect(copyOverMtp(usb, OLDER_XYF)).rejects.toThrow(/Two different/);
    expect(usb.find('os.ldr')!.data).toBe(OTHER_OS);
    expect(usb.find(PREVIOUS_PATH)!.data).toBe(IMAGE);
  });
  it('stops on low storage', async () => {
    const usb = new FakeUsb({ [STOCK_PATH]: STOCK }, 1024 * 1024);
    const stop = await copyOverMtp(usb, IMAGE).catch((e: unknown) => e);
    expect((stop as InstallStop).verdict.kind).toBe('space');
    expect(usb.find('os.ldr')).toBeUndefined();
  });
});

/**
 * A fake XY Forever over Web Serial, as its setup leaves it: job.status (the adoption job: target/menu/usb_menu_adopt.cpp),
 * library entry opxy-121's manifest fields, the default; while the job runs, file reads answer busy (the device's busy rule).
 */
class FakeClient {
  job: {
    phase: number;
    error: number;
    code?: number;
    done: number;
    total: number;
    detail: string;
    plan?: [number, number, string];
  } | null = null;
  info_txt: string | null = null;
  /** Other library entries (id -> manifest fields), as mods-a after a build. */
  others: Record<string, string> = {};
  defaultEntry: string | null = null;
  /** xy-forever/found.json, or null: none. */
  found: Uint8Array | null = null;
  /** xy-forever/onboarding.json's state, or null: none. */
  setup: string | null = null;
  /** menu.converge's report: 1 the sequence runs, 2 it stopped with this reason. */
  converge = { state: 0, reason: '' };
  info = { image: 'abcd1234', hello: { answers: () => false } };
  connected = true;
  log: string[] = [];
  async call(name: string): Promise<Record<string, unknown>> {
    this.log.push(name);
    if (name === 'menu.converge') return { version: 1, job: 0, ...this.converge };
    if (name !== 'job.status') throw new Error(`unexpected ${name}`);
    if (!this.job) throw new XyfError('not_found', 'job.status: not found', { command: 'job.status', status: 3 });
    const detail = new Uint8Array(32);
    detail.set(new TextEncoder().encode(this.job.detail));
    return {
      job: 1,
      phase: this.job.phase,
      done: this.job.done,
      total: this.job.total,
      error: this.job.error,
      code: this.job.code ?? 0,
      elapsed_ms: 0,
      steps: 0,
      longest_ms: 0,
      peak: 0,
      debris: 0,
      detail,
      plan_step: this.job.plan?.[0] ?? 0,
      plan_steps: this.job.plan?.[1] ?? 0,
      plan_label: new TextEncoder().encode(this.job.plan?.[2] ?? ''),
    };
  }
  private busy(): void {
    if (this.job && this.job.phase < 8)
      throw new XyfError('busy', 'file.read: busy', { command: 'file.read', status: 15, fields: { busy: 'job' } });
  }
  async libraryEntry(entry: string): Promise<Record<string, string>> {
    this.log.push(`entry ${entry}`);
    this.busy();
    const text = entry === ENTRY ? this.info_txt : (this.others[entry] ?? null);
    if (text === null) throw new XyfError('not_found', 'no such file', { command: 'file.read', status: 3 });
    return Object.fromEntries(
      text
        .trim()
        .split('\n')
        .map((l) => l.split('=') as [string, string]),
    );
  }
  async readState(): Promise<{ default: string | null }> {
    this.busy();
    return { default: this.defaultEntry };
  }
  async readFile(path: string): Promise<Uint8Array> {
    this.log.push(`read ${path}`);
    this.busy();
    if (path === SETUP_FILE && this.setup) return nativeRecord(SETUP_SCHEMA, { state: this.setup });
    if (path !== FOUND_FILE || this.found === null)
      throw new XyfError('not_found', 'no such file', { command: 'file.read', status: 3 });
    return this.found;
  }
}

const found = (differs: boolean): Uint8Array => nativeRecord(FOUND_SCHEMA, { differs });
const BOOTS_121 = "Your OP-XY's OS 1.2.1 is the firmware it starts.";

const INFO = `type=firmware\nname=OP-XY\nversion=1.2.1\nkind=official\nbytes=${STOCK_121.bytes}\ncrc32=${STOCK_121.crc32}\nsha256=${STOCK_121.sha256}\n`;

describe("XY Forever's own setup, read over Web Serial", () => {
  const state = async (c: FakeClient): Promise<unknown> =>
    installState(c as unknown as Client, { ...(await pinOf(IMAGE)), image: 'abcd1234' }).catch((e: unknown) => e);

  it('a recovery-capable OP-XY is installed only once its setup record says done, with or without a startup OS', async () => {
    const c = new FakeClient();
    c.info.hello.answers = () => true;
    expect(await state(c)).toEqual({ kind: 'waiting', other: false }); // the setup has not begun
    c.setup = 'running';
    c.converge = { state: 1, reason: '' };
    expect(await state(c)).toEqual({ kind: 'adopting', done: 0, total: 0 });
    c.info_txt = INFO; // a resumed setup: the default is there already
    c.defaultEntry = ENTRY;
    expect(await state(c)).toEqual({ kind: 'adopting', done: 0, total: 0 });
    c.info_txt = c.defaultEntry = null;
    c.job = { phase: 9, done: 0, total: 0, error: 4, detail: PREVIOUS_DETAIL, plan: [2, 5, 'Adding firmware'] };
    expect(await state(c)).toMatchObject({ kind: 'onboarding' });
    c.job.plan = [0, 0, '']; // between two steps, or stopped: the job alone does not tell
    expect(await state(c)).toEqual({ kind: 'adopting', done: 0, total: 0 });
    c.converge = { state: 2, reason: 'Failed: the content could not be read (4).' };
    expect(await state(c)).toMatchObject({
      kind: 'refused',
      verdict: { detail: expect.stringContaining('"Failed: the content could not be read (4)."') },
    });
    c.converge = { state: 0, reason: '' };
    c.setup = 'done'; // no OS found: the owner still reaches Device and Firmware
    expect(await state(c)).toEqual({ kind: 'installed', firstStart: null });
    c.info_txt = INFO;
    c.defaultEntry = ENTRY;
    expect(await state(c)).toEqual({ kind: 'installed', firstStart: BOOTS_121 });
  });
  it('installed once the stock entry is in the library and is the default, whatever image runs', async () => {
    const c = new FakeClient();
    c.info_txt = INFO;
    c.defaultEntry = ENTRY;
    c.job = { phase: 8, error: 0, done: 0, total: 0, detail: 'config' };
    expect(await state(c)).toEqual({ kind: 'installed', firstStart: BOOTS_121 });
    c.info = { ...c.info, image: 'ffffffff' };
    c.job = null;
    expect(await state(c)).toEqual({ kind: 'installed', firstStart: BOOTS_121 });
    expect(c.log.every((l) => l === 'job.status' || l.startsWith('entry') || l.startsWith('read'))).toBe(true); // reads only
  });
  it('installed when the default is another firmware: the stock entry there, the default another library entry (never a reflash)', async () => {
    const c = new FakeClient();
    c.info_txt = INFO;
    c.defaultEntry = 'open-xy';
    c.others = { 'open-xy': 'type=firmware\nname=Open-XY\n' };
    expect(await state(c)).toEqual({ kind: 'installed', firstStart: BOOTS_121 });
    c.defaultEntry = 'missing'; // a default naming no entry: not set up
    expect(await state(c)).toEqual({ kind: 'waiting', other: false });
  });
  it('adopting while the job runs (its progress), and while reads answer busy', async () => {
    const c = new FakeClient();
    c.job = { phase: 5, error: 0, done: 1_000_000, total: STOCK_121.bytes, detail: ADOPT_DETAIL };
    expect(await state(c)).toEqual({ kind: 'adopting', done: 1_000_000, total: STOCK_121.bytes });
    c.job = { phase: 1, error: 0, done: 0, total: 0, detail: 'something else' }; // another job holds the storage
    expect(await state(c)).toEqual({ kind: 'adopting', done: 0, total: 0 });
  });
  it('follows the setup in the menu step by step; installed only once its last step is answered', async () => {
    const c = new FakeClient();
    c.job = {
      phase: 5,
      error: 0,
      done: 1_000_000,
      total: STOCK_121.bytes,
      detail: ADOPT_DETAIL,
      plan: [2, 4, 'Adding firmware to the library'],
    };
    expect(await state(c)).toEqual({
      kind: 'onboarding',
      step: 2,
      steps: 4,
      label: 'Adding firmware to the library',
      done: 1_000_000,
      total: STOCK_121.bytes,
    });
    c.info_txt = INFO;
    c.defaultEntry = ENTRY;
    c.job = { phase: 8, error: 0, done: 0, total: 0, detail: 'config', plan: [4, 4, 'Saving the base'] };
    expect(await state(c)).toMatchObject({ kind: 'onboarding', step: 4, steps: 4, done: 0, total: 0 });
    c.job = { phase: 8, error: 0, done: 0, total: 0, detail: 'config' }; // ended: the plan done, the menu stays
    expect(await state(c)).toEqual({ kind: 'installed', firstStart: BOOTS_121 });
    c.job = {
      phase: 9,
      error: 16,
      done: 0,
      total: 0,
      detail: ADOPT_DETAIL,
      plan: [2, 4, 'Adding firmware to the library'],
    };
    expect(await state(c)).toMatchObject({ kind: 'refused', verdict: { kind: 'refuse' } }); // a refusal first
    c.job = { ...c.job, error: 4 }; // no stock os.ldr: no OS 1.2.1 entry, and the setup goes on
    expect(await state(c)).toMatchObject({ kind: 'onboarding', step: 2 });
    c.job = { ...c.job, error: 9, detail: PREVIOUS_DETAIL }; // stock 1.2.1 or an XY Forever kept: no previous entry
    c.info_txt = INFO; // ... beside OS 1.2.1: the setup goes on
    expect(await state(c)).toMatchObject({ kind: 'onboarding', step: 2 });
    c.info_txt = null; // ... and no OS 1.2.1 either: the setup stopped, nothing boots
    expect(await state(c)).toMatchObject({ kind: 'refused', verdict: { kind: 'reinstall', title: 'No OS found' } });
  });
  it('what the first start kept and found, in words, once installed', async () => {
    const c = new FakeClient();
    c.info_txt = INFO;
    c.others = { [PREVIOUS]: 'type=firmware\nname=Open-XY 0.0.6\n' };
    c.defaultEntry = PREVIOUS;
    c.found = found(true);
    expect(await state(c)).toEqual({
      kind: 'installed',
      firstStart:
        "Your previous OS, Open-XY 0.0.6, is kept as the startup firmware; OS 1.2.1 is one pick away on the Firmware page. OS 1.2.1's content differs from official: OS 1.2.1 keeps it as found.",
    });
    c.info_txt = null; // no OS 1.2.1 in upgrade/
    c.found = null;
    expect(await state(c)).toEqual({
      kind: 'installed',
      firstStart: 'Your previous OS, Open-XY 0.0.6, is kept as the startup firmware (no OS 1.2.1 in upgrade/).',
    });
    expect(foundWords(found(true))).toBe("OS 1.2.1's content differs from official: OS 1.2.1 keeps it as found.");
    expect(foundWords(found(false))).toBeNull();
    expect(foundWords(new TextEncoder().encode('differs=true\n'))).toBeNull(); // not a record
  });
  it("refused with the device's own words: an incomplete entry, any other failure (never a missing stock file)", async () => {
    const refused = async (error: number, code = 0, detail = ADOPT_DETAIL): Promise<Verdict> => {
      const c = new FakeClient();
      c.job = { phase: 9, error, code, done: 0, total: 0, detail };
      const s = (await state(c)) as { kind: string; verdict: Verdict };
      expect(s.kind).toBe('refused');
      return s.verdict;
    };
    expect(await refused(17, STATUS.state)).toMatchObject({
      kind: 'refuse',
      detail: expect.stringContaining('library entry opxy-121 is incomplete: remove it.'),
    });
    expect((await refused(17, STATUS.storage)).detail).not.toMatch(/remove/i); // a failed rename: never "remove the entry"
    const unread = await refused(8, STATUS.storage); // the library could not be read: no removal advice
    expect(unread).toMatchObject({
      kind: 'refuse',
      title: 'The library could not be read',
      detail: expect.stringContaining('"Failed: the library could not be read."'),
    });
    expect(unread.detail).not.toMatch(/remove/i);
    expect(await refused(16)).toMatchObject({ kind: 'refuse', title: 'OS 1.2.1 could not be added to the library' });
    expect(await refused(16, 0, PREVIOUS_DETAIL)).toMatchObject({
      title: 'Your previous OS could not be added to the library',
    });
    expect((await refused(17, STATUS.state, PREVIOUS_DETAIL)).detail).toContain('library entry previous is incomplete');
  });
  it('waiting while the setup has not started, saying whether another image runs (an older one never starts it)', async () => {
    const c = new FakeClient();
    expect(await state(c)).toEqual({ kind: 'waiting', other: false });
    c.info_txt = INFO; // the entry, not yet the default
    expect(await state(c)).toEqual({ kind: 'waiting', other: false });
    c.info = { ...c.info, image: 'ffffffff' };
    expect(await state(c)).toEqual({ kind: 'waiting', other: true });
    expect(otherImage('ffffffff', await pinOf(IMAGE)).title).toBe('Another XY Forever is running');
  });
  it('an opxy-121 entry holding other firmware stops', async () => {
    const c = new FakeClient();
    c.info_txt = INFO.replace(STOCK_121.sha256, 'ab'.repeat(32));
    expect(((await state(c)) as InstallStop).verdict.title).toBe('Library entry opxy-121 is not the stock OS 1.2.1');
  });
});

describe('looking for XY Forever', () => {
  it('never opens the chooser when no granted port answers', async () => {
    let asked = 0;
    const serial = {
      getPorts: async () => [],
      requestPort: async () => {
        asked++;
        throw new Error('chooser');
      },
    };
    const error = await connectWebSerial({ serial, filters: RELEASE_FILTERS, choose: false }).catch((e: unknown) => e);
    expect(error).toBeInstanceOf(XyfError);
    expect(asked).toBe(0);
  });
  it('never opens a second link: a port this page holds ends the connect, the other entry stays shut', async () => {
    const opened: string[] = [];
    const port = (name: string, fails: boolean) => ({
      getInfo: () => ({ ...RELEASE_FILTERS[0] }),
      close: async () => {},
      readable: null,
      writable: null,
      open: async () => {
        opened.push(name);
        if (fails) throw new DOMException('The port is already open.', 'InvalidStateError');
      },
    });
    const held = port('held', true),
      twin = port('twin', false); // Chrome listed two entries for one OP-XY
    const serial = { getPorts: async () => [held, twin], requestPort: async () => twin };
    const error = await connectWebSerial({ serial, filters: RELEASE_FILTERS, timeoutMs: 1000 }).catch(
      (e: unknown) => e,
    );
    expect(error).toMatchObject({ code: 'aborted', message: expect.stringContaining('already connected') });
    expect(opened).toEqual(['held']);
  });
});
