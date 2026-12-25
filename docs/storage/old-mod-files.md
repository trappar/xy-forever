# XY Forever storage layout: old mod files

Part of the [XY Forever storage layout](../STORAGE.md).

Before Open-XY loaded mods from `.xymod` files, its site and its `sdk.py` copied each mod's files into
`/yaffs2/content/` and never removed them: `display/<mod>.svg`, `presets/<mod>/`, `samples/<mod>/`,
`aux_presets/<mod>/` (and `aux_presets/cv/init.json`), beside an extended `op1_factory.json`. A real file in
`content/presets/` wins over a loaded mod's own, so an old one can hide a new one.

## Which are left

- **Content XY Forever installed** goes with the [content switch](content-state.md).
- **The OS that ran before XY Forever** keeps every file found as entry `previous`
  ([content set](content-set.md#what-the-first-start-keeps)), and a switch away from it moves them out.
- **What stays:** files found when the OS replaced was stock (or missing), and files open-xy.com's own install added
  later. These are the ones recognised here.
- **`op1_factory.json`** needs nothing here: the first start puts an extended catalog back, and the content switch
  writes the target's whenever another tool changed it. It is never listed or removed.

## Recognised

`clients/python/src/xy_forever/old_mod_files.json` lists, by path, each published version's size and the first 128 bits
of its SHA-256; no file contents. `scripts/gen/old_mod_files.py` makes it from an Open-XY clone, running each version's
own code over the mods it pinned: every release tag and every other state of its `main` (the JSON names them), the
site's files in colour and in grayscale and the command line's. It refuses a path the OS itself uses. Run it again when
Open-XY publishes a release that still installs content. Test versions (`staging`, beta.open-xy.com) are not listed.

`clients/ts/src/old-mods.ts` and `clients/python/src/xy_forever/old_mods.py` find them:

1. List `display/`, `presets/`, `samples/` and `aux_presets/`, and the folders there named after a listed mod. Nothing
   found: nothing more is read.
2. Leave out every path in `content-state.json` or in an Open-XY or `previous` entry's `files.sha256`. Offer nothing
   at all when that can't be known: a content switch or `job.json` unfinished, a damaged list, or an entry that starts
   with the files as they are (kind `custom`, or `unverified` without its own content).
3. Have the OP-XY hash (`file.hash`) each file whose size matches. Another size or hash: changed, so it stays.

## Removed

Only when asked: the Mods page's button, or `xyf old-mods --remove`. It finds them again, deletes each file, then each
listed mod's folder that is empty. A cut leaves fewer files or an empty mod folder; both are found the next time.
