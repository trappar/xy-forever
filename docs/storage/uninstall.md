# Uninstall

Part of [content state](content-state.md). What uninstall restores, checks and keeps.

Before confirmation, the Uninstall page, the website and `xyf-host` only look (`usb_menu_look.ipp`,
`boot.restore_status` mode 2): OS 1.2.1 by its size, the factory list by its hash, each factory file by its presence
and all of them by the sum of their sizes, a previous or upgrade OS by the size in its record. Nothing else is read
and nothing is written. A missing file shows at once. If the sum is wrong, the whole check runs before the
confirmation instead: only it can say which file is bad and whether another copy is good.

After the confirmation the job runs the whole check once, over every byte, before it changes any live file or the boot
partition (it can save missing [recovery copies](stock-recovery.md) in XY Forever's folder). A different result (OS,
name, source or completeness) ends the job there and requires a new confirmation: the device's page comes back with
what can be restored now, and until a whole check finds a complete set or the OP-XY restarts, every look is a whole
check. No good result is kept: each uninstall checks again. `boot.restore_status` mode 1 is the whole check before
confirmation, for hosts from before mode 2.
A check that cannot finish says why in its job's detail, on the page and to a client: the space to
free for a complete restore, or an unfinished content switch. Leaving the page stops the check it
started at the next read, never a client's check or an uninstall.
A host from before 1.51 can still start the same checks and uninstall with its original request.

The progress screen's bar covers the whole job. Each stage has a share by its measured time
(`target/ui/step_times.hpp` `uninstall_ms`), filled by its bytes done, or by its files when XY
Forever's are removed: counted first, each folder kept open so every entry is read once. `job.status` reports the running stage's count. The website divides its
bar the same way (`web/src/lib/job-bar.ts`). The boot partition's write (about 8 s) is one call of the stock writer, and
USB gets no answer in it. The screen moves from the writer's own log lines and the read-back's pieces
(`uninstall_writes`).

With a complete recovery set, uninstall reads the verified 1.2.1 list even if the library entry
is gone. It checks the free space for a second copy of every factory file, the root OS and a
metadata reserve. It refuses a linked parent folder or an unfinished content journal. Each of
the 839 factory files, including the catalog, replaces the live name. This discards changes at
those paths. A private copy must match the expected hash on both read and read-back before
rename. A uses the [stock copy](stock-recovery.md) with a new writable scratch file
(exclusive create, mode 0644), with no link to the sealed blob. The device makes no attempt to recreate timestamps, inode numbers or a historical
permission mask.

When the confirmed check finds a verified stock OS and list and ample free space, it copies each sealed
blob of at least 32 KiB to writable scratch while hashing the source. The 442 names include the list index,
so equal files still get independent copies. The restore counts their space only once and hashes each new
file on read-back just before rename. A damaged source goes through the normal repair check. Smaller files,
tight space and previews use separate passes. Only this job remembers which copies it made. On failure it
discards them, and after a cut the upload sweep removes leftovers.

The content state says `switching` until every file has been published. After a power loss,
return to the menu and check again. A retry needs enough free space for the full operation.

With the `previous` entry's content installed, its own files may exist only in `content/`. After the
space check the job writes `job.json` with `previous` as both target and previous entry and no
default, then moves the files into `firmware/previous/content/` (`st_keep`) before the `switching`
marker. The journal ends with the job, so a cut or failure before that puts the previous OS's
content back at the next start; later, picking the previous OS installs its kept files as usual.
Every other entry's live files have a kept copy or a blob already.

The restored files are ordinary writable ones, as an owner's replacement is. The file
`recovery/restored`, written before the first of them, tells the two apart: while it exists, the next
switch (the replay after a cut, or another firmware after a failure) replaces every factory file and
removes those its target does not carry. It then deletes the file. Edits not yet restored go too, as
the owner confirmed.

The verified recovery files stay available through the boot writer's read-back. After boot
commit a cut can leave manager files behind even though the stock OS is bootable.
Before it, `/yaffs2/firmware.version` gets the restored OS's version back: `1.2.1+0`, or the upgrade entry's.

With only the stock OS, the page warns that the factory set is incomplete. The original
library switch and its safeguards still apply. Edits at official paths other than the catalog
can survive. A missing official path or a catalog that cannot be put back stops the operation.
If the entry needed to switch back is gone, the preview checks the previous and upgrade
images instead. With neither, the result has a verified OS but no target. Supply the original
1.2.1 firmware archive to restore the missing factory files.

For both 1.2.1 paths, `adopt_uninstall_tidy` accepts the official state or the installed record
for the exact stock entry just restored. It checks the official paths and catalog and removes
non-official regular files outside protected user and DLC areas. This includes extra files added
by other tools. It leaves links and removes a folder left or found empty: the factory set has none.
The target workspace is restored before parked workspaces are removed, and the owner's mods before the folder that holds
them during [a test](../architecture/boot/dev-mods.md). The manager tree includes
other firmware, disabled packs, uploads and recovery. Active packs stay in place with their current
file modes. The real bootloader is untouched.

## What goes after XY Forever's folder

The system drive ends as one that never had XY Forever (`tests/test_sim_uninstall_tree.py` compares all of it). Over the OS just
written and read back, `uninstall_leftovers` removes one thing at a time:

1. With stock 1.2.1: `open-xy/`; Open-XY's settings in `user/` (`<id>.cfg`, `<id>.g0`, `<id>.g1`: stock has
   no such names); `logs/log_*.txt`, as other firmware's lines are among them; `content/dlc/` if empty; `layout.json` and
   `build.json` at the top, if their first 64 bytes name Open-XY's formats (`opxy-layout/1`, `opxy-kit-build/1`).
   open-xy.com copied both there with every build up to 0.0.8.9: beside `os.ldr`, all it put outside `content/`.
2. `previous-os.ldr`, then the root `os.ldr`. Neither is a stock file: the bootloader reads `os.ldr` only
   for the dev menu's install, the updater its own in `upgrade/`. The uninstall writes it so that the dev menu can finish an
   interrupted boot write.
3. With stock 1.2.1 and its complete factory set, last: the dev-menu marker ([safety](../SAFETY.md#enforced-by-the-firmware)).

A cut or failure in between leaves the restored OS starting, with the marker still there. The rehearsal keeps the marker.

It leaves `upgrade/` (never XY Forever's), the rest of `user/`, active packs, `op1.dev` and other files at the top that
XY Forever and Open-XY don't write, and on the user drive everything but `xy-forever/`.
