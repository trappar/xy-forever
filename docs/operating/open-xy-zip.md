# Importing Open-XY builder ZIPs

Part of [Operating the device](../OPERATING.md).

`open-xy.com` downloads a builder `.zip` containing `os.ldr`, `content/` (`op1_factory.json` plus machine/extension assets and presets), `build.json` (`format: "opxy-kit-build/1"`), and `layout.json` (`format: "opxy-layout/1"`). A build with Open-XY's loader also holds `open-xy/modules/<id>.xymod` and `open-xy/settings.json` ([mod files](#mod-files)). XY Forever imports these bundles directly on both the website and the `xyf` CLI, with automatic content management whenever you switch to or from them.

## Website

On the **Firmware** page, drop or choose an Open-XY `.zip` (or drop it on an existing added firmware row to replace it). XY Forever checks the archive before uploading, prefills the name (`Open-XY`, or `Open-XY 2` and so on when another has it), and installs it into the firmware library. A build with the loader [updates the one there](one-open-xy.md). Select it under **Startup** (or pick it in the OP-XY's Firmware menu): the next start switches `/yaffs2/content/` to it.

## Command line (`xyf`)

```sh
xyf add open-xy.zip                     # add to the firmware library, or update the Open-XY that loads mods
xyf add open-xy.zip --name "Live Set"   # add under a custom name
xyf add open-xy.zip --replace ID        # update an added entry in place (keeps the name you gave it)
xyf dev open-xy.zip                     # try once; next plain power-on returns to saved setup
xyf dev --persist open-xy.zip           # save as startup firmware, verify, and boot
```

Neither `xyf add` nor `xyf dev <zip>` requires a local Open-XY checkout or `xyf stock-os`.

## Validation and content switching

Before uploading, both the web client (`clients/ts/src/open-xy-zip.ts`) and `xyf` (`clients/python/src/xy_forever/open_xy_zip.py`) enforce the same rules:

- `build.json` has `format: "opxy-kit-build/1"`, `source_sha256` matching stock OS 1.2.1, `os.ldr`, and `content/op1_factory.json`.
- Every listed file is present and matches its SHA-256; no unexpected files exist outside `build.json`, `layout.json`, and `files`.
- Each `open-xy/modules/<id>.xymod` has the package magic, format 4, its own size and CRC-32, and a manifest for the OP-XY whose kind is the header's and whose ID is `<id>` (at most 15 characters, 19 for an extension); `open-xy/settings.json` is version 1. No other `open-xy/` file is accepted.
- `os.ldr` passes XY Forever's boot admission check; every `content/` path passes the device's list, depth (at most 6 folders below `/yaffs2`, i.e. 2 subfolders inside `content/`), and non-official path rules (never `dlc/`, `user/`, or `bootloader`).

The entry is stored with `kind: "open-xy"` and `content: "open-xy"` in `manifest.json`, so the device's built-in content switch ([content state](../storage/content-state.md)) installs its files when selected and removes them when switching back to `OP-XY 1.2.1` or another Open-XY build. When replacing an entry whose content is currently installed, XY Forever automatically restores official content first, publishes the replacement, and switches back to it so its new content is immediately in place; any other entry gets its new content when it next starts. The web app and `xyf` follow the same rule.

## Mod files

Open-XY owns `/yaffs2/open-xy/` and its formats ([contract](https://github.com/etcetc000/open-xy/blob/595be63b/docs/loadable-standard.md), read at `595be63b`); XY Forever writes only `modules/<id>.xymod`, `state.json`, `settings.json` and `settings.newer.json` there, with the ordinary file writes (`clients/ts/src/open-xy-mods.ts`, `clients/python/src/xy_forever/open_xy_mods.py`), and deletes only a `*.previous.json` it went on from, [crash and start records](one-open-xy.md) after an update and, when asked to on the website's Mods page, a mod's `modules/<id>.xymod` and the records that keep every mod off. They are not part of the library entry.

1. Every refusal comes first ([too many mods](one-open-xy.md#how-many-mods) among them), then the packages. One the OP-XY already holds (same size and SHA-256) is skipped; each other one is written to `xy-forever/tmp/` and renamed into place, so a cut never leaves part of a file under its name.
2. The library entry, and its content when it replaces the one in place.
3. `state.json`: a machine the OP-XY has no numbers for gets those in `layout.json` (`machines`), so projects made with an earlier build find it. Numbers already there stay. Projects find a machine by its number, so one whose page is the OS's own (built into the firmware, it had none of its own) or another mod's keeps its number and gets a free page, 84 to 202; the loader changes that page if the firmware has it. One whose number another mod has is left for the loader to give. What a later Open-XY adds to the file, in fields or entries this version doesn't know, stays as it stands, and a number in it is given to no mod. No number is ever changed or dropped: a project whose machine has none loses that track's sound at its next save. A damaged or newer file, or a `state.damaged.json` without a `state.json`, is left alone: the loader reads a newer one's numbers itself, but gives new mods none.
4. `settings.json` last: the ZIP's mods get `enabled: true`, but [those that stay off](one-open-xy.md); other modules, options and unknown fields are kept. From a newer `schema_version` the loader would turn on nothing: the file is copied to `settings.newer.json`, then replaced by a new one with each mod's plain `enabled` and no options, and reported (`xyf dev` leaves it as it is). A missing or unreadable file starts afresh, as in Open-XY's own merge.

Open-XY's own site keeps a copy (`state.previous.json`, `settings.previous.json`) while it replaces either file. One left by an interrupted send is what XY Forever goes on from when the file itself is missing or damaged; the website and `xyf` delete it once the new file is written, the menu (`settings.json` alone) leaves it.

The website's [Mods page](../../web/docs/device.md#mods) writes `modules/<id>.xymod` and `settings.json` for `.xymod` files added there, by the same rules. Its switches wait on the OP-XY as the menu's do. A mod deleted there (`removeMods`) loses a switch that waits to turn it on, then its entry in `settings.json`, then its file, all at once, so a cut leaves one that is off; its options and its numbers in `state.json` stay. Damaged settings are left as they are, and a newer version's keep the mod.

The menu's Mods page (`target/menu/usb_menu_open_xy.cpp`; the files' rules: `target/content/open_xy_mods.cpp`) keeps a switch in `config.json` (`desired.mod_switches`, [configuration](../storage/native-json/schemas.md#configuration-configjson)) until the next boot or "apply", whose plan then writes `settings.json` alone, with the config job (`mods_save.ipp`, "Switching mods"), and only when the firmware it starts loads mods. It edits the text it has just read, so everything else in the file stays byte for byte. A switch goes once `settings.json` has the mod that way already (a computer changed it), its file is gone, or the settings are a newer version's; while they can't be read it waits. A mod marked for deletion waits there too: the plan turns it off, deletes its file, then saves `config.json`, so the next start finishes what a cut left. Another file put in its place stays. Its options and numbers stay. The page reads each package's header and manifest once a menu start, and again after a write in `open-xy/`. It says when records above keep every mod off; m4 (resume) deletes those that do, as the website's button.

`xyf dev <zip>` sends the mods before the build, which boots as soon as it is on the OP-XY, to [a set of their own](../architecture/boot/dev-mods.md): after the one boot the mods on the OP-XY are as they were, but for the numbers added to `state.json`. `--persist` adds them to `open-xy/`, where they stay.
