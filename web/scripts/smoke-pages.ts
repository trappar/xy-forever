// Smoke test a production build served by `wrangler pages dev web/dist`.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { existsSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { chromium } from '@playwright/test';
import { staticPaths } from '../src/app/routing.ts';

const site = 'http://127.0.0.1:8788/';
const browser = await chromium.launch({
  channel: 'chrome',
  headless: true,
  args: ['--disable-blink-features=Serial,WebUSB'],
});
try {
  const context = await browser.newContext({ acceptDownloads: true });
  await context.addInitScript(() => {
    Object.defineProperty(navigator, 'requestMIDIAccess', { value: undefined });
  });
  // Home stays at / without a device, and so does every Manage page (each sends a visitor without a connection Home).
  // Check independent direct links and reloads in separate tabs.
  await Promise.all(
    ['', ...staticPaths()].map(async (path) => {
      const page = await context.newPage();
      assert((await page.goto(site + path))?.ok(), `Direct navigation must serve ${path || 'the home page'}`);
      const at = path === 'install' ? 'install/' : '';
      await page.waitForURL(site + at);
      const shown = at === '' ? 'main h1:visible' : '#page-install h1:text-is("Install XY Forever"):visible';
      await page.locator(shown).waitFor();
      assert((await page.reload())?.ok(), `Reload must serve ${path || 'the home page'}`);
      await page.waitForURL(site + at);
      await page.locator(shown).waitFor();
      await page.close();
    }),
  );

  const page = await context.newPage();
  // ?sim= below makes the pages look for the simulator: WebSockets to /xyf-relay, which this build has no relay for.
  // wrangler pages dev refuses such an upgrade with a 404, then never answers the next request on that connection,
  // and Chrome reuses it: a navigation sent on it hangs (#475). The page gets the refusal here instead, never wrangler.
  let upgrades = 0;
  let looked = (): void => {};
  const relayLooked = new Promise<void>((resolve) => (looked = resolve));
  await page.routeWebSocket(/\/xyf-relay\b/, (relay) => {
    looked();
    relay.close();
  });
  page.on('websocket', () => {
    upgrades++;
    looked();
  });

  for (const path of ['unknown-page/', 'release/missing.ldr']) {
    assert.equal((await page.request.get(site + path)).status(), 404, `Serve a real 404 for ${path}`);
  }
  assert((await page.request.get(site + 'LICENSES.txt')).ok(), 'Serve the notices with the web assets');

  await page.goto(site + 'manage/files/?sim=smoke');
  await page.waitForURL(site + '?sim=smoke'); // Home keeps ?sim=, the one query the app retains (app/routing.ts)
  const install = page.getByRole('link', { name: 'Install XY Forever', exact: true }).first();
  assert.equal(await install.getAttribute('href'), '/install/?sim=smoke'); // ?sim= is kept
  await install.click();
  await page.waitForURL(site + 'install/?sim=smoke');
  await page.goBack();
  await page.waitForURL(site + '?sim=smoke');
  await page.goForward();
  await page.waitForURL(site + 'install/?sim=smoke');
  await relayLooked; // the ?sim= pages looked for the simulator
  assert.equal(upgrades, 0, 'No WebSocket upgrade reaches wrangler pages dev');

  const pin = JSON.parse(await readFile(new URL('../src/install/release.json', import.meta.url), 'utf8'));
  const digest = (data: Buffer): string => createHash('sha256').update(data).digest('hex');
  const staged = new URL('../dist/canary/release.json', import.meta.url);
  const canary = existsSync(staged) ? JSON.parse(await readFile(staged, 'utf8')) : null;
  const releaseUrl = site + 'release/os.ldr';
  await page.goto(site + 'install/');
  // On a preview deployment, Preview is selected by default; switch to Stable before checking the release download.
  if (canary?.channel === 'preview') {
    const previewButton = page.getByRole('button', { name: 'Preview', exact: true });
    await previewButton.waitFor();
    assert.equal(await previewButton.getAttribute('aria-pressed'), 'true', 'Preview must be selected by default');
    await page.getByRole('button', { name: 'Stable', exact: true }).click();
  }
  const [, file] = await Promise.all([
    page.waitForRequest((request) => request.url() === releaseUrl),
    page.waitForEvent('download'),
    page.getByRole('button', { name: 'Download os.ldr', exact: true }).click(),
  ]);
  assert.equal(file.suggestedFilename(), 'os.ldr');
  const bytes = await readFile(await file.path());
  assert.equal(bytes.length, pin.bytes);
  assert.equal(digest(bytes), pin.sha256);
  if (existsSync(new URL('../dist/release/release.json', import.meta.url)))
    assert.deepEqual(await (await page.request.get(site + 'release/release.json')).json(), pin);

  // The canary or preview build (scripts/web/web_canary.py stage): when this deploy has one, the site serves it and
  // Install offers it (Preview selected by default, Canary opt-in).
  let said = 'no canary';
  if (canary) {
    assert.deepEqual(await (await page.request.get(site + 'canary/release.json')).json(), canary);
    const image = await (await page.request.get(site + 'canary/os.ldr')).body();
    assert.equal(image.length, canary.bytes);
    assert.equal(digest(image), canary.sha256);
    await page.evaluate(() => sessionStorage.clear());
    await page.goto(site + 'install/');
    const label = canary.channel === 'preview' ? 'Preview' : 'Canary';
    const button = page.getByRole('button', { name: label, exact: true });
    await button.waitFor();
    assert.equal(
      await button.getAttribute('aria-pressed'),
      canary.channel === 'preview' ? 'true' : 'false',
      `${label} default selection mismatch`,
    );
    said = `${canary.channel} ${canary.commit.slice(0, 7)} (${canary.image})`;
  } else {
    assert.equal((await page.request.get(site + 'canary/release.json')).status(), 404, 'No canary: a real 404');
  }
  console.log(`Cloudflare Pages smoke passed for release ${pin.version} (${pin.image}) and ${said}.`);
} finally {
  await browser.close();
}
