// pnpm run test:e2e: the app in the system Chrome (headless) against the device simulator and fake devices (e2e/).
// One Vite dev server serves the whole run (webServer, on a free port chosen once and passed to the workers in the
// environment), so a cold dependency cache is optimized once. Files run in parallel, tests in a file in order (but
// install-sim.e2e.ts, parallel). Projects: app (Web Serial off) and install (Web Serial and WebUSB off: the pages use
// the fakes); bounds runs the planted hang (planted-hang.ts) in a nested run, the only place it runs (XYF_E2E_PLANTED),
// and only when asked for (`pnpm run test:e2e:bounds`, `mise run web-e2e-bounds`: CI runs it when the rig changes).
// Budgets (e2e/budgets.ts, enforced, on the work of a test's worker, Chrome and the simulators, e2e/cpu.ts: on macOS
// instructions retired, which a busy machine does not raise, on Linux CPU time; about twice an unloaded run's; scaled
// on slower hardware): each test's, by project, and the sum of the run's. The hang bounds, on wall time, stay the outer
// limit: each test (timeout) and the run (globalTimeout: twice the 90 s of a run beside a busy loop on every core and
// other checks); a hung page fails its test by name within its bound.
import { createServer } from 'node:net';
import { defineConfig } from '@playwright/test';
import type { PlaywrightTestOptions, PlaywrightWorkerOptions } from '@playwright/test';

function freePort(): Promise<number> {
  return new Promise((done, fail) => {
    const probe = createServer();
    probe.once('error', fail);
    probe.listen(0, '127.0.0.1', () => {
      const { port } = probe.address() as { port: number };
      probe.close(() => done(port));
    });
  });
}

const planted = process.env['XYF_E2E_PLANTED'] === '1';
process.env['XYF_E2E_PORT'] ??= String(await freePort()); // the workers load this file again: same port
const url = (process.env['XYF_E2E_URL'] = `http://127.0.0.1:${process.env['XYF_E2E_PORT']}/`);
/** The system Chrome (no browser download), headless; features: the Blink features switched off. Reduced motion on
 * every page, browser.newPage's too (a test that looks at the motion asks for it): an animation draws at the wall's
 * pace, so its work would grow as a busy machine slows the run, and count against the budgets (the Home and Device
 * pages' figure: 120 to 175 ms of the budgets' measure a second). */
const chrome = (features: string): Partial<PlaywrightTestOptions & PlaywrightWorkerOptions> => ({
  channel: 'chrome',
  headless: true,
  reducedMotion: 'reduce',
  launchOptions: { args: [`--disable-blink-features=${features}`] },
});

export default defineConfig({
  testDir: 'e2e',
  testMatch: '*.e2e.ts',
  timeout: 15_000,
  globalTimeout: planted ? 20_000 : 180_000,
  expect: { timeout: 5_000 },
  reporter: planted
    ? 'list'
    : [['list'], ['./e2e/budgets.ts', { runMs: 70_000, tests: { app: 4_000, install: 20_000, bounds: 15_000 } }]],
  outputDir: 'node_modules/.cache/playwright',
  workers: 3,
  forbidOnly: true,
  ...(planted
    ? {}
    : {
        webServer: {
          command: `node node_modules/vite/bin/vite.js --port ${process.env['XYF_E2E_PORT']} --strictPort --logLevel error`,
          url,
          timeout: 30_000,
          reuseExistingServer: false,
        },
      }),
  projects: planted
    ? [{ name: 'planted', testMatch: 'planted-hang.ts', timeout: 2_000, use: chrome('Serial,WebUSB') }]
    : [
        { name: 'app', testMatch: 'app.e2e.ts', use: chrome('Serial') },
        {
          name: 'install',
          testMatch: ['install.e2e.ts', 'install-sim.e2e.ts', 'serial-reads.e2e.ts'],
          use: chrome('Serial,WebUSB'),
        },
        { name: 'bounds', testMatch: 'hang-bound.e2e.ts' },
      ],
});
