// The app in the system Chrome (headless) against the device simulator: with ?sim=PORT the site opens on Home and
// switches to Manage by itself; Disconnect leads Home; Manage without a connection leads Home, and connecting
// there returns to it; the header's button connects in place; shows the Device page, then the Firmware, Sound packs and Files pages. Starts `python -m xyf_dev.sim` from this repository's venv
// through the client's simulator helpers, with its state under <private sessions>/web-e2e (the
// private folder of xyf_dev/paths.py, so XYF_PRIVATE applies; override with XYF_SIM_STATE), and
// removes the state afterwards. Skipped with the reason without the private stock files or clang++.
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, readdirSync, renameSync, rmSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { expect, test } from './cpu.ts';
import type { Browser, Page, Route } from '@playwright/test';
import { advance, control, findSimulator, simOpener, startAll } from 'xy-forever/test/simulators.ts';
import type { SimInfo } from 'xy-forever/test/simulators.ts';
import { modSettings, modStatusFile, openXyZip, xymod, xymodCrc } from 'xy-forever/test/open-xy-build.ts';
import { Client, addOpenXyFirmware, parseOpenXyZip, sendMods, setStartup, protocol as v1 } from 'xy-forever';
import { verifiedBuild } from './needs.ts';
import { nav } from './navigation.ts';
import * as files from '../scripts/files-steps.ts';

const found = findSimulator();
if (found.why) console.warn(`\nweb e2e skipped: ${found.why}\n`);
const state = process.env['XYF_SIM_STATE'] ?? join(found.sessions, `web-e2e-${process.pid}`);
let stopSim: (() => Promise<void>) | undefined;
let simPort = 0; // the simulator's USB endpoint: a port it holds (simulators.ts)
let simRoot = ''; // its /yaffs2 folder
let sim: SimInfo;
let simControl = 0; // its control port: its clock moved on (advance)
let browser: Browser | undefined; // the project's Chrome (playwright.config.ts: no real Web Serial)

test.beforeAll(async ({ browser: projectBrowser }) => {
  browser = projectBrowser;
  if (found.why) return;
  const started = await startAll(state, [['web', []]]);
  stopSim = started.stopAll;
  sim = started.infos['web']!;
  simPort = started.infos['web']!.port;
  simRoot = started.infos['web']!.root;
  simControl = started.infos['web']!.control;
});

/** React render loops and layout feedback during a resize fail the test. */
const loops: string[] = [];
const LOOP = /Maximum update depth exceeded|Too many re-renders|ResizeObserver loop/;

async function newPage(): Promise<Page> {
  const page = await browser!.newPage();
  // Chrome reports undelivered ResizeObserver notifications on window, without a JS exception.
  await page.addInitScript(() => {
    window.addEventListener('error', (event) => {
      if (event.message?.includes('ResizeObserver loop')) console.error(location.pathname, event.message);
    });
  });
  page.on('console', (message) => {
    if (message.type() === 'error' && LOOP.test(message.text())) loops.push(message.text().split('\n')[0]!);
  });
  page.on('pageerror', (error) => {
    if (LOOP.test(error.message)) loops.push(error.message.split('\n')[0]!);
  });
  return page;
}

test.afterEach(() => {
  expect(loops.splice(0), 'a render or resize loop on the page').toEqual([]);
});

test.afterAll(async () => {
  await stopSim?.();
  if (!found.why) rmSync(state, { recursive: true, force: true });
});

/** The run's dev server (playwright.config.ts webServer). */
const appUrl = (query = ''): string => `${process.env['XYF_E2E_URL']!}${query}`;

test('without a device Home offers Install and Connect, including at phone width', async ({ page }) => {
  await page.goto(appUrl());
  const install = page.getByRole('link', { name: 'Install XY Forever' });
  await expect(install).toHaveCount(2);
  expect(new URL(page.url()).pathname).toBe('/');
  await install.first().click();
  await expect(page.getByRole('heading', { name: 'Install XY Forever', exact: true })).toBeVisible();
  expect(new URL(page.url()).pathname).toBe('/install/');
  await page.goBack();
  await page.setViewportSize({ width: 375, height: 812 });
  await expect(page.getByText(/Back up your projects first/)).toBeVisible();
  await install.last().click();
  await expect(page.locator('#page-install h1')).toBeInViewport();
  await page.goBack();
  // the header's button connects in place: without Web Serial, its dialog says what to use
  await page.getByRole('button', { name: /Connect/ }).click();
  await expect(page.getByTestId('connect').locator('[data-refusal=browser]')).toBeVisible();
  expect(new URL(page.url()).pathname).toBe('/');
  await page.getByRole('button', { name: 'Close' }).click();
  await expect(page.getByTestId('connect')).toHaveCount(0);
  // Manage without a connection leads Home
  await page.goto(appUrl('manage/files/'));
  await expect(page.getByRole('heading', { level: 1, name: /Keep your OP/ })).toBeVisible();
  expect(new URL(page.url()).pathname).toBe('/');
});

test('a ?from this site does not know is dropped: the Install page as for everyone', async ({ page }) => {
  for (const from of ['elsewhere', 'https://example.com/', 'constructor']) {
    await page.goto(appUrl(`install/?from=${encodeURIComponent(from)}`));
    await expect(page.getByRole('heading', { name: 'Install XY Forever', exact: true })).toBeVisible();
    await expect(page.getByTestId('from')).toHaveCount(0);
    await expect(page.getByRole('button', { name: 'Connect device' })).toBeVisible();
  }
});

test('Home says what it does and explains when to use Preview or Canary', async ({ page }) => {
  const stable = { schema: 1, sha256: 'a'.repeat(64), bytes: 1 };
  await serveRelease(page, { ...stable, protocol: '1.48' });
  await page.goto(appUrl());
  const subtitle = page.getByText(/^Keep official releases, Open-XY, and your own builds side by side/);
  await expect(subtitle).toBeInViewport();
  await expect(page).toHaveTitle('XY Forever: a firmware manager for the OP-XY');
  await expect(page.getByText(/requires OS 1.2.1 and desktop Chrome or Edge/)).toBeVisible();
  const cards = page.locator('#owners article');
  await expect(cards.locator('h3')).toHaveText([
    'Choose what boots',
    'Manage sound packs',
    'Pick up where you left off',
    'Access all your files',
    'Change your mind',
    'Go back to stock',
  ]);
  await expect(cards.first()).toContainText('Hold PLAY');
  await expect(cards.first().locator('[data-button=play]')).toBeVisible();
  await expect(cards.nth(1)).toContainText('Drop a pack on this site and press the');
  await expect(cards.nth(1).getByRole('img', { name: 'button 4' })).toBeVisible();
  await expect(cards.last()).toContainText(
    'keeps a checked copy of 1.2.1 and shows what comes back before you uninstall',
  );
  const channel = page.getByText(/available in Preview or Canary/);
  await expect(channel).toBeVisible();
  await page.locator('#firmware').scrollIntoViewIfNeeded();
  await expect(page.getByRole('heading', { name: 'Official firmware. Without the lock-in.' })).toBeInViewport();
  const section = page.locator('#firmware');
  await expect(section.getByRole('img', { name: /Bootloader/ })).toBeInViewport();
  await expect(section).toContainText(
    'add it next to your other firmware. Switch back to 1.2.1, Open-XY, or your own builds',
  );
  await expect(section).toContainText('Updating to 1.2.5 or later with TE Boot can’t be undone.');
  await serveRelease(page, { ...stable, protocol: '1.49' });
  await page.reload();
  await expect(subtitle).toBeVisible();
  await expect(channel).toHaveCount(0);
});

test('Home opens the boot sequence into the menu and copies the pip line', async ({ page }) => {
  await page.emulateMedia({ reducedMotion: 'no-preference' }); // its motion, on the page's own clock (below)
  await page.setViewportSize({ width: 375, height: 812 });
  await page.addInitScript(() => {
    Object.defineProperty(navigator, 'clipboard', {
      value: {
        writeText: async (text: string) => {
          document.body.dataset.copied = text;
        },
      },
    });
  });
  // the page's clock, stopped (installed alone it goes on in real time, the dot fields drawing every frame): the
  // diagram's hold and steps take no real time, and the dot fields draw only when it moves
  await page.clock.install({ time: 0 });
  await page.clock.pauseAt(1000);
  /** Moves the page's clock on, a second at a time, until the diagram's attribute reaches value. */
  const until = (attribute: string, value: string) =>
    expect
      .poll(
        async () => {
          await page.clock.fastForward(1000);
          return page.locator('.boot').getAttribute(attribute);
        },
        { intervals: [20] },
      )
      .toBe(value);
  const play = (phase: string) => until('data-phase', phase);
  await page.goto(appUrl());
  const boot = page.getByRole('img', { name: /Bootloader/ });
  await expect(boot).toHaveAccessibleName(/directly to OP-XY 1.2.1/);
  await page.locator('#firmware').scrollIntoViewIfNeeded();
  await play('xyf');
  await expect(boot).toHaveAccessibleName(/XY Forever/);
  await play('menu');
  // one rendered menu screen per firmware, all loaded: the menu boots each in turn, showing it selected
  for (const image of await page.locator('.boot img').all()) await expect(image).toHaveJSProperty('naturalWidth', 960);
  await expect(page.locator('.branches .box')).toHaveText([
    'OP-XY 1.2.1',
    'OP-XY 1.2.6',
    'Open-XY 0.0.8',
    'Custom firmware',
  ]);
  const shown = page.locator('.boot img[data-on]');
  for (const id of ['opxy-121', 'opxy-126', 'open-xy', 'custom', 'opxy-121']) {
    await until('data-boots', id);
    await expect(shown).toHaveAttribute('src', new RegExp(`firmware-${id}`));
    await expect(page.locator(`.branches .box.${id}`)).toHaveAttribute('data-lit', 'true');
    await expect(page.locator('.branches .box[data-lit]')).toHaveCount(1);
    // The last drop of the orange route lines up with the lit destination, including the two inside branches.
    // The first box slides from centre on the CSS clock, independent of the page clock above: to its end at once.
    await expect
      .poll(async () => {
        await page.evaluate(() => {
          for (const motion of document.getAnimations())
            if (motion.effect?.getComputedTiming().endTime !== Infinity) motion.finish();
        });
        const drop = await page.locator('.boot .route .v').boundingBox();
        const box = await page.locator('.branches .box[data-lit]').boundingBox();
        return drop!.x + drop!.width / 2 - (box!.x + box!.width / 2);
      })
      .toBeCloseTo(0, 0);
  }
  // Replay, once the menu shows: back to stock, then the menu again
  const replay = page.getByRole('button', { name: 'Replay' });
  await replay.click();
  await expect(boot).toHaveAccessibleName(/directly to OP-XY 1.2.1/);
  await expect(replay).toHaveCount(0); // hidden while it plays
  await play('menu');
  await page.locator('#developers').scrollIntoViewIfNeeded();
  await expect(boot).toHaveAccessibleName(/directly to OP-XY 1.2.1/);
  await page.locator('#firmware').scrollIntoViewIfNeeded();
  await play('xyf');
  await expect(boot).toHaveAccessibleName(/Custom firmware/);
  // reduced motion: the menu at once, Official OS booting, no cycle
  await page.emulateMedia({ reducedMotion: 'reduce' });
  await page.locator('#developers').scrollIntoViewIfNeeded();
  await page.locator('#firmware').scrollIntoViewIfNeeded();
  await expect(page.locator('.boot')).toHaveAttribute('data-boots', 'opxy-121');
  await page.clock.fastForward(4000); // a cycle's step: still Official OS
  await expect(page.locator('.boot')).toHaveAttribute('data-boots', 'opxy-121');
  await expect(page.locator('#developers .terminal code')).toHaveText([
    'xyf dev ./build/os.ldr',
    'xyf dev --watch ./builds',
    'xyf dev --persist ./build/os.ldr',
    'xyf logs',
  ]);
  await page.getByRole('button', { name: 'Copy', exact: true }).click();
  await expect(page.locator('body')).toHaveAttribute('data-copied', 'pip install xy-forever');
  expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBe(375);
});

test('the sidebar shows the battery, and says when the OP-XY powers the computer', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const page = await newPage();
  const row = page.getByTestId('battery');
  for (const [state, text] of [
    ['82 640', 'Battery82% charging'],
    ['100 0', 'Battery100% full'],
    ['95 0', 'Battery95% not charging'],
    ['61 -970 1', 'Battery61%Powering your computer: replug USB'],
  ] as const) {
    expect((await control(simControl, `battery ${state}`))['ok']).toBe(true);
    await advance(simControl, 600); // the menu read it
    await page.goto(appUrl(`?sim=${simPort}`));
    await expect(row).toHaveText(text, { timeout: 20_000 });
    const shots = process.env['XYF_BATTERY_SHOTS'];
    if (shots) await page.screenshot({ path: `${shots}/sidebar-${state.replaceAll(' ', '_')}.png` });
  }
  expect((await control(simControl, 'battery 82 640'))['ok']).toBe(true);
  await advance(simControl, 600);
  await page.close();
});

test('connects to the simulator and shows the device, its packs and its files', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const page = await newPage();
  await page.goto(appUrl(`?sim=${simPort}`));
  expect(await page.evaluate(() => 'serial' in navigator)).toBe(false);
  // no click: XY Forever answers, so Home switches to Manage
  await expect(page.locator('[data-fact=version]')).toHaveText(/^\d+\.\d+\.\d+$/, { timeout: 20_000 });
  expect(new URL(page.url()).pathname).toBe('/manage/');
  expect(new URL(page.url()).search).toBe(`?sim=${simPort}`); // kept as typed, never JSON-quoted
  const battery = page.getByTestId('battery');
  await expect(battery).toHaveText('Battery82% charging');
  // both storages, named as the Files page names them
  await expect(page.getByTestId('free-space-system')).toHaveText(/^system[\d,.]+ MiB$/);
  await expect(page.getByTestId('free-space-user')).toHaveText(/^user[\d,.]+ MiB$/);
  await nav(page, 'Sound packs').click();
  await expect(page.getByTestId('drop-zone')).toContainText('No sound packs yet.');
  await nav(page, 'Files').click();
  const crumbs = page.getByRole('navigation', { name: 'Folder' });
  await expect(crumbs).toHaveText('OP-XY', { timeout: 10_000 }); // the two storages, named as MTP names them
  await expect(page.getByText('Upload', { exact: true })).toHaveCount(0);
  await page.getByRole('button', { name: 'Unfold user' }).click(); // /fat32: the user files
  await expect(page.locator('[data-path="/fat32/projects"]')).toBeVisible();
  await page.getByRole('button', { name: 'system/', exact: true }).click(); // /yaffs2
  await expect(crumbs).toHaveText('OP-XY/system');
  await expect(page.getByText('Upload', { exact: true })).toBeVisible(); // /yaffs2 itself takes changes
  // a folder's chevron unfolds it in place; its name opens it, the folder in the address (a reload, back)
  const unfold = page.getByRole('button', { name: 'Unfold content' });
  await unfold.click();
  await expect(page.getByRole('button', { name: 'Fold content' })).toHaveAttribute('aria-expanded', 'true');
  await expect(page.locator('[data-path="/yaffs2/content/op1_factory.json"]')).toBeVisible();
  await expect(crumbs).toHaveText('OP-XY/system');
  await page.getByRole('button', { name: 'content/', exact: true }).click();
  await expect(crumbs).toHaveText('OP-XY/system/content');
  expect(new URL(page.url()).searchParams.get('dir')).toBe('system/content');
  await page.reload();
  await expect(crumbs).toHaveText('OP-XY/system/content', { timeout: 20_000 });
  await page.goBack();
  await expect(crumbs).toHaveText('OP-XY/system');
  await page.goBack();
  await expect(crumbs).toHaveText('OP-XY');
  // Disconnect leads Home, which stays: no look without a click
  await page.getByRole('button', { name: 'Disconnect' }).click();
  await expect(page.getByRole('heading', { level: 1, name: /Keep your OP/ })).toBeVisible();
  expect(new URL(page.url()).pathname).toBe('/');
  // the header's button, a click: it looks again and connects in place; the Device page shows the startup firmware
  await page.getByRole('button', { name: 'Open my OP-XY' }).click();
  await expect(page.getByTestId('startup')).toContainText('Startup', { timeout: 20_000 });
  await expect(page.getByTestId('startup').getByRole('link')).toHaveCount(0); // the sidebar leads to Firmware
  await expect(page.getByTestId('content-state')).toHaveCount(0);
  await nav(page, 'Firmware').click();
  await expect(nav(page, 'Firmware')).toHaveAttribute('data-status', 'active');
  // while connected the logo shows Home, and stays there
  await page.getByRole('link', { name: 'XY Forever' }).first().click();
  await expect(page.getByRole('link', { name: 'Open my OP-XY' })).toBeVisible();
  expect(new URL(page.url()).pathname).toBe('/');
  // a Manage address without a connection: Home, which finds the OP-XY by itself and returns to that address
  await page.goto(appUrl(`manage/files/?sim=${simPort}&dir=user`));
  await expect(page.getByRole('navigation', { name: 'Folder' })).toHaveText('OP-XY/user', { timeout: 20_000 });
  expect(new URL(page.url()).pathname).toBe('/manage/files/');
  await page.close();
});

test('Settings: the device menu settings, a few words on each value; a pick is saved as the knob saves it', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const page = await newPage();
  await page.goto(appUrl(`?sim=${simPort}`));
  await nav(page, 'Settings').click({ timeout: 20_000 });
  const settings = page.getByTestId('settings');
  for (const section of ['Start-up', 'USB', 'Screen'])
    await expect(settings.getByRole('region', { name: section })).toBeVisible();
  await expect(settings.getByRole('region', { name: 'Mods' })).toHaveCount(0); // no Mods section
  const saver = settings.getByRole('radiogroup', { name: 'Screen saver' });
  await expect(saver.getByRole('radio', { name: '1 min', exact: true })).toBeChecked(); // the seed: the defaults
  const usb = settings.getByRole('radiogroup', { name: 'USB mode' });
  await expect(usb.getByRole('radio', { name: 'MTP', exact: true })).toHaveAccessibleDescription(
    "files only; web app and xyf can't connect",
  );
  const workspaces = settings.getByRole('radiogroup', { name: 'Workspaces' });
  await expect(workspaces.getByRole('radio').first()).toHaveAccessibleName('On'); // On first (the device: Off first)
  await expect(workspaces.getByRole('radio', { name: 'On', exact: true })).toBeChecked();
  await expect(workspaces.getByRole('radio', { name: 'On', exact: true })).toHaveAccessibleDescription(
    'each firmware reopens the project you left it on',
  );
  await expect(settings.locator('[data-setting=workspaces]')).toContainText(
    'The project your OP-XY has open, saved as you work.',
  );
  await expect(settings.locator('[data-setting=usb] p')).toHaveCount(0); // no line under the other names
  await saver.getByRole('radio', { name: 'Off', exact: true }).click();
  await expect(saver.getByRole('radio', { name: 'Off', exact: true })).toBeChecked();
  const stored = join(simRoot, 'xy-forever/settings.json');
  await expect
    .poll(async () => {
      await advance(simControl, 500); // the OP-XY's quiet moment, on its clock
      return (JSON.parse(readFileSync(stored, 'utf8')) as { saver: string }).saver;
    })
    .toBe('off');
  // MTP only asks first (the app would lose its connection); Cancel leaves it
  await usb.getByRole('radio', { name: 'MTP', exact: true }).click();
  await expect(page.getByRole('alertdialog')).toContainText('stops answering this site');
  await page.getByRole('button', { name: 'Cancel' }).click();
  await expect(usb.getByRole('radio', { name: 'MTP + serial', exact: true })).toBeChecked();
  await saver.getByRole('radio', { name: '1 min', exact: true }).click(); // as the seed had it, for the tests after
  await expect(saver.getByRole('radio', { name: '1 min', exact: true })).toBeChecked();
  await page.close();
});

/** The simulator's verified build as a release pin, with its bytes. */
function simRelease() {
  const imagePath = verifiedBuild(found);
  const image = readFileSync(imagePath);
  const sha256 = createHash('sha256').update(image).digest('hex');
  const { version } = JSON.parse(readFileSync(join(dirname(imagePath), 'manifest.json'), 'utf8')) as {
    version: string;
  };
  return { image, pin: { schema: 1, version, sha256, image: sha256.slice(0, 8), bytes: image.length } };
}

/**
 * Relays the page to the simulator, rewriting each HELLO reply's info (the same simulator executable handles every
 * boot, so the test says which build it reports, given the restart target the page asked for so far, if any);
 * returns that restart target. hold: after a frame from the simulator, what to wait for before the next one goes on.
 * busy: a request answered `busy` in the simulator's place, which never sees it.
 */
async function relayHello(
  page: Page,
  rewrite: (info: string, restart: number | undefined) => string,
  hold?: (frame: v1.Frame) => Promise<unknown> | undefined,
  busy?: (frame: v1.Frame) => boolean,
): Promise<() => number | undefined> {
  let restart: number | undefined;
  await page.routeWebSocket('**/xyf-relay?*', (socket) => {
    const server = socket.connectToServer();
    const requests = new v1.FrameParser();
    const replies = new v1.FrameParser();
    let held: Promise<unknown> = Promise.resolve();
    socket.onMessage((message) => {
      for (const frame of requests.feed(Buffer.from(message))) {
        if (frame.type === v1.TYPE['device.reboot']) restart = v1.decodeDeviceRebootRequest(frame.payload).target;
        if (busy?.(frame)) {
          const status = Buffer.alloc(4);
          status.writeUInt32LE(v1.STATUS.busy);
          socket.send(Buffer.from(v1.encodeFrame(frame.type | v1.REPLY, frame.seq, status)));
          return; // (sent on its own)
        }
      }
      server.send(message);
    });
    server.onMessage((message) => {
      for (const frame of replies.feed(Buffer.from(message))) {
        let payload = frame.payload;
        if (frame.type === (v1.TYPE.hello | v1.REPLY)) {
          const reply = v1.decodeHelloReply(payload);
          if (reply.ok)
            payload = v1.encodeHelloReply({ ...reply, fields: { info: rewrite(reply.fields.info, restart) } });
        }
        const send = () => socket.send(Buffer.from(v1.encodeFrame(frame.type, frame.seq, payload)));
        if (!hold) send();
        else held = held.then(() => (send(), hold(frame)));
      }
    });
  });
  return () => restart;
}

/** The first boot reports an older build (older(info)); the restarted one, the simulator's own. */
const relayOlderFirstBoot = (
  page: Page,
  older: (info: string) => string,
  hold?: (frame: v1.Frame) => Promise<unknown> | undefined,
  busy?: (frame: v1.Frame) => boolean,
): Promise<() => number | undefined> =>
  relayHello(page, (info, restart) => (restart === undefined ? older(info) : info), hold, busy);

/**
 * image with one byte of its first data record's payload changed: another build (other bytes, another image ID)
 * that still installs, since the LDR check reads record headers and the cold descriptor, never payloads
 * (native/ldr.cpp).
 */
function otherBuild(image: Buffer): Buffer {
  const copy = Buffer.from(image);
  const descriptor = copy.indexOf(Buffer.from('HCLX', 'latin1')); // its magic, 0x584c4348 little-endian
  for (let offset = 16; offset + 16 < copy.length;) {
    const flags = copy.readUInt32LE(offset) & 0xffff;
    const count = copy.readUInt32LE(offset + 8);
    const payload = offset + 16;
    if (flags === 4 && count > 0 && (payload + count <= descriptor || payload >= descriptor + 28)) {
      copy[payload]! ^= 0xff;
      return copy;
    }
    offset = payload + (flags === 0x104 ? 0 : count);
  }
  throw new Error('no data record outside the cold descriptor');
}

async function serveRelease(page: Page, stable: object, image?: Buffer): Promise<void> {
  await page.route('**/src/install/release.json*', (route) =>
    route.fulfill({ contentType: 'text/javascript', body: `export default ${JSON.stringify(stable)};` }),
  );
  if (image) await page.route('**/release/os.ldr', (route) => route.fulfill({ body: image }));
}

/** The most a firmware's name holds (47 bytes): the Device page's heading still fits it on one line. */
const LONG = 'Understudy with the longest name a firmware has';

test('Firmware: queue a .tfw with its own name without changing startup, and show it only once', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const page = await newPage();
  await relayHello(page, (info) => info.replace(/;proto=[^;]+/, ';proto=1.53')); // it leaves the import to the next start
  const path = join(simRoot, 'xy-forever/inbox/opxy-126.tfw');
  try {
    await page.goto(appUrl(`?sim=${simPort}`));
    await nav(page, 'Firmware').click({ timeout: 20_000 });
    const fw = page.getByTestId('firmware');
    const tfw = Buffer.alloc(400);
    tfw.set([0xba, 0xbe, 0xca, 0xfe]);
    tfw.set([0xbe, 0xef, 0xca, 0xfe, 1], 64);
    tfw.set([1, 0, 2, 0, 6], 8);
    for (const status of ['will install', 'already queued']) {
      await fw
        .getByTestId('drop-zone')
        .locator('input[type=file]')
        .setInputFiles({ name: 'os.tfw', mimeType: '', buffer: tfw });
      const add = fw.getByTestId('add-firmware');
      await expect(add).toContainText('OP-XY 1.2.6');
      await expect(add.getByLabel('Name it')).toHaveCount(0);
      await add.getByRole('button', { name: 'Add' }).click();
      await expect(fw.getByTestId('firmware-status')).toContainText(status);
      const row = fw.locator('[data-firmware=opxy-126]');
      await expect(row.locator('td[data-state]')).toHaveText('queued');
      await expect(row.getByRole('radio')).toBeEnabled();
      await expect(row.getByRole('radio')).not.toBeChecked();
      expect(readFileSync(path).equals(tfw)).toBe(true);
    }
    // The actual config.startup handler has to recognize the new id without a reboot.
    const before = await fw
      .getByRole('radio', { checked: true })
      .locator('xpath=ancestor::tr')
      .getAttribute('data-firmware');
    for (const id of ['opxy-126', before]) {
      await fw.locator(`[data-firmware="${id}"] label`).first().click();
      await expect
        .poll(async () => {
          await advance(simControl, 500);
          const config = join(simRoot, 'xy-forever/config.json');
          return existsSync(config) && (JSON.parse(readFileSync(config, 'utf8')) as Config).desired.base;
        })
        .toBe(id);
      expect(readFileSync(path).equals(tfw)).toBe(true);
    }
  } finally {
    await page.close();
    rmSync(path, { force: true });
  }
});

test('Firmware: refuses what is not an image, adds one under a name, replaces, renames and marks it', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const page = await newPage();
  await page.goto(appUrl(`?sim=${simPort}`));
  await nav(page, 'Firmware').click({ timeout: 20_000 });
  const fw = page.getByTestId('firmware');
  const refusal = fw.getByRole('alert');
  await fw
    .getByTestId('drop-zone')
    .locator('input[type=file]')
    .setInputFiles({
      name: 'notes.txt',
      mimeType: 'text/plain',
      buffer: Buffer.from('not a firmware image'),
    });
  await expect(refusal).toContainText('notes.txt can');
  await expect(refusal).toContainText('it is 20 bytes: XY Forever starts one of 32 to 7,340,032 bytes.');
  const tfw = Buffer.alloc(400);
  tfw.set([0xba, 0xbe, 0xca, 0xfe]);
  await refusal.locator('input[type=file]').setInputFiles({ name: 'update.tfw', mimeType: '', buffer: tfw });
  await expect(refusal).toContainText('Choose an OP-XY firmware .tfw file.');
  const image = readFileSync(found.fixtures['stock_os_ldr']!);
  await refusal.locator('input[type=file]').setInputFiles({ name: 'os.ldr', mimeType: '', buffer: image });
  const add = fw.getByTestId('add-firmware');
  await expect(add).toContainText("XY Forever doesn't check what this firmware does.");
  await add.getByLabel('Name it').fill('Stand-in');
  await add.getByRole('button', { name: 'Add' }).click();
  const status = fw.getByTestId('firmware-status');
  await expect(status).toHaveText('Stand-in is on your OP-XY.', { timeout: 20_000 });
  const folder = join(simRoot, 'xy-forever/firmware/user-stand-in');
  expect(JSON.parse(readFileSync(join(folder, 'manifest.json'), 'utf8'))).toMatchObject({
    name: 'Stand-in',
    kind: 'custom',
  });
  const newer = otherBuild(image);
  await fw
    .getByLabel('Replace Stand-in with another .ldr or .zip')
    .setInputFiles({ name: 'os.ldr', mimeType: '', buffer: newer });
  await add.getByRole('button', { name: 'Replace' }).click();
  await expect(status).toHaveText(
    'Stand-in is replaced: your OP-XY starts the new one the next time it starts Stand-in.',
    { timeout: 20_000 },
  );
  expect(readFileSync(join(folder, 'os.ldr')).equals(newer)).toBe(true);

  await fw.getByRole('button', { name: 'Rename Stand-in' }).click();
  await fw.getByLabel('Name', { exact: true }).fill(LONG);
  await fw.getByLabel('Name', { exact: true }).press('Enter');
  const row = fw.locator('[data-firmware=user-stand-in]');
  await expect(row).toContainText(LONG); // saved meanwhile
  await expect(() => {
    // (not there for a moment while it is replaced: looked at again)
    expect(JSON.parse(readFileSync(join(folder, 'manifest.json'), 'utf8'))).toMatchObject({ name: LONG });
  }).toPass({ timeout: 20_000 });
  await expect(fw.getByRole('button', { name: 'Delete OP-XY 1.2.1', exact: true })).toHaveCount(0); // kept for recovery
  // a mark shows at once (the OP-XY's clock stands still: nothing waits for its write), is saved at once and written
  // once the OP-XY is quiet: its clock moved on, as idle time passes on a device
  const config = join(simRoot, 'xy-forever/config.json');
  const record = () => (existsSync(config) ? (JSON.parse(readFileSync(config, 'utf8')) as Config) : null);
  const written = async (marked: boolean) =>
    expect
      .poll(async () => {
        await advance(simControl, 500);
        return record()?.desired.deleted?.includes('user-stand-in') ?? false;
      })
      .toBe(marked);
  await fw.getByRole('button', { name: `Delete ${LONG}` }).click();
  await expect(row.locator('td[data-state]')).toHaveText('delete');
  await written(true);
  await fw.getByRole('button', { name: `Keep ${LONG}` }).click();
  await expect(row.locator('td[data-state]')).toHaveText('');
  await written(false);
  // a mark made on the OP-XY itself (its Firmware page, an undo in its changes list) shows here by itself
  const kept = record()!;
  writeFileSync(config, JSON.stringify({ ...kept, desired: { ...kept.desired, deleted: ['user-stand-in'] } }));
  await expect(row.locator('td[data-state]')).toHaveText('delete', { timeout: 10_000 });
  writeFileSync(config, JSON.stringify(kept));
  await expect(row.locator('td[data-state]')).toHaveText('', { timeout: 10_000 });
  // Startup: the pick shows at once and is saved as the record's base once quiet, as the menu's own pick
  const before = fw.getByRole('radio', { checked: true });
  const was = (await before.getAttribute('aria-label'))!.replace(/^Start up with /, '');
  const base = () => (JSON.parse(readFileSync(join(simRoot, 'xy-forever/config.json'), 'utf8')) as Config).desired.base;
  const pick = async (name: string, id: string) => {
    await fw
      .locator('label')
      .filter({ has: page.getByRole('radio', { name: `Start up with ${name}`, exact: true }) })
      .click(); // its drawn indicator
    await expect(fw.getByRole('radio', { name: `Start up with ${name}`, exact: true })).toBeChecked(); // before its write: the clock stands still
    await expect
      .poll(async () => {
        await advance(simControl, 500);
        return base();
      })
      .toBe(id);
  };
  const wasId = (await before.locator('xpath=ancestor::tr').getAttribute('data-firmware'))!;
  await pick(LONG, 'user-stand-in');
  await fw.getByRole('button', { name: `Delete ${LONG}` }).click();
  await expect(fw).toContainText('Choose another startup firmware');
  await fw.getByRole('button', { name: `Keep ${LONG}` }).click();
  // the Device page names the startup firmware in full, on one line however long (scaled down to fit)
  await nav(page, 'Device').click();
  const boots = page.locator('[data-fact=boots]');
  await expect(boots).toHaveText(LONG, { timeout: 20_000 });
  for (const width of [1280, 850, 1440]) {
    await page.setViewportSize({ width, height: 800 });
    // Read the text itself so the test also catches a heading left small after widening the window.
    await expect
      .poll(() =>
        boots.evaluate((e) => {
          const text = document.createRange();
          text.selectNodeContents(e);
          return {
            cut: e.scrollWidth > e.clientWidth,
            fills: text.getBoundingClientRect().width > e.clientWidth * 0.95,
            lines: text.getClientRects().length,
          };
        }),
      )
      .toEqual({ cut: false, fills: true, lines: 1 });
  }
  await nav(page, 'Firmware').click();
  await pick(was, wasId); // back, for the tests after
  // a radio group for the keyboard and screen readers: Tab lands on the checked option, arrows move and select
  const group = fw.getByRole('radiogroup', { name: 'Startup firmware' });
  const checked = group.getByRole('radio', { checked: true });
  await expect(checked).toBeEnabled();
  await expect(checked).toHaveAttribute('aria-label', `Start up with ${was}`);
  await checked.focus();
  await page.keyboard.press('Shift+Tab');
  await expect(checked).not.toBeFocused();
  await page.keyboard.press('Tab'); // into the group: the checked option
  await expect(checked).toBeFocused();
  await page.keyboard.press('ArrowDown');
  const moved = group.getByRole('radio', { checked: true });
  await expect(moved).toBeFocused();
  await expect(moved).not.toHaveAttribute('aria-label', `Start up with ${was}`);
  await page.keyboard.press('ArrowUp');
  await expect(group.getByRole('radio', { name: `Start up with ${was}`, exact: true })).toBeChecked();
  await expect(group.getByRole('radio', { name: `Start up with ${was}`, exact: true })).toBeFocused();
  await expect
    .poll(async () => {
      await advance(simControl, 500);
      return base();
    })
    .toBe(wasId);
  await page.close();
});

test('Firmware: imports an Open-XY .zip; the startup pick only saves, the next start switches content', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const officialCatalog = readFileSync(join(simRoot, 'content/op1_factory.json'));
  const officialSha = createHash('sha256').update(officialCatalog).digest('hex');
  writeFileSync(join(simRoot, 'xy-forever/firmware/opxy-121/content.sha256'), `${officialSha}  op1_factory.json\n`);
  writeFileSync(join(simRoot, 'xy-forever/firmware/opxy-121/firmware.version'), '1.2.1\n');

  const page = await newPage();
  await page.goto(appUrl(`?sim=${simPort}`));
  await nav(page, 'Firmware').click({ timeout: 20_000 });
  const fw = page.getByTestId('firmware');
  const refusal = fw.getByRole('alert');

  // Invalid .zip is refused cleanly
  await fw
    .getByTestId('drop-zone')
    .locator('input[type=file]')
    .setInputFiles({ name: 'bad.zip', mimeType: 'application/zip', buffer: Buffer.from('PK\x03\x04not-a-zip') });
  await expect(refusal).toContainText("bad.zip can't be added");

  // Valid Open-XY .zip prefills name, shows summary, and adds to library
  const image1 = otherBuild(readFileSync(found.fixtures['stock_os_ldr']!));
  const image2 = otherBuild(image1);
  const layout = { format: 'opxy-layout/1', profile: 'opxy-1.2.1', extensions: ['capture'] };
  const loader = { 'modules/karplus.xymod': xymod('karplus'), 'settings.json': modSettings(['karplus']) };
  const zip1 = Buffer.from(
    openXyZip({
      osLdr: image1,
      content: {
        'op1_factory.json': '{"web":1}\n',
        'display/fm2op.svg': '<svg id="w1"/>',
        'aux_presets/conductor/init.json': '{"w":1}\n',
      },
      layout: { ...layout, selected: ['fm2op', 'conductor'] },
    }),
  );
  const zip2 = Buffer.from(
    openXyZip({
      osLdr: image2,
      content: {
        'op1_factory.json': '{"web":2}\n',
        'display/ether.svg': '<svg id="w2"/>',
        'aux_presets/conductor/init.json': '{"w":2}\n',
      },
      layout: { ...layout, selected: ['ether', 'conductor'] },
      loader,
    }),
  );
  await refusal
    .locator('input[type=file]')
    .setInputFiles({ name: 'open-xy.zip', mimeType: 'application/zip', buffer: zip1 });
  const add = fw.getByTestId('add-firmware');
  await expect(add.getByTestId('bundle-summary')).toHaveText(
    'Open-XY 0.0.8 · 2 machines · 1 extension · 3 content files',
  );
  await expect(add.getByLabel('Name it')).toHaveValue('Open-XY');
  await add.getByLabel('Name it').fill('Open-XY 0.0.8'); // as an older version named it
  await add.getByRole('button', { name: 'Add' }).click();
  const status = fw.getByTestId('firmware-status');
  await expect(status).toHaveText('Open-XY 0.0.8 is on your OP-XY.', { timeout: 20_000 });

  // Picking the startup firmware only saves the pick, as the OP-XY's menu does: no progress, no job, the content as it was; the
  // next start switches it
  const config = join(simRoot, 'xy-forever/config.json'); // not there until something is saved
  const base = () => existsSync(config) && (JSON.parse(readFileSync(config, 'utf8')) as Config).desired.base;
  const pick = async (name: string, id: string) => {
    await fw
      .locator('label')
      .filter({ has: page.getByRole('radio', { name: `Start up with ${name}`, exact: true }) })
      .click(); // its drawn indicator
    await expect(fw.getByRole('radio', { name: `Start up with ${name}`, exact: true })).toBeChecked(); // before its write: the clock stands still
    await expect(fw.getByTestId('progress')).toHaveCount(0);
    await expect
      .poll(async () => {
        await advance(simControl, 500);
        return base();
      })
      .toBe(id);
    await expect(status).toHaveText('');
    expect(existsSync(join(simRoot, 'content/display/fm2op.svg'))).toBe(false);
    expect(readFileSync(join(simRoot, 'content/op1_factory.json')).equals(officialCatalog)).toBe(true);
  };
  await pick('Open-XY 0.0.8', 'user-open-xy-0-0-8');

  // Replacing it then sends the new build only: its content goes in place when it starts
  await fw
    .getByLabel('Replace Open-XY 0.0.8 with another .ldr or .zip')
    .setInputFiles({ name: 'open-xy-2.zip', mimeType: 'application/zip', buffer: zip2 });
  // With the loader's mods, on an OP-XY whose mod settings a newer Open-XY wrote: kept aside, and the page says so
  await expect(add.getByTestId('bundle-summary')).toContainText('3 content files · 1 mod file');
  await expect(add).toContainText('It gets the name Open-XY and keeps your other mods. Mods you turned off stay off.');
  const settings = join(simRoot, 'open-xy/settings.json');
  mkdirSync(dirname(settings), { recursive: true });
  writeFileSync(settings, '{"schema":"open-xy.settings","schema_version":2}');
  await add.getByRole('button', { name: 'Replace' }).click();
  await expect(status).toHaveText(
    'Open-XY is replaced: your OP-XY starts the new one the next time it starts Open-XY. ' +
      "The newer Open-XY's mod settings are kept in open-xy/settings.newer.json.",
    { timeout: 20_000 },
  );
  expect(readFileSync(settings, 'utf8')).toContain('"karplus"');
  expect(existsSync(join(simRoot, 'open-xy/modules/karplus.xymod'))).toBe(true);
  expect(existsSync(join(simRoot, 'content/display/ether.svg'))).toBe(false);

  // Now it loads mods: another build that does updates it, wherever it is dropped
  const beta = openXyZip({
    osLdr: image1,
    version: '0.3.0',
    loader,
    mutateBuild: (build) => void (build['channel'] = 'beta'),
  });
  await fw
    .getByTestId('drop-zone')
    .locator('input[type=file]')
    .setInputFiles({ name: 'open-xy-beta.zip', mimeType: 'application/zip', buffer: Buffer.from(beta) });
  await expect(add).toContainText('Replace Open-XY 0.0.8 with open-xy-beta.zip');
  await expect(add).toContainText('It keeps the name Open-XY and your other mods. Mods you turned off stay off.');
  await expect(add.getByLabel('Name it')).toHaveCount(0);
  await add.getByRole('button', { name: 'Replace' }).click();
  await expect(status).toContainText('Open-XY is replaced', { timeout: 20_000 });
  await expect(fw.locator('[data-firmware=user-open-xy-0-0-8]')).toContainText('0.3.0 beta');
  await pick('OP-XY 1.2.1', 'opxy-121');
  await page.close();
  rmSync(join(simRoot, 'xy-forever/firmware/user-open-xy-0-0-8'), { recursive: true }); // else the next Open-XY updates it
});

/** The mods to switch at the next boot, as saved. */
async function waitingSwitches(): Promise<string[]> {
  await advance(simControl, 500); // the clock stands still
  const config = join(simRoot, 'xy-forever/config.json');
  if (!existsSync(config)) return []; // nothing saved yet
  const { desired } = JSON.parse(readFileSync(config, 'utf8')) as { desired: { mod_switches?: string[] } };
  return desired.mod_switches ?? [];
}

/** Runs work on the simulator over a connection of its own, before a page has the link. */
async function onDevice(work: (client: Client) => Promise<unknown>): Promise<void> {
  const client = await Client.connect(simOpener(sim));
  try {
    await work(client);
  } finally {
    await client.close();
  }
}

/** Adds an Open-XY that loads mods, which the site needs as the startup firmware to show Mods. */
const LOADER = 'user-loader';
const addLoader = (startup: boolean): Promise<void> =>
  onDevice(async (client) => {
    const loader = { 'settings.json': modSettings([]) };
    const zip = openXyZip({ content: { 'op1_factory.json': '{"web":3}\n' }, loader });
    await addOpenXyFirmware(client, await parseOpenXyZip(zip), { name: 'Loader' });
    if (startup) await setStartup(client, LOADER);
  });
async function removeLoader(): Promise<void> {
  await onDevice((client) => setStartup(client, 'opxy-121'));
  rmSync(join(simRoot, 'xy-forever/firmware', LOADER), { recursive: true, force: true });
}

test('the sidebar counts the firmware and the mods on, and has Mods only while the startup firmware loads them', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const folder = join(simRoot, 'open-xy');
  rmSync(folder, { recursive: true, force: true });
  await addLoader(false);
  await onDevice(async (client) => {
    await sendMods(client, new Map(['dust', 'halo'].map((id) => [id, xymod(id, { name: id })])));
    // one on without a file isn't counted
    await client.writeFile('/yaffs2/open-xy/settings.json', modSettings(['dust', 'gone']));
  });
  const page = await newPage();
  try {
    // its address while OP-XY 1.2.1 starts: the Device page
    await page.goto(appUrl(`manage/mods/?sim=${simPort}`));
    await expect(page.getByTestId('startup')).toContainText('OP-XY 1.2.1', { timeout: 20_000 });
    expect(new URL(page.url()).pathname).toBe('/manage/');
    await expect(nav(page, 'Mods')).toHaveCount(0);

    await nav(page, 'Firmware').click();
    await expect(page.locator(`[data-firmware=${LOADER}]`)).toBeVisible();
    const rows = await page.locator('[data-firmware]').count();
    expect(rows).toBeGreaterThan(1);
    await expect(nav(page, 'Firmware')).toHaveAccessibleName(`Firmware ${rows} firmwares`);
    await expect(nav(page, 'Firmware')).toHaveText(`Firmware${rows}`);
    const pick = (id: string) => page.locator(`[data-firmware="${id}"] label`).first().click();
    await pick(LOADER);
    await expect(nav(page, 'Mods')).toHaveAccessibleName('Mods 1 of 2 mods on');
    await nav(page, 'Mods').click();
    await page.getByRole('switch', { name: 'halo on' }).click(); // waits for the next boot
    await expect(nav(page, 'Mods')).toHaveText('Mods2/2');
    await expect.poll(waitingSwitches).toEqual(['+halo']);

    await nav(page, 'Firmware').click();
    await pick('opxy-121');
    await expect(nav(page, 'Mods')).toHaveCount(0);
    await page.goBack(); // to the Mods page
    await expect(page.getByTestId('startup')).toBeVisible();
    await expect(page.getByTestId('mods')).toHaveCount(0);
  } finally {
    await page.close();
    await removeLoader();
    rmSync(folder, { recursive: true, force: true });
  }
});

test('Mods: listed with why one did not load, switched for the next boot, added several at once', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const folder = join(simRoot, 'open-xy');
  const settings = join(folder, 'settings.json');
  const saved = () => JSON.parse(readFileSync(settings, 'utf8')) as Record<string, unknown>;
  const put = (path: string, data: Uint8Array) => {
    mkdirSync(dirname(join(folder, path)), { recursive: true });
    writeFileSync(join(folder, path), data);
  };
  const file = (name: string, data: Uint8Array) => ({ name, mimeType: '', buffer: Buffer.from(data) });
  rmSync(folder, { recursive: true, force: true });
  await addLoader(true);
  const page = await newPage();
  try {
    await page.goto(appUrl(`?sim=${simPort}`));
    await nav(page, 'Mods').click({ timeout: 20_000 });
    const mods = page.getByTestId('mods');
    await expect(mods.getByTestId('drop-zone')).toContainText('No mods yet.');
    await expect(mods.getByRole('table')).toHaveCount(0);
    const zoneHeight = async () => (await mods.getByTestId('drop-zone').boundingBox())!.height;
    expect(await zoneHeight()).toBeGreaterThan(150);

    // after a start of Open-XY that had no room for one of them
    const about = { description: 'Dry grit for <b>drums</b>.', how_to: 'Raise the send. Turn knob 1.' };
    const dust = xymod('dust', { name: 'Dust', version: 'v1.2', kind: 'effect', ...about });
    const halo = xymod('halo', { name: 'Halo' });
    const own = { note: 'keep', options: { dust: { tone: 4 } } };
    put('settings.json', modSettings(['dust', 'halo'], own));
    const status = modStatusFile({ dust: [28, 'heap-budget', xymodCrc(dust)], halo: [0, '', xymodCrc(halo)] });
    for (const role of ['audio', 'gui']) put(`logs/status-${role}.json`, status);
    const first = [file('dust.xymod', dust), file('halo.xymod', halo)]; // over USB, so the OP-XY reads them too
    await mods.getByTestId('drop-zone').locator('input[type=file]').setInputFiles(first);
    const row = (id: string) => mods.locator(`[data-mod=${id}]`);
    await expect(row('dust')).toContainText('DustThe other mods left it too little memory.', {
      timeout: 20_000,
    });
    await expect(row('dust')).toContainText('effect');
    expect(await zoneHeight()).toBeLessThan(70); // with mods, one row
    await expect(row('halo').locator('[data-problem]')).toHaveCount(0);

    // the picked mod's details beside the list, the first one's at first; its switch and bin don't pick a mod
    const panel = mods.getByTestId('mod-panel');
    const name = (title: string) => row(title.toLowerCase()).getByRole('button', { name: title, exact: true });
    await expect(name('Dust')).toHaveAttribute('aria-pressed', 'true');
    const facts = `effect · v1.2 · ${dust.length} B`;
    await expect(panel).toHaveText(`Dust${facts}${about.description}How to use${about.how_to}`);
    await row('halo').getByRole('cell', { name: 'synth' }).click();
    await expect(name('Dust')).toHaveAttribute('aria-pressed', 'false');
    await expect(panel).toHaveText(`Halosynth · ${halo.length} B`); // no description, no guide: nothing about them
    await row('dust').getByRole('button', { name: 'Delete Dust' }).click();
    await page.getByRole('alertdialog').getByRole('button', { name: 'Cancel' }).click();
    await expect(name('Halo')).toHaveAttribute('aria-pressed', 'true');
    await name('Dust').focus();
    await page.keyboard.press('Enter');
    await expect(panel).toContainText('How to use');
    // no room beside it: under the row, closed by a second click
    await page.setViewportSize({ width: 390, height: 800 });
    const details = mods.getByTestId('mod-details');
    await expect(panel).toHaveCount(0);
    await expect(name('Dust')).toHaveAttribute('aria-expanded', 'true');
    await expect(details).toHaveText(`${facts}${about.description}How to use${about.how_to}`);
    await name('Dust').click();
    await expect(details).toHaveCount(0);
    await name('Halo').click();
    await expect(details).toHaveText(`synth · ${halo.length} B`);
    await page.setViewportSize({ width: 1280, height: 720 });

    // a switch: kept for the next boot, the file as it was; what the last start said no longer holds
    await mods.getByRole('switch', { name: 'Halo on' }).click();
    await expect(mods.getByRole('switch', { name: 'Halo on' })).not.toBeChecked();
    await expect(row('dust').locator('[data-problem]')).toHaveCount(0);
    await expect.poll(waitingSwitches).toEqual(['-halo']);
    expect(saved()).toMatchObject({ ...own, modules: { dust: { enabled: true }, halo: { enabled: true } } });

    // several files at once: the refused one says why, the others are added and on
    const silt = xymod('silt', { name: 'Silt', kind: 'drum' });
    const files = [file('notes.xymod', Buffer.from('notes')), file('silt (1).xymod', silt), file('b.xymod', dust)];
    await mods.getByTestId('drop-zone').locator('input[type=file]').setInputFiles(files);
    await expect(mods.getByRole('alert')).toContainText("notes.xymod can't be addedIt is not a mod package.");
    await expect(mods.getByTestId('mods-status')).toHaveText('2 mods are on your OP-XY.');
    await expect(mods.getByRole('switch', { name: 'Silt on' })).toBeChecked();
    expect(readFileSync(join(folder, 'modules/silt.xymod')).equals(silt)).toBe(true);
    expect(saved()).toMatchObject({ ...own, modules: { halo: { enabled: true }, silt: { enabled: true } } });

    // the filters: by arrow keys too; "On only" keeps what is switched off there until another is picked
    const show = mods.getByRole('radiogroup', { name: 'Show' });
    const ids = () => mods.locator('[data-mod]').evaluateAll((all) => all.map((tr) => tr.getAttribute('data-mod')));
    const kinds = mods.getByRole('columnheader', { name: 'Kind' });
    expect(await ids()).toEqual(['dust', 'halo', 'silt']); // an effect, a synth, a drum
    await expect(kinds).toBeVisible();
    await show.getByRole('radio', { name: 'Drums' }).click();
    expect(await ids()).toEqual(['silt']);
    await expect(kinds).toBeVisible();
    await expect(panel).toContainText('Siltdrum'); // Halo, picked before, isn't listed
    await page.keyboard.press('ArrowRight', { delay: 50 }); // (Radix picks while the key is down)
    await expect(show.getByRole('radio', { name: 'Samplers' })).toBeChecked();
    await expect(mods.getByTestId('mods-listed')).toHaveText('No mods of this kind.');
    await expect(mods.getByRole('table')).toHaveCount(0);
    await show.getByRole('radio', { name: 'On only' }).click();
    expect(await ids()).toEqual(['dust', 'silt']);
    await expect(kinds).toBeVisible();
    await mods.getByRole('switch', { name: 'Silt on' }).click();
    await expect(mods.getByRole('switch', { name: 'Silt on' })).not.toBeChecked();
    expect(await ids()).toEqual(['dust', 'silt']);
    // "Off only" the other way round
    await show.getByRole('radio', { name: 'Off only' }).click();
    expect(await ids()).toEqual(['halo', 'silt']);
    await expect(kinds).toBeVisible();
    await mods.getByRole('switch', { name: 'Halo on' }).click();
    await expect(mods.getByRole('switch', { name: 'Halo on' })).toBeChecked();
    expect(await ids()).toEqual(['halo', 'silt']);
    await mods.getByRole('switch', { name: 'Halo on' }).click();
    await expect(mods.getByRole('switch', { name: 'Halo on' })).not.toBeChecked();
    await show.getByRole('radio', { name: 'Synths' }).click();
    expect(await ids()).toEqual(['halo']);
    // a file added that the filter would hide brings back All
    await mods.getByRole('button', { name: 'Close' }).click();
    await mods
      .getByTestId('drop-zone')
      .locator('input[type=file]')
      .setInputFiles([file('silt.xymod', silt)]);
    // the OP-XY reads its mods again at a quiet moment before the switch that waited goes
    await expect
      .poll(async () => {
        await advance(simControl, 500);
        return mods.getByTestId('mods-status').textContent();
      })
      .toBe('silt.xymod is on your OP-XY.');
    await expect(show.getByRole('radio', { name: 'All' })).toBeChecked();
    await expect(mods.getByRole('switch', { name: 'Silt on' })).toBeChecked();

    // two unfinished starts, two crashes, or both keep every mod off: the button deletes what does, and nothing else
    const record = (schema: string, more: object) =>
      Buffer.from(JSON.stringify({ schema: `open-xy.${schema}`, schema_version: 1, ...more }));
    const listed = () => readdirSync(folder, { recursive: true }).map(String).sort();
    const held = mods.getByTestId('mods-held');
    const letLoad = async (says: string, gone: string[]) => {
      await page.reload();
      await expect(held).toContainText(says, { timeout: 20_000 });
      const before = listed();
      await held.getByRole('button', { name: 'Let mods load again' }).click();
      await expect(mods.getByTestId('mods-status')).toHaveText('Mods load again the next time Open-XY starts.');
      await expect(held).toHaveCount(0);
      expect(listed()).toEqual(before.filter((path) => !gone.includes(path)));
    };
    await expect(held).toHaveCount(0);
    put('logs/starting.json', record('starting', { attempts: 2 }));
    put('crash.json', record('crash', { unattributed_in_a_row: 1 })); // one crash holds nothing: kept
    await letLoad("didn't finish its last two starts", ['logs/starting.json']);
    put('logs/starting.json', record('starting', { attempts: 1 })); // nor does one unfinished start
    put('crash.json', record('crash', { unattributed_in_a_row: 2 }));
    await letLoad('crashed twice with mods on', ['crash.json']);
    put('logs/starting.json', record('starting', { attempts: 2 }));
    put('logs/starting-gui.json', record('starting', { attempts: 2 })); // the other processor's
    put('crash.json', record('crash', { unattributed_in_a_row: 2 }));
    const all = ['logs/starting.json', 'logs/starting-gui.json', 'crash.json'];
    await letLoad("didn't finish its last two starts", all);

    // settings from a newer Open-XY: shown, never changed
    const newer = modSettings(['halo'], { schema_version: 2 });
    put('settings.json', newer);
    await page.reload();
    const halos = mods.getByRole('switch', { name: 'Halo on' });
    await expect(halos).toBeChecked({ timeout: 20_000 });
    await expect(halos).toBeDisabled();
    await expect(mods.getByRole('button', { name: 'Delete Halo' })).toBeDisabled();
    // dropped anywhere on the page
    const data = await page.evaluateHandle(
      (bytes) => {
        const transfer = new DataTransfer();
        transfer.items.add(new File([new Uint8Array(bytes)], 'moth.xymod'));
        return transfer;
      },
      [...xymod('moth', { name: 'Moth' })],
    );
    await mods.dispatchEvent('drop', { dataTransfer: data });
    await expect(mods.getByTestId('mods-status')).toContainText('moth.xymod is on your OP-XY, but not turned on');
    await expect(row('moth')).toBeVisible();
    expect(readFileSync(settings).equals(newer)).toBe(true);
    await expect.poll(waitingSwitches).toEqual([]); // Halo's goes at a quiet moment: not left for the next test
  } finally {
    await page.close();
    await removeLoader();
    rmSync(folder, { recursive: true, force: true });
  }
});

test('Mods: one deleted, on or damaged, asks first and goes with its setting; a failure says what is left', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const folder = join(simRoot, 'open-xy');
  const at = (id: string) => join(folder, `modules/${id}.xymod`);
  const saved = () => JSON.parse(readFileSync(join(folder, 'settings.json'), 'utf8')) as Record<string, unknown>;
  rmSync(folder, { recursive: true, force: true });
  mkdirSync(join(folder, 'modules'), { recursive: true });
  const dust = xymod('dust', { name: 'Dust', kind: 'effect' });
  writeFileSync(at('dust'), dust);
  writeFileSync(at('halo'), xymod('halo', { name: 'Halo' }));
  writeFileSync(at('dust (1)'), dust); // misnamed: Dust too
  writeFileSync(at('torn'), dust.slice(0, -16));
  const own = { note: 'keep', options: { dust: { tone: 4 } } };
  writeFileSync(join(folder, 'settings.json'), modSettings(['dust', 'halo'], own));
  writeFileSync(join(folder, 'state.json'), 'numbers');
  await addLoader(true);
  const page = await newPage();
  try {
    await page.goto(appUrl(`?sim=${simPort}`));
    await nav(page, 'Mods').click({ timeout: 20_000 });
    const mods = page.getByTestId('mods');
    const ids = () => mods.locator('[data-mod]').evaluateAll((all) => all.map((tr) => tr.getAttribute('data-mod')));
    const ask = page.getByRole('alertdialog');
    const press = (name: string) => mods.getByRole('button', { name: `Delete ${name}`, exact: true }).click();
    await press('Dust');
    await expect(ask).toContainText("Delete Dust?It's removed from your OP-XY. This can't be undone.");
    await ask.getByRole('button', { name: 'Cancel' }).click();
    expect(existsSync(at('dust'))).toBe(true);
    await press('Dust');
    await ask.getByRole('button', { name: 'Delete' }).click();
    await expect.poll(ids).toEqual(['dust (1)', 'halo', 'torn']);
    expect(existsSync(at('dust'))).toBe(false);
    expect(saved()).toMatchObject({ ...own, modules: { halo: { enabled: true } } });
    expect(saved()['modules']).not.toHaveProperty('dust');
    for (const [id, left] of [
      ['dust (1)', ['halo', 'torn']],
      ['torn', ['halo']],
    ] as const) {
      await expect(mods.getByRole('switch', { name: id === 'torn' ? 'torn on' : 'Dust on' })).toBeDisabled();
      await press(`${id}.xymod`);
      await expect(ask).toContainText(`Delete ${id}.xymod?`);
      await ask.getByRole('button', { name: 'Delete' }).click();
      await expect.poll(ids).toEqual(left);
    }

    // a switch that waits for the next boot goes with its mod
    // (sent, not written into its folder: the menu takes a switch only for a mod it knows of)
    await page.goto('about:blank'); // gives the link back
    await onDevice((client) => sendMods(client, new Map([['dust', dust]])));
    await page.goto(appUrl(`manage/mods/?sim=${simPort}`));
    await mods.getByRole('switch', { name: 'Dust on' }).click({ timeout: 20_000 });
    await expect.poll(waitingSwitches).toEqual(['+dust']);
    await press('Dust');
    await ask.getByRole('button', { name: 'Delete' }).click();
    await expect.poll(ids).toEqual(['halo']);
    await expect.poll(waitingSwitches).toEqual([]);

    // marked in the menu for its next boot: struck through with "Keep", which takes the mark away
    const menuInput = async (line: string) => {
      expect((await control(simControl, line))['ok']).toBe(true);
      await advance(simControl, 100);
    };
    // (home's first row: knob 1 down two and pushed, then m2 on the only mod)
    for (const line of ['knob 1 2', 'knob 1 2', 'realkey 10 1', 'realkey 10 0', 'realkey 7 1', 'realkey 7 0'])
      await menuInput(line);
    await expect.poll(async () => (await waitingSwitches()).join()).toMatch(/^!5[0-9a-f]{8}halo$/);
    await page.evaluate(() => window.dispatchEvent(new Event('focus'))); // the page's next look, at once
    await expect(mods.locator('[data-mod=halo]')).toContainText('Deleted the next time Open-XY starts.');
    await expect(mods.getByRole('switch', { name: 'Halo on' })).toBeDisabled();
    await expect(mods.getByRole('button', { name: 'Delete Halo' })).toHaveCount(0);
    await mods.getByRole('button', { name: 'Keep Halo' }).click();
    await expect(mods.locator('[data-mod=halo]')).not.toContainText('Deleted');
    await expect.poll(waitingSwitches).toEqual([]);
    expect(saved()['modules']).toEqual({ halo: { enabled: true } });

    // its file can't go (a folder has its name by now): off, still there, and the notice says both
    rmSync(at('halo'));
    mkdirSync(at('halo'));
    await press('Halo');
    await ask.getByRole('button', { name: 'Delete' }).click();
    await expect(page.getByTestId('notice')).toContainText(
      "Halo is off, but couldn't be deleted. A folder, not a file.",
    );
    expect(saved()['modules']).toEqual({});
    expect(readFileSync(join(folder, 'state.json'), 'utf8')).toBe('numbers');
  } finally {
    await page.close();
    await removeLoader();
    rmSync(folder, { recursive: true, force: true });
  }
});

test('Mods: the files an older Open-XY left in content/ are offered and removed, everything else stays', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const at = (path: string) => join(simRoot, 'content', path);
  const put = (path: string, data: string) => {
    mkdirSync(dirname(at(path)), { recursive: true });
    writeFileSync(at(path), data);
  };
  const listed = () =>
    readdirSync(at(''), { recursive: true, withFileTypes: true })
      .filter((e) => e.isFile())
      .map((e) => join(e.parentPath, e.name).slice(at('').length + 1))
      .sort();
  // as Open-XY 0.0.7 and 0.0.8 wrote them: each matches the published list
  const preset = (type: string, params?: number[]) =>
    `${JSON.stringify({ ...(params && { params }), platform: 'OP-XY', type, version: 1 }, null, 2)}\n`;
  const old = {
    'aux_presets/cv/init.json': preset('cv'),
    'aux_presets/conductor/init.json': preset('conductor', [1366, 2340, 2729, 16384, 13107, 12288, 0, 9830]),
    'aux_presets/conductor/jazz.json': preset('conductor', [15017, 2340, 24575, 16384, 24575, 12288, 18022, 13107]),
    'aux_presets/omnifilter/open.json': preset('omnifilter', [32767, 0, 0, 16384, 0, 0, 0, 0]),
  };
  const kept = {
    'aux_presets/omnifilter/warm.json': preset('omnifilter', [1, 2, 3, 4, 5, 6, 7, 8]), // changed
    'presets/fm2op/mine.json': '{"mine":1}',
    'dlc/a-pack/aux_presets/cv/init.json': preset('cv'),
    'user/aux_presets/cv/init.json': preset('cv'),
  };
  const before = listed();
  // firmware the earlier tests added is set aside: what one uses, or may use, is not offered
  const library = join(simRoot, 'xy-forever/firmware');
  const aside = `${simRoot}-aside`;
  const others = readdirSync(library).filter((id) => id !== 'opxy-121');
  mkdirSync(aside, { recursive: true });
  for (const id of others) renameSync(join(library, id), join(aside, id));
  for (const [path, data] of Object.entries({ ...old, ...kept })) put(path, data);
  await addLoader(true);
  const page = await newPage();
  try {
    await page.goto(appUrl(`?sim=${simPort}`));
    await nav(page, 'Mods').click({ timeout: 20_000 });
    const line = page.getByTestId('old-mods');
    await expect(line).toContainText('An older Open-XY left 4 mod files that nothing uses.', { timeout: 20_000 });
    await line.getByRole('button', { name: 'Remove' }).click();
    await expect(page.getByTestId('mods-status')).toHaveText('Removed 4 mod files. 1 changed file stayed in place.', {
      timeout: 20_000,
    });
    await expect(line).toHaveCount(0);
    expect(listed()).toEqual([...before, ...Object.keys(kept)].sort());
    expect(existsSync(at('aux_presets/conductor'))).toBe(false);
  } finally {
    await page.close();
    await removeLoader();
    for (const id of others) renameSync(join(aside, id), join(library, id));
    rmSync(aside, { recursive: true, force: true });
    for (const folder of ['aux_presets', 'presets/fm2op', 'dlc/a-pack', 'user/aux_presets'])
      rmSync(at(folder), { recursive: true, force: true });
  }
});

interface Config {
  desired: { base: string; deleted?: string[] };
}

test('XY Forever 0.4.0 (protocol 1.42): the Device page alone, offering the pinned release', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const pinned = JSON.parse(readFileSync(new URL('../src/install/release.json', import.meta.url), 'utf8')) as {
    version: string;
  };
  const page = await newPage();
  try {
    await page.route('**/canary/release.json', (route) => route.fulfill({ status: 404 }));
    await relayHello(page, (info) =>
      info.replace(/;version=[^;]+/, ';version=0.4.0').replace(/proto=1\.[0-9]+/, 'proto=1.42'),
    );
    await page.goto(appUrl(`manage/settings/?sim=${simPort}`)); // Home connects, then back to the Device page alone
    await expect(page.getByTestId('outdated')).toBeVisible({ timeout: 20_000 });
    expect(new URL(page.url()).pathname).toBe('/manage/');
    await expect(page.getByRole('navigation', { name: 'Pages' }).getByRole('link')).toHaveText(['Device']);
    await expect(page.getByTestId('free-space')).toHaveCount(0);
    await expect(page.getByTestId('update-offer')).toHaveText(`${pinned.version} ready`);
    await expect(page.getByRole('button', { name: 'Update', exact: true })).toBeVisible();
  } finally {
    await page.close();
  }
});

test('an OP-XY older than the site: the Device page alone, its update, then every page', async () => {
  const { image, pin } = simRelease();
  const release = pin;
  const { version } = release;
  const page = await newPage();
  try {
    await serveRelease(page, release, image);
    await page.route('**/canary/release.json', (route) => route.fulfill({ status: 404 }));
    // the first progress report of each phase goes on to the page alone, once the bar has shown it: a busy page could
    // otherwise draw only the last of a burst of reports
    const barShows = (pattern: string) =>
      page
        .waitForFunction(
          (p) => (window as unknown as { barTexts: string[] }).barTexts.some((t) => new RegExp(p).test(t)),
          pattern,
          { timeout: 0 }, // (load: no bound but the test's)
        )
        .catch(() => {}); // the page closed
    const phases = new Set<number>();
    let installs = 0; // the first is answered busy, as while the menu saves something
    // an earlier release: an earlier version and protocol (outdated: only its update is sent)
    const restart = await relayOlderFirstBoot(
      page,
      (info) => info.replace(/;version=[^;]+/, ';version=0.1.0').replace(/proto=1\.[0-9]+/, 'proto=1.40'),
      (frame) => {
        if (frame.type !== v1.TYPE.progress) return undefined;
        const { phase } = v1.decodeProgressEvent(frame.payload);
        if (phases.has(phase)) return undefined;
        phases.add(phase);
        return barShows(phase === 2 ? 'Read back \\d+ of \\d+ sectors' : 'Written \\d+ of \\d+ sectors');
      },
      (frame) => frame.type === v1.TYPE['boot.install'] && installs++ === 0,
    );
    await page.addInitScript(() => {
      // every text the update's bar shows, as it shows it (the device's write and read-back progress)
      const seen: string[] = ((window as unknown as { barTexts: string[] }).barTexts = []);
      new MutationObserver(() => {
        const text = document.querySelector('[data-testid=work-line]')?.textContent;
        if (text && seen.at(-1) !== text) seen.push(text);
      }).observe(document, { subtree: true, childList: true, characterData: true });
    });
    // a site without the image (a dev server without it staged) says so on the page, in one line, once asked to update:
    // the page fetches it ahead of the click, without a word
    const page404 = (route: Route) => route.fulfill({ contentType: 'text/html', body: '<!doctype html>' });
    await page.route('**/release/os.ldr', page404);
    const ahead = page.waitForRequest('**/release/os.ldr');
    await page.goto(appUrl(`?sim=${simPort}`)); // Home switches to Manage by itself
    await ahead;
    const update = page.getByRole('button', { name: 'Update', exact: true });
    await update.waitFor();
    await expect(page.getByTestId('update-offer')).toHaveText(`${version} ready`);
    await expect(page.getByTestId('outdated')).toBeVisible();
    await expect(page.getByRole('navigation', { name: 'Pages' }).getByRole('link')).toHaveText(['Device']);
    await expect(page.getByTestId('free-space')).toHaveCount(0);
    const canarySwitch = page.getByRole('switch', { name: 'Canary builds' });
    await expect(canarySwitch).toHaveCount(0); // no canary: nothing to opt into, so no switch
    await expect(page.getByTestId('update-status')).toBeEmpty();
    await update.click();
    await expect(page.getByTestId('update-status')).toHaveText(
      `This site has no copy of XY Forever ${version} to send.`,
    );
    await page.unroute('**/release/os.ldr', page404);
    await update.click();
    await expect(page.getByTestId('update-status')).toHaveText(`XY Forever ${version} is running in the menu.`, {
      timeout: 30_000,
    });
    expect(restart()).toBe(2);
    expect(installs).toBe(2);
    await expect(page.locator('[data-fact=version]')).toHaveAttribute('data-image', release.image);
    expect(await page.getByTestId('work').count()).toBe(0); // the bar gone with the update
    const bar = await page.evaluate(() => (window as unknown as { barTexts: string[] }).barTexts);
    expect(bar.some((t) => /Written \d+ of \d+ sectors/.test(t))).toBe(true);
    expect(bar.some((t) => /Read back \d+ of \d+ sectors/.test(t))).toBe(true);
    expect(await update.count()).toBe(0);
    expect(new URL(page.url()).pathname).toBe('/manage/'); // the restart's drop kept the page
    await expect(page.getByTestId('outdated')).toHaveCount(0); // the current protocol: every page back
    await expect(page.getByTestId('startup')).toBeVisible();
    await expect(nav(page, 'Firmware')).toBeVisible();
  } finally {
    await page.close();
  }
});

test('from Open-XY with an XY Forever older than the site: its update, then the way back', async () => {
  const { image, pin } = simRelease();
  const page = await newPage();
  try {
    await serveRelease(page, pin, image);
    await page.route('**/canary/release.json', (route) => route.fulfill({ status: 404 }));
    await relayOlderFirstBoot(page, (info) =>
      info
        .replace(/;version=[^;]+/, ';version=0.1.0')
        .replace(/;image=[^;]+/, ';image=0ld0ld00') // (the test before may have installed this release)
        .replace(/proto=1\.[0-9]+/, 'proto=1.40'),
    );
    await page.goto(appUrl(`install/?from=open-xy&sim=${simPort}`));
    await expect(page.getByTestId('outdated')).toHaveText(
      'Your OP-XY needs a newer XY Forever for Open-XY. You’ll go back there when it’s updated.',
    );
    await page.getByRole('button', { name: 'Update', exact: true }).click();
    const dialog = page.getByTestId('ready');
    await expect(dialog).toContainText('XY Forever is updated', { timeout: 30_000 });
    await page.route('https://open-xy.com/', (route) => route.fulfill({ contentType: 'text/html', body: 'Open-XY' }));
    await dialog.getByRole('button', { name: 'Configure and install Open-XY' }).click();
    await page.waitForURL('https://open-xy.com/#connect');
  } finally {
    await page.close();
  }
});

test('only a visitor from Open-XY has links there: they wait while the OP-XY is written to and close the connection first', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const page = await newPage();
  const held: (() => void)[] = [];
  let hold = false;
  const open = new Set<object>();
  await page.routeWebSocket('**/xyf-relay?*', (socket) => {
    const server = socket.connectToServer();
    open.add(socket);
    socket.onMessage((message) => void (hold ? held.push(() => server.send(message)) : server.send(message)));
    socket.onClose(() => {
      open.delete(socket); // (it may be called twice)
      void server.close();
    });
  });
  const openAtArrival: number[] = [];
  await page.route('https://open-xy.com/', (route) => {
    openAtArrival.push(open.size);
    return route.fulfill({ contentType: 'text/html', body: 'Open-XY' });
  });
  await addLoader(true);
  const home = 'https://open-xy.com/#connect';
  const named = page.locator('.subtitle').getByRole('link', { name: 'Open-XY' });
  const link = page.getByRole('main').getByRole('link', { name: 'open-xy.com' });
  try {
    // anyone else
    await page.goto(appUrl());
    await expect(page.locator('.subtitle')).toContainText('official releases, Open-XY, and your own builds');
    await expect(named).toHaveCount(0);
    await page.goto(appUrl(`manage/firmware/?sim=${simPort}`));
    await expect(page.getByTestId('drop-zone')).toContainText('.ldr', { timeout: 20_000 });
    await expect(link).toHaveCount(0);
    await nav(page, 'Mods').click();
    await expect(page.getByTestId('drop-zone')).toContainText('No mods yet.');
    await expect(link).toHaveCount(0);

    await page.goto(appUrl('?from=open-xy'));
    await expect(named).toHaveAttribute('href', home);
    await page.goto(appUrl(`manage/mods/?from=open-xy&sim=${simPort}`));
    await expect(link).toHaveAttribute('href', home, { timeout: 20_000 });
    await nav(page, 'Firmware').click();
    await expect(page.getByTestId('drop-zone')).toContainText('Get Open-XY and its mods at open-xy.com');
    await expect(page.getByTestId('link')).toHaveText('Connected');
    hold = true;
    await page.locator('[data-firmware=opxy-121] label').first().click(); // saved as the startup firmware
    await expect(link).toBeDisabled();
    await expect(link).not.toHaveAttribute('href');
    hold = false;
    for (const send of held.splice(0)) send();
    await expect(link).toBeEnabled();
    await link.click();
    await page.waitForURL(home);
    expect(openAtArrival).toEqual([0]);
  } finally {
    await page.close();
    await removeLoader();
  }
});

test('switches Stable to Canary, then offers Stable back at once: the offer follows the running image', async () => {
  const { image, pin: stable } = simRelease();
  const canaryBytes = otherBuild(image);
  const sha256 = createHash('sha256').update(canaryBytes).digest('hex');
  const canary = {
    ...stable,
    sha256,
    image: sha256.slice(0, 8),
    channel: 'canary',
    commit: '0123456789abcdef0123456789abcdef01234567',
    date: '2026-11-23T10:00:00Z',
  };
  const page = await newPage();
  try {
    let running = stable.image; // the build the OP-XY reports: the last one the page downloaded to install
    await serveRelease(page, stable, image);
    await page.route('**/canary/release.json', (route) => route.fulfill({ json: canary }));
    await page.route('**/canary/os.ldr', (route) => {
      running = canary.image;
      return route.fulfill({ body: canaryBytes });
    });
    const restart = await relayHello(page, (info) => info.replace(/;image=[^;]+/, `;image=${running}`));
    await page.goto(appUrl(`?sim=${simPort}`)); // Home switches to Manage by itself
    const runs = (image: string) => expect(page.locator('[data-fact=version]')).toHaveAttribute('data-image', image);
    const none = page.getByTestId('update-none');
    const status = page.getByTestId('update-status');
    const canaryName = 'Canary 2026-11-23 (0123456)';
    const offer = page.getByTestId('update-offer');
    const go = page.getByRole('button', { name: 'Update', exact: true });
    const back = page.getByRole('button', { name: `Switch to stable ${stable.version}`, exact: true });
    const canarySwitch = page.getByRole('switch', { name: 'Canary builds' });

    await expect(page.locator('[data-fact=version]')).toHaveAttribute('data-image', stable.image, { timeout: 20_000 });
    await expect(none).toHaveText('Up to date'); // Stable chosen: already running
    // the switch sits on the version row, after the update status
    const [rowTop, switchTop] = await Promise.all([none.boundingBox(), canarySwitch.boundingBox()]);
    expect(Math.abs(rowTop!.y + rowTop!.height / 2 - (switchTop!.y + switchTop!.height / 2))).toBeLessThan(20);
    expect(switchTop!.x).toBeGreaterThan(rowTop!.x);
    await canarySwitch.click();
    await expect(offer).toHaveText(`Canary ${stable.version} (0123456) ready`);
    await expect(page.getByTestId('running-build')).toHaveCount(0); // the stable release: its version says it all
    await go.click();
    await expect(status).toHaveText(`${canaryName} is running in the menu.`, { timeout: 30_000 });
    expect(restart()).toBe(2);
    await runs(canary.image); // read again from the restarted OP-XY
    await expect(none).toHaveText('Up to date');

    await canarySwitch.click(); // no reload: the way back is offered, the last update's outcome cleared
    await expect(offer).toHaveCount(0); // the stable offer is the button alone
    await expect(back).toBeVisible();
    await expect(page.getByTestId('running-build')).toHaveText('canary 0123456'); // not a release: which build
    await expect(back).toBeEnabled();
    await expect(status).toHaveText('');
    await canarySwitch.click();
    await expect(none).toHaveText('Up to date');
  } finally {
    await page.evaluate(() => localStorage.removeItem('xyf.channel')).catch(() => {});
    await page.close();
  }
});

test('selects the preview build by default on preview deployments, and lets the user toggle back to Stable', async () => {
  const { image, pin: stable } = simRelease();
  const previewBytes = otherBuild(image);
  const sha256 = createHash('sha256').update(previewBytes).digest('hex');
  const preview = {
    ...stable,
    sha256,
    image: sha256.slice(0, 8),
    channel: 'preview',
    commit: '0123456789abcdef0123456789abcdef01234567',
    date: '2026-11-23T10:00:00Z',
  };
  const page = await newPage();
  try {
    let running = stable.image;
    await serveRelease(page, stable, image);
    await page.route('**/canary/release.json', (route) => route.fulfill({ json: preview }));
    await page.route('**/canary/os.ldr', (route) => {
      running = preview.image;
      return route.fulfill({ body: previewBytes });
    });
    await relayHello(page, (info) => info.replace(/;image=[^;]+/, `;image=${running}`));
    await page.goto(appUrl(`?sim=${simPort}`));
    const previewSwitch = page.getByRole('switch', { name: 'Preview build' });
    const offer = page.getByTestId('update-offer');
    const none = page.getByTestId('update-none');
    const back = page.getByRole('button', { name: `Switch to stable ${stable.version}`, exact: true });

    await expect(previewSwitch).toHaveAttribute('aria-checked', 'true', { timeout: 20_000 });
    await expect(offer).toHaveText(`Preview ${stable.version} (0123456) ready`);
    await expect(page.getByText(/not the tip of main/)).toBeVisible();

    // Toggling off switches to Stable (already running)
    await previewSwitch.click();
    await expect(previewSwitch).toHaveAttribute('aria-checked', 'false');
    await expect(none).toHaveText('Up to date');

    // Toggling back on and updating installs the preview build and names it as preview
    await previewSwitch.click();
    await page.getByRole('button', { name: 'Update', exact: true }).click();
    await expect(page.getByTestId('update-status')).toHaveText('Preview 2026-11-23 (0123456) is running in the menu.', {
      timeout: 30_000,
    });
    await previewSwitch.click();
    await expect(back).toBeVisible();
    await expect(page.getByTestId('running-build')).toHaveText('preview 0123456');
  } finally {
    await page.evaluate(() => localStorage.removeItem('xyf.channel')).catch(() => {});
    await page.close();
  }
});

test('a connection error shows in the notice', async () => {
  const page = await newPage();
  const failure = 'synthetic port selection error';
  await page.addInitScript((message) => {
    Object.defineProperty(navigator, 'serial', {
      value: {
        addEventListener: () => {},
        removeEventListener: () => {},
        getPorts: async () => [],
        requestPort: () => {
          throw new Error(message);
        },
      },
    });
  }, failure);
  await page.goto(appUrl());
  await page.getByRole('button', { name: 'Connect device' }).click(); // no OP-XY answers: the dialog
  await page.getByRole('button', { name: 'Find my OP-XY' }).click();
  await expect(page.getByTestId('notice')).toHaveText(failure);
  await expect(page.getByTestId('link')).toHaveText('Not connected');
  await page.close();
});

test('a browser that connected before opens on Home; its button offers Find and Install when no OP-XY answers', async () => {
  const page = await newPage();
  await page.addInitScript(() => {
    localStorage.setItem('xyf.granted', '1');
    Object.defineProperty(navigator, 'serial', {
      value: { addEventListener: () => {}, removeEventListener: () => {}, getPorts: async () => [] },
    });
  });
  await page.goto(appUrl('manage/'));
  await expect(page.getByRole('heading', { level: 1, name: /Keep your OP/ })).toBeVisible();
  expect(new URL(page.url()).pathname).toBe('/');
  await expect(page.getByTestId('link')).toHaveText('Not connected');
  await page.getByRole('button', { name: 'Open my OP-XY' }).click();
  const dialog = page.getByTestId('connect');
  await expect(dialog.getByRole('button', { name: 'Find my OP-XY' })).toBeVisible();
  await dialog.getByRole('link', { name: 'Install XY Forever' }).click();
  await expect(page.getByTestId('connect')).toHaveCount(0);
  expect(new URL(page.url()).pathname).toBe('/install/');
  await page.close();
});

test('a link cut while a pack is sent: the notice says so, not "Not connected"', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const page = await newPage();
  let pieces = 0;
  await page.routeWebSocket('**/xyf-relay?*', (socket) => {
    const server = socket.connectToServer();
    const requests = new v1.FrameParser();
    socket.onMessage((message) => {
      if (pieces >= 3) return;
      for (const frame of requests.feed(Buffer.from(message)))
        if (frame.type === v1.TYPE['file.write_data'] && ++pieces === 3) {
          socket.close(); // the cable pulled mid-send
          server.close();
          return;
        }
      server.send(message);
    });
    server.onMessage((message) => socket.send(message));
  });
  await page.goto(appUrl(`manage/sound-packs/?sim=${simPort}`));
  await expect(page.getByTestId('drop-zone')).toBeVisible({ timeout: 20_000 });
  const pack = Buffer.alloc(64 * 1024);
  pack.set([0xba, 0xbe, 0xca, 0xfe], 0);
  pack.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
  pack[0x44] = 6; // a sound pack, not an OS update
  await page.locator('input[type=file]').first().setInputFiles({ name: 'cut.tfw', mimeType: '', buffer: pack });
  await expect(page.getByTestId('notice')).toHaveText('The connection to your OP-XY was lost while sending cut.tfw.');
  await expect(page.getByTestId('link')).toHaveText('Not connected');
  await page.close();
});

test('Files: protected system entries are read-only, including in a multi-file upload', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const marker = 'Bootloader.DEV';
  const inbox = 'Upgrade';
  const sibling = 'notes.txt';
  const page = await newPage();
  const file = (name: string) => ({ name, mimeType: 'text/plain', buffer: Buffer.from('new') });
  try {
    writeFileSync(join(simRoot, marker), 'marker');
    mkdirSync(join(simRoot, inbox));
    await page.goto(appUrl(`manage/files/?sim=${simPort}&dir=system`));
    const button = (name: string) => page.getByRole('button', { name, exact: true });
    await expect(button(`Download ${marker}`)).toBeVisible();
    for (const name of [marker, inbox]) {
      await expect(button(`Duplicate ${name}`)).toBeVisible();
      await expect(button(`Rename or move ${name}`)).toHaveCount(0);
      await expect(button(`Delete ${name}`)).toHaveCount(0);
    }
    const picker = page.locator('input[type=file]');
    await picker.setInputFiles([file(sibling), file(marker.toLowerCase())]);
    await expect(page.getByTestId('notice')).toContainText('No files were sent.');
    expect(existsSync(join(simRoot, sibling))).toBe(false);
    await picker.setInputFiles(file(sibling));
    await expect(button(`Rename or move ${sibling}`)).toBeVisible();
    await expect(button(`Delete ${sibling}`)).toBeVisible();
    const replacement = Buffer.from('replacement');
    await picker.setInputFiles({ ...file(sibling), buffer: replacement });
    await button('Replace').click();
    await expect(page.locator(`[data-name="${sibling}"]`)).toHaveAttribute('data-size', String(replacement.length));
    expect(readFileSync(join(simRoot, sibling))).toEqual(replacement);
    await expect(page.getByTestId('notice')).toHaveCount(0);
    await picker.setInputFiles(file(marker)); // even an exact match must not offer Replace
    await expect(page.getByTestId('notice')).toContainText('never changed by hand');
    await expect(button('Replace')).toHaveCount(0);
  } finally {
    await page.close();
    for (const name of [marker, inbox, sibling]) rmSync(join(simRoot, name), { recursive: true, force: true });
  }
});

test('Files: an upload says Checking while the OP-XY reads the file back, as Sound packs does; a download shows its percent', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const page = await newPage();
  let release: (() => void) | undefined;
  const hold = new Set<number>([v1.TYPE['file.write_end']]); // the replies held
  await page.routeWebSocket('**/xyf-relay?*', (socket) => {
    const server = socket.connectToServer();
    const replies = new v1.FrameParser();
    socket.onMessage((message) => server.send(message));
    server.onMessage((message) => {
      for (const frame of replies.feed(Buffer.from(message))) {
        const bytes = Buffer.from(v1.encodeFrame(frame.type, frame.seq, frame.payload));
        if (hold.has(frame.type & ~v1.REPLY)) release = () => socket.send(bytes); // held
        else socket.send(bytes);
      }
    });
  });
  await page.goto(appUrl(`manage/files/?sim=${simPort}&dir=system`));
  await expect(page.getByRole('navigation', { name: 'Folder' })).toHaveText('OP-XY/system', { timeout: 20_000 });
  await page
    .locator('input[type=file]')
    .first()
    .setInputFiles({ name: 'check.txt', mimeType: 'text/plain', buffer: Buffer.from('checked') });
  await expect(page.getByRole('region', { name: 'Checking check.txt' })).toBeVisible();
  await expect.poll(() => release !== undefined).toBe(true);
  release!();
  await expect(page.getByRole('region', { name: 'Checking check.txt' })).toHaveCount(0);
  await expect(page.locator('[data-path="/yaffs2/check.txt"]')).toBeVisible();
  release = undefined;
  hold.add(v1.TYPE['file.read_stream']);
  const saved = page.waitForEvent('download');
  await page.getByRole('button', { name: 'Download check.txt', exact: true }).click();
  await expect(page.getByRole('progressbar', { name: 'Downloading' })).toHaveAttribute('aria-valuenow', '0');
  await expect.poll(() => release !== undefined).toBe(true);
  hold.clear();
  release!();
  await saved;
  rmSync(join(simRoot, 'check.txt'));
  await page.close();
});

test('a change on the Files page shows on the others, and one made there on the Files page', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const made = ['content/dlc', 'xy-forever/inbox'].map((path) => join(simRoot, path));
  for (const path of made) mkdirSync(path, { recursive: true });
  const page = await newPage();
  const packsOn = page.getByLabel(/^\d+ of \d+ packs on$/);
  try {
    await page.goto(appUrl(`manage/sound-packs/?sim=${simPort}`));
    await expect(page.getByTestId('drop-zone')).toContainText('No sound packs yet.', { timeout: 20_000 });
    await nav(page, 'Files').click();
    for (const name of ['system', 'content', 'dlc'])
      await page.getByRole('button', { name: `${name}/`, exact: true }).click();
    await page.getByRole('button', { name: 'New folder' }).click();
    await page.getByRole('textbox', { name: 'New folder' }).fill('mine');
    await page.getByRole('button', { name: 'Create' }).click();
    await expect(packsOn).toHaveText('1/1');
    await nav(page, 'Sound packs').click();
    await expect(page.locator('[data-pack=mine]')).toBeVisible();
    await nav(page, 'Files').click();
    for (const name of ['system', 'content', 'dlc'])
      await page.getByRole('button', { name: `${name}/`, exact: true }).click();
    await page.getByRole('button', { name: 'Delete mine' }).click();
    await page.getByRole('alertdialog').getByRole('button', { name: 'Delete' }).click();
    await expect(packsOn).toHaveText('0/0');
    // the inbox listed, then a pack sent on the Sound packs page
    await page.getByRole('button', { name: 'system', exact: true }).click();
    for (const name of ['xy-forever', 'inbox'])
      await page.getByRole('button', { name: `${name}/`, exact: true }).click();
    await expect(page.getByText('This folder is empty.')).toBeVisible();
    await nav(page, 'Sound packs').click();
    const tfw = Buffer.alloc(400);
    tfw.set([0xba, 0xbe, 0xca, 0xfe], 0);
    tfw.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
    tfw[0x44] = 6; // a sound pack, not an OS update
    await page.locator('input[type=file]').first().setInputFiles({ name: 'new.tfw', mimeType: '', buffer: tfw });
    await expect(page.locator('[data-pack="new.tfw"]')).toBeVisible();
    await page.goBack();
    await expect(page.locator('[data-path="/yaffs2/xy-forever/inbox/new.tfw"]')).toBeVisible();
  } finally {
    for (const path of made) rmSync(path, { recursive: true, force: true });
    await page.close();
  }
});

test('Sound packs: an OP-XY from before protocol 1.61 holds 24 packs, the inbox counted; a full one takes no more, one past it says what to do', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const inbox = join(simRoot, 'xy-forever/inbox');
  const tfw = (n: number): Buffer => {
    const data = Buffer.alloc(400);
    data.set([0xba, 0xbe, 0xca, 0xfe], 0);
    data.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
    data[0x44] = data[0x80 + 0x9c] = 6; // a sound pack, not an OS update
    data[0x80 + 0x9c + 1] = n; // its own identity
    return data;
  };
  mkdirSync(inbox, { recursive: true });
  for (let n = 1; n < v1.MAX_PACKS - 1; n++) writeFileSync(join(inbox, `p${n}.tfw`), tfw(n));
  const page = await newPage();
  await relayHello(page, (info) => info.replace(/proto=[\d.]+/, 'proto=1.60'));
  try {
    await page.goto(appUrl(`manage/sound-packs/?sim=${simPort}`));
    await expect(page.getByTestId('drop-zone')).toBeVisible({ timeout: 20_000 });
    // Before the menu has identified this pack, the verified upload frees the page for another.
    await page
      .locator('input[type=file]')
      .first()
      .setInputFiles({ name: 'next.tfw', mimeType: '', buffer: tfw(98) });
    await expect(page.getByTestId('sound-packs-status')).toHaveText('next.tfw was uploaded and verified.');
    await expect(page.getByTestId('drop-zone')).toBeVisible();
    expect(readFileSync(join(inbox, 'next.tfw'))).toEqual(tfw(98));
    await page
      .locator('input[type=file]')
      .first()
      .setInputFiles({ name: 'last.tfw', mimeType: '', buffer: tfw(99) });
    // the OP-XY's own check of what was sent (each .tfw in the inbox read in turn, about 10 s), on its clock
    await expect
      .poll(
        async () => {
          await advance(simControl, 1000);
          return page.getByTestId('sound-packs-status').textContent();
        },
        { intervals: [50], timeout: 20_000 },
      )
      .toContain('last.tfw is on your OP-XY: it is imported');
    // full: no drop zone, why instead
    await expect(page.getByTestId('sound-packs-full')).toHaveText(
      '24 sound packs are on your OP-XY: the most it holds. To add another, delete one: it goes the next time your OP-XY starts.',
    );
    await expect(page.getByTestId('drop-zone')).toHaveCount(0);
    // one more copied in by hand: past the limit, the way out named
    writeFileSync(join(inbox, 'hand.tfw'), tfw(100));
    await page.reload();
    const over = page.getByRole('alert', { name: 'Too many sound packs' });
    await expect(over).toContainText('25 sound packs are on your OP-XY, more than the 24 it holds', {
      timeout: 20_000,
    });
    await over.getByRole('link', { name: 'Files' }).click();
    await expect(page.getByRole('navigation', { name: 'Folder' })).toHaveText('OP-XY/system/xy-forever/inbox', {
      timeout: 20_000,
    });
    expect(new URL(page.url()).searchParams.get('sim')).toBe(String(simPort));
  } finally {
    rmSync(inbox, { recursive: true, force: true });
    await page.close();
  }
});

test('Sound packs: a .tfw a pack on the OP-XY came from is refused before it is sent, the pack named', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const record = { schema: 'xy-forever.pack', schema_version: 1, source: 'dup.tfw', runs_on: 'official', bytes: 1 };
  mkdirSync(join(simRoot, 'content/dlc/dup'), { recursive: true });
  writeFileSync(join(simRoot, 'content/dlc/dup/manifest.json'), JSON.stringify({ name: 'Dup Pack' }));
  mkdirSync(join(simRoot, 'xy-forever/pack-records/dup'), { recursive: true });
  writeFileSync(join(simRoot, 'xy-forever/pack-records/dup/xyf-pack.json'), JSON.stringify(record));
  const page = await newPage();
  try {
    await page.goto(appUrl(`manage/content/?sim=${simPort}`)); // the page's old address opens it
    await page.waitForURL(appUrl(`manage/sound-packs/?sim=${simPort}`));
    await expect(page.locator('[data-pack=dup]')).toBeVisible({ timeout: 20_000 });
    const tfw = Buffer.alloc(400);
    tfw.set([0xba, 0xbe, 0xca, 0xfe], 0);
    tfw.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
    tfw[0x44] = 6; // a sound pack, not an OS update
    await page.locator('input[type=file]').first().setInputFiles({ name: 'dup.tfw', mimeType: '', buffer: tfw });
    await expect(page.getByRole('alert', { name: "dup.tfw can't be added" })).toContainText(
      'dup.tfw is on your OP-XY already, as Dup Pack.',
    );
    expect(existsSync(join(simRoot, 'xy-forever/inbox/dup.tfw'))).toBe(false);
  } finally {
    for (const path of ['content/dlc/dup', 'xy-forever/pack-records/dup'])
      rmSync(join(simRoot, path), { recursive: true, force: true });
    await page.close();
  }
});

test('Sound packs: a pack deleted on the OP-XY without a restart leaves the page', async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const [live, records] = ['content/dlc/gone', 'xy-forever/pack-records/gone'].map((path) => join(simRoot, path));
  const record = { schema: 'xy-forever.pack', schema_version: 1, source: 'gone.tfw', runs_on: 'official', bytes: 1 };
  for (const path of [live!, records!]) mkdirSync(path, { recursive: true });
  writeFileSync(join(live!, 'manifest.json'), JSON.stringify({ name: 'Gone Pack' }));
  writeFileSync(join(records!, 'xyf-pack.json'), JSON.stringify(record));
  const page = await newPage();
  try {
    await page.goto(appUrl(`manage/sound-packs/?sim=${simPort}`));
    const row = page.locator('[data-pack=gone]');
    await row.getByRole('button', { name: 'Delete' }).click({ timeout: 20_000 });
    const config = join(simRoot, 'xy-forever/config.json');
    const marked = () => existsSync(config) && readFileSync(config, 'utf8').includes('"deleted":["gone"]');
    await expect.poll(async () => (await advance(simControl, 500), marked()), { intervals: [20] }).toBe(true);
    const [SHIFT, M4] = [55, 9]; // apply, the menu stays
    for (const [key, pressed] of [
      [SHIFT, 1],
      [M4, 1],
      [M4, 0],
      [SHIFT, 0],
    ]) {
      expect((await control(simControl, `realkey ${key} ${pressed}`))['ok']).toBe(true);
      await advance(simControl, 100);
    }
    await expect.poll(async () => (await advance(simControl, 500), existsSync(live!)), { intervals: [20] }).toBe(false);
    // the page's next look, at once
    await expect
      .poll(
        async () => {
          await advance(simControl, 500);
          await page.evaluate(() => window.dispatchEvent(new Event('focus')));
          return row.count();
        },
        { intervals: [50] },
      )
      .toBe(0);
  } finally {
    for (const path of [live!, records!]) rmSync(path, { recursive: true, force: true });
    await page.close();
  }
});

test("device-browser-test.ts's steps: the Files page to system/xy-forever, a file up, down and deleted, then Disconnect", async () => {
  test.skip(found.why !== null, 'skipped: see the warning above');
  const page = await newPage();
  const name = 'device-script.txt';
  const data = Buffer.from("the device script's file");
  try {
    await page.goto(appUrl(`manage/?sim=${simPort}`));
    expect(await files.connect(page)).toContain('XY Forever');
    expect(await files.openDir(page)).toContain('firmware/');
    expect(await files.upload(page, name, data)).toBe(data.length);
    expect(readFileSync((await (await files.download(page, name)).path())!)).toEqual(data);
    await files.remove(page, name);
    expect(existsSync(join(simRoot, 'xy-forever', name))).toBe(false);
    expect(await files.disconnect(page)).toContain('Not connected');
  } finally {
    rmSync(join(simRoot, 'xy-forever', name), { force: true });
    await page.close();
  }
});
