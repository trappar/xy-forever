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
  // Keep the Home canvases still during route checks. app.e2e.ts exercises the animations.
  const page = await browser.newPage({ acceptDownloads: true, reducedMotion: 'reduce' });
  await page.addInitScript(() => {
    Object.defineProperty(navigator, 'requestMIDIAccess', { value: undefined });
  });
  // ?sim= below makes the pages look for the simulator: WebSockets to /xyf-relay, which this build has no relay for.
  // wrangler pages dev refuses such an upgrade with a 404, then never answers the next request on that connection,
  // and Chrome reuses it: a navigation sent on it hangs. The page gets the refusal here instead, never wrangler.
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

  // Every Manage route redirects to Home without a device. Visit each direct link, then
  // reload the one URL Chrome landed on. Install gets its own visit and reload below.
  const home = page.locator('main h1:visible');
  for (const path of ['', ...staticPaths()]) {
    if (path === 'install') continue;
    assert((await page.goto(site + path))?.ok(), `Direct navigation must serve ${path || 'the home page'}`);
    await page.waitForURL(site);
    await home.waitFor();
  }
  assert((await page.reload())?.ok(), 'Reload must serve the home page');
  await page.waitForURL(site);
  await home.waitFor();

  for (const path of ['unknown-page/', 'release/missing.ldr']) {
    assert.equal((await page.request.get(site + path)).status(), 404, `Serve a real 404 for ${path}`);
  }
  assert((await page.request.get(site + 'LICENSES.txt')).ok(), 'Serve the notices with the web assets');

  // Hashed assets are kept for good (public/_headers), a missing one never; each page's preloads exist.
  const cacheOf = async (path: string) => (await page.request.get(site + path)).headers()['cache-control'] ?? '';
  assert.match(await cacheOf('assets/missing.js'), /no-store/);
  for (const path of ['', ...staticPaths().map((p) => `${p}/`)]) {
    const html = await (await page.request.get(site + path)).text();
    const linked = [...html.matchAll(/(?:href|src)="\/(assets\/[^"]+)"/g)].map(([, file]) => file!);
    assert(linked.length > 10, `Preload the code of /${path}`);
    for (const file of linked) assert.match(await cacheOf(file), /immutable/, `Serve /${file} for good`);
  }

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
  const installHeading = page.locator('#page-install h1:text-is("Install XY Forever"):visible');
  assert((await page.goto(site + 'install'))?.ok(), 'Direct navigation must serve Install');
  await page.waitForURL(site + 'install/');
  await installHeading.waitFor();
  // On a preview deployment, Preview is selected by default; switch to Stable before checking the release download.
  if (canary?.channel === 'preview') {
    const previewButton = page.getByRole('button', { name: 'Preview', exact: true });
    await previewButton.waitFor();
    assert.equal(await previewButton.getAttribute('aria-pressed'), 'true', 'Preview must be selected by default');
    await page.getByRole('button', { name: 'Stable', exact: true }).click();
  }
  await page.getByRole('button', { name: /^I already see/ }).click(); // the dev menu, the step before the download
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

  // Check the default channel on a fresh reload, after clearing any selection made above.
  await page.evaluate(() => sessionStorage.clear());
  assert((await page.reload())?.ok(), 'Reload must serve Install');
  await page.waitForURL(site + 'install/');
  await installHeading.waitFor();

  // The canary or preview build (scripts/web/web_canary.py stage): when this deploy has one, the site serves it and
  // Install offers it (Preview selected by default, Canary opt-in).
  let said = 'no canary';
  if (canary) {
    assert.deepEqual(await (await page.request.get(site + 'canary/release.json')).json(), canary);
    const image = await (await page.request.get(site + 'canary/os.ldr')).body();
    assert.equal(image.length, canary.bytes);
    assert.equal(digest(image), canary.sha256);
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
