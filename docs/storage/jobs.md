# Content jobs and recovery

Part of [package storage](packages.md). The existing single-job exclusion covers content switches,
assembly, configuration saves, package sessions, MTP operations and storage-window closing.
`job.status` retains its protocol 1.10 layout. Reporting APIs are in [the protocol](../protocol/cmd-storage.md).

## Durable intent (`job.json`)

Before a content switch changes shared content, B publishes `/yaffs2/xy-forever/job.json` (schema
`xy-forever.job`, [device records](native-json/device-records.md)): `target`, `previous`, `default` and `undo`
(booleans), `target_info`, `target_list`, `previous_info`, `previous_list`. The four identity values are lowercase SHA-256
of the exact selected metadata and `files.sha256` bytes. A missing list is all
zeroes and allowed only for an entry without a generation. A missing or empty manifest is never an official target.
Every field, valid entry ids and 64 hex digits per identity are required; the file is below 512 bytes.
A newer schema version or malformed record stays unchanged and the menu explains why it cannot replay it.

Publication writes `job.json.part`, reads it back, then renames it in. Replacement moves the old
record to `job.json.old` first; when `job.json` is absent, `job.json.old` is authoritative. A `.part` alone
is disposable and never requests recovery. A cut before initial publication leaves the old content.
The content engine keeps its existing switching record, verified copies and catalog-last order.

Only the menu/USB service loop reads and replays intent. It validates the recorded source identity,
then runs the existing content job in bounded slices. A plain power-on that finds a journal converges
first ([boot convergence](../architecture/boot/convergence.md)): the menu replays it on the progress
screen, then boots; the content-state rule still rejects an unusable default.
A missing or changed source, including a file that disappears during replay, leaves the journal and
shows `Source missing. PLAY on the first row undoes: <previous>`. PLAY on the menu's first row then
makes that previous entry the default (`content_undo`), as a prepared pick of it (`config.boots_next`) does; the undo direction is published before its first
content change. A cut during replay or undo replays that direction again. A boot once's journal (#204) has
`default` false: it never writes the default, and one left at a later start (#406) replays back to `previous` and ends. Unrelated defaults cannot
replace unresolved intent. Neither `job.cancel` nor a new repair command is used for content jobs.

The journal remains through default commit and is removed only after success (`job.json.old`, `.part`,
then `job.json`, so cleanup cannot resurrect older intent). The menu's converge sequence (Boot
without mods, Restore, the first row's apply; [state.md](state.md#saved-configuration)) retains intent
through its configuration/default commit: a switch is always followed by the record and the default. If
power is lost before the configuration is saved, its existing old record remains; recovery installs the
intended content/default, and the menu's Changes row lists what differs: the first row's PLAY converges to the record.
Both native and host collectors suspend blob deletion while any authoritative journal remains,
including a malformed or newer one. Ordinary package publication/removal retains its existing
rename transaction and disposable-scratch behavior.

## The first start's setup (#289)

A fresh install opens the menu and sets up there, in steps `job.status` reports: [the first start's
setup](onboarding.md).

## The stock entry's adoption (#178)

The first start after Track 5 wrote XY Forever onto a stock OP-XY finds no stock library entry and no default.
The converge sequence's check (`xyf_mods_save.ipp` `adopt`; at the first start's setup above, or a plain power-on
A doubts for a missing default, or PLAY at power-on with no record and no default) then runs the adoption, a job of B's menu loop
(`usb_service_adopt.ipp`, job kind 3: `job.status`, `busy` for file commands, no cancel). It reads the stock
updater's own `/yaffs2/upgrade/firmware/blackfin/bin/os.ldr` (never changed) and hashes it first: only the exact
stock 1.2.1 image (the size and SHA-256 `boot.uninstall` admits) goes on. #417: when that file is missing or other, the
root `os.ldr` and then `previous-os.ldr` are checked the same way, and the first that matches is copied. The previous
entry takes `previous-os.ldr`, else the root `os.ldr` itself (as an uninstall rehearsal leaves it), whichever is another
OS (not stock 1.2.1, not an XY Forever), moved in; with none and no OS 1.2.1 entry, upgrade/'s other `os.ldr` (copied);
a stock `previous-os.ldr` the OS 1.2.1 entry holds is removed. An upgrade/ `os.ldr` that is neither stock 1.2.1 nor the
previous entry's image is copied in as entry `upgrade` (kind custom, never the default). upgrade/'s image is named from
its `os.version` ("OP-XY 1.2.5"), else "Official firmware". The uninstall restores stock 1.2.1 from upgrade/'s copy or
the library's `opxy-121/os.ldr`, else the `previous` entry (its image as its manifest's SHA-256, with its content), else
the `upgrade` entry (the content as it is), and says which ("Restoring Open-XY 0.0.8"); with none it stops. No match ends the adoption with
nothing written (#407: no OS 1.2.1 entry; the setup goes on to the previous OS, [content-set.md](content-set.md#what-the-first-start-keeps-407),
and the menu says "No OS 1.2.1 in upgrade/." or "upgrade/'s OS is not OS 1.2.1: no OS 1.2.1 entry."). In A's write window it sweeps `tmp/adopt-opxy-121/`, copies
`os.ldr` there and reads it back (SHA-256), writes `manifest.json` and `files.sha256` (as `uv run xyf-host library-add`
and a package publish) and reads them back, then renames the folder to `firmware/opxy-121`: a cut leaves only
`tmp/`, and the next start adopts again. After A's rescan it makes the entry the default; the sequence checks
again and goes on (the setup's next steps; the previous OS's adoption then makes itself the default). In
the simulator `XYF_SIM_STOCK_OS` (`<sha256> <bytes>`) names a test's synthetic stock image instead. A stock entry there with no record and no default is only made the default ("OS 1.2.1 is the
default."). A library A could not read (no catalog, or an `opxy-121` folder its catalog does not list, as after a
failed scan) adopts nothing: "Failed: the library could not be read.". `job.status`:
phase 1 hashing, 5 copying, 6 reading back (`done`/`total` in bytes), 7 the texts, rename and default; `detail`
`adopt opxy-121` while it runs or when it failed, `opxy-121` when done; `error` 4 the file is missing, 10 not the
stock image, 8 (status `storage`) the library could not be read, 17 with status `state` an `opxy-121` entry A
lists is there already, unusable (incomplete), else 16, 18, 21 as other jobs.

## The base's content set (#183) and what the first start keeps (#407)

The first start's setup, a start whose base has no `content.sha256`, and a mod build make the base's content set
from the live content as found; the first start also keeps the previous OS and its content: [the content set](content-set.md).

## Inspection

Protocol 1.21 adds `package.list` (one item/page, inbox/library/mod store), `state.get` (paged exact
boot-slot, content and journal records), and `storage.space` (the existing 64-bit free-byte query).
All replies are at most 1 KiB. Package identity is the SHA-256 of exact `files.sha256` bytes; a
single file, including a firmware entry without a list, uses the file's own SHA-256.
The image SHA/dependencies remain separate fields. Inbox file recognition uses bytes, not extensions.
Large files are hashed in bounded slices with bounded memory; callers allow the documented 600-second
package-list timeout. Reporting does not change admission.
