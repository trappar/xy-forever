# Boot convergence

Part of [boot architecture](../boot.md).

### Converge at power-on

Every convergence ends by storing `/yaffs2/xy-forever/converged.json` (`target/boot/converge.hpp`): the
SHA-256 of the [selected configuration](../../storage/state.md#saved-configuration), the default it
converged to and the version the OS shows for it. A's check at a plain power-on (`file_boot.cpp` `a_converge`) reads the configuration and mark. The same record and no doubt: the default boots
at once, writing nothing (but yaffs's [checkpoint](writes.md#the-checkpoint-before-the-os) when there was none). B runs
the plan in the menu, whose Home stays hidden: the start's picture stays until the plan has work worth a progress screen
(`mods_save.ipp` `worth`), the firmware starts, or the plan fails (the menu, with the reason). It does so if the
fingerprint differs or is missing, a journal or unfinished switch exists, or the default or its content is missing. It
also does when another tool
changed `content/op1_factory.json` (`doubt_catalog`: A reads it, about 8 KB, and hashes it): its SHA-256 differs
from the catalog line of the installed entry's `files.sha256`, or, in the official state, of the stock default's
`content.sha256` while `content-official/` holds that catalog (the first start saves it; an older install's menu
start does, [content set](../../storage/content-set.md)). The plan then switches to the same target again, which
writes the right catalog back. User firmware and the previous OS (content as found) are never checked; a failed read
is no doubt. The menu replays the journal, runs
the operations returned by `plan()`, stores the
fingerprint and boots. With no setup saved, that plan is the switch back
to the default's own content alone (nothing saved is written; the switch ends its journal). Menu at power-on set to
Always opens the menu instead when only the default's content is missing; m4 converges. No stock entry, or no record and no
default: it adopts the stock entry first ([jobs.md](../../storage/jobs.md#the-stock-entrys-adoption)). PLAY at power-on only opens the menu,
except to adopt, or to finish a plan
that STOP or a power cut left unfinished ([STOP and resume](stop-resume.md)). The menu stays open.

Over USB, `menu.converge` starts the same sequence: mode 1 as m4 on Home (`menu.continue` runs it too), mode 2 a library
entry booted once with its own content (the stock base's content set first when it has none; the
content pack steps, as every boot runs them (content is global; the pack lists saved with the default as it is), the mods to switch when it loads mods; its
content switch, then the boot: no record or default written; `library.boot` and the Firmware page's boot once run it too); `job.status` follows its jobs and mode 0 reports it (running, booting, or why it stopped).

SHIFT + m4 on Home (`why_apply_stay`) runs the sequence m4 runs, fingerprint included, and ends in the menu. Home comes
back once the record and the packs are read again (`settle`), so the next boot finds nothing to do. It is offered
(`menu::applies`) only when m4 would change something first; the workspace is checked when SHIFT goes down.

**Per-firmware workspaces** (`target/content/workspace.hpp`, `target/menu/usb_menu_workspace.cpp`): when
`settings.json` has `workspaces` enabled (the default), A's `a_converge` shares the `settings.json` read
with `power_on` and checks `/yaffs2/xy-forever/workspace-state.json` (else `.old`), never mounting `/fat32`.
If `workspace-state.json` is present and `active` for `default_id`, zero doubt is added (zero-write fast
path); otherwise (absent, `.old`-only, `parking`/`restoring`, malformed, or another entry) A sets
`doubt_workspace`. A newer `schema_version` never sets `doubt_workspace` and is never overwritten. On B,
convergence swaps `/fat32/projects/`'s `workspace.xy`, `workspace.oxy` and `workspace@players.oxy` with
`/fat32/xy-forever/workspaces/<id>/` by pure `rename` for every boot target (including Boot Once and
`custom`-kind firmwares), skipping gracefully if `/fat32` is absent or unmountable; `Action::continue_boot` in
the menu promotes to converge when the active workspace does not match the default.

**A build tried once** that loads mods has [a set of them of its own](dev-mods.md): `doubt_mods` while it is in place.

**The version the OS shows** (`converge.hpp` `os_version`): every OS reads `/yaffs2/firmware.version` at its start and shows
it on its boot screen, in its log and as its MTP device version. Nothing else uses it: the bootloader only writes it, after
an official update, and compares its own records of the versions. So the last step before a boot (`mods_save.ipp`
`version_step`) replaces it when it differs: the entry's own version; `1.2.1+0` for Open-XY, which shows its own label;
`0.0.0+0`, what the OS shows without the file, for an entry with no version. A boot once that changes it first replaces
the fingerprint with `plan`: `once`, so the next plain power-on puts the default's back. A write that fails never stops a
boot. Uninstall leaves it as the restored OS's own package has it.

Code: `target/menu/usb_menu_home.cpp` (`home_*`), `file_boot.cpp` and `key_ui.cpp`,
`storage_server.cpp`, `peer_services.cpp` (RPC mode), `menu_link.cpp`. Home, reads, dry runs, reboots,
writes, set default without a reboot, and install from home have run on the device.
