# XY Forever storage layout

Everything XY Forever owns on the OP-XY lives under `/yaffs2/xy-forever/` (processor A's yaffs volume): boot state, the firmware library,
reports and the saved configuration. These pages give each file's format and the bounds its readers enforce.

## Contents

- [The folder](storage/layout.md): the `/yaffs2/xy-forever/` tree, what changes by hand may touch, `log/`, entry ids
- [State files](storage/state.md): the A/B state slots, the saved configuration
- [Stock recovery](storage/stock-recovery.md) covers verified OS and shared factory files.
- [Content state](storage/content-state.md): `content-state.json`, the content switch and its repair
- [Old mod files](storage/old-mod-files.md): what Open-XY installs left in `content/`, how it is recognised and removed
- [Content jobs](storage/jobs.md): durable intent, automatic menu/service replay, missing-source undo and inspection
- [The first start's setup](storage/onboarding.md): a fresh install's setup in the menu, its steps, `onboarding.json`, resume
- [The content set](storage/content-set.md): a base's `content.sha256` from the live content; the previous OS kept
- [Uninstall](storage/uninstall.md): what it checks, restores and removes; the way back after a cut
- [Package transactions](storage/package-transactions.md): atomic publication/removal, verified content blobs and collection
- [Replacing an entry](storage/entry-swap.md): the swap in the library, and what ends one that was cut
- [Deleted packs](storage/deleted-packs.md): a deleted pack's cleanup while the menu is idle
- [Pack take-over](storage/pack-take-over.md): a pack put in content/dlc some other way, made ours in place when turned off
- [Package files](storage/packages.md): `manifest.json` keys, `files.sha256`, recognising a dropped file or folder, stage 2 (`stage2/main.xys2`)
- [Native JSON schemas](storage/native-json.md): independently versioned package/configuration records and bounded adapters
