# The Device page

The web app's **Device**, **Firmware**, **Sound packs**, **Mods** and **Settings** pages (`src/pages/device.tsx`,
`firmware.tsx`, `sound-packs.tsx`, `mods.tsx`, `settings.tsx`), in full; the summary is in [the web app's README](../README.md#pages). Device shows the startup firmware (its full name with its version, on one line, scaled down to fit) and
the XY Forever build over an animated dot figure (one still frame with reduced motion), the content state only when it
needs repair, the Update offer and Uninstall.

## Update

When a newer XY Forever release is available, the page offers it with an Update button. When the site offers a canary
or preview build, a switch (kept in this browser) selects it: **Canary builds** (opt-in) on the live site, or
**Preview build** (selected by default) on PR preview deployments. Beside the version, only a build that is not its
release is named: a canary or preview (by commit) or a dev build. A failed update says why in one line
under the row. Updating shows one bar over five steps: it downloads
and verifies the release, sends it, writes and reads it back (from the device's own progress, sectors written then
read back), restarts straight into the XY Forever menu and checks the running image. When the OP-XY stops answering
for 2 s the line under the bar says so; when it does not come back after the restart, the page asks for a power-on
holding PLAY and reconnects by itself. USB control uses the usual device trust prompt.

An OP-XY whose XY Forever speaks a protocol before the client's `OLDEST_PROTOCOL` (`DeviceInfo.outdated`) gets this
update alone:
Manage shows only the Device page, with one line asking to update and the Update row, and reads nothing else from it
(no free space, packs, library or checks). Once the update's restart reports the current protocol, the pages come
back. `OLDEST_PROTOCOL` (1.48, 0.5.0's) is at most the pinned release's protocol, so the site manages what it
installs; an OP-XY on 0.4.0 or older gets the update alone.

## Firmware

The library's firmware, one per row. **Startup** shows the selection from `config.get`. Picking a firmware
saves it as the OP-XY's own Firmware page does (`config.startup`, `setStartup`; written to `config.json`
at a quiet moment). Nothing else changes then: the next start switches to it, its content included.

Choose or drop an OP-XY firmware `.tfw` (protocol 1.49 and later) to send it to the device inbox.
The device then imports it at once (`importQueuedFirmware`, protocol 1.54) and the page says it is ready. The first one takes about 20 s longer: the
device saves the factory files before it, the first half of the bar. An older build leaves the first one to the next start. If it is
stopped, runs out of space or cannot start, the page says why, the firmware stays queued, and the next start imports it.
A damaged `.tfw` is not added: the device sets it aside as `inbox/NAME.tfw.failed`, or keeps it if it is the startup firmware's own, and the page says to remove it first. Adding a firmware leaves the startup choice alone. An Open-XY ZIP goes into the library with its content; one that loads mods [replaces the one there](../../docs/operating/one-open-xy.md), wherever it is dropped, and the title and one line say so.

Choose or drop an `os.ldr` (refused with the reason when XY Forever would not boot it: `xyf dev`'s check, at most
7,340,032 bytes), name it, read the one warning, and it is sent
as a library entry of kind `custom` (`clients/ts/src/firmware.ts`). A new name is refused when another firmware has it,
case aside, or it is Development A, B or C (`xyf dev --persist`'s), and a new firmware when the library holds 16. A
firmware added here or by `xyf dev --persist` can be replaced (chosen, or a file dropped on its row: the name is kept)
and renamed (`renameFirmware`: its manifest and `files.sha256` rewritten in one package transaction). The OP-XY starts
it exactly as it is ([package files](../../docs/storage/packages.md)).

Delete marks a firmware for deletion, saved at once in the selection's `deleted` list as the OP-XY's own Firmware page
does. The next start deletes it, and Keep takes the mark away. A marked firmware can't be picked.
Protocol 1.49 allows deletion of OP-XY 1.2.1 and the startup firmware too. Deleting the startup choice without
picking a replacement leaves the menu as the startup destination.

A startup pick, a rename and Delete or Keep show at once and are saved in turn (`showChange` in `src/manage/shown.ts`). The OP-XY
writes a change about a second after taking it, in a short job of its own, and answers busy until it ends: a change
right after waits that out (`config.get` asked again; every file command follows `job.status` until the job ends), never
fails on it.

## Sound packs

The sound packs, whatever firmware boots: `content/dlc` (on now), `xy-forever/packs` (kept off) and `.tfw` files in
`xy-forever/inbox` (imported at the next start), with their sizes (`clients/ts/src/packs.ts`). Each change is saved at
once (`config.set`'s pack inputs) and carried out at the next start: on and off, delete and Keep. Changes made while
one is being saved go together in the next `config.set`, in the order made. What differs from
what runs now shows in orange. Changes applied in the OP-XY's menu without a restart (SHIFT + m4) show by `checkDevice`: its
row is looked for in its folder (`rowsMoved`), as `config.get` can't tell: every 15 s while a change waits, at once when a
delete mark goes, after the page was hidden or after the OP-XY was busy. A `.tfw` sound pack chosen or dropped is sent to the inbox, on; an OS update, another
file or a name already there is refused before anything is sent; the OP-XY then reads it in a job of its own, which
every read and write after it waits out (the client's file commands: job.status followed until it ends). The OP-XY holds at most 24 packs, on, off or in the inbox.

## Mods

Open-XY's loadable mods, from its own files in `/yaffs2/open-xy/` ([mod files](../../docs/operating/open-xy-zip.md#mod-files);
`clients/ts/src/open-xy-installed.ts` reads, `open-xy-mods.ts` writes). Nothing is downloaded, and only
a mod you delete, `logs/starting.json`, `logs/starting-gui.json`, `crash.json`, old mod files and a used `*.previous.json` are ever deleted here ([an update](../../docs/operating/one-open-xy.md) clears more).

- **When it is there** (`useModsPage`, `loadsMods`): only while the startup firmware loads mods, by the rule of the menu's
  home row (`loads_mods`): an Open-XY entry whose record says `loader: yes`, or says nothing while there are mod files.
  It follows a new pick at once; its address leads to the Device page meanwhile. The sidebar counts the switches that are
  on, of all (`modsOn`).
- **The list** reads each package's header and manifest alone: one `file.read_stream` of 1 KiB, a second one when the
  manifest is longer (often, with a guide). Names, kinds and versions are the manifest's; `0.0.0` is no version.
- **The picked mod** shows its facts (`modFacts`), description and guide (`how_to`) in a panel that stays in view beside
  the list, the first one listed until another is picked. In a window under 1140 px (`useWide`) they open under its row
  instead, none at first. Both texts are the file's, shown as plain text: a description is cut at 255 characters, and a
  guide that Open-XY's standard doesn't allow (1 to 240 printable ASCII characters) is left out, as in the menu.
- **The filters** (`MOD_FILTERS`) are the menu's, in its order and by its names. **On only** keeps a mod switched off
  there, and **Off only** one switched on there, until another filter is picked, as the menu does. Files added that the
  filter would hide bring back **All**. A kind the page doesn't know is listed under All, On only and Off only. The
  list is by name, files that can't be read last (`modsInOrder`).
- **The drop area** is one row once there are mods (`DropZone`'s `compact`); a drop works anywhere on the page.
- **A switch** shows at once and waits on the OP-XY for its next boot (`switchMod` in `src/manage/mods.ts`; `config.set`),
  as one made in the menu does: either side sees, replaces and undoes the other's (`checkDevice`). Orange (`modChanged`) is
  what waits. Switches made while one is sent go together in the next request. An XY Forever before protocol 1.58 keeps
  none: `settings.json` is changed at once, and orange is what differs from the last start (`logs/status-audio.json`), or
  before the first one, what was switched here since connecting. A newer Open-XY's settings turn the switches off.
- **Adding** checks each file as the ZIP import does and names it by the ID in its manifest. `settings.json` comes last,
  with the mods that were stored: they are on at once, and a switch that waits to turn one off goes (`setMods`).
- **Delete** (`src/manage/delete-mod.ts`, `removeMods`) happens at once, so it asks first, as the Files page does (a pack
  or a firmware is only marked for the next boot, and needs no question). A switch that waits to turn the mod on goes
  first, then its entry in `settings.json`, then its file; the row is struck through meanwhile. When the file can't go, the notice says that the mod is off and still there. A file
  with a problem is asked about by its own name: a misnamed copy has the name of the real one. Off with a newer Open-XY's
  settings, as the switches are. A mod marked in the menu to be deleted (`InstalledMods.deleting`) is struck through, with
  **Keep** in place of the bin (`keepMod`).
- **Why a mod did not load** (`modProblems`) comes from both processors' status files, only for a mod that is on, refused
  or skipped, or left out because Open-XY started without mods or had no number for it. It is left out once the file's CRC-32 differs from the status's, and, for a reason that depends on the
  other mods (memory, a conflict), once any mod was switched or replaced. The status files don't say which build wrote
  them, so a reason stays after a switch to another Open-XY build until that one has started.
- **Every mod kept off** (`modsHeld`): `logs/starting.json` or `logs/starting-gui.json` (one for each processor) counts
  two unfinished starts or is damaged, or `crash.json` counts two crashes blamed on no mod. The first two end by
  themselves: once a start without mods has finished, the next one tries them. The button reads all three again and
  deletes only what keeps mods off (`letModsLoad`); for `crash.json` that is the contract's acknowledgement. The menu's **resume** does the same. One start
  without mods (`next-start.json`, or a single crash) shows nothing.
- **Old mod files** (`useOldMods`): read after the mods, with their list loaded only then; one line and a button, last on
  the page, when an older Open-XY left any ([old mod files](../../docs/storage/old-mod-files.md)).

## Faster uploads (MTP)

On a Mac, a firmware's `os.ldr` or `.tfw` and a `.tfw` pack go over the OP-XY's own MTP (WebUSB, its interface beside serial),
about four times serial's speed, when the browser may use the OP-XY over WebUSB (granted at install or here): the pack
straight into the inbox, the firmware into `xy-forever/tmp/pkg-mtp-*/`, then renamed into place in a package session (one
cut short is swept: [package transactions](../../docs/storage/package-transactions.md)). Each
is checked over serial by `file.hash` first; a failed send or a different hash goes over serial instead, with the same
progress (`clients/ts/src/aside.ts`, `web/src/link/fast-upload.ts`). Firmware's Add/Replace click asks for the permission
(once a load); Sound packs offers one link, "Allow faster uploads", until it is granted. Not on Windows (its own MTP driver
holds the interface) or with the simulator.

## Settings

`src/pages/settings.tsx`, `src/manage/settings.ts`: every setting of the OP-XY's own Settings pages, by its sections,
under the device's names, each value as a radio with a few words beside it (none where the name says it all: the screen saver's minutes, in one row), On before Off. The names and words are the
spec's (`protocol/v1.json` `settings`, generated into both clients as `SETTINGS`), so the page and `xyf settings` say
the same; `tests/test_settings.py` checks the names against the firmware's. Read with `settings.get` (busy until A
answers, asked again); a pick is shown at once and sent with `settings.set` in the device scope, applied by the OP-XY
at once and saved by it a moment later, as its knob does. One it refuses (a `settings.json` from a newer XY Forever:
the controls are then off, with one line) goes back (the settings are read again once no
other pick waits), the reason in the notice. **USB mode → MTP** asks first
(`confirmAction`); once sent the app disconnects (held: no reconnect) with the serial-off notice. **Serial** keeps
working: fast uploads fall back to serial. A change made on the OP-XY
shows by `checkDevice`'s settings read (every check once the page has read them).
