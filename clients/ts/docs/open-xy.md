# Open-XY from a web page

This guide explains how a page finds an OP-XY in the XY Forever menu, and how it installs Open-XY and its mods.
[open-xy.mjs](open-xy.mjs) has the code for all the steps, from Connect to a started Open-XY. This repository's tests run that
code, and XY Forever's own site uses the same functions.

## One file, no bundler

The npm package has `dist/xy-forever.mjs`: all of `xy-forever` in one readable browser module (about 340 KB, 86 KB gzipped). Its
version and the license are at the top. It imports nothing and loads nothing. Copy it from an exact version to the folder of
your page, and load it when you need it:

```sh
npm pack xy-forever@X.Y.Z && tar xzf xy-forever-X.Y.Z.tgz package/dist/xy-forever.mjs
```

```js
const { connectWebSerial } = await import('./xy-forever.mjs');
```

The module needs only `script-src 'self'`. The page must be secure (https or localhost) for Web Serial and SHA-256. It must also
allow Web Serial (`Permissions-Policy: serial=(self)`, the default in browsers). For types, use `npm install xy-forever`, and
take the same version.

## What to call

| Task | Call |
|---|---|
| Find the OP-XY | `connectWebSerial({ choose: false })` when the page opens, `connectWebSerial()` from a click |
| "Allow this computer?" on the OP-XY | `client.onAsk(listener)`: the call that caused the question waits for the answer |
| Get the library and the startup firmware | `libraryBases(client)`. `(await configGet(client)).base` is the `id` of the startup firmware |
| Find Open-XY in the library | `findOpenXy(client)`: the one that loads mods from files, or `undefined`. Its `version` is the version of the build, with ` beta` for a beta. Older all-in-one builds (`loader` is `no`) are separate firmware |
| Get the mods, which ones are on, and why one didn't load | `installedMods(client)`, `modProblems(mods)` |
| Read or write machine numbers, or any file | `client.readFile(path)`, `client.writeFile(path, data)` |
| Get the free space | `freeSpace(client)` |
| Get the original OS 1.2.1 | `readStockOs(client)`: it checks the OS by SHA-256. `null` means that the OP-XY has none |
| Add OS 1.2.1 | `addFirmwareTfw(client, tfw)`: the OP-XY unpacks it while it starts its OS, not in the menu. Start it (`startFirmware`), ask the person to go back to the menu, and read again |
| Add a full build | `parseOpenXyZip(zip)`, `addOpenXyFirmware(client, bundle, { name: defaultOpenXyName(bundle) })`: adds the firmware and its mods, and turns the mods on. It updates the Open-XY that is there. `name` is only for the first one |
| Send only the mods of a build whose firmware is there | `updateMods(client, bundle)`: it sends them and turns them on by the same rule. A new mod gets the machine number of the build |
| Send only mods | `readXymod(file)` for the ID, `checkMods(client, ids)`, `sendMods(client, files)`, then `setMods` |
| Turn mods on or off | `switchMods(client, new Map([[id, true]]))`: this applies at the next boot, and the person can undo it in the OP-XY's menu. `setMods` has the same arguments and applies now. `false` means that the settings are from a newer Open-XY and didn't change |
| Delete mods | `removeMods(client, ids)`, after you ask the person. It turns the mods off, cancels a change that waits, then deletes their files. Their options and machine numbers stay for when you add the mods again. `false` means that the settings are from a newer Open-XY and nothing changed |
| Load mods again after crashes | `installedMods(client).held` shows that Open-XY keeps them off. `letModsLoad(client)` ends this |
| Select the startup firmware, and start it | `setStartup(client, id)`, `startFirmware(client)` |

Send the mods before you call `setMods`, so that no mod is on before its file is there. The OP-XY replaces each file completely.
If the cable disconnects, the OP-XY has the old file or the new file. Read again, and send the files that are left. The client
doesn't send mods that the OP-XY already has.

`removeMods` works in the opposite order. If the connection stops, the mods are off but some files may still be there. Call it
again.

After `startFirmware`, the OP-XY isn't in the menu and the client is closed.

## Updating Open-XY

Open-XY is one firmware file, `os.ldr`, and separate mod files. The page makes `os.ldr` from the owner's OS 1.2.1. A new Open-XY
is a new `os.ldr`:

1. Call `readStockOs(client)` to get the OS for the build. The person doesn't need to find that file again.
2. Build with the mods that are there (`installedMods(client)`). The mods in the build are on after the update. If a mod is off on
   the OP-XY, it gets its new file and stays off. Mods that aren't in the build don't change. To turn on the mods that the person
   selected on your page, pass their IDs as `{ turnOn: ids }`.
3. Call `addOpenXyFirmware(client, bundle, { name })`. It replaces the old Open-XY, from your site or another one. The result has
   `replaced` if it was an update.

The library has only one Open-XY that loads mods. The entry keeps its `id` and the name that its owner gave it, but a name such as
"Open-XY 0.0.9" becomes "Open-XY". These things also stay: the startup firmware, machine numbers, mod options, and the mods that
aren't in the build.

- **An older version, or a change between stable and beta:** use the same call. After the new build is in place, the client clears
  the crash records and the list of mods that Open-XY skipped after a crash. If only a newer Open-XY can read the mod settings,
  the client keeps them in `/yaffs2/open-xy/settings.newer.json` (`settingsKept` in the result). It then makes new settings with
  the same mods on or off, without their options. It never changes or deletes machine numbers.
- **The cable disconnects:** the OP-XY can still start. To finish, call it again with the same build.
- **The startup firmware** doesn't change. If Open-XY ran last, the update needs an original firmware in the library, because the
  OP-XY installs the content of that firmware first.
- **Only the mods changed:** the same build gives the same `os.ldr` for all selections of mods. `install` compares it with the
  entry's `files.sha256`, then sends only the mods.
- **Machine numbers for mods that you send separately:** Open-XY gives a new mod its machine number at its next start. If you
  already have a number for it, add it to `/yaffs2/open-xy/state.json` yourself (`client.writeFile`). Projects from another device
  can then find the mod. `addOpenXyFirmware` does this from `layout.json`.
- **An older all-in-one build** (`loader` is `no`) stays in the library too. Its machines have no numbers in `state.json`. Build
  with the `layout.json` that its owner saved, or with the numbers that the page remembers. The client then adds them.
- **Space:** a build needs space for all its files (`bundle.totalBytes`) and its mods, even if it replaces another build. The
  library holds `protocol.MAX_LIBRARY` firmware versions.

## Errors

- An `XyfError` comes from the OP-XY or the connection. Its `code` is one of these, or another status name from the protocol:
  - `timeout`: nothing answered as XY Forever.
  - `disconnected`
  - `in_use`: another tab or app uses the OP-XY.
  - `declined`: the person didn't allow this on the OP-XY.
  - `update_required`
  - `storage`: the storage is full, or it fails.
- `fileReason(error)` gives a file error in plain words.
- All other `Error` messages have the reason in plain words. From `addOpenXyFirmware`, `checkMods`, and `parseOpenXyZip`, the error
  is a refusal, and nothing was written. From `startFirmware`, it is the reason why the OP-XY stayed in its menu.
- A `JobError` means that the OP-XY couldn't install content during a firmware update. Send the build again.
- If the person closes the browser's chooser, the browser throws its own `NotFoundError`.
- `readXymod` doesn't throw. If you can't use a file, it gives `{ why }`.

## Which XY Forever

| On the OP-XY | What works |
|---|---|
| 0.6.0 (protocol 1.56) and later | Everything |
| 0.5.0 (1.48) | Everything except `addFirmwareTfw`, which refuses and asks for an update of XY Forever |
| Older | `connectWebSerial` connects, and `client.info.outdated` is true. All other calls throw `update_required`. Send the person to XY Forever's site for the update |

If a menu doesn't have a command, that command also throws `update_required`, and the client sends nothing.
