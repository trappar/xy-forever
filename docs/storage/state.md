# XY Forever storage layout: state files

Part of the [XY Forever storage layout](../STORAGE.md).

## Records

Every state file is JSON ([device records](native-json/device-records.md)). A package's `manifest.json` is read
straight into the strict reader's fields (`package_record.hpp`, `manifest.hpp`: package admission, the inbox, the
library scan and the boot check; [admission decision](package-transactions.md#reader-and-writer-decisions)): the first problem
refuses the whole record, with a status. Unknown fields are ignored (older builds read newer records) but count
and are bounded.

### State slots

yaffs rename is not reachable at cold time, so writes alternate between
`state-a.json` and `state-b.json` and are read back. Each slot ends with `seq` and
`crc32`, the CRC-32 of every byte before `,"crc32":"`. The valid slot with the
higher `seq` wins (`target/records/state.hpp`).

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
(`no_content`: prepare it to install its content); `config.startup` with `prepare` runs the
content switch first and writes the default only when it succeeded (`started`, then `job.status`).

### Content state

What `/yaffs2/content/` holds (`content-state.json`) and how a content switch changes it:
[content state](content-state.md).

### Saved configuration

[`config.json`](native-json/schemas.md#configuration-configjson) stores the desired
inputs: the base and the content packs. Readers take `config.json`, else the `config.json.old` a cut in 0.5.0 left. An
unreadable or unsupported selected record stops convergence and saving.

A pick on the Firmware page, a pack change or a mod switched saves at a quiet moment. The USB `config.set` and
`config.startup` commands save the same inputs. A write that fails is tried again at the next quiet moment, three
writes in all; then `config.get` reports it failed until the next change or a boot writes it (settings.json the same:
`settings.get`). One rename [replaces the record](native-json/device-records.md#replacement).

Continue converges to the saved inputs (`target/boot/converge.hpp`, run by `mods_save.ipp`). The device
switches content if it differs. After the switch it publishes the record and commits the default via
`config_store`. First it runs the content pack steps the saved `desired.packs` and `desired.deleted` plan
(`target/content/pack_plan.hpp`, run by `usb_menu_pack_plan.cpp`): delete, free space, take over (a pack in
`desired.off`), unlink, link, import. Then, when the firmware it starts loads mods, it makes the switches in
`desired.mod_switches` in Open-XY's `settings.json` and deletes the mods marked there ([mod files](../operating/open-xy-zip.md#mod-files)).
`job.status` reports each step of the boot plan (`plan_step` of `plan_steps`, `plan_label`); the menu log
has a `plan:` line per step.

The menu's changes list (`target/boot/changes.hpp`) compares the saved base with the library's default (a
firmware change is its own row), and the saved pack inputs with the packs on the device (the boot plan's own pack
steps), and the mods to switch while such a firmware is the startup one. Anything else the plan of the saved inputs would do (a content switch, say) is one "other changes: apply"
row, but for the startup firmware's content after a boot once: the next boot puts that back.

Convergence writes `converged.json` when its fingerprint differs. A plain power-on that finds the same
configuration bytes and default can boot immediately ([boot convergence](../architecture/boot/convergence.md)).

`log/save-times.txt` (`target/records/save_log.hpp`; read with `uv run xyf-host save-times`): one line per
menu converge or content switch, the last 20; `kind result mods memory added removed total` then each
part's milliseconds and the switch's counts. Written by B in the last write window of the sequence (`.part`,
the old file removed, renamed); a failed write is ignored, a failed converge writes none.

`log/menu.txt` (`target/records/menu_log.hpp`; `uv run xyf-host menu-log [--follow | --file]`, `xyf logs`): what the
menu showed and did, `b<boot> <seconds>.<ms> <text>`, the last 16 KiB of whole lines. B keeps the running boot's lines
in RAM (diag.menu_log reads them live) and writes the whole file (`.part`, the old file removed, renamed; a missing
file is read from its `.part`) once at the start, then only when the menu is quiet (no job, transfer or open write
window; at most every 10 s) and before a boot into a firmware. While a boot plan runs it is also written at each step's
start and at most every 2 s, in the job's window: the job waits for that write, since A refuses a link to a blob while
B holds any file open. A restart into the menu writes nothing: the next boot
carries the RAM lines on. A boot straight to the default never reaches the menu: its lines are not kept.
