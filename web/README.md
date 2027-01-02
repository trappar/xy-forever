# XY Forever Web

The website of XY Forever, the firmware manager for the OP-XY: it installs XY Forever, keeps the firmware library and
the sound packs, browses the OP-XY's files, and updates or uninstalls XY Forever, talking to the OP-XY over Web
Serial. Desktop Chrome (or Edge) only.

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
in a Zustand store outside React (`src/link/connection.ts`); device data comes through TanStack Query, and every device
action is a mutation in one shared scope, so the OP-XY gets one at a time (`src/link/device.ts`). The port chooser opens only
from a click.

`src/` holds the entry (`main.tsx`) and these folders, imported as `@/…` (but by `app/routing.ts`, which Node reads):

- `app/`: the routes, the shell, the notices and the questions.
- `link/`: the connection, the device calls, finding the OP-XY, the MTP uploads.
- `manage/`: what the Manage pages read and change: device data, settings, update, uninstall, the pure rules.
- `install/`: the Install checklist and its steps.
- `tutorial/`: the tutorial's lesson, for its page and the Install page's last step.
- `pages/`: one component per page; `components/`: the shared pieces (`components/ui`: shadcn/ui); `lib/`: helpers.

Each page has its own path (TanStack Router, `src/app/routing.ts`). **Home** (`/`) introduces XY Forever and links to
**Install** (`/install/`) and **Manage** (`/manage` for the Device page, `/manage/firmware/`, `/manage/sound-packs/`, `/manage/mods/`, `/manage/files/`,
`/manage/settings/`). An OP-XY whose XY Forever is older than the site has only the Device page, with its update.
The build emits an HTML index for each route so direct links and reloads work on static hosting at `/`.

The site opens on Home, or on Manage in a browser that connected before; a granted port (or the simulator) answering
as XY Forever switches it to Manage by itself (`src/link/detect.ts`). Home, the flow between the pages and the shared
header: [Home and the site's flow](docs/site.md).

- **Connect** (the header's button): an OP-XY this browser was given, else a dialog with Find my OP-XY over Web
  Serial (or the simulator with `?sim=PORT`); in browsers without Web Serial, the one thing to do.
- **Install**: installs XY Forever on a stock OP-XY as one live checklist (the dev menu switched on over Web MIDI,
  unless it is on already; then its MTP over WebUSB, or a drag into Explorer on Windows); XY Forever then sets itself up in its menu, the page follows each step and hands off to Manage's Device page. It installs Stable, or the site's Canary (opt-in) or Preview (default on PR previews) build. The whole flow: [the Install page](docs/install.md).
- **Tutorial** (`/tutorial/`): teaches XY Forever in eight steps while the person uses the OP-XY's knobs and buttons:
  [the tutorial](docs/site.md#the-tutorial).
- **Device**: the startup firmware and the XY Forever build, with the Update offer and Uninstall:
  [the Device page](docs/device.md).
- **Firmware**: the firmware library. Add an official `.tfw`, Open-XY `.zip` or custom `.ldr`, pick startup, mark for
  deletion: [the Firmware page](docs/device.md#firmware).
- **Sound packs**: on or off, marked for deletion, and new `.tfw` packs sent to the inbox:
  [the Sound packs page](docs/device.md#sound-packs).
- **Mods** (only while the startup firmware loads them): Open-XY's `.xymod` files, each on or off, why one did not load,
  new ones added, and one deleted:
  [the Mods page](docs/device.md#mods).
- **Files**: browse the two storages, named as MTP names them: `system` (`/yaffs2`) and `user` (`/fat32`, the OS's
  user files) under OP-XY in the breadcrumbs (the folder shown is `?dir=`, `system/content`; a folder's chevron unfolds
  it in place), download, upload, new folder, rename/move (by full path, in the row), copy, delete.
  Manual transfers can change all of `user` and most of `system`: the page and the device keep `bootloader.dev` and the
  stock `upgrade/` inbox read-only.

- **Settings**: the OP-XY's settings, each value with what it does, applied at once:
  [the Settings page](docs/device.md#settings).

File and package removals ask first in plain words. The sidebar shows the pages (with the
firmwares counted, and the packs and mods on), the battery
(`battery.get`, `readBattery`; hidden with an XY Forever that has none), the free space on system and
user (`storage.space`, `freeSpace`) and the link with Disconnect; the Device page links to Firmware and Sound packs.

## Uninstall

On the OP-XY: Settings → uninstall, then hold m2 until the bar fills. In the web app:
**Uninstall** on the **Device** page (XY Forever 0.5.0 or later). On builds with a restore preview,
the OP-XY checks what it can restore and offers to [add the original firmware](../docs/guide/website.md#stock-recovery)
if needed. After confirmation the OP-XY restores the chosen OS, removes its XY Forever library and
settings, and restarts. Progress appears on the
device and in the connected browser. The device continues if USB disconnects. The browser confirms
the same unit returned to stock when its stock USB identity is visible. Otherwise it asks you to
confirm when the usual instrument screen appears.

## Test

```sh
mise run web-test    # the client's Vitest run, then this app's (test/: path rules,
                     # the install checks and steps), then both type checks
mise run web-e2e     # Playwright: the app in the system Chrome against the simulator and fake devices (e2e/)
```

What each covers, budgets, targeted runs and the run against the OP-XY itself: [testing](docs/testing.md).

## The client library

The client is the npm package `xy-forever` ([clients/ts](../clients/ts/README.md)), here a pnpm workspace package
(`workspace:*`). Its workspace `exports` point at its TypeScript source, so Vite, Vitest and `tsc` use it as it is,
with no build step. Two entries are for this app only and never published: `xy-forever/app` (the strings and values
only this app shows or uses) and `./test/*` (the dev server's simulator relay, the e2e tests' simulator helpers).

## Release

The pinned release image, the canary and the Cloudflare Pages deployment are described in [release](docs/release.md).

## Not built yet

- Files: recursive delete of a non-empty folder, drag and drop upload, upload of folders.
- Bluetooth.

## Licence

MIT, as the rest of the repository: see `../LICENSE`.
