# xy-forever

The TypeScript client for [XY Forever](https://xy-forever.trappar.com) on the OP-XY: talk to an OP-XY running XY
Forever from a web app (Web Serial) or from Node (the device simulator's TCP port). Files, firmware, content packs
and settings, with typed errors. ES modules, `.d.ts` included, no runtime dependencies. XY Forever's own web app uses
it for every device call.

```sh
npm install xy-forever
```

## Entries

| Import | Holds |
|---|---|
| `xy-forever` | Browser and Node: `connectWebSerial`, `Client` (the call layer), `XyfError`/`isXyfError`, files, firmware, Open-XY's mods, packs, settings, the device's jobs, `protocol` (the generated module) |
| `xy-forever/node` | Everything above, plus `tcpOpener` (TCP: the simulator). Node 22.4 or later; its types need `@types/node` |
| `xy-forever/dev` | **Unstable**, outside the version rules below: the raw link, developer commands, the WebSocket transport (the simulator through the development relay; needs Node 22.4 or later) |

Web Serial needs a desktop Chromium browser (Chrome, Edge, Opera), and gives a port to one page or app at a time: while
another has the OP-XY's open, `connectWebSerial` throws `in_use`. TypeScript: `moduleResolution` `bundler`,
`node16` or `nodenext`.

## Use

In a browser, from a click (a port Chrome granted before is used when it answers, else Chrome's chooser opens):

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

In Node, against the device simulator (`mise run sim` in a checkout of this repository; it needs the stock firmware
files from your own OP-XY, see [contributing](../../CONTRIBUTING.md)):

```ts
import { Client, isXyfError, tcpOpener } from 'xy-forever/node';

const client = await Client.connect(tcpOpener('127.0.0.1:7341'));
await client.writeFile('/yaffs2/xy-forever/notes.txt', data, { onProgress: (done, total) => {} });
try { await client.reboot(); await client.reconnect(); } catch (e) { if (isXyfError(e, 'timeout')) {} }
```

The OP-XY's settings: `SETTINGS` lists each
with its sections, the device's names and a few words on what each value does, the words `xyf settings` uses.

```ts
const { values, newer, write } = await settingsGet(client); // values.saver: an index in SETTINGS' saver values
await settingsSet(client, 'saver', 4); // in effect at once, saved by the OP-XY; refused (a newer settings.json): why
```

`SERIAL_OFF_VALUE` (USB mode MTP) turns serial off: ask first; after it every call but hello fails with `serial_off`.

Free bytes on the OP-XY's two storages, named as MTP names them: `await freeSpace(client)` for system (`/yaffs2`), and
`await freeSpace(client, 'user')` for user (`/fat32`).

On protocol 1.57 or later (`batterySupported(client)`), `await readBattery(client)` is the battery's last reading: percent,
current, and `powersComputer`, true while the OP-XY charges the computer instead. `null`: nothing read yet.

The tutorial on the OP-XY, explained by a page (protocol 1.62: `tutorialSupported(client)`, else XY Forever has to be updated
first). `beginTutorial(client, step)` opens it at a step, `endTutorial(client)` ends it, and about ten times a second:

```ts
const now = await followTutorial(client, { timeoutMs: 1000 }); // also while a file is sent
if (now.uses !== before.uses && !now.control?.worked) say(now.control); // a control that the step has no use for
if (now.step !== before.step) show(now.step); // the OP-XY goes on by itself, but from start and lookAround
```

On protocol 1.49 or later, send an OP-XY firmware file with `await addFirmwareTfw(client, data)`, where
`data` is a `Uint8Array`. The return value includes `id`, `name`, `version` and `outcome` (`queued`, or `pending`
or `installed` if the version was already there; `repair` if it was, with missing or damaged files the next start puts back). Pass `{ onProgress, onCheck }` as the third argument to follow
the upload and read-back check. `await importQueuedFirmware(client, id)`
then has the OP-XY verify and unpack it at the menu (protocol 1.54). If that answers `ready: false`, the next start
does it, unless `queued` is false too: the file can never be
imported. `remove` then names the file to delete from the inbox before adding another, if the OP-XY kept it. Until then,
`libraryBases(client)` shows it with `pending: true`. To boot it on that start, call `await setStartup(client, id)`
without `prepare`. Uploading alone leaves the startup choice unchanged.

The startup firmware: `await setStartup(client, id)` picks a library entry as the OP-XY's Firmware page does:
saved, reported by `configGet` at once; the next start switches to it, its content included. With `{ prepare: true }`
it picks it and gets it ready now: its content is installed at once, still at the menu, so the next start boots
straight in (a content switch answers `started`; follow it with `job.status`).

Starting it: `await startFirmware(client)` resolves once the OP-XY has left the menu, or throws the OP-XY's reason for
staying in it.

Open-XY and its mods, from a page of your own: [Open-XY from a web page](docs/open-xy.md), with an
[example](docs/open-xy.mjs). Without a bundler: `dist/xy-forever.mjs` in the package is all of `xy-forever` in one browser
module.

A call's `timeoutMs` and `signal` bound it. Read-only commands such as `file.read` and `file.list` retry once after
`RESEND_MS` (3 s). Streamed downloads and pipelined uploads can resume at the missing byte in smaller pieces, up to
four times without progress. The final attempt gets the full request timeout. Writes, deletes and
firmware and pack changes change the owner's OP-XY: ask them first. Guide: [files](docs/files.md) (the file
methods and their errors).

## Versions and protocol

The package is 0.x: a minor release may change the API. Each release speaks XY Forever's USB protocol 1.x, generated
from one revision of its spec (`protocol/v1.json`; `VERSION` exports it):

| Package | Protocol spec | Devices it connects to |
|---|---|---|
| 0.1.x | 1.42 (XY Forever 0.4.0) | protocol 1.1 and later |
| 0.2.x | 1.48 (XY Forever 0.5.0) | XY Forever 0.5.0 and later; an older one only to update it |
| 0.3.x | 1.56 (XY Forever 0.6.0) | XY Forever 0.5.0 and later; an older one only to update it |
| 0.4.x | 1.58 (XY Forever 0.7.0) | XY Forever 0.5.0 and later; an older one only to update it |

A mismatch is an `XyfError`, never a wrong answer. `Client.connect` throws `update_required` for a device without a
command list (a build from before the first release) and `protocol` for another major version. A device on
a 1.x protocol before `OLDEST_PROTOCOL` (1.48, XY Forever 0.5.0's) is `info.outdated`: only its update is sent
to it (`UPDATE_COMMANDS`:
`hello`, `stage.*`, `boot.install`, `device.reboot`), and any other command throws `update_required` before anything is
sent. A command the device's `hello` does not list (`cmds`: a build without it) throws `update_required` naming it,
before anything is sent; so does a command a newer 1.x device retired (it leaves `cmds`).

## Stock recovery

If `recoverySupported(client)`, `await checkRecovery(client)` returns the verified OS and factory content status
independently. Pass `{ refresh: true }` to check and preserve current files again. With the owner’s chosen bytes,
`await supplyRecovery(client, data)` accepts the exact 1.2.1 archive (queued until restart) or OS-only backup
(checked immediately). Pass `{ archiveOnly: true }` if you need the factory files. `await backupStockOs(client)`
returns verified OS bytes; `await readStockOs(client)` gives the same from the recovery copy or the library, on any menu,
or `null`. Retain the original archive for
the factory files.

Before uninstall on protocol 1.51 or later, `await previewRestore(client)` says which OS it would restore.
A completed check with no usable target throws `RestoreUnavailable` with the verified `os` and `content`
flags. Offer to supply the original firmware and check again before asking for confirmation.
When a target is available, show the owner its `label`, the `target` (stock, previous, or upgrade) and whether the stock `os` and
factory `content` are verified. Ask for confirmation after explaining [what uninstall removes](../../docs/guide/troubleshooting.md#uninstall).
Only then pass the returned `token` alongside `confirm: 1` to `boot.uninstall_start`. A failed check or
refused token must stop the action. Check again and get fresh confirmation. A client on an older device
receives `null` because there is no preview.

## Developing in this repository

`clients/ts` is a pnpm workspace package; [XY Forever's web app](../../web/README.md) uses it as `workspace:*`, from
its TypeScript source (the workspace `exports`), with no build step. `src/v1.ts` is generated by
`scripts/gen/protogen.py` from `protocol/v1.json`; never edit it. Two entries are workspace only, left out of the
published package (`publishConfig.exports`, `files`): `./app` (strings and values only the web app uses) and
`./test/*` (the simulators and relay, for the web app's dev server and e2e tests).

```sh
pnpm install      # from the repository root (one workspace with web/)
pnpm test         # Vitest: codec, call layer, Web Serial, end to end, relay, files
pnpm typecheck    # tsc (mise run web-test runs it once, after the tests)
pnpm exec vitest run test/files.spec.ts -t 'rename'   # one file, one test
node test/conformance.ts --sim 127.0.0.1:7341,7342    # the conformance cases against a running simulator
pnpm pack         # the published tarball: builds dist/ (tsc -p tsconfig.build.json), then packs it
node scripts/pack-check.ts   # that tarball installed in a project outside the repository: imports and types
```

`mise run web-test` and CI's checks job run `pnpm test` (`mise run web-test-changed`: only the tests your changes
affect). One runner, Vitest, in Node: the Web Serial specs (`webserial`, `chooser`, `buffer`) drive the real transport
through the fake `navigator.serial` of `test/fake-serial.ts`; the app in Chrome with the same fake is
`web/e2e/install-sim.e2e.ts`. The web app against the OP-XY itself: `web/scripts/device-browser-test.ts`
([web testing](../../web/docs/testing.md)).

The run starts its own simulators (`python -m xyf_dev.sim --port 0` from the project venv; state under the private
sessions folder; `XYF_TS_SIM_STATE`, `XYF_KEEP_SIM=1`). Without the private stock files or clang++ (CI) it skips the
simulator tests with the reason. Their transport pauses on the simulator's clock (`simOpener`, `Transport.pause`).
Budgets, on CPU time (`test/cpu.ts`, `test/run-budget.ts`; on macOS the simulator's in instructions, which load does not
raise): each test's and the run's; over one fails the run and names the test. Development uses Node 26 (pinned in `mise.toml`).

Publishing: [npm](../../docs/operating/npm.md).
