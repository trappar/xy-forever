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
  // reload the one URL Chrome landed on. The tutorial stays; Install gets its own visit and reload below.
  const home = page.locator('main h1:visible');
  for (const path of ['', ...staticPaths()]) {
    if (path === 'install' || path === 'tutorial') continue;
    assert((await page.goto(site + path))?.ok(), `Direct navigation must serve ${path || 'the home page'}`);
    await page.waitForURL(site);
    await home.waitFor();
  }
  assert((await page.reload())?.ok(), 'Reload must serve the home page');
  await page.waitForURL(site);
  await home.waitFor();

  // The address on the OP-XY's screen, as it is typed there.
  assert((await page.goto(site + 'tutorial'))?.ok(), 'Direct navigation must serve the tutorial');
  await page.waitForURL(site + 'tutorial/');
  await page.getByText('Use Chrome or Edge on a computer').waitFor(); // no Web Serial here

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
  // The line under the steps names the build this page installs and offers the other one: a staged preview is the
  // default, a canary is not. A preview of unchanged firmware has the release's image, so the text counts too.
  const installs = (release: { version: string; image: string; channel?: string }): Promise<void> => {
    const text = `XY Forever ${release.version}${release.channel ? ` (${release.channel} build)` : ''}`;
    return page.locator(`[data-testid="release-identity"][data-image="${release.image}"]:text-is("${text}")`).waitFor();
  };
  const instead = page.getByRole('button', { name: /^Install the .* build instead$/ });
  const change = async (to: string): Promise<void> => {
    assert.equal(await instead.innerText(), `Install the ${to} build instead`);
    await instead.click();
  };
  const byDefault = canary?.channel === 'preview' ? canary : pin;
  const startsWithDefault = async (): Promise<void> => {
    if (canary) await instead.waitFor(); // the page has read the staged build
    await installs(byDefault);
    if (!canary) assert.equal(await instead.count(), 0, 'No other build without a staged one');
  };
  await startsWithDefault();
  // To the other build and back, ending on the release, which the download below takes.
  if (canary) {
    if (byDefault === canary) await change('stable');
    await installs(pin);
    await change(canary.channel);
    await installs(canary);
    await change('stable');
    await installs(pin);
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

  // The default again on a fresh reload, without the selection made above.
  await page.evaluate(() => sessionStorage.clear());
  assert((await page.reload())?.ok(), 'Reload must serve Install');
  await page.waitForURL(site + 'install/');
  await installHeading.waitFor();
  await startsWithDefault();

  // The canary or preview build (scripts/web/web_canary.py stage): when this deploy has one, the site serves it.
  let said = 'no canary';
  if (canary) {
    assert.deepEqual(await (await page.request.get(site + 'canary/release.json')).json(), canary);
    const image = await (await page.request.get(site + 'canary/os.ldr')).body();
    assert.equal(image.length, canary.bytes);
    assert.equal(digest(image), canary.sha256);
    said = `${canary.channel} ${canary.commit.slice(0, 7)} (${canary.image})`;
  } else {
    assert.equal((await page.request.get(site + 'canary/release.json')).status(), 404, 'No canary: a real 404');
  }
  console.log(`Cloudflare Pages smoke passed for release ${pin.version} (${pin.image}) and ${said}.`);
} finally {
  await browser.close();
}
