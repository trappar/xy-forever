# Boot writes

Part of [boot architecture](../boot.md).

Boot state uses power-safe A/B slots (`state-a.json` / `state-b.json`).
Sequence on A: stock callbacks → read-write → write ≤ 4 KiB → read back → checkpoint → read-only, gates back. The volume
stays mounted; without a saved checkpoint it is unmounted and mounted again instead
([storage server](../../hardware/storage-server.md#read-only-and-read-write-without-a-new-mount)). Writes are
exact-path checked and happen only on an explicit user/host action or a power-on convergence; a power-on whose fingerprint matches writes nothing. The boot partition is written only by the stock
writer `88a06a7e` (commit-last A/B, power-loss safe).

### A boot plan's write windows

Closing a write window costs a yaffs checkpoint, a read-only mount and A's library scan, so the plan's jobs share one
(`mods_save.ipp` `window_follow`, `usb_menu_files.cpp` `window_keep`, `settle_job`, `window_release`). A switch opens
four:

1. Pack on/off steps, deletes, the freed blobs, the content switch, `config.json`. Its close is the barrier before the
   default; a plan that keeps the default goes on in it to 3 (a delete opens two in all).
2. A's own, for the state slot (`default_commit`: B checks the default in A's new scan). Only then is anything that
   depends on it removed: the journal, the firmware that ran.
3. The journal's removal, the workspace, the plan's fingerprint. Closed before the boot.
4. The menu log's last lines.

- Inside a window each file is closed before the next is touched, which puts it on flash: 1.2.1's yaffs flushes a file
  at its close (0x889fb6fa calls the flush 0x88a00818 at 0x889fb73a: cached data, then the header).
- STOP and a failure close it at once (never under a running job: a setting's save); the boot waits for the close. A
  step that imports, takes over or deletes an upload starts with it closed.
- The setup shares one from what it found to its record "done" (five in all); before that its jobs need A's new scan.
- Until the close B's catalog still lists a deleted firmware: the steps go from the last library row up.
- A deleted file's space is free at once: yaffs counts it at the delete (`0x889fe27c`, `0x889ff534`), and its room
  check (`0x889fda7a`) reads that count.
- Sharing is only an optimisation: every job enters the window again, so A's own close after 10 s idle costs one more
  window and nothing else.

### A admission rehearsal

The lab build's test command `dev.a_rehearsal` (`XYF_A_STAGE`: `--xyf-frames` and the simulator, never the
product) transfers the current verified USB staging input from
B's `0x8b820000` into **A's separate RAM** at the same address. It never invokes a writer. The
cooperative B pump leaves one bounded file-client request out per pass; USB, menu and status keep
running while A is delayed. Shipping B install/uninstall keep their existing path.

A owns its existing file-boot staging exclusively during begin/chunk/finalize/proof/abort. Begin
revokes normal CHECK preparation before mutation; competing commands/requests revoke the lease
and are refused before scratch, mount or file work. A checks version, token replay, exact contiguous
offsets/size, chunk CRC, its own complete CRC/SHA and the existing install or stock-uninstall
admission policy. The extra padding sector remains within the original reservation. An admitted
install buffer never becomes a BOOT/default prepared image. Success collects A's digest and then
aborts the lease; failure, cancellation, timeout and session end also release logical ownership.
Transport failure keeps the existing lost-link behavior, with no reset, retry or fallback.
