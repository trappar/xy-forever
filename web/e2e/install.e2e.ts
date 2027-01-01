// The Install page's live checklist in the system Chrome (headless): its steps, their help, every
// refusal and guidance branch and the copy, against fake te-boot MIDI and a fake dev-menu MTP device
// (test/fake-devices.ts, installed over navigator.requestMIDIAccess and navigator.usb before the page uses them), with
// the browser's platform set to the computer under test. No simulator and no real device: Web Serial and WebUSB are
// switched off in Chrome. The release pin and image are test ones, served in place of release.json and release/os.ldr.
// Fake upgrade bytes have the right size but the wrong hash. The page's timers run on Playwright's clock.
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
  protocol: '1.62',
  channel: 'canary',
  commit: '0123456789abcdef0123456789abcdef01234567',
  date: '2026-11-23T10:00:00Z',
};
const PREVIEW = { ...CANARY, channel: 'preview' };
const OK_121 = 'mode:bootloader;product:OP-XY;serial:X1;bl_version:1000.0.20+0;os_version:1.2.1+0';
const STOCK = 'upgrade/firmware/blackfin/bin/os.ldr';
const STOCK_SIZE = 'size:2373336'; // a stand-in of the stock 1.2.1 size: wrong hash

let browser: Browser | undefined; // the project's Chrome (playwright.config.ts: no real Web Serial or WebUSB)
test.beforeAll(({ browser: projectBrowser }) => {
  browser = projectBrowser;
});

/** The app on a Mac or Windows with fake devices: te-boot answering with fields, an MTP device holding files (path ->
 * size:N or text); with canary, the site also offers the test canary (canary/release.json and canary/os.ldr). midi: blocked is a
 * denied permission. */
async function open(
  computer: 'Mac' | 'Windows',
  fields = OK_121,
  files: Record<string, string> = { [STOCK]: STOCK_SIZE },
  free = 64 * 1024 * 1024,
  offered: false | 'canary' | 'preview' = false,
  midi: 'there' | 'blocked' | 'missing' = 'there',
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
  await page.goto(base); // Home: no install checklist yet: it starts with the fakes in place (the Install click)
  const install = page.getByRole('link', { name: 'Install XY Forever' }).first();
  await install.waitFor(); // its look done before the fakes
  await page.addScriptTag({
    type: 'module',
    content: `
    import { FakeMidi, FakeUsb } from '/test/fake-devices.ts';
    const fields = Object.fromEntries(${JSON.stringify(fields)}.split(';').map((kv) => kv.split(':')));
    const files = {};
    for (const [path, source] of Object.entries(${JSON.stringify(files)}))
      files[path] = source.startsWith('size:') ? new Uint8Array(Number(source.slice(5))) : new TextEncoder().encode(source);
    const midi = new FakeMidi(fields), usb = new FakeUsb(files, ${free});
    const access = {
      there: midi.requestMIDIAccess,
      blocked: async () => { throw new DOMException('denied', 'NotAllowedError'); },
      missing: undefined,
    }[${JSON.stringify(midi)}];
    Object.defineProperty(navigator, 'requestMIDIAccess', { value: access, configurable: true });
    Object.defineProperty(navigator, 'usb', { value: usb, configurable: true });
    Object.defineProperty(navigator, 'userAgentData', {
      value: { platform: ${JSON.stringify(computer === 'Mac' ? 'macOS' : 'Windows')} }, configurable: true });
    window.fakes = { midi, usb };
    document.body.dataset.fakes = 'ready';`,
  });
  await page.waitForSelector('body[data-fakes=ready]');
  await install.click();
  await page.locator('#page-install').waitFor();
  return page;
}

const step = (page: Page, n: number): Locator => page.locator(`[data-step="${n}"]`);
/** Once the step shows that state (done, now, work, bad, todo): a locator check, it waits for the page. */
const stepIs = (page: Page, n: number, state: string): Promise<void> =>
  expect(step(page, n)).toHaveAttribute('data-state', state);
/** The OP-XY's buttons drawn there, by the names a screen reader says. */
const buttons = (where: Locator): Promise<(string | null)[]> =>
  where.locator('svg[data-button]').evaluateAll((all) => all.map((one) => one.getAttribute('aria-label')));
const press = (page: Page, name: string | RegExp): Promise<void> =>
  page.getByRole('button', { name, exact: typeof name === 'string' }).click();
/** Step 1's buttons: the dev menu switched on from the page, and its owner seeing it in te-boot's list. */
const SWITCH_ON = 'Switch on the dev menu',
  SEEN = /^I (already )?see “3\. dev menu”$/;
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

test('Mac: ticks as it happens (the copy and its read-back, leaving file transfer); a step shows only its title but the current one', async () => {
  const page = await open('Mac');
  await stepIs(page, 1, 'now');
  await stepIs(page, 2, 'todo');
  await press(page, SEEN); // already in the list: straight on
  await stepIs(page, 1, 'done');
  await stepIs(page, 2, 'now');
  await stepIs(page, 3, 'todo');
  await expect(page.locator('[data-step]')).toHaveCount(5); // this release has no tutorial
  const text = await step(page, 2).textContent();
  expect(text).toContain('Open file transfer (Mac).');
  expect(text).not.toContain('Switch your OP-XY off.'); // it is at the list already
  const help = step(page, 2).getByTestId('help');
  await expect(help).toHaveJSProperty('open', false); // closed until asked
  await help.locator('summary').click();
  await expect(help).toContainText('Quit Field Kit');

  await press(page, 'Copy XY Forever');
  await stepIs(page, 2, 'done');
  await stepIs(page, 3, 'now');
  for (const n of [1, 2, 4, 5]) await expect(step(page, n).locator('li, p, button, details')).toHaveCount(0);
  const copy = await fakes(page, (f) => ({ copied: [...f.usb.find('os.ldr')!.data], reads: f.usb.reads }));
  expect(Buffer.from(copy.copied).equals(IMAGE)).toBe(true);
  expect(copy.reads).toEqual(['os.ldr', 'os.ldr']); // upgrade and copy read-back
  expect(await sent(page)).toEqual([]); // the dev menu was there: no MIDI at all

  const left = step(page, 3).locator('[data-done]');
  await expect(left).toHaveCount(0);
  await fakes(page, (f) => f.usb.leave()); // 2 pressed: WebUSB's disconnect
  await expect(left).toContainText('Leave file transfer.');

  await press(page, 'It’s stuck'); // TE Boot froze: once more without file transfer
  expect(await buttons(step(page, 3).locator('[data-done]'))).toEqual(['track button 2', 'track button 5']);
  await page.reload(); // the copy is kept, and that it was stuck
  await stepIs(page, 2, 'done');
  await stepIs(page, 3, 'now');
  expect(await buttons(page.getByTestId('stuck'))).toEqual(['COM', 'track button 3', 'track button 5']);
  await expect(page.getByTestId('stuck')).toContainText('Don’t open file transfer this time.');
  await expect(step(page, 3).getByRole('button')).toHaveText(['It says “firmware written ok!”', 'Copy it again']);

  await press(page, 'Copy it again'); // not the dev menu again; the OP-XY has left its list
  await stepIs(page, 1, 'done');
  await stepIs(page, 2, 'now');
  await expect(step(page, 2)).toContainText('Switch your OP-XY off.');
  await page.close();
});

test('Mac: Field Kit holding USB is an error on Copy; low storage stops the copy, missing stock does not', async () => {
  let page = await open('Mac');
  await fakes(page, (f) => (f.usb.held = true));
  await press(page, SEEN);
  await press(page, 'Copy XY Forever');
  await stepIs(page, 2, 'bad');
  expect(await step(page, 2).getByRole('alert').textContent()).toMatch(
    /Another app is using your OP-XY.*Quit Field Kit, OpenMTP or Android File Transfer.*Nothing was copied/,
  );
  await press(page, 'OK');
  await fakes(page, (f) => (f.usb.held = false));
  await press(page, 'Copy XY Forever'); // again, Field Kit quit
  await stepIs(page, 2, 'done');
  await page.close();

  page = await open('Mac', OK_121, { 'content/op1_factory.json': '{}' });
  await press(page, SEEN);
  await press(page, 'Copy XY Forever');
  await stepIs(page, 3, 'now');
  await page.close();

  page = await open('Mac', OK_121, { [STOCK]: STOCK_SIZE }, 1024 * 1024);
  await press(page, SEEN);
  await press(page, 'Copy XY Forever');
  await expect(page.locator('[data-problem=space]')).toContainText('Not enough free storage');
  await expect(page.locator('[data-problem=space]')).toContainText('1.0 MiB free');
  expect(await fakes(page, (f) => f.usb.find('os.ldr') ?? null)).toBeNull();
  await page.close();
});

test('the write, then the restart and connecting in one step; the way back to the write', async () => {
  const page = await open('Mac');
  await press(page, SEEN);
  await press(page, 'Copy XY Forever');
  await stepIs(page, 3, 'now');
  expect(await buttons(step(page, 3))).toEqual(['track button 2', 'track button 5']);
  await press(page, 'It says “firmware written ok!”');
  await stepIs(page, 3, 'done');
  await stepIs(page, 4, 'now');
  await page.reload();
  await stepIs(page, 4, 'now');
  await stepIs(page, 5, 'todo');
  await expect(step(page, 4)).toContainText('Don’t hold any key.');

  await step(page, 4).getByTestId('help').locator('summary').click(); // the usual OS started: maybe never written
  await press(page, 'go back to step 3');
  await stepIs(page, 3, 'now');
  expect(await buttons(step(page, 3))).toEqual(['COM', 'track button 3', 'track button 5']); // no file transfer to leave
  await page.close();
});

test('a new OP-XY: the page switches the dev menu on (never off), the owner redraws the list and goes on; kept over a reload', async () => {
  const page = await open('Mac');
  await stepIs(page, 1, 'now');
  await expect(step(page, 1)).toContainText('TE Boot appears.');
  expect(await sent(page)).toEqual([]); // no MIDI unasked
  await press(page, SWITCH_ON);
  await expect(page.getByTestId('dev-menu')).toContainText('Now refresh TE Boot');
  expect(await buttons(page.getByTestId('dev-menu'))).toEqual(['track button 8']);
  await expect(page.getByTestId('dev-menu')).toContainText('Press track button 8 two times.');
  await expect(step(page, 1).locator('[data-done]')).toHaveCount(3); // what is done stays, ticked
  const types = await sent(page);
  expect([types[0], types.at(-1)]).toEqual([0x09, 0xac]);
  expect(await fakes(page, (f) => [...f.midi.sent.at(-1)!.payload.slice(-2)])).toEqual([0xba, 0xa7]); // on, never off
  expect(await page.locator('a[href*="bagofwaffles.github.io"]').count()).toBe(0); // the hosted Ferret can switch it off
  await press(page, 'It’s not there'); // back to the switch
  await press(page, SWITCH_ON);
  await expect(page.getByTestId('dev-menu')).toBeVisible();

  await page.reload(); // the OP-XY is still at its list
  await expect(page.getByTestId('dev-menu')).toBeVisible();
  await press(page, SEEN);
  await stepIs(page, 1, 'done');
  await stepIs(page, 2, 'now');
  await page.reload();
  await stepIs(page, 2, 'now');
  await step(page, 2).getByTestId('help').locator('summary').click();
  await press(page, 'Go back to step 1'); // not in the list after all
  await stepIs(page, 1, 'now');
  await stepIs(page, 2, 'todo');
  await page.close();
});

test('the dev menu step refuses a 1.2.5 bootloader, guides an older OS, and says when MIDI is blocked or missing', async () => {
  let page = await open('Mac', 'mode:bootloader;product:OP-XY;serial:X1;bl_version:1000.0.23+0;os_version:1.2.5+0');
  await press(page, SWITCH_ON);
  await stepIs(page, 1, 'bad');
  await expect(step(page, 1).locator('[data-problem=refuse]')).toContainText('1.2.5 bootloader');
  expect(await sent(page)).toEqual([0x09]); // nothing but the identity request
  await expect(page.getByRole('button', { name: SEEN })).toHaveCount(0); // no way on
  await press(page, 'Start again');
  await stepIs(page, 1, 'now');
  await page.close();

  page = await open('Windows', 'mode:bootloader;product:OP-XY;serial:X1;bl_version:1000.0.20+0;os_version:1.1.33+0');
  await press(page, SWITCH_ON);
  await expect(page.locator('[data-problem=update]')).toContainText('older than 1.2.1');
  await expect(page.locator('[data-problem=update]')).toContainText('installed with TE Boot cannot be undone');
  await expect(page.locator('[data-problem=update] [data-official] a')).toHaveAttribute('href', /1_2_1\.tfw$/);
  await page.close();

  page = await open('Mac', OK_121, undefined, undefined, false, 'blocked');
  await press(page, SWITCH_ON);
  await expect(step(page, 1).getByRole('alert')).toContainText('Your browser blocked MIDI');
  await page.close();

  page = await open('Mac', OK_121, undefined, undefined, false, 'missing');
  await expect(step(page, 1)).toContainText('This browser can’t switch it on');
  await expect(page.getByRole('button', { name: SWITCH_ON })).toHaveCount(0);
  await press(page, SEEN); // who has the dev menu can still go on
  await stepIs(page, 2, 'now');
  await page.close();
});

test('Windows: the owner copies the downloaded os.ldr in File Explorer; no WebUSB', async () => {
  const page = await open('Windows');
  expect(await page.getByTestId('channel').count()).toBe(0); // no canary on this site: Stable only
  expect(await page.getByTestId('release-identity').textContent()).toBe('XY Forever 0.1.0');
  expect(await page.getByTestId('release-identity').getAttribute('data-image')).toBe(PIN.image);
  await press(page, SEEN);
  await expect(page.getByRole('button', { name: 'I copied it' })).toBeDisabled(); // the download first
  const download = page.waitForEvent('download');
  await press(page, 'Download os.ldr');
  const file = await download;
  await expect(step(page, 2)).toContainText('Open file transfer (Windows).');
  await expect(step(page, 2)).toContainText('Rename it to previous-os.ldr first');
  await expect(step(page, 2)).toContainText('about 69 KB');
  expect(file.suggestedFilename()).toBe('os.ldr');
  expect(readFileSync((await file.path())!).equals(IMAGE)).toBe(true);
  await press(page, 'I copied it');
  await stepIs(page, 2, 'done');
  expect(await step(page, 3).locator('[data-done]').count()).toBe(0); // no "left file transfer": Explorer copied
  expect(await fakes(page, (f) => f.usb.requested)).toBe(0); // no WebUSB on Windows
  await page.close();
});

test('installs the canary when chosen, and keeps it over a reload and a newer deploy', async () => {
  const page = await open('Windows', OK_121, {}, undefined, 'canary');
  const identity = page.getByTestId('release-identity');
  await expect(identity).toHaveAttribute('data-image', PIN.image); // Stable by default
  await expect(page.locator('[data-step]')).toHaveCount(5);
  await press(page, 'Install the canary build instead');
  await expect(page.locator('[data-step]')).toHaveCount(6); // it has the tutorial
  await expect(identity).toHaveAttribute('data-image', CANARY.image);
  await expect(identity).toHaveText('XY Forever 0.1.0 (canary build)');
  await page.unroute('**/canary/release.json'); // a deploy without that canary: the install keeps its image
  await page.route('**/canary/release.json', (route) => route.fulfill({ json: { ...CANARY, commit: 'f'.repeat(40) } }));
  await page.reload();
  await expect(identity).toHaveAttribute('data-image', CANARY.image);
  await press(page, SEEN);
  const download = page.waitForEvent('download');
  await press(page, 'Download os.ldr');
  expect(readFileSync((await (await download).path())!).equals(CANARY_IMAGE)).toBe(true);
  await page.close();
});

test('offers the canary to visitors from Open-XY and its beta too', async () => {
  const page = await open('Windows', OK_121, {}, undefined, 'canary');
  for (const from of ['open-xy', 'open-xy-beta']) {
    await page.goto(`${process.env['XYF_E2E_URL']}install/?from=${from}`);
    await expect(page.getByTestId('from')).toBeVisible();
    await expect(page.getByTestId('release-identity')).toHaveAttribute('data-image', PIN.image); // Stable by default
    await expect(page.getByTestId('channel')).toHaveText('Install the canary build instead');
  }
  await page.close();
});

test('selects the preview build by default on preview deployments, and lets the user switch to Stable', async () => {
  const page = await open('Windows', OK_121, {}, undefined, 'preview');
  const identity = page.getByTestId('release-identity');
  await expect(identity).toHaveAttribute('data-image', PREVIEW.image); // Preview by default
  await expect(identity).toHaveText('XY Forever 0.1.0 (preview build)');
  await press(page, SEEN);
  const previewDownload = page.waitForEvent('download');
  await press(page, 'Download os.ldr');
  expect(readFileSync((await (await previewDownload).path())!).equals(CANARY_IMAGE)).toBe(true);

  await press(page, 'Install the stable build instead');
  await expect(identity).toHaveAttribute('data-image', PIN.image);
  await page.reload(); // explicit Stable choice survives reload
  await expect(identity).toHaveAttribute('data-image', PIN.image);
  const stableDownload = page.waitForEvent('download');
  await press(page, 'Download os.ldr');
  expect(readFileSync((await (await stableDownload).path())!).equals(IMAGE)).toBe(true);
  await page.close();
});
