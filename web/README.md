# XY Forever Web

The friendly front end for XY Forever, the firmware and mod manager for the OP-XY: a package manager for
Open-XY mods and a file manager, talking to the OP-XY over Web Serial. Desktop Chrome (or Edge) only.

The host never assembles firmware: it sends mod packages and asks the OP-XY to build.
Mods are off for launch (#393, `src/flags.ts`): no Mods page or link; its tests turn them on (`globalThis.xyfMods`).

## Run

From the repository root (the tools pinned in `mise.toml`; `pnpm install` covers `web/` and `clients/ts`):

```sh
pnpm install
mise run web         # pnpm run dev in web/: http://127.0.0.1:5173/
```

Open it in Chrome, start the OP-XY into the XY Forever menu, connect USB: the site switches to Manage by itself on a
computer that connected before; otherwise select Connect device, then Find my OP-XY.
For development without a device, start the simulator from the repository root
(`mise run sim`, port 7341; it needs the private stock files, see `../docs/operating/first-install.md`) and open
`http://127.0.0.1:5173/?sim=7341` (the dev server relays a WebSocket to the simulator's TCP port).

## Pages

React 19, Tailwind 4 and shadcn/ui (`src/components/ui`), one component per page in `src/pages`. The connection lives
in a Zustand store outside React (`src/connection.ts`); device data comes through TanStack Query, and every device
action is a mutation in one shared scope, so the OP-XY gets one at a time (`src/device.ts`). The port chooser opens only
from a click.

Each page has its own path (TanStack Router, `src/routing.ts`). **Home** (`/`) introduces XY Forever and links to
**Install** (`/install/`, also reached by earlier links such as `/install/transfer`) and
**Manage** (`/manage` for the Device page, `/manage/mods/`,
`/manage/files/`). The earlier pages' links (`/connect`, `/device`, `/mods`, `/files`) lead to their Manage pages.
The build emits an HTML index for each route so direct links and reloads work on static hosting at `/`.

Home speaks to owners first, developers below: the hero, the boot sequence, three owner cards, For developers (one
`xyf` session, output excerpts without simulator timings; Copy writes the pip line), the roadmap's next line, the
install band. The boot diagram starts on stock, switches to XY Forever soon after it is half in view, then its box opens
into the menu screen, and resets once it is entirely offscreen; reduced motion shows the menu at once. That screen,
`src/assets/menu-home.png`, is rendered from the device code (`mise run web-menu`), never drawn: a Python test fails
while it is stale. The pictures are dot fields (`src/lib/dot-field.ts`, `src/lib/dot-motif.ts`), moving only in view.

The site opens on Home. When a port this browser was given before (or the simulator) answers as XY Forever, on
load, after the install's copy or when a port appears, the app takes the connection and switches to Manage
(`src/detect.ts`). Without a connection, Manage shows **Connect** in place of its pages and looks the same way;
after **Disconnect** (beside the link status) nothing reconnects without a click until a reload.

- **Connect**: Find my OP-XY over Web Serial, or the simulator with `?sim=PORT`; in browsers without Web Serial, the
  one thing to do.
- **Install** (#178, #283): installs XY Forever on a stock OP-XY as one live checklist that ticks itself (the dev
  menu's MTP over WebUSB, or a drag into Explorer on Windows; te-boot over Web MIDI only behind "I don't see 3. dev
  menu"); XY Forever then sets itself up in its menu, the page follows each step and hands off to Manage (**Mods** with mods on, else Device). It installs Stable, or the site's Canary (opt-in) or Preview (default on PR previews) build. The whole flow: [the Install page](docs/install.md).
- **Device**: what boots next and the XY Forever build, with the Update offer and Uninstall:
  [the Device page](docs/device.md).
- **Firmware**: the firmware library. Boots next, add a bare `os.ldr` under a name, replace, rename, mark for
  deletion: [the Firmware page](docs/device.md#firmware).
- **Content**: the sound packs, on or off, marked for deletion, and new `.tfw` packs sent to the inbox:
  [the Content page](docs/device.md#content).
- **Mods** (while mods are on): **Open-XY mods**: Open-XY's published kit (`https://open-xy.com/kit.json.gz`, read fresh each time, so
  a newer kit's entries show without a new deployment) and its release's builder (`core.mjs` from
  `https://open-xy.com/sdk/<version>/builder/`, with its imports beside it in the repository's layout), both loaded at
  run time (`src/kit/source.ts`; in development the dev server proxies them, the builder falling back to the release
  tag on jsDelivr). The builder checks the kit and finishes each machine's content; the app splits it into packages
  exactly as `modkit split` does (`src/kit/`); choose mods, send the base and the chosen packages, and save the
  selection (`config.set`). A kit it cannot package is refused with the reason, a failed download says what to do.
  When the live kit cannot be read or split, the site's pinned Open-XY 0.0.7 kit stands in ("(pinned)"): served here
  without teenage engineering's material (`scripts/web_open_xy.py`, run by the Pages build, with Open-XY's notices and
  sources), refilled from Open-XY's repository at v0.0.7 (`src/kit/pinned.ts`).
  The vendored v0.0.7 builder (`src/vendor/open-xy/builder/`) is the tests' reference and the pinned kit's builder.
  Packages on the device grouped by kind (synths, drums, samplers, effects, players, extensions) with their
  saved on/off state; add packages from a folder (a `modkit split` generation folder); remove a package or a whole set;
  **Mods on the OP-XY**: the mods it runs and Mod memory, saved as the device's Mods menu does
  (`config.set`: checked and kept, or refused with the reason; built the next time XY Forever starts).
- **Files**: browse `/yaffs2` (OP-XY in the breadcrumbs; the folder shown is `?dir=`, a folder's chevron unfolds it in
  place), download, upload, new folder, rename/move (by full path, in the row), copy, delete.
  Manual transfers can change `user/` and most of the drive. The page and device keep `bootloader.dev` and the stock
  `upgrade/` inbox read-only.

File and package removals ask first in plain words. The sidebar shows the pages while an OP-XY is connected, its free
space (`storage.space`) and the link with Disconnect; notices show over it.

## Uninstall

On the OP-XY: Settings → about → uninstall, then hold m4 until the band fills. In the web app:
**Uninstall XY Forever** on the **Device** page (device protocol 1.38 or later). After confirmation
the OP-XY restores official OS 1.2.1 and its content, removes its XY Forever library, mods and
settings, and restarts. Progress appears on the
device and in the connected browser. The device continues if USB disconnects. The browser confirms
the same unit returned to stock when its stock USB identity is visible. Otherwise it asks you to
confirm when the usual instrument screen appears.

## Test

```sh
mise run web-test    # the client's Vitest run, then this app's (test/: config parsing, mod grouping, path rules,
                     # the install checks and steps), then both type checks
mise run web-e2e     # Playwright: the app in the system Chrome against the simulator and fake devices (e2e/)
```

What each covers, budgets, targeted runs and the run against the OP-XY itself: [testing](docs/testing.md).

## The client library

`xy-forever-client` is a pnpm workspace package (`workspace:*`, `clients/ts`). Its `exports` point at its
TypeScript source, so Vite, Vitest and `tsc` use it as it is, with no build step; the dev server's simulator relay
and the e2e tests' simulator helpers come from its `./test/*` export.

## Release

The pinned release image, the canary and the Cloudflare Pages deployment are described in [release](docs/release.md).

## Not built yet

- Firmware library management beyond custom firmware, firmware and companion install, Bluetooth.
- Recursive delete of a non-empty folder, drag and drop upload, upload of folders.

## Licence

MIT, as the rest of the repository: see `../LICENSE`.
