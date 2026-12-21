# Importing Open-XY builder ZIPs

Part of [Operating the device](../OPERATING.md).

`open-xy.com` downloads a builder `.zip` containing `os.ldr`, `content/` (`op1_factory.json` plus machine/extension assets and presets), `build.json` (`format: "opxy-kit-build/1"`), and `layout.json` (`format: "opxy-layout/1"`). XY Forever imports these bundles directly on both the website and the `xyf` CLI, with automatic content management whenever you switch to or from them.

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
- `os.ldr` passes XY Forever's boot admission check; every `content/` path passes the device's list, depth (at most 6 folders below `/yaffs2`, i.e. 2 subfolders inside `content/`), and non-official path rules (never `dlc/`, `user/`, or `bootloader`).

The entry is stored with `kind: "open-xy"` and `content: "open-xy"` in `manifest.json`, so the device's built-in content switch ([content state](../storage/content-state.md)) installs its files when selected and removes them when switching back to `OP-XY 1.2.1` or another Open-XY build. When replacing an entry whose content is currently installed, XY Forever automatically restores official content first, publishes the replacement, and switches back to it so its new content is immediately in place; any other entry gets its new content when it next starts. The web app and `xyf` follow the same rule.
