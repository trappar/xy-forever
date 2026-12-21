# XY Forever storage layout: content state

Part of the [XY Forever storage layout](../STORAGE.md). The state slots and saved configuration:
[state files](state.md).

## Content state

`/yaffs2/content/` is the OS's content; an Open-XY firmware halts without its files, and a catalog naming machines
the firmware lacks breaks the OS's menus, so it must match the booted entry.
`content-state.json` (schema `xy-forever.content-state`, its exact line layout in
[device records](native-json/device-records.md#exact-layouts); read by A's library scan, head line only; written by B as `.part` and renamed):

| Head | Meaning |
|---|---|
| no file | the official content, nothing installed |
| `"state":"official"` | the same, after a switch back |
| `"state":"installed"`, `"entry":"<id>"` | content/ matches entry `<id>`, including a managed factory set |
| `"state":"removed"` | the active package was deleted. Its paths remain for the next switch. Reusing the same id still requires a switch |
| `"state":"switching"`, `"target":"<id>"` | a switch did not finish: nothing is usable, the menu says "content needs repair" |

Then `files`, one line per file XY Forever installed (relative to `/yaffs2/content/`, any order): `["<path>"]`; in an
installed record each is `["<path>","<SHA-256 hex>"]`, the bytes installed. Managed records put the catalog last. A switch compares the filesystem identities of the
live file and the prepared blob. It links an independent live copy even when it has the expected bytes.
Replaying an interrupted switch uses the same checks. A's engine renames onto an existing file only from an upload (`tmp/put-*`),
so B replaces the record as record -> `content-state.json.old`, `.part` ->
record, `.old` removed; only a `.old` (a cut between) reads as switching, never as official. Legacy stock entries are usable in the official
state or when installed for their id, an entry with its own content only when the record is installed for it; a firmware the owner added (kind `custom`,
[package files](packages.md)) in any state: nothing is switched for it. A plain power-on never writes: an unusable default opens the menu with the reason
("Startup <name>: content not installed" or "content needs repair"), except that a default whose content is missing
converges (`menu.converge` mode 2 installed another entry's content for a boot once), and so does one whose
catalog another tool changed (the switch to it runs again; [convergence](../architecture/boot/convergence.md)).

## Before migration

The switch (B's job, `target/content/content_job.hpp`; one file request per step, USB live): the target's manifest (`content`: its own content), the record (or its
`.old`); in the official state the live catalog's SHA-256 matches the `op1_factory.json` line of a library entry's `content.sha256` (when none does,
the saved `content-official/op1_factory.json`, then the live one put back; another tool's catalog is
never saved as official; none matches, so the saved copy is missing or damaged: refused, code 5; no stock list at
all: code 1), otherwise the saved list is used; the target's `content/` lines of `files.sha256` (a path the official list names is refused, as is any path the
rule refuses). Every refusal comes before the first write. Then: the official list and catalog saved under `content-official/` (official state, unless the same
copies are there); installed for `previous` (its files only in `content/`), each moved into
`firmware/previous/content/` unless there already (after the durable intent; a file that cannot move refuses);
the record `switching` (the target's files and the previous ones still to remove);
remove the files the target lacks (and the empty directories they leave); link changed assets from sealed
blobs through `tmp/`; write the catalog; publish the target record. A prepared kept file and the blob alias
have the same filesystem identity. A replaced blob or older independent kept file needs a SHA-256 check
before first adoption. Managed factory catalogs use the same sealed aliases. A failure or cut leaves `switching` (or the old or new record).
The menu/service replays its [durable intent](jobs.md), or offers the previous entry when its source is missing. Running the switch again also repairs it.
Writes cover the record, the saved copies, the blob store, the kept files and the catalog and listed paths under `/yaffs2/content/`,
never `dlc/`, `user/` or a name holding `bootloader` (`xyf::content::allowed`, one function).


## Managed factory sets

Before the first firmware import or deletion of the original OP-XY 1.2.1,
`factory_adopt.ipp` reads the files named in the existing `content.sha256`. Each present file is hashed
again so edits made since setup survive. Missing files are omitted. With an overlay installed, the
catalog comes from the saved official copy. The job verifies and seals each blob before replacing
the live name with an alias to the same bytes. It publishes each updated list from verified scratch
by atomic rename. The last one, `content-official/managed.sha256`, marks migration complete. A cut
before this rename repeats the work safely.

A firmware with `"kind":"official","content":"factory"` gets its complete list from
`firmware/<id>/content.sha256`. Open-XY entries add their files to the migrated 1.2.1 baseline, with
their own catalog. They retain those baseline blobs even when the original OS entry is removed.
The first switch includes the baseline paths in the previous set. Later switches use the active
record. The switching record preserves hashes for removals, so replay can still check alias identity.
A newly added or changed path gets a verified link. After adoption, a writable file at a set's path is the owner's
replacement and stays (every linked file is read-only), except the catalog and a path an Open-XY build brings
itself. Once the owner deletes it, the next switch puts the factory file back. A removed path is unlinked only if it still
names the recorded blob. Empty parent directories are removed. Equal aliases stay untouched.

Each distinct factory `op1_factory.json` has one immutable blob. The saved baseline and live
factory catalog alias their corresponding blobs. The catalog switches last, after its assets.
Installing an absent 1.2.1 refreshes both saved lists and its catalog link before removing the upload.
Repairing recovery with 1.2.1 already present preserves that entry and its baseline.
Switching between entries with equal intact content makes zero changes under `/yaffs2/content/`.

When deleting a firmware, the foreground collector sorts all remaining references before removing
unreferenced live aliases and their blobs. It matches device, inode and size, so an independent user
replacement stays in place. While an entry without a content list remains (a custom firmware starts with the files
as they are), the live set counts as referenced: the content record's hashes, else the 1.2.1 baseline's. An absent
startup leaves the menu open until a new selection. A verified OS and restorable content are still
required for uninstall.

## Stock recovery

Setup and the upgrade of an existing configuration's factory list check local recovery sources.
The owner can repeat the check with **m3** on Firmware or a client using
[`boot.recovery`](../protocol/cmd-boot-write.md#0x23-bootrecovery). Normal startup skips the scan.
The device runs the check in the content job slot and reports progress through `job.status`.
The last result lives in RAM for this boot and external file changes invalidate it.

The two checks are independent.

- An image must match both the stock 1.2.1 size and SHA-256. The device checks the preserved
  image, an owner-supplied backup, the installed stock entry, upgrade, root, previous OS and
  other installed images. It verifies the saved copy before publication.
- The complete, sorted path and hash list must match the pinned 1.2.1 list digest. The device
  can use the same list from another version. It verifies each of the 839 blobs, using a matching
  live file or saved catalog to supply missing data. Recovery and the library share the sealed
  blobs. The collector reads the recovery list independently of the selected firmware. A second
  list under `pack-records/.stock-recovery/` also keeps them reachable for older collectors.
  It has no sound pack manifest or library entry.

An original 1.2.1 archive in `inbox/recovery-121.tfw` follows normal on-device verification
and extraction on the next boot. An existing 1.2.1 slot can have a different OS or edited
factory files. The repair leaves that slot and the startup choice intact. A successful import
removes the archive. A failed validation of an explicit recovery upload moves it to
`recovery/rejected-<timestamp>.tfw` when possible so the boot plan can continue. STOP and
storage errors keep the inbox file for retry.
