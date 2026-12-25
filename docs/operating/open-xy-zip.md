# Importing Open-XY builder ZIPs

Part of [Operating the device](../OPERATING.md).

`open-xy.com` downloads a builder `.zip` containing `os.ldr`, `content/` (`op1_factory.json` plus machine/extension assets and presets), `build.json` (`format: "opxy-kit-build/1"`), and `layout.json` (`format: "opxy-layout/1"`). A build with Open-XY's loader also holds `open-xy/modules/<id>.xymod` and `open-xy/settings.json` ([mod files](#mod-files)), and, when its core is a file of its own, `open-xy/core.xymod` ([core](#the-core)). XY Forever imports these bundles directly on both the website and the `xyf` CLI, with automatic content management whenever you switch to or from them.

## Website

On the **Firmware** page, drop or choose an Open-XY `.zip` (or drop it on an existing added firmware row to replace it). XY Forever checks the archive before uploading, prefills the name from `build.json` (`Open-XY <version>`), and installs it into the firmware library. Select it under **Startup** (or pick it in the OP-XY's Firmware menu): the next start switches `/yaffs2/content/` to it.

## Command line (`xyf`)

```sh
xyf add open-xy.zip                     # add to the firmware library (name from build.json)
xyf add open-xy.zip --name "Live Set"   # add under a custom name
xyf add open-xy.zip --replace ID        # update an added entry in place (keeps its name)
xyf dev open-xy.zip                     # try once; next plain power-on returns to saved setup
xyf dev --persist open-xy.zip           # save as startup firmware, verify, and boot
```

Neither `xyf add` nor `xyf dev <zip>` requires a local Open-XY checkout or `xyf stock-os`.

## Validation and content switching

Before uploading, both the web client (`clients/ts/src/open-xy-zip.ts`) and `xyf` (`clients/python/src/xy_forever/open_xy_zip.py`) enforce the same rules:

- `build.json` has `format: "opxy-kit-build/1"`, `source_sha256` matching stock OS 1.2.1, `os.ldr`, and `content/op1_factory.json`.
- Every listed file is present and matches its SHA-256; no unexpected files exist outside `build.json`, `layout.json`, and `files`.
- Each `open-xy/modules/<id>.xymod` has the package magic, format 4, its own size and CRC-32, and a manifest for the OP-XY whose kind is the header's and whose ID is `<id>` (at most 15 characters, 19 for an extension); `open-xy/settings.json` is version 1. No other `open-xy/` file is accepted but the core.
- `open-xy/core.xymod` is an intact package of kind `core`, and its firmware number is `build.json`'s top-level `"firmware": N` (integer, 1..65535). Each needs the other.
- `os.ldr` passes XY Forever's boot admission check; every `content/` path passes the device's list, depth (at most 6 folders below `/yaffs2`, i.e. 2 subfolders inside `content/`), and non-official path rules (never `dlc/`, `user/`, or `bootloader`).

The entry is stored with `kind: "open-xy"` and `content: "open-xy"` in `manifest.json`, so the device's built-in content switch ([content state](../storage/content-state.md)) installs its files when selected and removes them when switching back to `OP-XY 1.2.1` or another Open-XY build. When replacing an entry whose content is currently installed, XY Forever automatically restores official content first, publishes the replacement, and switches back to it so its new content is immediately in place; any other entry gets its new content when it next starts. The web app and `xyf` follow the same rule.

## The core

An Open-XY can keep its core in `/yaffs2/open-xy/core.xymod`; its `os.ldr` has a number, and starts only a core made for that number. The OP-XY has one core, for every Open-XY in the library.

- **In a build:** the core goes after the library entry and before `settings.json` (`xyf dev` sends it before the build, which boots at once). It is written to `xy-forever/tmp/` and renamed over the old one, so a cut leaves the old core or the new one, whole. The entry's `manifest.json` keeps the number as `core`.
- **Alone:** drop a `core.xymod` on the website's **Firmware** page, or run `xyf add core.xymod`. It is refused unless an Open-XY in the library has its firmware number. The same core again is not sent.
- **At a start:** processor A reads the core before it starts an entry that has `core`, and checks its size, number and CRC-32 (`target/content/open_xy_core.hpp`). If it fails, the menu opens with **core missing**, **core damaged** or **core doesn't match** and nothing starts. Other firmware skips this.

The core is never taken as a mod, nor a mod as the core (`clients/ts/src/open-xy-core.ts`, `clients/python/src/xy_forever/open_xy_core.py`).

## Mod files

Open-XY owns `/yaffs2/open-xy/` and its formats ([contract](https://github.com/etcetc000/open-xy/blob/da621569/docs/loadable-standard.md), read at `da621569`); XY Forever writes only `core.xymod`, `modules/<id>.xymod`, `state.json` and `settings.json` there, with the ordinary file writes (`clients/ts/src/open-xy-mods.ts`, `clients/python/src/xy_forever/open_xy_mods.py`), and deletes only a `*.previous.json` it went on from and, when asked to on the website's Mods page, the records that keep every mod off (`logs/starting.json`, `logs/starting-gui.json`, `crash.json`). They are not part of the library entry.

1. Every refusal comes first (`settings.json` over the loader's limits among them), then the packages. One the OP-XY already holds (same size and SHA-256) is skipped; each other one is written to `xy-forever/tmp/` and renamed into place, so a cut never leaves part of a file under its name.
2. The library entry, and its content when it replaces the one in place.
3. `state.json`: a machine the OP-XY has no numbers for gets those in `layout.json` (`machines`), so projects made with an earlier build find it. Numbers already there stay; one that another mod has, or whose page is the OS's own, is left for the loader to give. A damaged or newer file, or a `state.damaged.json` without a `state.json`, is left alone.
4. `settings.json` last: the ZIP's mods get `enabled: true`; other modules, options and unknown fields are kept. A newer `schema_version` is left as it is and reported. A missing or unreadable file starts afresh, as in Open-XY's own merge.

Open-XY's own site keeps a copy (`state.previous.json`, `settings.previous.json`) while it replaces either file. One left by an interrupted send is what XY Forever goes on from when the file itself is missing or damaged; the website and `xyf` delete it once the new file is written, the menu (`settings.json` alone) leaves it.

The website's [Mods page](../../web/docs/device.md#mods) writes `modules/<id>.xymod` and `settings.json` for `.xymod` files added there and for its switches, by the same rules.

The menu's Mods page (`target/menu/usb_menu_open_xy.cpp`; the files' rules: `target/content/open_xy_mods.cpp`) writes `settings.json` alone, with the config job. It edits the text it has just read, so everything else in the file stays byte for byte. It reads each package's header and manifest once a menu start, and again after a write in `open-xy/`. It says when one of the records above keeps every mod off, by the website's rules, and deletes none.

`xyf dev <zip>` sends the mods, `state.json` and `settings.json` before the build, which boots as soon as it is on the OP-XY; they stay there after the one boot.
