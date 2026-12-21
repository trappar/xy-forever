# XY Forever storage layout: state files

Part of the [XY Forever storage layout](../STORAGE.md).

## Records

Every state file is JSON ([device records](native-json/device-records.md)). A package's `manifest.json` passes
through its native adapter into a bounded key=value text view, and the strict reader (`xyf_manifest`: package
admission, the inbox, the library scan and the boot check;
[admission decision](package-transactions.md#reader-and-writer-decisions)) checks that view: the first problem
refuses the whole record, with a status. Unknown fields are ignored (older builds read newer records) but count
and are bounded.

### State slots

yaffs rename is not reachable at cold time, so writes alternate between
`state-a.json` and `state-b.json` and are read back. Each slot ends with `seq` and
`crc32`, the CRC-32 of every byte before `,"crc32":"`. The valid slot with the
higher `seq` wins (`target/xyf_state.hpp`).

| Key | Meaning |
|---|---|
| `default` | `<id>` booted when no key is held |
| `once` | `<id>` booted on the next start only, then cleared |
| `seq`, `crc32` | slot sequence number and checksum (written last) |
| `stage2`, `stage2_previous`, `stage2_tries` | planned: current/previous stage-2 file and unconfirmed start attempts |

If `default` is missing or its entry is unusable, XY Forever opens its menu.

An entry is unusable without `os.ldr`, or when its content is not installed in `/yaffs2/content/`
(the one rule `xyf::library::content_installed`: the [content state](content-state.md) matches it). Such an entry is
listed ("content not installed", catalog flag 8); `library.boot` refuses it
(`no_content`: prepare it to install its content); `config.boots_next` with `prepare` runs the
content switch first and writes the default only when it succeeded (`started`, then `job.status`).

### Content state

What `/yaffs2/content/` holds (`content-state.json`) and how a content switch changes it:
[content state](content-state.md).

### Saved configuration

[`config.json`](native-json/schemas.md#configuration-configjson) stores the desired
selection and the built slot's identity. Readers take `config.json`, else `config.json.old`. An
unreadable or unsupported selected record stops convergence and saving.

A Mods page or Mod memory flip saves at a quiet moment. The USB `config.set` command saves the same
inputs. The writer stages `config.json.part`, moves any current record to `config.json.old`, then publishes
the part. A cut between renames leaves the backup authoritative.

Boot without mods, Restore Open-XY and Continue converge to the saved inputs
(`target/xyf_converge.hpp`, run by `xyf_mods_save.ipp`). The device builds into the spare slot when needed
and switches content if it differs. After the switch it publishes the record and commits the default via
`config_store`. Safe mode boots the base with official content and keeps the saved mods and slot.
Before the build (#290) it runs the content pack steps the saved `desired.packs` and `desired.deleted` plan
(`target/xyf_pack_plan.hpp`, run by `usb_service_pack_plan.ipp`): delete, free space, take over (#424, a pack in
`desired.off`), unlink, link, import.
`job.status` reports each step of the boot plan (`plan_step` of `plan_steps`, `plan_label`); the menu log
has a `plan:` line per step.

Before the fingerprint, convergence writes `applied.json` (#293, `target/xyf_converge.hpp` `applied_path`) when it
differs: the record as this plan applied it (its `desired.packs` left out). Safe mode changes only its `safe=1`: the mods and Mod
memory applied before stay, and mod changes made in safe mode wait for Restore Open-XY. The menu's changes list
(`target/xyf_changes.hpp`) compares the saved inputs with it, and the saved pack inputs with the packs on the device
(the boot plan's own pack steps). A stopped or failed plan leaves the one before it. An install without the file
takes the record it reads first as applied when nothing is pending, and writes it once; otherwise the list has one
"other changes: apply" row. A firmware change is its own row either way: against the applied record's base, else the
library's default (with mods off no applied record is written). Safe mode is kept with every mod off while a slot is recorded (`safe` needs a slot only).

Convergence writes `converged.json` when its fingerprint differs. A plain power-on that finds the same
configuration bytes and default can boot immediately ([boot convergence](../architecture/boot/convergence.md)).

`log/save-times.txt` (#27, `target/xyf_save_log.hpp`; read with `uv run xyf-host save-times`): one line per
menu converge, USB build or content switch, the last 20; `kind result mods memory added removed total` then each
part's milliseconds and the switch's counts. Written by B in the last write window of the sequence (`.part`,
the old file removed, renamed); a failed write is ignored, a failed converge writes none.

`log/menu.txt` (#356, `target/xyf_menu_log.hpp`; `uv run xyf-host menu-log [--follow | --file]`, `xyf logs`): what the
menu showed and did, `b<boot> <seconds>.<ms> <text>`, the last 16 KiB of whole lines. B keeps the running boot's lines
in RAM (diag.menu_log reads them live) and writes the whole file (`.part`, the old file removed, renamed; a missing
file is read from its `.part`) once at the start, then only when the menu is quiet (no job, transfer or open write
window; at most every 10 s) and before a boot into a firmware. A restart into the menu writes nothing: the next boot
carries the RAM lines on. A boot straight to the default never reaches the menu: its lines are not kept.
