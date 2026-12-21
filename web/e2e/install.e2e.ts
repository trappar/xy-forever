// The Install page's live checklist (#178, #283) in the system Chrome (headless): its ticks, the stall help, every
// refusal and guidance branch and the copy, against fake te-boot MIDI and a fake dev-menu MTP device
// (test/fake-devices.ts, installed over navigator.requestMIDIAccess and navigator.usb before the page uses them), with
// the browser's platform set to the computer under test. No simulator and no real device: Web Serial and WebUSB are
// switched off in Chrome. The release pin and image are test ones, served in place of release.json and release/os.ldr.
// The page never reads the stock os.ldr (XY Forever adopts it on the device: install-sim.e2e.ts), so a stand-in file
// is enough. The page's timers run on Playwright's clock.
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { expect, test } from './cpu.ts';
import type { Browser, Page, Locator } from '@playwright/test';

const IMAGE = Buffer.from(Uint8Array.from({ length: 70_000 }, (_, i) => (i * 31 + 7) & 0xff));
const SHA = createHash('sha256').update(IMAGE).digest('hex');
const PIN = { schema: 1, version: '0.1.0', image: SHA.slice(0, 8), sha256: SHA, bytes: IMAGE.length };
const CANARY_IMAGE = Buffer.from(IMAGE.map((b) => b ^ 0x5a));
const CANARY_SHA = createHash('sha256').update(CANARY_IMAGE).digest('hex');
const CANARY = {
  ...PIN,
  image: CANARY_SHA.slice(0, 8),
  sha256: CANARY_SHA,
  channel: 'canary',
  commit: '0123456789abcdef0123456789abcdef01234567',
  date: '2026-11-23T10:00:00Z',
};
const PREVIEW = { ...CANARY, channel: 'preview' };
const OK_121 = 'mode:bootloader;product:OP-XY;serial:X1;bl_version:1000.0.20+0;os_version:1.2.1+0';
const STOCK = 'upgrade/firmware/blackfin/bin/os.ldr';
const STOCK_SIZE = 'size:2373336'; // a stand-in of the stock 1.2.1 size: the page never reads it

let browser: Browser | undefined; // the project's Chrome (playwright.config.ts: no real Web Serial or WebUSB)
test.beforeAll(({ browser: projectBrowser }) => {
  browser = projectBrowser;
});

/** The app on a Mac or Windows with fake devices: te-boot answering with fields, an MTP device holding files (path ->
 * size:N or text); with canary, the site also offers the test canary (canary/release.json and canary/os.ldr). */
async function open(
  computer: 'Mac' | 'Windows',
  fields = OK_121,
  files: Record<string, string> = { [STOCK]: STOCK_SIZE },
  free = 64 * 1024 * 1024,
  offered: false | 'canary' | 'preview' = false,
): Promise<Page> {
  const base = process.env['XYF_E2E_URL']!; // the run's dev server (playwright.config.ts webServer)
  const page = await browser!.newPage({ acceptDownloads: true });
  await page.clock.install();
  await page.route('**/src/install/release.json*', (route) =>
    route.fulfill({ contentType: 'text/javascript', body: `export default ${JSON.stringify(PIN)};` }),
  );
  await page.route('**/release/os.ldr', (route) =>
    route.fulfill({ contentType: 'application/octet-stream', body: IMAGE }),
  );
  if (offered) {
    await page.route('**/canary/release.json', (route) =>
      route.fulfill({ json: offered === 'preview' ? PREVIEW : CANARY }),
    );
    await page.route('**/canary/os.ldr', (route) =>
      route.fulfill({ contentType: 'application/octet-stream', body: CANARY_IMAGE }),
    );
  } else {
    // A local preview (mise run web) may have staged a real Canary in public/.
    await page.route('**/canary/release.json', (route) => route.fulfill({ status: 404 }));
  }
  await page.goto(`${base}manage/`); // no install checklist yet: it starts with the fakes in place (the Install click)
  await page.getByRole('link', { name: 'Install XY Forever' }).waitFor(); // its look done before the fakes
  await page.addScriptTag({
    type: 'module',
    content: `
    import { FakeMidi, FakeUsb } from '/test/fake-devices.ts';
    const fields = Object.fromEntries(${JSON.stringify(fields)}.split(';').map((kv) => kv.split(':')));
    const files = {};
    for (const [path, source] of Object.entries(${JSON.stringify(files)}))
      files[path] = source.startsWith('size:') ? new Uint8Array(Number(source.slice(5))) : new TextEncoder().encode(source);
    const midi = new FakeMidi(fields), usb = new FakeUsb(files, ${free});
    Object.defineProperty(navigator, 'requestMIDIAccess', { value: midi.requestMIDIAccess, configurable: true });
    Object.defineProperty(navigator, 'usb', { value: usb, configurable: true });
    Object.defineProperty(navigator, 'userAgentData', {
      value: { platform: ${JSON.stringify(computer === 'Mac' ? 'macOS' : 'Windows')} }, configurable: true });
    window.fakes = { midi, usb };
    document.body.dataset.fakes = 'ready';`,
  });
  await page.waitForSelector('body[data-fakes=ready]');
  await page.getByRole('link', { name: 'Install XY Forever' }).click();
  await page.locator('#page-install').waitFor();
  return page;
}

const step = (page: Page, n: number): Locator => page.locator(`[data-step="${n}"]`);
/** Once the step shows that state (done, now, work, bad, todo): a locator check, it waits for the page. */
const stepIs = (page: Page, n: number, state: string): Promise<void> =>
  expect(step(page, n)).toHaveAttribute('data-state', state);
const press = (page: Page, name: string | RegExp): Promise<void> =>
  page.getByRole('button', { name, exact: typeof name === 'string' }).click();
/** Opens "I don't see 3. dev menu", which switches the dev menu on. */
const devMenuHelp = (page: Page): Promise<void> => page.getByTestId('dev-menu-help').locator('summary').click();
type Fakes = {
  midi: { sent: { type: number; payload: Uint8Array }[] };
  usb: {
    find: (p: string) => { data: Uint8Array } | undefined;
    reads: string[];
    requested: number;
    held: boolean;
    leave(): void;
  };
};
/** Runs read on the page's fakes (read is sent as source: no closures). */
const fakes = <T>(page: Page, read: (f: Fakes) => T): Promise<T> =>
  page.evaluate(`(${read.toString()})(window.fakes)`) as Promise<T>;
const sent = (page: Page): Promise<number[]> => fakes(page, (f) => f.midi.sent.map((x) => x.type));

test('Mac: ticks as it happens (the copy and its read-back, leaving file transfer); its help opens on a stall', async () => {
  const page = await open('Mac');
  await stepIs(page, 1, 'now');
  await stepIs(page, 2, 'todo');
  expect(await step(page, 1).textContent()).toContain('Open file transfer (Mac).');
  const help = step(page, 1).getByTestId('stall-help');
  await expect(help).toHaveJSProperty('open', false);
  await page.clock.fastForward(21_000); // 20 s on one step: its help opens by itself
  await expect(help).toHaveJSProperty('open', true);
  expect(await help.textContent()).toContain('The copy keeps failing?');

  await press(page, 'Send XY Forever');
  await stepIs(page, 1, 'done');
  await stepIs(page, 2, 'now');
  expect(await step(page, 1).textContent()).toContain('Copied and read back');
  expect(
    await step(page, 2)
      .getByTestId('stall-help')
      .evaluate((d) => (d as HTMLDetailsElement).open),
  ).toBe(false);
  const stuck = step(page, 2).getByTestId('stuck-help'); // the write's own help: closed until asked
  await expect(stuck).toHaveJSProperty('open', false);
  await stuck.locator('summary').click();
  await expect(stuck).toContainText('Don’t open file transfer this time');
  const copy = await fakes(page, (f) => ({ copied: [...f.usb.find('os.ldr')!.data], reads: f.usb.reads }));
  expect(Buffer.from(copy.copied).equals(IMAGE)).toBe(true);
  expect(copy.reads).toEqual(['os.ldr']); // our copy read back; the stock file never
  expect(await sent(page)).toEqual([]); // the dev menu was there: no MIDI at all

  const left = step(page, 2).locator('[data-tick]', { hasText: 'Left file transfer' });
  await expect(left).toHaveAttribute('data-tick', 'open');
  await fakes(page, (f) => f.usb.leave()); // 2 pressed: WebUSB's disconnect
  await expect(left).toHaveAttribute('data-tick', 'done');
  const written = step(page, 2).locator('[data-tick]', { hasText: 'Written and started' });
  expect(await written.getAttribute('data-tick')).toBe('open'); // only XY Forever answering ticks it
  expect(await step(page, 2).textContent()).toContain('Leave file transfer.');

  await page.reload(); // the copy is kept
  await stepIs(page, 1, 'done');
  await stepIs(page, 2, 'now');
  await page.close();
});

test('Mac: Field Kit holding USB is an error on Send; a missing stock file and low storage stop the copy', async () => {
  let page = await open('Mac');
  await fakes(page, (f) => (f.usb.held = true));
  await press(page, 'Send XY Forever');
  await stepIs(page, 1, 'bad');
  expect(await step(page, 1).getByRole('alert').textContent()).toMatch(
    /Another app is using your OP-XY.*Quit Field Kit, OpenMTP or Android File Transfer.*Nothing was copied/,
  );
  await press(page, 'OK');
  await fakes(page, (f) => (f.usb.held = false));
  await press(page, 'Send XY Forever'); // again, Field Kit quit
  await stepIs(page, 1, 'done');
  await page.close();

  page = await open('Mac', OK_121, { 'content/op1_factory.json': '{}' });
  await press(page, 'Send XY Forever');
  await stepIs(page, 1, 'bad');
  expect(await page.locator('[data-problem=reinstall]').textContent()).toContain('factory reset');
  expect(await page.getByRole('link', { name: /Download official OS 1\.2\.1/ }).getAttribute('href')).toBe(
    'https://teenage.engineering/_software/op-xy/opxy_firmware_1_2_1.tfw',
  );
  await page.close();

  page = await open('Mac', OK_121, { [STOCK]: STOCK_SIZE }, 1024 * 1024);
  await press(page, 'Send XY Forever');
  await expect(page.locator('[data-problem=space]')).toContainText('Not enough free storage');
  await expect(page.locator('[data-problem=space]')).toContainText('1.0 MiB free');
  expect(await fakes(page, (f) => f.usb.find('os.ldr') ?? null)).toBeNull();
  await page.close();
});

test('"I don\'t see 3. dev menu" is the only way to MIDI: switches it on (never off), refuses 1.2.5, guides an older OS', async () => {
  let page = await open('Mac');
  expect(await sent(page)).toEqual([]);
  await devMenuHelp(page);
  await expect(page.getByTestId('dev-menu')).toContainText('Press 8, then 8 again');
  const types = await sent(page);
  expect([types[0], types.at(-1)]).toEqual([0x09, 0xac]);
  expect(await fakes(page, (f) => [...f.midi.sent.at(-1)!.payload.slice(-2)])).toEqual([0xba, 0xa7]); // on, never off
  expect(await page.locator('a[href*="bagofwaffles.github.io"]').count()).toBe(0); // the hosted Ferret can switch it off
  await page.close();

  page = await open('Mac', 'mode:bootloader;product:OP-XY;serial:X1;bl_version:1000.0.23+0;os_version:1.2.5+0');
  await devMenuHelp(page);
  await expect(page.locator('[data-problem=refuse]')).toContainText('1.2.5 bootloader');
  expect(await sent(page)).toEqual([0x09]); // nothing but the identity request
  await page.close();

  page = await open('Windows', 'mode:bootloader;product:OP-XY;serial:X1;bl_version:1000.0.20+0;os_version:1.1.33+0');
  await devMenuHelp(page);
  await expect(page.locator('[data-problem=update]')).toContainText('older than 1.2.1');
  expect(await page.locator('[data-problem=update] [data-official]').textContent()).toContain('Never install 1.2.5');
  await page.close();
});

test('Windows: the owner checks the stock file in File Explorer, then copies the downloaded os.ldr; no WebUSB', async () => {
  let page = await open('Windows');
  const first = (await step(page, 1).textContent()) ?? '';
  expect(first).toContain('Open file transfer (Windows).');
  expect(first).toContain('upgrade › firmware › blackfin › bin › os.ldr is there, about 2,318 KB');
  await page.getByRole('button', { name: "It's missing or another size" }).click();
  await expect(page.locator('[data-problem=reinstall]')).toContainText('missing or not the size');
  await page.close();

  page = await open('Windows');
  expect(await page.getByTestId('channel').count()).toBe(0); // no canary on this site: Stable only
  expect(await page.getByTestId('release-identity').textContent()).toBe('XY Forever 0.1.0');
  expect(await page.getByTestId('release-identity').getAttribute('data-image')).toBe(PIN.image);
  await expect(page.getByRole('button', { name: 'I copied it' })).toBeDisabled(); // the download first
  const download = page.waitForEvent('download');
  await press(page, 'Download os.ldr');
  const file = await download;
  await expect(step(page, 1)).toContainText('about 69 KB');
  expect(file.suggestedFilename()).toBe('os.ldr');
  expect(readFileSync((await file.path())!).equals(IMAGE)).toBe(true);
  await press(page, 'I copied it');
  await stepIs(page, 1, 'done');
  expect(await step(page, 1).textContent()).toContain('Copiedyou said so');
  expect(await step(page, 2).locator('[data-tick]').count()).toBe(1); // no "left file transfer": Explorer copied
  expect(await fakes(page, (f) => f.usb.requested)).toBe(0); // no WebUSB on Windows
  await page.close();
});

test('installs the canary when chosen, and keeps it over a reload and a newer deploy', async () => {
  const page = await open('Windows', OK_121, {}, undefined, 'canary');
  const identity = page.getByTestId('release-identity');
  await expect(identity).toHaveAttribute('data-image', PIN.image); // Stable by default
  await press(page, 'Canary');
  await expect(identity).toHaveAttribute('data-image', CANARY.image);
  await expect(page.getByText('Experimental', { exact: true })).toBeVisible();
  await page.unroute('**/canary/release.json'); // a deploy without that canary: the install keeps its image
  await page.route('**/canary/release.json', (route) => route.fulfill({ json: { ...CANARY, commit: 'f'.repeat(40) } }));
  await page.reload();
  await expect(identity).toHaveAttribute('data-image', CANARY.image);
  const download = page.waitForEvent('download');
  await press(page, 'Download os.ldr');
  expect(readFileSync((await (await download).path())!).equals(CANARY_IMAGE)).toBe(true);
  await page.close();
});

test('selects the preview build by default on preview deployments, and lets the user switch to Stable', async () => {
  const page = await open('Windows', OK_121, {}, undefined, 'preview');
  const identity = page.getByTestId('release-identity');
  await expect(identity).toHaveAttribute('data-image', PREVIEW.image); // Preview by default
  await expect(page.getByRole('button', { name: 'Preview', exact: true })).toHaveAttribute('aria-pressed', 'true');
  await expect(page.getByText('Preview build', { exact: true })).toBeVisible();
  const previewDownload = page.waitForEvent('download');
  await press(page, 'Download os.ldr');
  expect(readFileSync((await (await previewDownload).path())!).equals(CANARY_IMAGE)).toBe(true);

  await press(page, 'Stable');
  await expect(identity).toHaveAttribute('data-image', PIN.image);
  await expect(page.getByRole('button', { name: 'Stable', exact: true })).toHaveAttribute('aria-pressed', 'true');
  await page.reload(); // explicit Stable choice survives reload
  await expect(identity).toHaveAttribute('data-image', PIN.image);
  const stableDownload = page.waitForEvent('download');
  await press(page, 'Download os.ldr');
  expect(readFileSync((await (await stableDownload).path())!).equals(IMAGE)).toBe(true);
  await page.close();
});

test('the earlier per-stage links lead to the one page', async () => {
  const page = await browser!.newPage();
  await page.goto(`${process.env['XYF_E2E_URL']!}install/transfer/`);
  await page.waitForURL((url) => url.pathname === '/install/');
  await page.locator('#page-install').waitFor();
  await page.close();
});
