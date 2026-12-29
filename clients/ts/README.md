# xy-forever

The TypeScript client for [XY Forever](https://xy-forever.trappar.com) on the OP-XY. It connects to an OP-XY from a web app
(Web Serial), or to the device simulator from Node (TCP). It manages files, firmware, sound packs, and settings, and has typed
errors. The package has ES modules and `.d.ts` files, and no runtime dependencies. XY Forever's own website uses it for every
device call.

```sh
npm install xy-forever
```

## Entries

| Import | Holds |
|---|---|
| `xy-forever` | For the browser and Node: `connectWebSerial`, `Client` (the call layer), `XyfError`/`isXyfError`, files, firmware, Open-XY's mods, packs, settings, the device's jobs, and `protocol` (the generated module) |
| `xy-forever/node` | All of the above, and `tcpOpener` (TCP, for the simulator). It needs Node 22.4 or later, and its types need `@types/node` |
| `xy-forever/dev` | **Unstable**, and the version rules below don't apply. The raw link, developer commands, and the WebSocket transport (the simulator through the development relay). It needs Node 22.4 or later |

Web Serial needs a Chromium browser on a computer (Chrome, Edge, or Opera). Only one page or app can use a port at a time. If
another one uses the OP-XY's port, `connectWebSerial` throws `in_use`. For TypeScript, set `moduleResolution` to `bundler`,
`node16`, or `nodenext`.

## Use

In a browser, connect from a click. If a port that Chrome granted before answers, the client uses it. If not, Chrome's chooser
opens.

```ts
import { connectWebSerial, decodeScreen, fileReason, isXyfError } from 'xy-forever';

button.onclick = async () => {
  const client = await connectWebSerial(); // hello; a device too old: XyfError update_required
  console.log(client.info.proto, client.info.version, client.info.limits);
  const { rgba } = decodeScreen(await client.screenshot());
  try {
    const text = new TextDecoder().decode(await client.readFile('/yaffs2/firmware.version'));
  } catch (e) {
    if (isXyfError(e)) console.log(e.code, fileReason(e)); // the device's error in plain words
  }
  await client.close();
};
```

In Node, connect to the device simulator. Run `mise run sim` in a checkout of this repository. The simulator needs the stock
firmware files from your own OP-XY. See [contributing](../../CONTRIBUTING.md).

```ts
import { Client, isXyfError, tcpOpener } from 'xy-forever/node';

const client = await Client.connect(tcpOpener('127.0.0.1:7341'));
await client.writeFile('/yaffs2/xy-forever/notes.txt', data, { onProgress: (done, total) => {} });
try { await client.reboot(); await client.reconnect(); } catch (e) { if (isXyfError(e, 'timeout')) {} }
```

### Settings

`SETTINGS` lists the OP-XY's settings with their sections, the device's names, and a short text for each value. `xyf settings`
uses the same text.

```ts
const { values, newer, write } = await settingsGet(client); // values.saver: an index in SETTINGS' saver values
await settingsSet(client, 'saver', 4); // in effect at once, saved by the OP-XY; refused (a newer settings.json): why
```

`SERIAL_OFF_VALUE` (USB mode MTP) turns serial off, so ask the owner first. After that, every call except hello fails with
`serial_off`.

### Free space and battery

The names of the two storages are the same as in MTP. `await freeSpace(client)` gives the free bytes on system (`/yaffs2`).
`await freeSpace(client, 'user')` gives the free bytes on user (`/fat32`).

On protocol 1.57 or later (`batterySupported(client)`), `await readBattery(client)` gives the last reading of the battery:
percent, current, and `powersComputer`. `powersComputer` is true while the OP-XY charges the computer. The result is `null` if
there is no reading yet.

### Add an OP-XY firmware file

On protocol 1.49 or later, send the file with `await addFirmwareTfw(client, data)`, where `data` is a `Uint8Array`. To follow
the upload and the read-back check, pass `{ onProgress, onCheck }` as the third argument. The return value has `id`, `name`,
`version`, and `outcome`:

| `outcome` | Meaning |
|---|---|
| `queued` | The file is in the queue. |
| `pending` or `installed` | The version was already there. |
| `repair` | The version was already there, with missing or damaged files. The next start restores them. |

Then call `await importQueuedFirmware(client, id)` (protocol 1.54). The OP-XY checks the file and unpacks it at the menu. If the
answer has `ready: false`, the next start does this. Until then, `libraryBases(client)` shows the firmware with `pending: true`.

If `queued` is also false, the OP-XY can never import the file. If the OP-XY kept the file, `remove` has its name. Delete that
file from the inbox before you add another one.

An upload doesn't change the startup firmware. To boot the new firmware at the next start, call `await setStartup(client, id)`
without `prepare`.

### Select and start a firmware

`await setStartup(client, id)` selects a library entry, as the OP-XY's Firmware page does. The OP-XY saves the selection, and
`configGet` reports it immediately. The next start changes to that firmware and its content.

With `{ prepare: true }`, the OP-XY also installs the content now, while the menu is open. The next start then has no content to
change. A content change answers `started`. Follow it with `job.status`.

`await startFirmware(client)` resolves when the OP-XY leaves the menu. If the OP-XY stays in the menu, it throws the reason.

### Open-XY and its mods

To add Open-XY and its mods from your own page, see [Open-XY from a web page](docs/open-xy.md) and its
[example](docs/open-xy.mjs). If you don't use a bundler, `dist/xy-forever.mjs` in the package has all of `xy-forever` in one
browser module.

### Timeouts and retries

`timeoutMs` and `signal` set the limits of a call. Read-only commands such as `file.read` and `file.list` retry once after
`RESEND_MS` (3 s). Streamed downloads and pipelined uploads can resume at the missing byte in smaller pieces, up to four times
without progress. The final attempt gets the full request timeout.

Writes, deletes, and changes to firmware or packs change the owner's OP-XY. Ask the owner first. The [files guide](docs/files.md)
explains the file methods and their errors.

## Versions and protocol

The package is 0.x, so a minor release may change the API. Each release supports XY Forever's USB protocol 1.x, generated from
one revision of its specification (`protocol/v1.json`). `VERSION` exports that revision.

| Package | Protocol spec | Devices it connects to |
|---|---|---|
| 0.1.x | 1.42 (XY Forever 0.4.0) | protocol 1.1 and later |
| 0.2.x | 1.48 (XY Forever 0.5.0) | XY Forever 0.5.0 and later. Older ones only for an update |
| 0.3.x | 1.56 (XY Forever 0.6.0) | XY Forever 0.5.0 and later. Older ones only for an update |
| 0.4.x | 1.58 (XY Forever 0.7.0) | XY Forever 0.5.0 and later. Older ones only for an update |

A mismatch gives an `XyfError`, never a wrong answer:

- `Client.connect` throws `update_required` for a device without a command list, which is a build from before the first release.
- `Client.connect` throws `protocol` for a different major version.
- A device with a 1.x protocol before `OLDEST_PROTOCOL` (1.48, from XY Forever 0.5.0) has `info.outdated`. The client sends only
  the commands for its update (`UPDATE_COMMANDS`: `hello`, `stage.*`, `boot.install`, `device.reboot`). All other commands throw
  `update_required`, and the client sends nothing.
- If the device's `hello` doesn't list a command in `cmds`, that command throws `update_required` with its name, and the client
  sends nothing. This is also true for a command that a newer 1.x device retired.

## Stock recovery

If `recoverySupported(client)` is true, you can use these calls:

- `await checkRecovery(client)` gives the status of the OS and of the factory content separately. To check the current files and
  save them again, pass `{ refresh: true }`.
- `await supplyRecovery(client, data)` sends the file that the owner selected. It accepts the exact 1.2.1 archive, which waits
  for a restart, or a backup of only the OS, which the OP-XY checks immediately. If you need the factory files, pass
  `{ archiveOnly: true }`.
- `await backupStockOs(client)` gives the checked bytes of the OS.

`await readStockOs(client)` works on any menu. It gives the same bytes from the recovery copy or the library, or `null`. Keep the
original archive for the factory files.

### Before an uninstall

On protocol 1.51 or later, do these steps:

1. Call `await previewRestore(client)`. It says which OS the uninstall would restore.
2. If the check finds no OS to restore, it throws `RestoreUnavailable` with the checked `os` and `content` flags. Offer to add the
   original firmware, then check again.
3. Show the owner the `label`, the `target` (stock, previous, or upgrade), and if the stock `os` and factory `content` passed the
   check.
4. Explain [what the uninstall deletes](../../docs/guide/troubleshooting.md#uninstall), and ask the owner to confirm.
5. Only after the owner confirms, pass the `token` with `confirm: 1` to `boot.uninstall_start`.

If a check fails or the device refuses the token, stop. Check again and ask the owner to confirm again. An older device has no
preview, so the result is `null`.

## Developing in this repository

`clients/ts` is a pnpm workspace package. [XY Forever's website](../../web/README.md) uses it as `workspace:*`, from its
TypeScript source (the workspace `exports`), with no build step. Never edit `src/v1.ts`. `scripts/gen/protogen.py` generates it
from `protocol/v1.json`.

Two entries are only for the workspace, and the published package doesn't have them (`publishConfig.exports`, `files`):

- `./app`: strings and values that only the website uses.
- `./test/*`: the simulators and relay, for the website's dev server and e2e tests.

```sh
pnpm install      # from the repository root (one workspace with web/)
pnpm test         # Vitest: codec, call layer, Web Serial, end to end, relay, files
pnpm typecheck    # tsc (mise run web-test runs it once, after the tests)
pnpm exec vitest run test/files.spec.ts -t 'rename'   # one file, one test
node test/conformance.ts --sim 127.0.0.1:7341,7342    # the conformance cases against a running simulator
pnpm pack         # the published tarball: builds dist/ (tsc -p tsconfig.build.json), then packs it
node scripts/pack-check.ts   # that tarball installed in a project outside the repository: imports and types
```

`mise run web-test` and CI's checks job run `pnpm test`. `mise run web-test-changed` runs only the tests that your changes affect.
All tests run with Vitest in Node.

- The Web Serial specs (`webserial`, `chooser`, `buffer`) use the real transport with the fake `navigator.serial` in
  `test/fake-serial.ts`.
- `web/e2e/install-sim.e2e.ts` tests the website in Chrome with the same fake.
- `web/scripts/device-browser-test.ts` tests the website with a real OP-XY ([web testing](../../web/docs/testing.md)).

The run starts its own simulators (`python -m xyf_dev.sim --port 0` from the project venv). Their state is in the private sessions
folder (`XYF_TS_SIM_STATE`, `XYF_KEEP_SIM=1`). Without the private stock files or clang++, as in CI, the simulator tests skip and
show the reason. Their transport pauses on the simulator's clock (`simOpener`, `Transport.pause`).

Each test and the full run have a CPU time budget (`test/cpu.ts`, `test/run-budget.ts`). On macOS, the simulator's budget is in
instructions, which load doesn't increase. If a test is over its budget, the run fails and shows the name of the test.
Development uses Node 26 (pinned in `mise.toml`).

To publish the package, see [npm](../../docs/operating/npm.md).
