// The Install page's live checklist in the system Chrome (headless) against the device simulator, which
// runs XY Forever's own code and command rules: after the write, XY Forever's first start opens its menu and sets
// itself up there (it adopts the stock os.ldr as library entry opxy-121 and makes it the default, asking
// nothing); the page follows each step over job.status, then the tutorial, adds OP-XY 1.2.6 behind it
// (a synthetic .tfw, tests/test_sim_firmware_held.py archive), and hands over to Manage's Device page once both are over,
// the OP-XY still in its menu. The tutorial's own page, all eight steps, is here too. te-boot and the dev menu's MTP are the fakes of
// test/fake-devices.ts; Web Serial is the fake navigator.serial of the client's Web Serial tests
// (clients/ts/test/fake-serial.ts: Chrome's 255-byte default receive buffer, the chooser, granted ports, a device that
// goes away and comes back), reaching the simulator through the relay. Each test starts a fresh simulator: a stock
// OP-XY just after the write (`--fresh`); its port is hidden (the relay's status says not attached) while the page is
// before the power cycle, as te-boot and file transfer have none. Skipped with the reason when Chrome or the simulator
// cannot run here. No real-time waits: the device's clock moves by `until` (host/sim/clock.cpp), the page's own timers (its
// looks, its polls) by Playwright's clock, and the checks wait for the page's events.
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, readdirSync, rmSync, symlinkSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { expect, test } from './cpu.ts';
import type { Browser, Page, Locator } from '@playwright/test';
import { ldrImage } from 'xy-forever/test/ldr-image.ts';
import { startRelay } from 'xy-forever/test/relay.ts';
import type { Relay } from 'xy-forever/test/relay.ts';
import { PYTHON, REPO, control, findSimulator, startAll, until as simUntil } from 'xy-forever/test/simulators.ts';
import type { SimInfo } from 'xy-forever/test/simulators.ts';
import { Client, tcpOpener } from 'xy-forever/node';
import { verifiedBuild } from './needs.ts';
import { nav } from './navigation.ts';
import { isXyfError, protocol as wire } from 'xy-forever';

const IMAGE = Buffer.from(Uint8Array.from({ length: 70_000 }, (_, i) => (i * 31 + 7) & 0xff));
const OK_121 = 'mode:bootloader;product:OP-XY;serial:X1;bl_version:1000.0.20+0;os_version:1.2.1+0';
const FAKE_SERIAL = fileURLToPath(import.meta.resolve('xy-forever/test/fake-serial.ts'));
const ENTRY = 'xy-forever/firmware/opxy-121';
// The install page's timers (src/install/checklist.ts): its look every LOOK_MS after the copy, its polls of the setup
// and of the tutorial.
const LOOK_MS = 3000,
  POLL_MS = 700,
  TUTORIAL_MS = 1000;

const found = findSimulator();
// This worker's state folder: other workers and checkouts may run this test at the same time (the simulator and relay
// hold ports the system picks).
const STATE = join(found.sessions, `web-install-${process.pid}`);
const why: string | null = found.why;
let browser: Browser | undefined; // the project's Chrome (playwright.config.ts: no real Web Serial or WebUSB)

// The pin's image. Only a setup that never starts compares it (finish.ts), so any name will do; the uninstall test pins its build.
let image = 'test-pin';
let running: { sim: SimInfo; relay: Relay; stop: () => Promise<void> } | null = null;

// Each test has its own simulator: they run in parallel (a worker each: its own Chrome and state folder).
test.describe.configure({ mode: 'parallel' });

test.beforeAll(({ browser: projectBrowser }) => {
  browser = projectBrowser;
  if (why) console.warn(`\ninstall simulator test skipped: ${why}\n`);
});
test.afterEach(async () => {
  await running?.stop();
  running = null;
});
test.afterAll(async () => {
  if (!why) rmSync(STATE, { recursive: true, force: true });
});

/** A fresh simulator: a stock OP-XY just after the write (stock: its updater's os.ldr), switched on. */
async function powerOn(stock: 'stock' | 'missing', more: string[] = []): Promise<SimInfo> {
  const started = await startAll(STATE, [['sim', ['--fresh', stock, ...more]]]);
  const sim = started.infos['sim']!;
  const relay = await startRelay({ target: sim.port, control: sim.control });
  running = {
    sim,
    relay,
    stop: async () => {
      await relay.close();
      await started.stopAll();
    },
  };
  return sim;
}

const status = async (sim: SimInfo): Promise<Record<string, unknown>> => control(sim.control, 'status');
/** Until cond, the device's clock moved on between looks (it moves only when told: host/sim/clock.cpp); no host time waited. */
const until = (what: string, cond: () => boolean | Promise<boolean>): Promise<boolean> =>
  simUntil(running!.sim.control, what, cond);
/** Once the page has the reply to every request it sent (the device answers on its own time, however slowly the
 * replies travel): only then may the device's clock move on, or the page would see a later state than the one it
 * asked about, or none (a step it was meant to see, passed). */
const answered = async (page: Page): Promise<void> => {
  await page.waitForFunction('window.fakes.serial.xyfPorts.every((port) => port.waiting.size === 0)');
};
/** Until cond, the device's clock and the page's (by its next poll, or look) moved on between looks, the page's
 * requests answered first: for what takes device time (the setup's steps). What the device answers on its own time:
 * nextLookHandsOver. */
const untilPage = (page: Page, what: string, cond: () => boolean | Promise<boolean>, pageMs = POLL_MS) =>
  until(what, async () => {
    await page.clock.runFor(pageMs);
    await answered(page);
    return cond();
  });
const listening = async (sim: SimInfo): Promise<boolean> => (await status(sim))['listening'] === 1;
/** The first start's setup ended on its own (no question): its record "done". */
async function setupDone(sim: SimInfo): Promise<void> {
  const record = join(sim.root, 'xy-forever/onboarding.json');
  const done = '{"schema":"xy-forever.onboarding","schema_version":1,"state":"done"}\n';
  await until('the setup done', () => existsSync(record) && readFileSync(record, 'utf8') === done);
}

/** The app on a Mac or Windows with fake te-boot, MTP and Web Serial (granted: this site was given the port before).
 * visible: whether XY Forever's port is there (the relay's status, as the fake asks it). Its clock is Playwright's: it
 * runs as the wall clock does until a test moves it on (fastForward, runFor). */
async function open(
  relay: string,
  granted: boolean,
  options: {
    computer?: 'Mac' | 'Windows';
    bytes?: Buffer;
    visible?: () => boolean;
    prepare?: (page: Page) => Promise<unknown>;
    /** Straight to this address, the fakes there before the app on every load (a reload too), not from Home. */
    arrive?: string;
    /** The protocol its release speaks: before 1.62 it has no tutorial. */
    protocol?: string;
    /** The site offers a Canary build too: these bytes. */
    canary?: Buffer;
  } = {},
): Promise<Page> {
  const { computer = 'Mac', bytes = IMAGE, visible, prepare, arrive, protocol = '1.62', canary } = options;
  const base = process.env['XYF_E2E_URL']!.slice(0, -1); // the run's dev server (playwright.config.ts webServer), no trailing /
  const pin = {
    schema: 1,
    version: '0.1.0',
    image,
    sha256: createHash('sha256').update(bytes).digest('hex'),
    bytes: bytes.length,
    protocol,
  };
  const page = await browser!.newPage({ acceptDownloads: true });
  await page.clock.install();
  await page.route('**/src/install/release.json*', (route) =>
    route.fulfill({ contentType: 'text/javascript', body: `export default ${JSON.stringify(pin)};` }),
  );
  await page.route('**/release/os.ldr', (route) =>
    route.fulfill({ contentType: 'application/octet-stream', body: bytes }),
  );
  if (canary) {
    const sha256 = createHash('sha256').update(canary).digest('hex');
    const offered = { ...pin, image: sha256.slice(0, 8), sha256, bytes: canary.length, channel: 'canary' };
    await page.route('**/canary/release.json', (route) =>
      route.fulfill({ json: { ...offered, commit: 'a'.repeat(40), date: '2026-01-01T00:00:00Z' } }),
    );
    await page.route('**/canary/os.ldr', (route) =>
      route.fulfill({ contentType: 'application/octet-stream', body: canary }),
    );
  }
  if (visible)
    await page.route(relay.replace(/^ws/, 'http') + '/status', (route) =>
      visible()
        ? route.continue()
        : route.fulfill({ headers: { 'access-control-allow-origin': '*' }, json: { attached: false } }),
    );
  await prepare?.(page);
  const devices = `
    import { FakeMidi, FakeUsb } from '/test/fake-devices.ts';
    import { FakeSerial } from '/@fs${FAKE_SERIAL}';
    const fields = Object.fromEntries(${JSON.stringify(OK_121)}.split(';').map((kv) => kv.split(':')));
    const midi = new FakeMidi(fields), usb = new FakeUsb({ 'upgrade/firmware/blackfin/bin/os.ldr': new Uint8Array(2373336) }, 64 * 1024 * 1024);   // the stock size
    const serial = new FakeSerial(${JSON.stringify(relay)}, { identity: { usbVendorId: ${wire.TRANSPORT.usbVendorId.value}, usbProductId: 0x0021 }, granted: ${granted} || localStorage.getItem('xyf.granted') === '1' });
    Object.defineProperty(navigator, 'requestMIDIAccess', { value: midi.requestMIDIAccess, configurable: true });
    Object.defineProperty(navigator, 'usb', { value: usb, configurable: true });
    Object.defineProperty(navigator, 'userAgentData', {
      value: { platform: ${JSON.stringify(computer === 'Mac' ? 'macOS' : 'Windows')} }, configurable: true });
    serial.install();
    window.fakes = { midi, usb, serial };
    addEventListener('pagehide', () =>
      localStorage.setItem('ports-open', serial.xyfPorts.filter((p) => p.isOpen).length));
    document.documentElement.dataset.fakes = 'ready';`;
  if (arrive !== undefined) {
    // a page from route.fulfill has no address of its own: Chrome then asks before it reaches the relay on 127.0.0.1
    await page.context().grantPermissions(['local-network-access']);
    await page.route(
      (url) => url.href.startsWith(new URL(arrive, base).href),
      async (route) => {
        const response = await route.fetch();
        const html = (await response.text()).replace('<head>', `<head><script type="module">${devices}</script>`);
        await route.fulfill({ response, body: html });
      },
    );
    await page.goto(`${base}${arrive}`);
    return page;
  }
  await page.goto(`${base}/`); // Home: no install checklist yet: it starts with the fakes in place (the Install click)
  const install = page.getByRole('link', { name: 'Install XY Forever' }).first();
  await install.waitFor(); // its look done before the fakes
  await page.addScriptTag({ type: 'module', content: devices });
  await page.waitForSelector('html[data-fakes=ready]');
  await install.click(); // (an installed XY Forever found on load: Manage at once)
  return page;
}

const step = (page: Page, n: number): Locator => page.locator(`[data-step="${n}"]`);
/** Once the step shows that state (done, now, work, bad, todo): a locator check, it waits for the page. */
const stepIs = (page: Page, n: number, state: string): Promise<void> =>
  expect(step(page, n)).toHaveAttribute('data-state', state);
const press = (page: Page, name: string | RegExp): Promise<void> =>
  page.getByRole('button', { name, exact: typeof name === 'string' }).click();
/** Step 1's button for an OP-XY whose te-boot list has the dev menu already. */
const SEEN = /^I (already )?see “3\. dev menu”$/,
  /** Step 3: what only the owner sees. */
  WRITTEN = 'It says “firmware written ok!”',
  SKIP_NEWER = 'Skip 1.2.6';
type Fakes = {
  usb: { find: (p: string) => { data: Uint8Array } | undefined; reads: string[]; leave(): void };
  serial: {
    takenElsewhere: boolean;
    requestPort: () => Promise<never>;
    chooser: number;
    xyfPorts: { dropped: number; opens: number }[];
  };
};
/** Runs read on the page's fakes (sent as source: no closures). */
const fakes = <T>(page: Page, read: (f: Fakes) => T): Promise<T> =>
  page.evaluate(`(${read.toString()})(window.fakes)`) as Promise<T>;
const reads = (page: Page): Promise<string[]> => fakes(page, (f) => f.usb.reads);

/** The page handed the owner to the app: every step done and the installed notice over Install, whose Manage device leads
 * to Manage's Device page, connected. reopened: the tutorial's last step was done, which shows how to open XY Forever. */
async function handedOff(page: Page, reopened = false): Promise<void> {
  await page.getByTestId('installed').waitFor(); // over the Install page, every step done
  expect(new URL(page.url()).pathname).toBe('/install/');
  await expect(page.locator('#page-install')).toHaveAttribute('data-current', '7');
  expect(await page.getByTestId('installed').textContent()).toContain('XY Forever is installed');
  const how = page
    .getByTestId('installed')
    .getByText(/To open XY Forever later, hold .* while you switch your OP-XY on/);
  await expect(how).toHaveCount(reopened ? 0 : 1);
  expect(await page.getByTestId('link').textContent()).toMatch(/^Connected/);
  await expect(page.getByTestId('installed').getByRole('button', { name: /^(?!Close)/ })).toHaveCount(1);
  await press(page, 'Manage device');
  await page.getByRole('heading', { level: 1, name: 'Device' }).waitFor({ state: 'attached' });
  expect(await page.getByTestId('installed').isVisible()).toBe(false);
}
/**
 * Once XY Forever answers as installed, the page's next poll (or look: pageMs) hands over. Its clock is moved on once,
 * to that poll or look, then runs as the wall clock does while the page and the device talk: the device answers a host
 * on its own time. Moving the page's clock on again before the answer arrives would run out the page's time-out (a
 * look's 5 s) first, a race a loaded computer loses every time.
 */
async function nextLookHandsOver(page: Page, pageMs: number): Promise<void> {
  await page.clock.runFor(pageMs);
  await handedOff(page);
}
/** The setup ended on the device; the page's next poll (or look: pageMs) shows the tutorial the OP-XY offers (newer:
 * once OP-XY 1.2.6 is skipped). */
async function tutorialOffered(page: Page, sim: SimInfo, pageMs = POLL_MS, newer = false): Promise<void> {
  await setupDone(sim);
  await page.clock.runFor(pageMs);
  if (!newer) await press(page, SKIP_NEWER);
  // skipped before that poll's answer: the next one says so
  await untilPage(page, 'the tutorial', async () => (await step(page, 6).getAttribute('data-state')) === 'now');
  await expect(step(page, 6)).toContainText('This is only practice.');
  await expect(page.getByTestId('installed')).toHaveCount(0);
}
/** Keys of the OP-XY (target/ui/menu.hpp): its own, never a computer's. */
const M1 = 6,
  M4 = 9,
  KNOB_1 = 10,
  KNOB_2 = 11,
  STOP = 52;
async function key(sim: SimInfo, code: number): Promise<void> {
  await control(sim.control, `realkey ${code} 1`);
  await control(sim.control, `realkey ${code} 0`);
  await control(sim.control, 'advance 100');
}
/** That many lines down (up: below 0), one at a time. */
async function turn(sim: SimInfo, knob: number, lines = 1): Promise<void> {
  for (let n = 0; n !== Math.abs(lines); ++n) {
    await control(sim.control, `knob ${knob} ${lines > 0 ? 2 : -2}`);
    await control(sim.control, 'advance 300');
  }
}
/** The tutorial the OP-XY offers after its setup, ended before a page comes: open, it would bring its page. */
async function noTutorial(sim: SimInfo): Promise<void> {
  await key(sim, M4); // skip connecting
  await key(sim, STOP);
}
const lessonIs = (page: Page, n: number): Promise<void> =>
  expect(page.getByTestId('lesson')).toHaveAttribute('data-lesson', String(n));

/** XY Forever was already there: the page switched to Manage's Device page by itself, connected, no installed notice. */
async function foundInstalled(page: Page): Promise<void> {
  await page.waitForURL((url) => url.pathname === '/manage/');
  await page.locator('[data-fact=version]').waitFor();
  expect(await page.getByTestId('link').textContent()).toMatch(/^Connected/);
  expect(await page.getByTestId('installed').count()).toBe(0);
}

/** The entry XY Forever made on the device: the stock os.ldr, byte for byte, beside its manifest.json and files.sha256. */
function adopted(sim: SimInfo): void {
  const stock = readFileSync(found.fixtures['stock_os_ldr']!);
  expect(readFileSync(join(sim.root, ENTRY, 'os.ldr')).equals(stock)).toBe(true);
  expect(JSON.parse(readFileSync(join(sim.root, ENTRY, 'manifest.json'), 'utf8'))).toMatchObject({
    schema: 'xy-forever.package',
    schema_version: 1,
    type: 'firmware',
    name: 'OP-XY',
    version: '1.2.1',
    kind: 'official',
  });
  expect(readFileSync(join(sim.root, 'xy-forever/state-a.json'), 'utf8')).toContain('"default":"opxy-121",');
}

const OFFICIAL_CATALOG = '{"xyf_sim": "stand-in op1_factory.json"}\n';
async function stockWithCatalog(more: string[] = []): Promise<SimInfo> {
  // The stock manifest that belongs to this simulator fixture. It accepts only the original catalog.
  const path = 'op1_factory.json';
  const catalogHash = digestOf(Buffer.from(OFFICIAL_CATALOG));
  const listHash = digestOf(Buffer.from(`${catalogHash}  ${path}\n`));
  const pathHash = digestOf(Buffer.from(path)).slice(0, 8);
  const mark = (wire.crc32(Buffer.from(OFFICIAL_CATALOG)) ^ parseInt(catalogHash.slice(0, 8), 16)) >>> 0;
  const stock = {
    XYF_SIM_OFFICIAL_CONTENT: `${listHash} ${catalogHash} 0,0,0 ${pathHash}`,
    XYF_SIM_OFFICIAL_MARKS: `${mark.toString(16).padStart(8, '0')} `, // what an upload may leave out (official_marks.hpp)
  };
  const before = { ...process.env };
  Object.assign(process.env, stock);
  try {
    return await powerOn('stock', more);
  } finally {
    for (const name of Object.keys(stock)) {
      if (before[name] === undefined) delete process.env[name];
      else process.env[name] = before[name];
    }
  }
}

test('a verified 1.2.1 OS and complete factory set need no additional file', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await stockWithCatalog();
  await setupDone(sim);
  await noTutorial(sim);
  const requests: number[] = [];
  running!.relay.tap = () => {
    const parser = new wire.FrameParser();
    return {
      up(message) {
        for (const frame of parser.feed(message)) requests.push(frame.type);
        return true;
      },
    };
  };
  const page = await open(running!.relay.url, true);
  await foundInstalled(page);
  await expect(page.getByTestId('recovery')).toHaveCount(0);
  await expect(page.getByRole('button', { name: 'Uninstall XY Forever' })).toBeVisible();
  await expect(page.getByRole('button', { name: /Back up OS|Check again|Choose firmware file/ })).toHaveCount(0);
  await expect(page.locator('[data-fact=boots]')).toHaveText('OP-XY 1.2.1');
  expect(requests).not.toContain(wire.TYPE['boot.recovery']);
  expect(requests).not.toContain(wire.TYPE['boot.restore_status']);
  await page.close();
});

const UPGRADE = 'upgrade/firmware/blackfin/bin/os.ldr';
const CATALOG = 'content/op1_factory.json';
const OWN_FILE = 'content/uninstall-probe.txt';
const SAVED = 'xy-forever/content-official';
const digestOf = (data: Uint8Array): string => createHash('sha256').update(data).digest('hex');

/** The one active slot, opened as the stock reader does (the simulator holds the key), must contain every byte. */
async function expectActive(sim: SimInfo, expected: Uint8Array): Promise<void> {
  expect(await control(sim.control, 'partition')).toMatchObject({
    ok: true,
    size: expected.length,
    crc: wire.crc32(expected),
    sha256: digestOf(expected),
  });
}

/**
 * The page looks at a running job every half second of its own time: before its look goes on, the relay looks itself
 * (another seq), the device's clock moved on half a second between looks, until the job ended. The page's look then
 * finds it ended, and the page never waits.
 */
async function jobToEnd(
  sim: SimInfo,
  look: { seq: number; payload: Uint8Array },
  device: { exchange(data: Uint8Array, until: (reply: Buffer) => boolean): Promise<void> },
): Promise<void> {
  for (let n = 0; ; n++) {
    const seq = (look.seq + 128 + (n & 1)) & 0xff,
      parser = new wire.FrameParser();
    let reply: ReturnType<typeof wire.decodeJobStatusReply> | undefined;
    await device.exchange(wire.encodeFrame(wire.TYPE['job.status'], seq, look.payload), (bytes) => {
      for (const frame of parser.feed(bytes)) {
        if (frame.type === (wire.TYPE['job.status'] | wire.REPLY) && frame.seq === seq)
          reply = wire.decodeJobStatusReply(frame.payload);
      }
      return reply !== undefined;
    });
    if (!reply!.ok || reply!.fields.phase >= 8) return; // none, or final (8 done, 9 failed, 10 cancelled)
    await control(sim.control, 'advance 500');
  }
}

/** The stock dev-menu Track 5 action is manual. Use the simulator writer for the image it puts in the partition. */
async function simulatedTrack5(sim: SimInfo, bytes: Uint8Array): Promise<void> {
  const c = await Client.connect(tcpOpener(sim.address), { timeoutMs: 20_000 });
  try {
    await until('the simulated writer to be ready', async () => {
      try {
        await c.call('storage.space', { version: 1 });
        return true;
      } catch (error) {
        if (isXyfError(error, 'busy')) return false;
        throw error;
      }
    });
    const { sha256 } = await c.stage(bytes);
    expect((await c.bootInstall(sha256)).written).toBe(bytes.length);
  } finally {
    await c.close();
  }
  await expectActive(sim, bytes);
}

/** A device with another firmware's content installed and an owner's files. Inspect the web app's requests and the resulting media.
 * previous: instead of OS 1.2.1 (no upgrade/ copy, no library entry), only the OS it ran before XY Forever, as library
 * entry previous under that name, version 0.0.8. Its bytes must also differ from stock to exercise fallback.
 * kept: what an install earlier in this tab left for its page, which is not opened: straight to Manage. */
async function installedWithOtherContent(
  build: string,
  interrupted: boolean,
  previous: string | null = null,
  kept: object | null = null,
) {
  test.setTimeout(60_000);
  const candidate = readFileSync(build);
  const stock = readFileSync(found.fixtures['stock_os_ldr']!);
  image = digestOf(candidate).slice(0, 8);
  const sim = await stockWithCatalog();
  await setupDone(sim); // the first start's setup
  await simulatedTrack5(sim, candidate);
  const file = (rel: string): string => join(sim.root, rel);
  const catalog = readFileSync(file(CATALOG));
  const own = Buffer.from("only this recorded firmware's content file should go away");
  const otherEntry = file('xy-forever/firmware/other');
  mkdirSync(otherEntry, { recursive: true });
  const manifest = {
    type: 'firmware',
    name: 'Uninstall test firmware',
    version: '1.2.1',
    bytes: candidate.length,
    crc32: wire.crc32(candidate).toString(16).padStart(8, '0'),
    sha256: digestOf(candidate),
  };
  writeFileSync(
    join(otherEntry, 'manifest.json'),
    `${JSON.stringify({ schema: 'xy-forever.package', schema_version: 1, ...manifest })}\n`,
  );
  writeFileSync(join(otherEntry, 'files.sha256'), `${digestOf(own)}  ${OWN_FILE}\n`);
  writeFileSync(join(otherEntry, 'os.ldr'), candidate);
  writeFileSync(file('os.ldr'), candidate);
  mkdirSync(file('user'), { recursive: true });
  writeFileSync(file('user/project.xy'), 'owner project');
  writeFileSync(file('bootloader.dev'), 'recovery marker');
  symlinkSync(file('user'), file('xy-forever/user-alias'));
  mkdirSync(file(SAVED), { recursive: true });
  writeFileSync(file(`${SAVED}/op1_factory.json`), catalog);
  writeFileSync(file(`${SAVED}/content.sha256`), `${digestOf(catalog)}  op1_factory.json\n`);
  rmSync(file(CATALOG)); // Replace the live name. The verified recovery blob stays sealed.
  writeFileSync(file(CATALOG), '{"other":true}');
  writeFileSync(file(OWN_FILE), own);
  writeFileSync(
    file('xy-forever/content-state.json'),
    '{"schema":"xy-forever.content-state","schema_version":1,"state":"installed","entry":"other","files":[\n' +
      `["uninstall-probe.txt","${digestOf(own)}"]\n]}\n`,
  );
  if (previous) {
    rmSync(file(UPGRADE));
    rmSync(file('xy-forever/recovery/os.ldr'), { force: true });
    rmSync(file(ENTRY), { recursive: true });
    const entry = file('xy-forever/firmware/previous');
    mkdirSync(entry, { recursive: true });
    const custom = ldrImage(12_288);
    const fields = { type: 'firmware', name: previous, version: '0.0.8', kind: 'unverified', bytes: custom.length };
    writeFileSync(
      join(entry, 'manifest.json'),
      `${JSON.stringify({ schema: 'xy-forever.package', schema_version: 1, ...fields, crc32: wire.crc32(custom).toString(16).padStart(8, '0'), sha256: digestOf(custom) })}\n`,
    );
    writeFileSync(join(entry, 'os.ldr'), custom);
    writeFileSync(
      file('xy-forever/content-state.json'),
      '{"schema":"xy-forever.content-state","schema_version":1,"state":"installed","entry":"previous","files":[\n]}\n',
    );
  }
  await control(sim.control, 'power play');
  await until('the menu after preparing content', () => listening(sim));

  let starts = 0,
    serialVisible = true;
  const relay = running!.relay;
  relay.tap = () => {
    const requests = new wire.FrameParser(),
      replies = new wire.FrameParser();
    return {
      async up(message, _toPage, device) {
        for (const frame of requests.feed(message)) {
          if (frame.type === wire.TYPE['boot.uninstall_start']) {
            starts++;
            const command = wire.decodeBootUninstallStartRequest(frame.payload);
            expect(command.confirm).toBe(1);
            expect(command.token).toBeGreaterThan(0);
            // the menu's own three looks at the partitions first, then the stock writer's first select fails
            if (interrupted) await control(sim.control, 'set fail_select 4');
          }
          if (starts && serialVisible) {
            expect([
              wire.TYPE['boot.uninstall'],
              wire.TYPE['device.reboot'],
              wire.TYPE['stage.begin'],
              wire.TYPE['file.write_begin'],
              wire.TYPE['file.delete'],
              wire.TYPE['file.rmdir'],
            ]).not.toContain(frame.type);
          }
          // the uninstall's job run to its end (not the setup's after the reinstall: it waits for its answer)
          if (starts && frame.type === wire.TYPE['job.status']) await jobToEnd(sim, frame, device);
        }
        return true;
      },
      async down(message) {
        for (const frame of replies.feed(message)) {
          if (!starts || frame.type !== (wire.TYPE['job.status'] | wire.REPLY)) continue;
          const reply = wire.decodeJobStatusReply(frame.payload);
          if (reply.ok && reply.fields.phase === 8) {
            await expectActive(sim, stock);
            expect(existsSync(file('xy-forever'))).toBe(false);
            expect(existsSync(file('os.ldr'))).toBe(false);
            expect(existsSync(file('bootloader.dev'))).toBe(false);
            expect(readFileSync(file(CATALOG)).equals(catalog)).toBe(true);
            expect(existsSync(file(OWN_FILE))).toBe(false);
            // A real stock reboot removes the XY Forever serial port. The simulator always runs the
            // compiled candidate, so hide the granted port until the simulated reinstall.
            serialVisible = false;
          }
        }
      },
    };
  };
  const page = await open(relay.url, true, {
    bytes: candidate,
    visible: () => serialVisible,
    ...(kept && {
      arrive: '/manage/',
      prepare: (tab: Page) =>
        tab.addInitScript((state) => sessionStorage.setItem('xyf.install', state), JSON.stringify(kept)),
    }),
  });
  await foundInstalled(page);
  return {
    sim,
    page,
    relay,
    file,
    candidate,
    stock,
    catalog,
    starts: () => starts,
    showSerial: () => {
      starts = 0;
      serialVisible = true;
    },
  };
}

async function openOffer(page: Page, action = 'Uninstall XY Forever'): Promise<Locator> {
  await press(page, action);
  const offer = page.getByRole('dialog');
  await untilPage(page, 'offer original firmware', () => offer.isVisible());
  await expect(offer).toHaveAccessibleName('Restore your OP-XY to stock?');
  await expect(page.getByRole('alertdialog')).toHaveCount(0);
  await expect(offer.getByRole('link', { name: 'Download 1.2.1 from teenage engineering' })).toHaveAttribute(
    'href',
    'https://teenage.engineering/_software/op-xy/opxy_firmware_1_2_1.tfw',
  );
  return offer;
}

async function previewUninstall(page: Page, fallback = false): Promise<void> {
  if (fallback) {
    await openOffer(page);
    await press(page, 'Continue without restoring to stock');
  } else await press(page, 'Uninstall XY Forever');
  const dialog = page.getByRole('alertdialog');
  await untilPage(page, 'restore target before uninstall', () => dialog.isVisible());
  for (const phrase of ['parked workspaces', 'disabled sound packs', 'queued uploads', 'active sound packs'])
    await expect(dialog).toContainText(phrase);
}

test('uninstalls to a verified stock partition, then installs again from the same browser', async () => {
  const { sim, page, relay, file, candidate, stock, starts, showSerial } = await installedWithOtherContent(
    verifiedBuild(found),
    false,
    null,
    { copied: true, written: true, lesson: 'over', newer: 'over' },
  );
  try {
    await nav(page, 'Device').click();
    await previewUninstall(page);
    await expect(page.getByRole('alertdialog')).toContainText('OP-XY 1.2.1 and its original factory files');
    await expect(page.getByRole('alertdialog')).toContainText('Edits and extra files');
    await expect(page.getByRole('alertdialog')).toContainText('The developer menu is switched off');
    await press(page, 'Uninstall');
    // The fake MTP endpoint has no stock-OS grant. Wait for the device job before confirming the screen.
    const failure = page.locator('[data-testid=notice][data-type=error]');
    await Promise.race([
      press(page, 'Its OS is running'),
      failure.waitFor().then(async () => {
        throw new Error(`uninstall failed: ${await failure.textContent()}`);
      }),
    ]);
    await page.waitForURL((url) => url.pathname === '/install/');
    expect(starts()).toBe(1);
    expect(await page.getByTestId('stock-restored').textContent()).toContain('running OP-XY 1.2.1');
    expect(readdirSync(sim.root).sort()).toEqual(['content', 'firmware.version', 'upgrade', 'user']);
    expect(readFileSync(file('user/project.xy'), 'utf8')).toBe('owner project');
    expect(readFileSync(file(UPGRADE)).equals(stock)).toBe(true);
    expect((await status(sim))['rw_open']).toBe(0);

    await expect(page.locator('#page-install')).toHaveAttribute('data-current', '1'); // the install starts over
    await press(page, SEEN);
    await press(page, 'Copy XY Forever');
    await stepIs(page, 3, 'now');
    expect(await reads(page)).toEqual(['os.ldr', 'os.ldr']);
    writeFileSync(file('os.ldr'), candidate); // the test's fake dev-menu MTP copy
    // The simulator always starts XY Forever: its first start (the setup) runs before the writer harness, so the page
    // finds it set up after the power cycle.
    await control(sim.control, 'power play');
    await setupDone(sim);
    await simulatedTrack5(sim, candidate);
    await control(sim.control, 'power play');
    showSerial();
    await until('the menu after the new install', () => listening(sim));
    await page.clock.runFor(LOOK_MS);
    await press(page, SKIP_NEWER);
    await press(page, 'Skip the tutorial');
    await handedOff(page);
    adopted(sim);
    expect(readFileSync(file('user/project.xy'), 'utf8')).toBe('owner project');
    expect(relay.tapErrors).toEqual([]);
  } finally {
    await page.close();
  }
});

test("an uninstall cancelled, then stopped at the boot write, keeps XY Forever, another firmware's content and the owner's files", async () => {
  const { sim, page, file, candidate, starts } = await installedWithOtherContent(verifiedBuild(found), true);
  try {
    await nav(page, 'Device').click();
    await previewUninstall(page);
    await press(page, 'Cancel');
    expect(starts()).toBe(0);
    expect(existsSync(file(OWN_FILE))).toBe(true);

    await previewUninstall(page);
    // On a slow machine the "Checking..." notice was up: a notice within 200 ms of its end is lost (src/app/notice.ts)
    await expect(page.getByTestId('notice')).toHaveCount(0);
    await press(page, 'Uninstall');
    // The page's own words, the OS named in full (the device's line reaches USB cut to 31 characters)
    await expect(page.locator('[data-testid=notice][data-type=error]')).toHaveText(
      'Uninstall failed: OP-XY 1.2.1: boot partition check failed.',
      {
        timeout: 0,
      },
    );
    await page.clock.runFor(500); // the earlier busy notice has finished leaving, the error stays
    await expect(page.getByTestId('notice')).toHaveAttribute('data-type', 'error');
    expect(starts()).toBe(1);
    await expectActive(sim, candidate);
    expect(existsSync(file('xy-forever/firmware'))).toBe(true);
    expect(readFileSync(file('user/project.xy'), 'utf8')).toBe('owner project');
  } finally {
    await page.close();
  }
});

test('an uninstall that would restore a custom firmware with a long name names it in full when it stops', async () => {
  const name = 'My long custom firmware build for the XY'; // the device's line over USB: 31 characters at most
  const { page, file } = await installedWithOtherContent(verifiedBuild(found), true, name);
  try {
    await nav(page, 'Device').click();
    await previewUninstall(page, true);
    await expect(page.getByRole('alertdialog')).toContainText(`previous OS, ${name} 0.0.8`);
    await expect(page.getByRole('alertdialog')).toContainText('won’t return it to stock');
    await press(page, 'Uninstall');
    await expect(page.locator('[data-testid=notice][data-type=error]')).toHaveText(
      `Uninstall failed: ${name} 0.0.8: boot partition check failed.`,
      {
        timeout: 0,
      },
    );
    expect(existsSync(file('xy-forever/firmware/previous'))).toBe(true);
  } finally {
    await page.close();
  }
});

test('Mac: sent, then (never granted here) Connect; the page follows the setup step by step; Skip ends the tutorial on the OP-XY', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  await control(sim.control, 'set a_slow_ms 10'); // slow enough to watch the setup's steps
  let visible = false; // te-boot and file transfer: no serial port
  const page = await open(running!.relay.url, false, { visible: () => visible });
  await stepIs(page, 1, 'now');
  await expect(page.getByRole('button', { name: 'Connect device' })).toBeVisible();
  await press(page, SEEN);
  await expect(page.getByRole('button', { name: 'Connect device' })).toHaveCount(0); // the page's own from here
  await press(page, 'Copy XY Forever');
  await stepIs(page, 3, 'now');
  expect(await reads(page)).toEqual(['os.ldr', 'os.ldr']); // upgrade and copy read-back
  await fakes(page, (f) => f.usb.leave()); // 2: leave file transfer
  await expect(step(page, 3).locator('[data-done]')).toContainText('Leave file transfer');
  await press(page, WRITTEN);
  await expect(step(page, 4)).toContainText('choose your OP-XY. It’s called “OP-XY (XY Forever)” or “OP-XY Boot”.');

  visible = true; // 5 written, switched off and on: the first start opens the menu, its port with it
  await until('the menu', () => listening(sim));
  await page.locator('#serial-connect').click(); // the chooser, from the click
  await stepIs(page, 4, 'done');
  const bar = step(page, 5).getByRole('status');
  await untilPage(page, 'the setup at work', async () =>
    /Adding firmware to the library.*\d%/.test((await bar.textContent()) ?? ''),
  );
  await stepIs(page, 5, 'work');
  await control(sim.control, 'set a_slow_ms 0'); // seen: the rest at full speed
  await tutorialOffered(page, sim);
  await press(page, 'Skip the tutorial'); // and over on the OP-XY too, before the page goes on
  await handedOff(page);
  const log = (): string => readFileSync(join(sim.root, '../sim.log'), 'utf8');
  await expect.poll(() => [...log().matchAll(/tutorial: stage (\d)/g)].map((m) => m[1]).at(-1)).toBe('0');
  adopted(sim);
  expect(existsSync(join(sim.root, 'xy-forever/settings.json'))).toBe(false); // power-on: PLAY held, as by default
  expect(await listening(sim)).toBe(true); // still in its menu: no second power cycle
  expect(await fakes(page, (f) => f.serial.chooser)).toBe(1);
  expect(await fakes(page, (f) => f.serial.xyfPorts.every((p) => p.dropped === 0))).toBe(true);
  await page.close();
});

/** Continue leads to Open-XY's own address, this site's USB port closed before the page goes. */
async function backToOpenXy(page: Page, home: string): Promise<void> {
  await page.route(/^https:\/\/(beta\.)?open-xy\.com\//, (route) =>
    route.fulfill({ contentType: 'text/html', body: '<title>Open-XY</title>' }),
  );
  await press(page, 'Configure and install Open-XY');
  await page.waitForURL(home);
  await page.goto(process.env['XYF_E2E_URL']!); // this site's storage again: what the page wrote as it left
  expect(await page.evaluate(() => localStorage.getItem('ports-open'))).toBe('0');
}

test("from Open-XY's beta: installs the canary, skips the tutorial, through a reload at each, and continues there", async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  let visible = false;
  const canary = Buffer.from(IMAGE.map((b) => b ^ 0x5a));
  const arrive = '/install/?from=open-xy-beta';
  const page = await open(running!.relay.url, false, { visible: () => visible, arrive, canary });
  const identity = page.getByTestId('release-identity');
  await expect(page.getByTestId('from')).toHaveText(
    'Once it’s installed, you’ll go back to Open-XY to pick your instruments and effects.',
  );
  await expect(page.getByRole('button', { name: 'Connect device' })).toHaveCount(0);
  await press(page, 'Install the canary build instead');
  await expect(identity).toHaveText('XY Forever 0.1.0 (canary build)');
  await page.reload(); // the choice, before the copy
  await expect(identity).toHaveText('XY Forever 0.1.0 (canary build)');
  await press(page, SEEN);
  await press(page, 'Copy XY Forever');
  await stepIs(page, 3, 'now');
  const copied = await fakes(page, (f) => [...f.usb.find('os.ldr')!.data]);
  expect(Buffer.from(copied).equals(canary)).toBe(true);
  await press(page, WRITTEN);
  await page.reload();
  await stepIs(page, 4, 'now');
  await expect(page.getByTestId('from')).toBeVisible();
  await expect(identity).toHaveText('XY Forever 0.1.0 (canary build)');
  visible = true;
  await until('the menu', () => listening(sim));
  await setupDone(sim); // connected late, the setup done: the tutorial, still offered
  await page.locator('#serial-connect').click();
  await press(page, SKIP_NEWER);
  await stepIs(page, 6, 'now');
  await expect(step(page, 6)).toContainText('This is only practice.');
  await page.evaluate(() => localStorage.setItem('xyf.granted', '1')); // Chrome remembers the port the owner chose
  await page.reload();
  await stepIs(page, 6, 'now');
  await key(sim, M1); // skip
  await page.clock.runFor(LOOK_MS);
  const dialog = page.getByTestId('installed');
  await expect(dialog).toContainText('XY Forever is installed');
  await expect(dialog).toContainText('on and connected');
  await backToOpenXy(page, 'https://beta.open-xy.com/install#connect');
  await page.close();
});

test('from Open-XY with XY Forever there already: straight to the way back, also beside the Manage pages', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  await setupDone(sim);
  await noTutorial(sim);
  const page = await open(running!.relay.url, true, { arrive: '/install/?from=open-xy' });
  const dialog = page.getByTestId('ready');
  await expect(dialog).toContainText('XY Forever is already installed');
  await press(page, 'Manage device with XY Forever');
  await foundInstalled(page);
  await expect(page.getByRole('button', { name: 'Back to Open-XY' })).toBeVisible();
  await page.goto(`${process.env['XYF_E2E_URL']}install/?from=open-xy`); // sent here again: found without a click
  await expect(dialog).toBeVisible();
  await backToOpenXy(page, 'https://open-xy.com/#connect');
  await page.close();
});

test('the OP-XY open in another tab: Install and the connect dialog say so, and go on once it is closed there', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  await setupDone(sim);
  await noTutorial(sim);
  const page = await open(running!.relay.url, false, { arrive: '/install/' });
  await fakes(page, (f) => (f.serial.takenElsewhere = true));
  await press(page, 'Connect device');
  await press(page, 'Find my OP-XY');
  await page.clock.runFor(500); // its second try
  await expect(page.locator('#page-install').getByTestId('in-use')).toHaveText(
    'Your OP-XY is in use in another tab or app. Close it there: this page then goes on by itself.',
  );
  await page.keyboard.press('Escape');
  await expect(page.locator('[data-problem]')).toHaveCount(0);
  await page.getByRole('link', { name: 'XY Forever' }).first().click();
  await press(page, 'Connect device');
  await page.clock.runFor(500);
  const dialog = page.getByRole('dialog', { name: 'Your OP-XY is in use in another tab or app' });
  await expect(dialog).toContainText('Close it there. This page then connects by itself.');
  expect(await fakes(page, (f) => f.serial.chooser)).toBe(1);
  await fakes(page, (f) => (f.serial.takenElsewhere = false));
  await page.clock.runFor(2000); // its next look
  await foundInstalled(page);
  await page.close();
});

test('Connect device selected while the next page still loads: the connect dialog opens there', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  await setupDone(sim);
  await noTutorial(sim);
  const page = await open(running!.relay.url, false, { arrive: '/install/' });
  let load = (): void => {};
  const held = new Promise<void>((done) => (load = done));
  await page.route('**/src/pages/home.tsx*', async (route) => {
    await held;
    await route.continue();
  });
  const asked = page.waitForRequest('**/src/pages/home.tsx*');
  await page.getByRole('link', { name: 'XY Forever' }).first().click();
  await asked;
  await press(page, 'Connect device'); // Install's header still shows
  const dialog = page.getByTestId('connect');
  await expect(dialog).toBeVisible();
  load();
  await expect(page.locator('.home')).toBeVisible();
  await expect(dialog).toContainText('Connect your OP-XY');
  await page.goBack(); // to another page after the click: the dialog closes
  await expect(page.locator('#page-install')).toBeVisible();
  await expect(dialog).toHaveCount(0);
  await page.close();
});

test('the chooser closed with nothing picked: the connect dialog stays, with no error', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  await setupDone(sim);
  await noTutorial(sim);
  const page = await open(running!.relay.url, false, { arrive: '/install/' });
  await fakes(page, (f) => {
    f.serial.requestPort = () => Promise.reject(new DOMException('No port selected by the user.', 'NotFoundError'));
  });
  await page.getByRole('link', { name: 'XY Forever' }).first().click();
  await press(page, 'Connect device');
  await press(page, 'Find my OP-XY');
  await page.clock.runFor(500);
  await expect(page.getByRole('button', { name: 'Find my OP-XY' })).toBeEnabled();
  await expect(page.getByText('No port selected')).toHaveCount(0);
  await page.close();
});

test('Windows: copied by hand; with a grant from before, the page finds XY Forever by itself (no click), follows the setup and the tutorial until STOP', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  let visible = false;
  const page = await open(running!.relay.url, true, {
    computer: 'Windows',
    visible: () => visible,
    prepare: (tab) => tab.addInitScript(() => localStorage.setItem('xyf.granted', '1')), // this browser connected before
  });
  const download = page.waitForEvent('download');
  await press(page, SEEN);
  await press(page, 'Download os.ldr');
  await download;
  await press(page, 'I copied it');
  await stepIs(page, 3, 'now');
  await press(page, WRITTEN); // and no more: XY Forever answering ends the rest
  visible = true;
  await until('the menu', () => listening(sim));
  await tutorialOffered(page, sim, LOOK_MS);
  await key(sim, STOP);
  await nextLookHandsOver(page, TUTORIAL_MS);
  adopted(sim);
  await page.close();
});

test('XY Forever found mid-setup on load (a grant from before): the page goes to its setup; unplugged in the tutorial, it waits, and goes on there to its end', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  await control(sim.control, 'set a_slow_ms 10'); // slow enough to watch
  await until('the menu', () => listening(sim));
  let unplugged = false;
  running!.relay.tap = () => ({ up: (_message, toPage) => (unplugged ? (toPage.close(), false) : true) });
  const page = await open(running!.relay.url, true, { visible: () => !unplugged }); // no click: the page looks on load
  await expect(page.locator('#page-install')).toHaveAttribute('data-current', '5'); // jumped ahead from the first step
  await expect(step(page, 5).getByRole('status')).toContainText(/%/);
  await control(sim.control, 'set a_slow_ms 0');
  await tutorialOffered(page, sim);
  await press(page, 'Start');
  await lessonIs(page, 1);
  await turn(sim, 1);
  await turn(sim, 1);
  await turn(sim, 1);
  await press(page, 'Next');
  await lessonIs(page, 2);
  unplugged = true;
  await expect(page.getByTestId('trouble')).toContainText('does not answer. Connect the USB cable.');
  await expect(page.getByTestId('installed')).toHaveCount(0);
  unplugged = false;
  await page.clock.runFor(LOOK_MS);
  await expect(page.getByTestId('trouble')).toHaveCount(0);
  await key(sim, KNOB_1); // on settings still
  await expect(page.getByTestId('trouble')).toContainText('Move to firmware first.');
  await turn(sim, 1, -3);
  await key(sim, KNOB_1);
  await turn(sim, 1);
  await key(sim, KNOB_1);
  await key(sim, M1);
  await turn(sim, 1, 2);
  await key(sim, KNOB_1);
  await turn(sim, 2);
  await key(sim, KNOB_2);
  await key(sim, M1);
  await key(sim, M1);
  await key(sim, M4);
  await lessonIs(page, 8);
  await control(sim.control, 'power play');
  await until('the menu', () => listening(sim));
  await page.clock.runFor(LOOK_MS);
  await handedOff(page, true);
  adopted(sim);
  await page.close();
});

test('the tutorial: a wrong control named, all eight steps, the last over a restart and a reload', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  await setupDone(sim);
  const page = await open(running!.relay.url, true, { arrive: '/tutorial/' }); // no click: the page looks on load
  const errors: string[] = [];
  page.on('console', (message) => message.type() === 'error' && errors.push(message.text()));
  const trouble = page.getByTestId('trouble');
  await turn(sim, 2);
  await answered(page);
  await expect(trouble).toHaveCount(0); // nothing to do there yet
  await press(page, 'Start');
  await lessonIs(page, 1);
  await turn(sim, 2);
  await expect(trouble).toHaveText('That was the second knob. Use the first knob.');
  await turn(sim, 1);
  await expect(trouble).toHaveCount(0);
  await turn(sim, 1);
  await turn(sim, 1);
  await press(page, 'Next');
  await lessonIs(page, 2);
  await control(sim.control, 'knob 1 -6');
  await control(sim.control, 'advance 300');
  await key(sim, KNOB_1);
  await lessonIs(page, 3);
  await turn(sim, 1);
  await key(sim, KNOB_1);
  await lessonIs(page, 4);
  await key(sim, M1);
  await turn(sim, 1);
  await turn(sim, 1);
  await key(sim, KNOB_1);
  await lessonIs(page, 5);
  await key(sim, STOP);
  await expect(trouble).toContainText('To end the tutorial, press STOP again.');
  await turn(sim, 2); // only the answer
  await expect(trouble).toHaveCount(0);
  await turn(sim, 2);
  await key(sim, KNOB_2);
  await lessonIs(page, 6);
  await key(sim, M1);
  await key(sim, M1);
  await lessonIs(page, 7);
  await key(sim, M4);
  await lessonIs(page, 8);
  await control(sim.control, 'power plain'); // off, and on without PLAY
  await expect(page.locator('[data-task=done]')).toHaveText(['Switch off your OP-XY.']);
  await page.reload();
  await lessonIs(page, 8);
  await control(sim.control, 'power play');
  await until('the menu', () => listening(sim));
  await expect(page.locator('#page-tutorial')).toContainText('The tutorial is complete.');
  await expect(page.getByTestId('add-your-own').getByRole('link')).toHaveText([
    'Firmware',
    'Sound packs',
    /^Open-XY and mods/,
  ]);
  expect(errors).toEqual([]);
  await press(page, 'Done');
  await press(page, 'Start the tutorial'); // Settings' button: from the start
  await lessonIs(page, 0);
  await expect(page.getByRole('button', { name: 'Start', exact: true })).toBeVisible();
  await page.close();
});

test('opened on the OP-XY, the tutorial opens in the page too, from anywhere; once, and never in the middle of work', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  await setupDone(sim); // the OP-XY shows the tutorial's address
  let sent = false,
    finish = (): void => {};
  const held = new Promise<void>((resolve) => (finish = resolve)); // the upload's end, kept from the OP-XY
  running!.relay.tap = () => {
    const requests = new wire.FrameParser();
    return {
      up: async (data) => {
        if (!requests.feed(data).some((frame) => frame.type === wire.TYPE['file.write_end'])) return;
        sent = true;
        await held;
      },
    };
  };
  const shows = (): string | undefined =>
    [...readFileSync(join(sim.root, '../sim.log'), 'utf8').matchAll(/tutorial: stage (.*)/g)].at(-1)?.[1];
  const page = await open(running!.relay.url, true, { arrive: '/manage/' });
  const isAt = (path: string) => expect.poll(() => new URL(page.url()).pathname).toBe(path);
  const stays = async (path: string): Promise<void> => {
    await page.clock.runFor(3000);
    await answered(page);
    await isAt(path);
  };
  /** Device -> tutorial on the OP-XY. */
  const opens = async (): Promise<void> => {
    await turn(sim, 1, 3);
    await turn(sim, 1, -1);
    await key(sim, KNOB_1);
    await turn(sim, 1, -8);
    await turn(sim, 1, 1);
    await key(sim, KNOB_1);
    expect(shows()).toMatch(/^1 step 0/);
  };
  await isAt('/tutorial/'); // it connected while that was there
  await lessonIs(page, 0);
  await page.goBack();
  await isAt('/manage/');
  await stays('/manage/');
  await key(sim, STOP);

  await nav(page, 'Settings').click();
  await expect(page.getByTestId('settings')).toBeVisible();
  await stays('/manage/settings/');
  await opens();
  expect(shows()).toBe('1 step 0'); // the page comes: the OP-XY shows no address
  await isAt('/tutorial/');
  await press(page, 'Start');
  await lessonIs(page, 1);
  await key(sim, STOP);
  await key(sim, STOP);
  await expect(page.locator('#page-tutorial')).toContainText('The tutorial is over.');
  await opens();
  await lessonIs(page, 0); // from the start
  await page.goBack();
  await isAt('/manage/settings/');
  await key(sim, STOP);

  await nav(page, 'Files').click();
  await page.getByRole('button', { name: 'user/' }).click();
  await page
    .locator('main input[type=file]')
    .first()
    .setInputFiles({ name: 'sent.bin', mimeType: '', buffer: Buffer.alloc(3000, 7) });
  await expect.poll(() => sent).toBe(true);
  await opens();
  await isAt('/manage/files/');
  await page.clock.runFor(1500);
  await isAt('/manage/files/');
  finish();
  await isAt('/tutorial/'); // that done, the tutorial still open there
  await page.goBack();
  await key(sim, STOP);

  await page.getByRole('link', { name: 'XY Forever' }).first().click();
  await isAt('/');
  await stays('/');
  await opens();
  await isAt('/tutorial/');
  await page.close();
});

test('the tutorial with an XY Forever that is too old for it: says to update first, and Settings does not offer it', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  await setupDone(sim);
  running!.relay.tap = () => ({ down: withoutTutorial });
  const page = await open(running!.relay.url, true, { arrive: '/tutorial/' });
  await expect(page.getByTestId('too-old')).toContainText('Update XY Forever first');
  await press(page, 'Update XY Forever');
  await page.waitForURL((url) => url.pathname === '/manage/');
  await nav(page, 'Settings').click();
  await expect(page.getByTestId('settings')).toBeVisible();
  await expect(page.getByRole('button', { name: 'Start the tutorial' })).toHaveCount(0);
  await page.close();
});

/** The device's hello as an XY Forever without menu.tutorial says it (cmds). */
function withoutTutorial(frame: Buffer): void {
  const at = frame.indexOf('cmds=') + 5;
  if (at < 5) return;
  const cmds = BigInt(`0x${frame.toString('latin1', at, at + 32)}`) & ~(1n << BigInt(wire.TYPE['menu.tutorial']));
  frame.write(cmds.toString(16).padStart(32, '0'), at, 'latin1');
  frame.writeUInt32LE(wire.crc32(frame.subarray(0, -4)), frame.length - 4);
}

test('no look while the MTP copy runs; once it ends, XY Forever found mid-setup is followed; one that says nothing of its tutorial: no such step', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('stock');
  let visible = false;
  running!.relay.tap = () => ({ down: withoutTutorial });
  const page = await open(running!.relay.url, true, { visible: () => visible, protocol: '1.58' }); // the looks' timers run on demand
  await page.evaluate(() => {
    // the copy holds mid-session until released
    const w = window as unknown as {
      fakes: {
        usb: { requestDevice: (o: unknown) => Promise<{ transferOut: (...a: unknown[]) => Promise<unknown> }> };
      };
      gate: { held: Promise<void>; hold: () => void; release: () => void; open: Promise<void> };
    };
    const usb = w.fakes.usb,
      request = usb.requestDevice;
    w.gate = { held: Promise.resolve(), hold: () => {}, release: () => {}, open: Promise.resolve() };
    w.gate.open = new Promise((ok) => {
      w.gate.release = ok;
    });
    w.gate.held = new Promise((ok) => {
      w.gate.hold = ok;
    });
    usb.requestDevice = async (o) => {
      const device = await request(o),
        out = device.transferOut;
      let n = 0;
      device.transferOut = async (...a) => {
        if (n++ === 2) {
          w.gate.hold();
          await w.gate.open;
        }
        return out(...a);
      };
      return device;
    };
  });
  await press(page, SEEN);
  await press(page, 'Copy XY Forever');
  await page.evaluate(() => (window as unknown as { gate: { held: Promise<void> } }).gate.held);
  visible = true; // XY Forever's port appears mid-copy
  await until('the menu', () => listening(sim));
  await page.evaluate(() =>
    (window as unknown as { fakes: { serial: EventTarget } }).fakes.serial.dispatchEvent(new Event('connect')),
  );
  await page.clock.runFor(6_000); // the looks after a port appears (5 s); MTP's timeout is 20 s
  expect(await fakes(page, (f) => f.serial.xyfPorts.every((p) => p.opens === 0))).toBe(true);
  expect(await page.locator('#page-install').getAttribute('data-current')).toBe('2');
  await page.evaluate(() => (window as unknown as { gate: { release: () => void } }).gate.release());
  await setupDone(sim);
  await page.clock.runFor(LOOK_MS);
  await press(page, SKIP_NEWER);
  await untilPage(page, 'installed', () => page.getByTestId('installed').isVisible());
  await expect(step(page, 6)).toHaveCount(0);
  await handedOff(page);
  expect(await reads(page)).toEqual(['os.ldr', 'os.ldr']); // read back: the copy finished first
  await page.close();
});

/** An official .tfw of 1.2.6 as far as the import looks (made-up firmware, this simulator's factory file and two more),
 * on an OP-XY with the keys it is packed with. */
async function withNewerTfw(): Promise<{ sim: SimInfo; tfw: Buffer }> {
  const script = `import sys
sys.path[:0] = ['tests', '.']
import sim_base
import test_sim_firmware_held as held
files = {'op1_factory.json': ${JSON.stringify(OFFICIAL_CATALOG)}.encode()}
files.update({'samples/new%d.wav' % i: held.packs.SAMPLE + bytes([i]) for i in range(2)})
open(sys.argv[1], 'wb').write(sim_base.OTP)
sys.stdout.buffer.write(held.archive(files))`;
  mkdirSync(STATE, { recursive: true });
  const keys = join(STATE, 'otp.bin');
  const tfw = execFileSync(PYTHON, ['-c', script, keys], { cwd: REPO, maxBuffer: 1 << 26 });
  return { sim: await stockWithCatalog(['--otp', keys]), tfw };
}
/** The file dropped on the box, as the browser hands it to the page. */
const dropNewer = async (page: Page, name: string, buffer: Buffer): Promise<void> => {
  const dataTransfer = await page.evaluateHandle(
    ([file, base64]) => {
      const dropped = new DataTransfer();
      dropped.items.add(new File([Uint8Array.from(atob(base64!), (c) => c.charCodeAt(0))], file!));
      return dropped;
    },
    [name, buffer.toString('base64')],
  );
  await page.getByTestId('newer').dispatchEvent('drop', { dataTransfer });
};
const newerIs = (page: Page, state: string): Promise<void> =>
  expect(page.getByTestId('newer')).toHaveAttribute('data-state', state);
/** Sent (the bar's first tenth), and unpacked now. */
const unpacks = async (page: Page): Promise<boolean> =>
  Number(await page.getByTestId('newer').getByRole('progressbar').getAttribute('aria-valuenow')) > 10;
const NEWER_ENTRY = 'xy-forever/firmware/opxy-126/os.ldr';

test('OP-XY 1.2.6 chosen during the setup is added behind the tutorial; the bar stays when that is skipped', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const { sim, tfw } = await withNewerTfw();
  await control(sim.control, 'set a_slow_ms 10');
  await until('the menu', () => listening(sim));
  const page = await open(running!.relay.url, true);
  await newerIs(page, 'ask');
  await expect(page.getByRole('link', { name: 'Download it from teenage engineering' })).toHaveAttribute(
    'href',
    'https://teenage.engineering/_software/op-xy/opxy_firmware_1_2_6.tfw',
  );
  await dropNewer(page, 'notes.txt', Buffer.from('not a firmware'));
  await expect(page.getByTestId('newer').getByRole('alert')).toHaveText(
    'notes.txt isn’t OP-XY firmware. Choose the OP-XY 1.2.6 file.',
  );
  await newerIs(page, 'ask');
  await dropNewer(page, 'opxy_firmware_1_2_6.tfw', tfw);
  await newerIs(page, 'ready');
  await control(sim.control, 'set a_slow_ms 0');
  await setupDone(sim);
  await control(sim.control, 'set a_slow_ms 200');
  await page.clock.runFor(POLL_MS);
  await stepIs(page, 6, 'now');
  await newerIs(page, 'adding');
  await expect(page.getByTestId('newer')).toContainText('Adding OP-XY 1.2.6');
  await untilPage(page, 'the import', () => unpacks(page));
  await press(page, 'Skip the tutorial');
  await expect(page.getByRole('button', { name: 'Skip the tutorial' })).toHaveCount(0);
  await newerIs(page, 'adding');
  expect(existsSync(join(sim.root, NEWER_ENTRY))).toBe(false);
  await control(sim.control, 'set a_slow_ms 0');
  await untilPage(page, 'OP-XY 1.2.6 added', () => page.getByTestId('installed').isVisible());
  expect(existsSync(join(sim.root, NEWER_ENTRY))).toBe(true);
  adopted(sim); // the startup firmware stays
  await handedOff(page);
  const firmware = nav(page, 'Firmware');
  await expect(firmware).toHaveAccessibleName('Firmware 2 firmwares');
  await firmware.click();
  await untilPage(page, 'its row', () => page.locator('[data-firmware=opxy-126]').isVisible());
  await page.close();
});

/** The page's question how far the tutorial is, made to begin step 8: the steps before it take no time then. Whether it
 * was that question. */
function toStep8(frame: Buffer): boolean {
  if (frame[2] !== wire.TYPE['menu.tutorial']) return false;
  const begin = new Uint8Array(new Uint32Array([2, 2, 8]).buffer); // version, action, step
  frame.set(wire.encodeFrame(frame[2], frame[3]!, begin));
  return true;
}

test('a reload in step 8 while the OP-XY unpacks OP-XY 1.2.6: the step waits until that is over', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const { sim, tfw } = await withNewerTfw();
  await control(sim.control, 'set a_slow_ms 10');
  await until('the menu', () => listening(sim));
  let ends = false,
    asked = 0;
  running!.relay.tap = () => ({ up: (frame) => void (ends && toStep8(frame) && ++asked) });
  const page = await open(running!.relay.url, true, { arrive: '/install/' });
  await newerIs(page, 'ask');
  await control(sim.control, 'set a_slow_ms 0');
  await setupDone(sim);
  await control(sim.control, 'set a_slow_ms 800');
  await dropNewer(page, 'opxy_firmware_1_2_6.tfw', tfw);
  await untilPage(page, 'the import', () => unpacks(page));
  ends = true;
  await untilPage(page, 'step 8', async () => (await page.getByTestId('lesson').getAttribute('data-lesson')) === '8');
  const waits = page.getByText('Do not switch off your OP-XY before that.');
  await expect(waits).toBeVisible();
  await page.reload();
  await page.waitForSelector('html[data-fakes=ready]');
  asked = 0;
  await untilPage(page, 'the tutorial followed again', () => asked > 2); // it looked what the OP-XY has before each
  await lessonIs(page, 8);
  await expect(waits).toBeVisible();
  expect(existsSync(join(sim.root, NEWER_ENTRY))).toBe(false);
  await control(sim.control, 'set a_slow_ms 0');
  await untilPage(page, 'OP-XY 1.2.6 added', async () => (await waits.count()) === 0);
  expect(existsSync(join(sim.root, NEWER_ENTRY))).toBe(true);
  await expect(page.getByTestId('lesson')).toContainText('Switch off your OP-XY.');
  await page.close();
});

test('a release without a tutorial: OP-XY 1.2.6 chosen after the setup, stopped on the OP-XY, then added in that step', async () => {
  test.skip(why !== null, 'skipped: see the warning above');
  const { sim, tfw } = await withNewerTfw();
  await setupDone(sim);
  let visible = false;
  running!.relay.tap = () => ({ down: withoutTutorial });
  const page = await open(running!.relay.url, true, { computer: 'Windows', visible: () => visible, protocol: '1.58' });
  await expect(page.locator('[data-step]')).toHaveCount(5);
  const download = page.waitForEvent('download');
  await press(page, SEEN);
  await press(page, 'Download os.ldr');
  await download;
  await press(page, 'I copied it');
  await press(page, WRITTEN);
  visible = true;
  await page.clock.runFor(LOOK_MS);
  await newerIs(page, 'ask');
  await key(sim, STOP); // the tutorial this simulator's own build offers
  await control(sim.control, 'set a_slow_ms 200');
  const chooser = page.waitForEvent('filechooser');
  await page.getByText('I have the file', { exact: true }).click();
  await (await chooser).setFiles({ name: 'opxy_firmware_1_2_6.tfw', mimeType: '', buffer: tfw });
  await stepIs(page, 5, 'now');
  await untilPage(page, 'the import', () => unpacks(page));
  await control(sim.control, `realkey ${STOP} 1`);
  await control(sim.control, `realkey ${STOP} 0`);
  await untilPage(
    page,
    'stopped',
    async () => (await page.getByTestId('newer').getAttribute('data-state')) === 'failed',
  );
  await expect(page.getByTestId('newer').getByRole('alert')).toContainText('Stopped');
  expect(existsSync(join(sim.root, NEWER_ENTRY))).toBe(false);
  await control(sim.control, 'set a_slow_ms 0');
  await press(page, 'Try again');
  await untilPage(page, 'OP-XY 1.2.6 added', () => page.getByTestId('installed').isVisible());
  expect(existsSync(join(sim.root, NEWER_ENTRY))).toBe(true);
  await handedOff(page);
  await page.close();
});

async function emptyDevice() {
  test.skip(why !== null, 'skipped: see the warning above');
  const sim = await powerOn('missing');
  await setupDone(sim);
  await noTutorial(sim);
  const page = await open(running!.relay.url, true);
  await foundInstalled(page);
  await expect(page.locator('[data-fact=boots]')).toHaveText('XY Forever menu');
  await expect(page.getByTestId('recovery')).toHaveCount(0);
  return { page, sim };
}

test('a verified official archive queues for restart without confirming uninstall', async () => {
  const archive = found.fixtures['stock_tfw'];
  test.skip(!archive, 'original 1.2.1 .tfw not available');
  test.setTimeout(60_000);
  const { page, sim } = await emptyDevice();
  const panel = await openOffer(page);
  await panel.locator('input[type=file]').setInputFiles(archive!);
  await expect(panel).toContainText('Restart your OP-XY', { timeout: 45_000 });
  await expect(panel).toContainText('Device → Uninstall again');
  await expect(panel.getByRole('button', { name: /Continue without restoring/ })).toHaveCount(0);
  await expect(page.getByRole('alertdialog')).toHaveCount(0);
  expect(existsSync(join(sim.root, 'xy-forever/inbox/recovery-121.tfw'))).toBe(true);
  await press(page, 'Done');
  await expect(page.locator('[data-fact=boots]')).toHaveText('OP-XY 1.2.1'); // the library's first firmware
  await page.close();
});

test('an empty library allows use without recovery, rejects wrong files and accepts an OS backup later', async () => {
  const { page, sim } = await emptyDevice();
  const panel = await openOffer(page);
  await expect(panel).toContainText('provide it before you can uninstall');
  await expect(panel.getByRole('button', { name: 'Try again' })).toHaveCount(0);
  await expect(panel.getByRole('button', { name: /Continue without restoring/ })).toHaveCount(0);
  await press(page, 'Cancel');
  await expect(page.getByRole('dialog')).toHaveCount(0);
  await openOffer(page);
  const picker = panel.locator('input[type=file]');
  await picker.setInputFiles({ name: 'wrong.tfw', mimeType: 'application/octet-stream', buffer: IMAGE });
  await expect(panel).toContainText('Nothing was sent');
  expect(existsSync(join(sim.root, 'xy-forever/inbox/recovery-121.tfw'))).toBe(false);
  const stock = readFileSync(found.fixtures['stock_os_ldr']!);
  await picker.setInputFiles({ name: 'backup.ldr', mimeType: 'application/octet-stream', buffer: stock });
  await untilPage(page, 'backup verified', () => panel.getByText(/OS 1.2.1 saved/).isVisible());
  await expect(panel).toContainText('original factory files');
  await expect(page.getByRole('alertdialog')).toHaveCount(0);
  expect(readFileSync(join(sim.root, 'xy-forever/recovery/os.ldr')).equals(stock)).toBe(true);
  await openOffer(page, 'Review uninstall');
  await expect(panel.getByRole('button', { name: 'Continue without restoring to stock' })).toBeVisible();
  await press(page, 'Continue without restoring to stock');
  const dialog = page.getByRole('alertdialog');
  await expect(dialog).toContainText('without a verified factory set');
  await page.setViewportSize({ width: 850, height: 475 });
  await dialog.evaluate((e) => {
    e.scrollTop = e.scrollHeight;
  });
  await expect(dialog.getByRole('button', { name: 'Cancel' })).toBeInViewport({ ratio: 1 });
  await expect(dialog.getByRole('button', { name: 'Uninstall' })).toBeInViewport({ ratio: 1 });
  await press(page, 'Cancel');
  await page.close();
});
