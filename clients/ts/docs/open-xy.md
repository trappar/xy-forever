# Open-XY from a web page

How a page finds an OP-XY in the XY Forever menu and puts Open-XY and its mods on it. [open-xy.mjs](open-xy.mjs)
is the whole way from Connect to a started Open-XY in code; it runs in this repository's tests. XY Forever's own site uses
the same functions.

## One file, no bundler

The npm package holds `dist/xy-forever.mjs`: all of `xy-forever` in one readable browser module (about 340 KB, 86 KB
gzipped), with its version and the licence at its top. It imports nothing and loads nothing. Copy it from an exact version
beside your page, and load it when it is needed:

```sh
npm pack xy-forever@X.Y.Z && tar xzf xy-forever-X.Y.Z.tgz package/dist/xy-forever.mjs
```

```js
const { connectWebSerial } = await import('./xy-forever.mjs');
```

`script-src 'self'` is enough for it. It needs a secure page (https or localhost) for Web Serial and SHA-256, and Web
Serial has to be allowed there (`Permissions-Policy: serial=(self)`, the browsers' default). Types: `npm install
xy-forever`, whose `.d.ts` files are the same version's.

## What to call

| For | Call |
|---|---|
| Finding the OP-XY | `connectWebSerial({ choose: false })` when the page opens, `connectWebSerial()` from a click |
| "Let this computer control your OP-XY?" on the OP-XY | `client.onAsk(listener)`: the call that made it ask waits for the answer |
| The library, and what starts | `libraryBases(client)`; `(await configGet(client)).base` is the startup firmware's `id` |
| The Open-XY in it | `findOpenXy(client)`: the one that loads mods from files, or `undefined`. Its `version` is the build's, with ` beta` for a beta. Older all-in-one builds (`loader` is `no`) are firmwares of their own |
| Mods, which are on, and why one didn't load | `installedMods(client)`, `modProblems(mods)` |
| Machine numbers, or any file | `client.readFile(path)`, `client.writeFile(path, data)` |
| Free space | `freeSpace(client)` |
| The original OS 1.2.1 | `readStockOs(client)`: checked by SHA-256; `null`: the OP-XY has none |
| Putting OS 1.2.1 on it | `addFirmwareTfw(client, tfw)`: unpacked while the OP-XY starts its OS, not in the menu. Start it (`startFirmware`), ask the person to come back to the menu, and read again |
| A whole build | `parseOpenXyZip(zip)`, `addOpenXyFirmware(client, bundle, { name: defaultOpenXyName(bundle) })`: the firmware and its mods, turned on. It updates the Open-XY that is there; `name` is for the first one |
| The mods of a build whose firmware is there | `updateMods(client, bundle)`: sent and turned on by the same rule. A new one gets the build's machine number |
| Only mods | `readXymod(file)` for the ID, `checkMods(client, ids)`, `sendMods(client, files)`, then `setMods` |
| Turning mods on or off | `switchMods(client, new Map([[id, true]]))`: at the next boot, as in the OP-XY's own menu, where it can be undone; it also keeps a mod marked there to be deleted (`deleting` in `installedMods`). `setMods`, the same call: now. `false`: the settings are from a newer Open-XY and stay as they are |
| Removing mods | `removeMods(client, ids)`, after asking: turned off (a switch that waits goes too), then their files deleted. Their options and machine numbers stay for when they come back. `false`: the settings are from a newer Open-XY, and nothing was changed |
| Mods that Open-XY keeps off after crashes | `installedMods(client).held` says so, `letModsLoad(client)` ends it |
| What starts next, and starting it | `setStartup(client, id)`, `startFirmware(client)` |

Mods before `setMods`: so nothing is on before its file is there. Each file is replaced whole, so after a pulled cable the
OP-XY holds the old one or the new one: read again, and send what is left. Mods that the OP-XY has already aren't sent
again. `removeMods` goes the other way round, so a cut leaves mods that are off with their files there: call it again.

After `startFirmware` the OP-XY has left the menu and the client is closed.

## Updating Open-XY

Open-XY is one firmware, `os.ldr`, made in the page from the owner's OS 1.2.1, and mod files beside it. A new Open-XY is a
new `os.ldr`:

1. `readStockOs(client)` gives the OS to build from, so nobody has to find that file again.
2. Build with the mods that are there (`installedMods(client)`). Those in the build are turned on, but one that is off on
   the OP-XY gets its new file and stays off. Mods that aren't in the build stay as they are. Name the ones the person just
   chose on your page, `{ turnOn: ids }`, and they are turned on in any case.
3. `addOpenXyFirmware(client, bundle, { name })` puts it in place of the old one, whichever site either came from. The
   entry keeps its `id` and the name its owner gave it (one like "Open-XY 0.0.9" becomes "Open-XY"), so there is one
   Open-XY that loads mods in the library. The startup firmware, machine numbers, mod options and the mods that aren't in
   the build are kept too. `replaced` in the result says it was an update.

- **Older, or from stable to beta and back:** the same call. What would keep the mods off is cleared once the new build is in
  place: crash records, and mods skipped after a crash. Mod settings that only a newer Open-XY reads are kept in
  `/yaffs2/open-xy/settings.newer.json` (`settingsKept` in the result), and new ones start with the same mods on or off,
  without their options. Machine numbers are never changed or removed.
- **A pulled cable** leaves an OP-XY that starts. Call it again with the same build to finish.
- **What starts** stays as chosen. When Open-XY ran last, updating it needs an original firmware in the library: that one's
  content goes on first.
- **Only mods changed:** the same build gives the same `os.ldr` whichever mods are chosen. `install` compares it with the
  entry's `files.sha256` and then sends the mods alone.
- **Numbers for mods sent alone:** Open-XY gives a new mod its machine number at its next start. To give it one you already
  have for it, so projects made with it elsewhere find it, add it to `/yaffs2/open-xy/state.json` yourself
  (`client.writeFile`). `addOpenXyFirmware` does that from `layout.json`.
- **An older all-in-one build** (`loader` is `no`) stays beside it. Its machines have no numbers in `state.json`: build with
  the `layout.json` its owner saved, or the numbers the page remembers, and the client puts them there.
- **Space:** a build needs room for all of itself (`bundle.totalBytes`) and its mods, also when it replaces one. The library
  holds `protocol.MAX_LIBRARY` firmwares.

## Errors

- An `XyfError` is the OP-XY's or the connection's. Its `code` tells them apart: `timeout` (nothing answered as XY
  Forever), `disconnected`, `in_use` (open in another tab or app), `declined` (not allowed on the OP-XY), `update_required`, `storage` (full, or failing) and the
  protocol's other status names. `fileReason(error)` puts a file error in plain words.
- Any other `Error` has its reason in plain words as its message. From `addOpenXyFirmware`, `checkMods` and
  `parseOpenXyZip` it is a refusal, and nothing was written; from `startFirmware`, why the OP-XY stayed in its menu.
- A `JobError` is content that could not be put in place while a firmware was updated: send the build again.
- Closing the browser's chooser is the browser's own `NotFoundError`.
- `readXymod` doesn't throw: for a file that can't be used it gives `{ why }`.

## Which XY Forever

| On the OP-XY | What works |
|---|---|
| 0.6.0 (protocol 1.56) and later | Everything |
| 0.5.0 (1.48) | Everything, but `addFirmwareTfw` refuses: it asks for an update of XY Forever |
| Older | `connectWebSerial` connects, `client.info.outdated` is true, and every other call throws `update_required`. Send people to XY Forever's site to update |

A command that a menu doesn't have throws `update_required` too, before anything is sent.
