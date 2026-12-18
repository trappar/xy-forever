# Testing the web app

The tests of the web app ([the web app](../README.md)); the client library's own are in
[its README](../../clients/ts/README.md). No test reaches a real OP-XY but the device run at the end.

## Unit tests and type check

`mise run web-test` runs the client's Vitest run, then this app's (`pnpm test`: `test/*.test.ts` in Node), then both
type checks (`pnpm run typecheck`: tsc once each; the build does not run it). `mise run web-test-changed` runs only the
tests of both packages that your uncommitted changes affect (Vitest `--changed`), or that import the files given
(`vitest related`). One file or test: `pnpm exec vitest run test/install.test.ts -t 'Mac'`. Budgets: as the client's
([its README](../../clients/ts/README.md)). `test/sections.test.ts` covers the switch from Install to Manage (found
and not found, on load and when a port appears) and Manage's own look, with the install checklist and `src/detect.ts`
as the page runs them; `test/checklist.test.ts` the checklist's ticks, stall clock and failure paths;
`test/update.test.ts` the update's steps and progress.

## Browser tests

`mise run web-e2e` (`pnpm run test:e2e`, Playwright; CI runs it when `web/`, `clients/ts` or the protocol change)
drives the app in the system Chrome, headless, never a downloaded browser:

- **One dev server per run.** `playwright.config.ts` starts Vite once (`webServer`, a free port passed to the
  workers); the specs share it, so a cold dependency cache is optimized once.
- **Projects.** `app` (`e2e/app.e2e.ts`: the switch from Install to Manage, the Device, Content and Files pages, a firmware refused, added,
  replaced, renamed and marked on the Firmware page, an update that restarts into the menu, a switch to Canary with
  Stable offered back at once, a connection error; `e2e/open-xy.e2e.ts`: Open-XY's catalog, the kit and the
  vendored builder served by the test: a failed download, a builder that cannot be loaded, and
  with the published 0.0.7 kit from the private fixtures a newer kit's late entry, a transfer and the pinned kit) against the
  simulator, Web Serial off in Chrome. `install` (`e2e/install.e2e.ts`: the Install checklist's ticks, its
  stall help and every refusal and guidance branch against fake te-boot MIDI and a fake dev-menu MTP device,
  `test/fake-devices.ts`, on the platform under test; `e2e/serial-reads.e2e.ts`: 3,000 file reads over the client's Web Serial transport; `e2e/install-sim.e2e.ts`: the install against the simulator, a stock OP-XY just
  after the write, through the client's fake Web Serial port, `clients/ts/test/fake-serial.ts`: the page follows
  the first start's setup step by step, the question is answered with PLAY on the simulated OP-XY, and the page
  hands over), Web Serial and WebUSB
  off. `bounds` (`e2e/hang-bound.e2e.ts`, only in `mise run web-e2e-bounds`: a check of the rig, so CI runs it when
  the rig's files change): a nested run of a planted hung page (`e2e/planted-hang.ts`) must fail, naming that test,
  within its bound.
- **The simulator.** The specs start `python -m xy_forever.sim` from the project venv on random ports, state in the
  private sessions folder (`XYF_PRIVATE` applies; `XYF_SIM_STATE` overrides app.e2e.ts's), removed afterwards;
  skipped with the reason without the private stock files or clang++; a missing venv fails the run. Device time
  moves only when a test moves it; the page's own timers run on Playwright's clock.
- **Budgets** (`e2e/budgets.ts`, enforced on CPU time: the worker's, Chrome's and the simulators', `e2e/cpu.ts`):
  each test's, by project, and the sum of the run's, about twice an unloaded run's and scaled on slower hardware
  (the client's `test/cpu.ts`); over one fails the run and names the test. Wall time is only reported. The hang
  bounds, on wall time, stay the outer limit: each test (`timeout`) and the run (`globalTimeout`). New specs import
  `test` and `expect` from `e2e/cpu.ts`.
- **The verified build.** The specs that install it (`e2e/needs.ts`) skip and say why when there is none, and fail
  when this checkout's verified build exists but is not found.
- **Targeted runs.** `pnpm exec playwright test --project install`, `pnpm exec playwright test e2e/app.e2e.ts -g
  'offline'` (from `web/`).

`tests/test_web.py` in the Python suite only checks that the web build output stays untracked.

## The app against the OP-XY

`web/scripts/device-browser-test.ts` drives the app in Chrome with no human step: Connect, the Device page, list
`/yaffs2/xy-forever`, upload a scratch file, download and compare it, delete it, list mod packages, disconnect.
PASS or FAIL per step, `result.json` and a screenshot per step in `--out`.

```sh
node scripts/device-browser-test.ts --out DIR --sim PORT   # the simulator through the dev server's relay
node scripts/device-browser-test.ts --out DIR --serial     # the OP-XY over Web Serial
node scripts/device-browser-test.ts --grant                # once, headed: pick the OP-XY in Chrome's chooser
```

`--serial` cannot answer Chrome's serial port chooser (no automation can), so it needs a Chrome profile
(`--profile`, default `<private>/xy-forever/chrome-device-test`; `<private>` is `XYF_PRIVATE` or `../private`)
that already holds a grant for the dev server's origin `http://127.0.0.1:5173`. Two ways to get one:

- once by hand: `--grant` opens that profile in a visible Chrome; pick the OP-XY in the list once. It waits for
  the grant, checks that a new launch connects without the chooser, and exits.
- the Chrome policy `SerialAllowUsbDevicesForUrls` (the vendor and product id of `USB_FILTERS`, that origin):
  no pick, but on macOS it is a managed preference and needs admin rights.

Serial runs hold the shared OP-XY device lock. The script prints a `NEED:` line if the granted port or lock is
unavailable, or if **Ask before USB control** is on. It stays a script, not a Playwright project: its grant step is
headed and waits for a person, and its persistent profile is per origin.
