# Boot convergence

Part of [boot architecture](../boot.md).

### Converge at power-on (#197)

Every convergence ends by storing `/yaffs2/xy-forever/converged.json` (`target/xyf_converge.hpp`): the
SHA-256 of the [selected configuration](../../storage/state.md#saved-configuration) and the default it
converged to. A's check at a plain power-on (`file_boot.cpp` `a_converge`) reads the configuration and mark. The same record and no doubt: the default boots
at once, writing nothing. B opens the menu on the progress screen if the fingerprint differs or is missing, a
journal or unfinished switch exists, or the default or its content is missing. It also does when another tool
changed `content/op1_factory.json` (#507, `doubt_catalog`: A reads it, about 8 KB, and hashes it): its SHA-256 differs
from the catalog line of the installed entry's `files.sha256`, or, in the official state, of the stock default's
`content.sha256` while `content-official/` holds that catalog (the first start saves it; an older install's menu
start does, [content set](../../storage/content-set.md)). The plan then switches to the same target again, which
writes the right catalog back. User firmware and the previous OS (content as found) are never checked; a failed read
is no doubt. The menu replays the journal, runs
the operations returned by `plan()`, stores the
fingerprint and boots. With no setup saved, that plan is the switch back
to the default's own content alone (nothing saved is written; the switch ends its journal). Menu at power-on set to
Always opens the menu instead when only the default's content is missing; its first row converges. No stock entry, or no record and no
default: it adopts the stock entry first ([jobs.md](../../storage/jobs.md#the-stock-entrys-adoption-178)). PLAY at power-on only opens the menu,
except to adopt, or to finish a plan
that STOP or a power cut left unfinished ([STOP and resume](stop-resume.md)). The menu stays open.

**Mods off** (#393, the launch build: `target/xyf_mods_switch.hpp`): the plan's inputs carry `off`, and the saved
setup converges as safe mode would, without its `safe=`: the base with its official content, the default the base,
never a build. The record is written with the values it holds (its mods, Mod memory, slot and stamp), `applied.json`
is left as it is, and the built slot stays in the library. The fingerprint ends `"mods":"off"`, so the first plain
power-on after an update that turns mods off or on converges once (a mods-on build goes back to the saved slot, with
no rebuild while it still holds the build).

Over USB, `menu.converge` (protocol 1.30) starts the same sequence: mode 1 as the first row's PLAY, mode 2 a library
entry booted once with its own content (since 1.31 the stock base's content set first when it has none, #284; the
content pack steps, as every boot runs them (#455: content is global; the pack lists saved with the default as it is); its
content switch, then the boot: no record, default or fingerprint written; `library.boot` runs it too); `job.status` follows its jobs and mode 0 reports it (running, booting, or why it stopped).

**Per-firmware workspaces** (#508, `target/xyf_workspace.hpp`, `target/usb_service_workspace.ipp`): when
`settings.json` has `workspaces` enabled (the default), A's `a_converge` shares the `settings.json` read
with `power_on` and checks `/yaffs2/xy-forever/workspace-state.json` (else `.old`), never mounting `/fat32`.
If `workspace-state.json` is present and `active` for `default_id`, zero doubt is added (zero-write fast
path); otherwise (absent, `.old`-only, `parking`/`restoring`, malformed, or another entry) A sets
`doubt_workspace`. A newer `schema_version` never sets `doubt_workspace` and is never overwritten. On B,
convergence swaps `/fat32/projects/workspace.{xy,oxy}` with `/fat32/xy-forever/workspaces/<id>/` by pure
`rename` for every boot target (including Boot Once and `user`-kind firmwares), skipping gracefully if
`/fat32` is absent or unmountable; `Action::continue_boot` in the menu promotes to converge when the active
workspace does not match the default.

Code: `target/usb_service.cpp` (`home_*`), `file_boot.cpp` and `key_ui.cpp` (`XYF_ONE_SESSION`),
`storage_server.cpp`, `peer_services.cpp` (RPC mode), `menu_link.cpp`. Home, reads, dry runs, reboots,
writes, set default without a reboot, and install from home have run on the device.
