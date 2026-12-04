# Content jobs and recovery

Part of [package storage](packages.md). The existing single-job exclusion covers content switches,
assembly, configuration saves, package sessions, MTP operations and storage-window closing.
`job.status` retains its protocol 1.10 layout. Reporting APIs are in [the protocol](../protocol/cmd-storage.md).

## Durable intent (`job.txt`, version 1)

Before a content switch changes shared content, B publishes `/yaffs2/xy-forever/job.txt`:
`version=1`, `target`, `previous`, `default=0|1`, `undo=0|1`, `target_info`, `target_list`,
`previous_info`, `previous_list`, then `crc32`. The four identity values are lowercase SHA-256
of the exact selected metadata and `files.sha256` bytes. A missing list is all
zeroes and allowed only for an entry without a generation. A missing or empty manifest is never an official target.
Canonical key order, LF, valid entry ids and the trailing CRC are required; the file is below 512 bytes.
A newer version or malformed record stays unchanged and the menu explains why it cannot replay it.

Publication writes `job.txt.part`, reads it back, then renames it in. Replacement moves the old
record to `job.old` first; when `job.txt` is absent, `job.old` is authoritative. A `.part` alone
is disposable and never requests recovery. A cut before initial publication leaves the old content.
The content engine keeps its existing switching record, verified copies and catalog-last order.

Only the menu/USB service loop reads and replays intent. It validates the recorded source identity,
then runs the existing content job in bounded slices. A plain power-on that finds a journal converges
first ([boot convergence](../architecture/boot/convergence.md)): the menu replays it on the progress
screen, then boots; the content-state rule still rejects an unusable default.
A missing or changed source, including a file that disappears during replay, leaves the journal and
shows `Source missing. PLAY on the first row undoes: <previous>`. PLAY on the menu's first row then
makes that previous entry the default (`content_undo`), as `library.set_default` of it does; the undo direction is published before its first
content change. A cut during replay or undo replays that direction again. Unrelated defaults cannot
replace unresolved intent. Neither `job.cancel` nor a new repair command is used for content jobs.

The journal remains through default commit and is removed only after success (`job.old`, `.part`,
then `job.txt`, so cleanup cannot resurrect older intent). The menu's converge sequence (Boot
without mods, Restore, the first row's apply; [state.md](state.md#saved-configuration)) retains intent
through its configuration/default commit: a switch is always followed by the record and the default. If
power is lost before the configuration is saved, its existing old record remains; recovery installs the
intended content/default, and the first row then reads (to apply): its PLAY converges to the record.
Both native and host collectors suspend blob deletion while any authoritative journal remains,
including a malformed or newer one. Ordinary package publication/removal retains its existing
rename transaction and disposable-scratch behavior.

## The first start's setup (#289)

A first start is a fresh install: no official firmware in the library. A's check of the default then reports
`doubt_onboard` (`xyf_converge.hpp`), and B opens the menu whatever Menu at power-on says; with PLAY held it opens
anyway. Once the menu has read the library and the record, it runs the setup as the converge sequence (`why_adopt`,
`xyf_mods_io.hpp`), in steps that `job.status` reports (`plan_step` of `plan_steps` 5, `plan_label`) and the menu
log names (`setup: step | i/5 | label`):

1. "Checking the OS": first `xy-forever/onboarding.txt` (`state=running`, written as `config.json` is), then the
   adoption below hashes the stock image.
2. "Adding OS 1.2.1 to the library": the adoption's copy, the light check and the base's content set
   ([content-set.md](content-set.md)).
3. "Reading add-ons": the content packs on the device (the boot plan's pack scan, #290).
4. "Saving the base": `config.json` with the entry as its base (read back from the record, never a constant: #188),
   the default and the fingerprint.
5. "Choosing what power-on does": the Settings page's Menu at power-on list opens. The pick is written to
   `settings.txt` (even when it is the value already there), then `onboarding.txt` says `state=done`, and the plan
   ends (`plan_steps` 0). The menu stays.

While `onboarding.txt` says `state=running`, A reports `doubt_onboard` again and the menu runs the setup again: each
step skips what is done (a power cut after the copy goes on at its content set), so a cut setup resumes and an
unanswered question is asked again. An OP-XY updated from an earlier XY Forever has official firmware and no
`onboarding.txt`: it starts as it did, and the menu log says `setup: not due: | <base> | is in the library`.

## The stock entry's adoption (#178)

The first start after Track 5 wrote XY Forever onto a stock OP-XY finds no stock library entry and no default.
The converge sequence's check (`xyf_mods_save.ipp` `adopt`; at the first start's setup above, or a plain power-on
A doubts for a missing default, or PLAY at power-on with no record and no default) then runs the adoption, a job of B's menu loop
(`usb_service_adopt.ipp`, job kind 3: `job.status`, `busy` for file commands, no cancel). It reads the stock
updater's own `/yaffs2/upgrade/firmware/blackfin/bin/os.ldr` (never changed) and hashes it first: only the exact
stock 1.2.1 image (the size and SHA-256 `boot.uninstall` admits) goes on; a missing or other file ends it with
nothing written, and the menu says why ("No official OS 1.2.1 found." or "OS file is not official 1.2.1.", then
"Reinstall official OS 1.2.1, then start again."). In A's write window it sweeps `tmp/adopt-opxy-121/`, copies
`os.ldr` there and reads it back (SHA-256), writes `manifest.json` and `files.sha256` (as `uv run xyf-host library-add`
and a package publish) and reads them back, then renames the folder to `firmware/opxy-121`: a cut leaves only
`tmp/`, and the next start adopts again. After A's rescan it makes the entry the default; the sequence checks
again and goes on (the setup's next steps; the menu stays: "OS 1.2.1 is in the library and is the default."). In
the simulator `XYF_SIM_STOCK_OS` (`<sha256> <bytes>`) names a test's synthetic stock image instead. A stock entry there with no record and no default is only made the default ("OS 1.2.1 is the
default."). A library A could not read (no catalog, or an `opxy-121` folder its catalog does not list, as after a
failed scan) adopts nothing: "Failed: the library could not be read.". `job.status`:
phase 1 hashing, 5 copying, 6 reading back (`done`/`total` in bytes), 7 the texts, rename and default; `detail`
`adopt opxy-121` while it runs or when it failed, `opxy-121` when done; `error` 4 the file is missing, 10 not the
stock image, 8 (status `storage`) the library could not be read, 17 with status `state` an `opxy-121` entry A
lists is there already, unusable (incomplete), else 16, 18, 21 as other jobs.

## The base's content set (#183) and Open-XY's leftovers (#331, #334)

The first start's setup, a start whose base has no `content.sha256`, and a mod build make the base's content set
from the live content, and the first start removes what Open-XY left in it: [the content set](content-set.md).

## Inspection

Protocol 1.21 adds `package.list` (one item/page, inbox/library/mod store), `state.get` (paged exact
boot-slot, content and journal records), and `storage.space` (the existing 64-bit free-byte query).
All replies are at most 1 KiB. Package identity is the SHA-256 of exact `files.sha256` bytes; a
single file, including a legacy firmware entry without a list, uses the file's own SHA-256.
The image SHA/dependencies remain separate fields. Inbox file recognition uses bytes, not extensions.
Large files are hashed in bounded slices with bounded memory; callers allow the documented 600-second
package-list timeout. Legacy library boot parsing remains lenient; reporting does not change admission.
