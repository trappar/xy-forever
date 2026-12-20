# XY Forever storage layout: content state

Part of the [XY Forever storage layout](../STORAGE.md). The state slots and saved configuration:
[state files](state.md).

## Content state

`/yaffs2/content/` is the OS's content; a mod firmware halts without its files, and a catalog naming mods
the firmware lacks breaks the OS's menus, so it must match the booted entry.
`content-state.json` (schema `xy-forever.content-state`, its exact line layout in
[device records](native-json/device-records.md#exact-layouts); read by A's library scan, head line only; written by B as `.part` and renamed):

| Head | Meaning |
|---|---|
| no file | the official content, nothing installed |
| `"state":"official"` | the same, after a switch back |
| `"state":"installed"`, `"entry":"<id>"` | content/ matches assembled mod set `<id>`, or an entry with its own content (#407: `"content"` in its manifest); only it is usable |
| `"state":"switching"`, `"target":"<id>"` | a switch did not finish: nothing is usable, the menu says "content needs repair" |

Then `files`, one line per file XY Forever installed (relative to `/yaffs2/content/`, any order): `["<path>"]`; in an
installed record (#27) each is `["<path>","<SHA-256 hex>"]`, sorted, the bytes installed. A switch compares the filesystem identities of the
live file and the prepared blob. It links an independent live copy even when it has the expected bytes.
Replaying an interrupted switch uses the same checks. A's engine renames onto an existing file only from an upload (`tmp/put-*`, #4),
so B replaces the record as record -> `content-state.json.old`, `.part` ->
record, `.old` removed; only a `.old` (a cut between) reads as switching, never as official. Stock entries (no `generation`) are usable only in the official
state; an assembled mod set only when the record is installed for it; a firmware the owner added (kind `user`,
[package files](packages.md)) in any state: nothing is switched for it. A plain power-on never writes: an unusable default opens the menu with the reason
("Default <id>: content not installed" or "content needs repair"), except that a default whose content is missing
converges (#204: `menu.converge` mode 2 installed another entry's content for a boot once), and so does one whose
catalog another tool changed (#507: the switch to it runs again; [convergence](../architecture/boot/convergence.md)).

The switch (B's job, `target/xyf_content_job.hpp`; one file request per step, USB live): the target's manifest (`generation` or `content`: its own content), the record (or its
`.old`); in the official state the live catalog's SHA-256 matches the `op1_factory.json` line of a library entry's `content.sha256` (#507: none does,
then the saved `content-official/op1_factory.json`, then the live one put back as #331 does; another tool's catalog is
never saved as official; none matches, so the saved copy is missing or damaged: refused, code 5; no stock list at
all: code 1), otherwise the saved list is used; the target's `content/` lines of `files.sha256` (a path the official list names is refused, as is any path the
rule refuses). Every refusal comes before the first write. Then: the official list and catalog saved under `content-official/` (official state, unless the same
copies are there); installed for `previous` (#407: its files only in `content/`), each moved into
`firmware/previous/content/` unless there already (after the durable intent; a file that cannot move refuses);
the record `switching` (the target's files and the previous ones still to remove);
remove the files the target lacks (and the empty directories they leave); link changed assets from sealed
blobs through `tmp/`; write the catalog; publish the target record. A prepared kept file and the blob alias
have the same filesystem identity. A replaced blob or older independent kept file needs a SHA-256 check
before first adoption. The live catalog remains writable for stock tools and is checked on restore. A failure or cut leaves `switching` (or the old or new record).
The menu/service replays its [durable intent](jobs.md), or offers the previous entry when its source is missing. Running the switch again also repairs it.
Writes cover the record, the saved copies, the blob store, the kept mod files and the catalog and listed paths under `/yaffs2/content/`,
never `dlc/`, `user/` or a name holding `bootloader` (`xyf::content::allowed`, one function).

