# XY Forever storage layout

Everything XY Forever owns on the OP-XY lives under `/yaffs2/xy-forever/` (processor A's yaffs volume): boot state, the firmware library, mod packages,
reports and the saved configuration. These pages give each file's format and the bounds its readers enforce.

## Contents

- [The folder](storage/layout.md): the `/yaffs2/xy-forever/` tree, what changes by hand may touch, the reporter's `log/`, entry ids
- [State files](storage/state.md): the `key=value` text format, the A/B state slots, the saved configuration
- [Content state](storage/content-state.md): `content-state.json`, the content switch and its repair
- [Content jobs](storage/jobs.md): durable intent, automatic menu/service replay, missing-source undo and inspection
- [The first start's setup](storage/onboarding.md): a fresh install's setup in the menu, its steps, `onboarding.json`, resume
- [The content set](storage/content-set.md): a base's `content.sha256` from the live content; Open-XY's leftovers removed
- [Package transactions](storage/package-transactions.md): atomic publication/removal, verified content blobs and collection
- [Pack take-over](storage/pack-take-over.md): a pack put in content/dlc some other way, made ours in place when turned off
- [Package files](storage/packages.md): `manifest.json` keys, `files.sha256`, recognising a dropped file or folder, stage 2 (`stage2/main.xys2`)
- [Native JSON schemas](storage/native-json.md): independently versioned package/configuration records and bounded adapters (storage integration in #95)
- [Mod packages](storage/mods.md): browser-only Open-XY migration boundary; mod packages: base, machine, extension, `edits.bin`, the linker and its bounds
- [`edits.bin`](storage/edits-bin.md): the base's stock edits in binary form (versions 1–3) and how the patcher applies them
- [The mod package store](storage/mods-store.md): a package set on the device, flat (`store.json`, stored names), older layouts
- [Mod assembly](storage/mods-assembly.md): assembly after the link, the job on the device, the assembled entry, into the library, trust
