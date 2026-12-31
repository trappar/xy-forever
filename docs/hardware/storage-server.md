# Hardware and stock-code facts: stock storage server requests

Part of [Hardware and stock-code facts](../HARDWARE.md).

## Stock storage server requests (role 0, as MTP uses them)

Classes by vtable; A's executor runs the op and replies. **Some classes always send a
data body, and B waits for it without a timeout**, so a refusal must have the same shape.

| Class (vtable) | Ops | Reply body |
|---|---|---|
| partition `0x11907694` (`889f76ca`) | 8 mount, 9 unmount, `0x2c` lseek, `0x2d` close, `0x30` closedir, `0x34` fsync, `0x36` truncate (by descriptor); 4 / `0x14` / `0x18` = raw partition layer | none |
| path `0x119076b4` (`889f6fea`) | `0x21` access, `0x25` unlink, `0x26` mkdir, `0x27` rmdir, `0x28` yaffs sync, `0x29` open (flags at +8), `0x2e` opendir, `0x35` set times | none |
| query `0x11907388` (`889f72e4`) | `0x22` stat, `0x23` statfs, `0x31` free space (64-bit) | always: `0x34`, `0x0c`, 8 bytes |
| sector `0x11907348` (`889f6b7c`) | `0x2f` readdir (result: A's dirent address, 0 at the end, `889f6c02`; never 1); `0x11` / `0x12` boot-partition sector reads | always: `0x10c` (page: 1 KiB, copy: 16 KiB); `0x200`·n |
| read `0x11907368` (`889f6cd6`) | `0x2a` read | streamed |
| write `0x11907710` (`889f6dca`) | `0x2b` write; `0x15` / `0x16` boot-partition sector writes | none |

**Our page of a folder:** `0x2f` with `file_engine::list_page` in its word `+0x18` (0 in the stock request) asks our A
for up to 1 KiB of ready entries (name, kind, size) instead of one readdir and one stat per name. A reads them in
`storage_server_list.ipp`: `yaffs_readdir` returns the folder's own `yaffs_DIR` (dirent at its start) and moves on; the object
of the next entry is at `+0x214`, its type at `+0x64`, a file's length or a hardlink's file at `+0x68`. The read itself
loads lazily mounted details (`88a0142e` -> `88a00f26`), and a delete moves an open folder on (`889fb350`). It works on
the read-only mount and with the write window open.

**Stock copies** use `0x2f` with `managed_blob_link::copy_page` at +0x18 and `copy_handle` at +8.
A returns 16 KiB even on refusal. The result is the valid byte count or −1. A short page ends the file.
See [stock recovery](../storage/stock-recovery.md).

**Many files in one folder**, `blobs/`: [stored files](stored-files.md).

There is no rename and no format request. A's slave interrupt answers the link handshake
(ops 1 and 10) by itself in every mode, so a B that restarts alone talks to the old A.

See [Write bodies and concurrency](write-concurrency.md) for stock write-buffer ownership
and serialization limits.

Restart order, request flags and other stock contracts: [stock contracts](stock-contracts.md).

## Protected inbox paths

A's mutation guard compares the marker's identity and walks the resolved parent directories of a path
before changing storage. This catches aliases directly into inbox subfolders, not just aliases to the
`upgrade/` root. YAFFS follows directory links before interpreting internal `..` (1.2.1 listing:
`889fa246` / `889fa258`; a final `..` uses the parent at `889fa300`). The guard uses the already-admitted
local stat call, never a new stock entry; client paths still reject literal `.` and `..` components.

The walk is bounded at 120 parent steps, enough for every direct client path's 239-byte limit. An alias
hiding deeper ancestry, a failed parent stat or a missing mount root refuses the mutation. This is not
the six-folder creation cap: existing deep files remain deletable when ancestry fits that bound.
The extra stats have not been timed on hardware.

**Files A creates or stores through `managed_blob_link`** (create and adopt) skip that walk, and the comparison with the marker and the inbox, when A has shown the same thing
with fewer lookups (`outside_inbox`): in the same request, every folder from `/yaffs2` down to the file is a real folder
and not a link, the path runs through `xy-forever/`, and `/yaffs2/upgrade` is absent or a real folder. If any of that
fails, `reaches_protected` decides. Both only add a name: create's exclusive open and the hardlink creator refuse one
that is there, a link included, so neither changes a file that exists.

**Final links:** stat follows a final link but exposes no parent, and a writable open follows it (stock open
`889fbbe4`: lookup `889fa2be`, then FollowLink `889fa134`). For writable opens only, A's
`final_link_reaches_inbox` (the one caller of the admitted lookup `find(relative, path, depth, equivalent, &parent,
&notdir, &loop)`) repeats that resolution: each link text copied first, relative ones from the link's own parent, at
most 6 links as stock, then the target's parents by object (`yaffs_obj` parent `+0x1c`, type `+0x64`: 2 link,
3 folder; link text `+0x68`). A missing target is judged by the folder that would hold it. A loop, a bound reached
or a span mismatch refuses. Unlink, rmdir and rename act on the link entry, so a link into the inbox can be deleted.
Hardlinks resolve through `equivalent`. The content switch's managed links
([package transactions](../storage/package-transactions.md#content-retention-and-collection)) check six more stock dispatch tables on A (`managed_blob_link::creator_spans`) before calling the creator; the simulator models those links.

## Read-only and read-write without a new mount

A holds `/yaffs2` read-only and changes it in a read-write window. A mount reads the whole checkpoint back
(160-200 ms), so the window changes the mounted volume in place, as upstream yaffs's remount does (`cold_storage.cpp`):

- Open: only the read-only flag (`+0xe8`) and the media callbacks change.
- Close: `889faf3c(device, path, 1)` flushes and saves the checkpoint, as unmount does first (`889fb096`, `889fb09c`);
  then the flag and the deny gates.

The checkpoint's page writes have no result to check: the media write (`88a3454a`) repeats until the eMMC reports
success, without a limit: a lasting eMMC error hangs A until a power cycle. Without a free block the save fails and leaves `+0xec` 0; only for its last page is that ignored (`889fd168`),
which the position `+0x10c` shows (16 after a written page). While the erased blocks are too few for a
checkpoint, each write first collects garbage, in at most two passes (`889ff20a`), so this should be rare.

Without a checkpoint (`+0xec` 0: after a power cut or another tool's writes) the read-only mount scanned the whole volume
(4.5-17 s), and a read-write one would scan it again. It gives the same: the mount (`88a020aa`) runs the same scan for
both, a write it wants fails ours (the deny gates), and in it the flag only skips the last two steps, `88a00c90` (deletes what
the folders of unlinked and deleted objects hold) and `88a00d00` (objects no folder leads to go to `lost+found`). The
open calls both, in that order, once the flag and the callbacks are changed.

The full unmount and mount still run when a volume with a checkpoint has something in the folders of unlinked and
deleted objects (`+0xdbc`, `+0xdc0`), when one without is set to empty `lost+found` (`+0x38`, 0 in stock's), when a handle
is open (`889faffa`), and when the close can't save a checkpoint. The first change drops the checkpoint (`88a0500a`), so a power cut leaves what it left before.

## yaffs's garbage collection

A write first collects a block when few are erased. After a very large delete that made a write about 3 ms slower
(2 MB: 1.97 s, not 0.46 s) until the leftovers are gone: at most about 900 writes, 3-7 s in all, once.

`889ff1be(device, background)` is the collector, `+0x14c` the erased blocks, `+0xd90` its misses in a row. In the
background it looks for a block with at most `(misses + 2) * 2` pages in use (`889ff196`; at least 4, at most 8 of 16)
and searches at most 100 blocks per call (`889ff1b4`), of 4,608: a call that collects nothing does not mean there is
nothing to collect. Collecting ahead while the menu is idle was tried and dropped: a few misses ended it early, and it
only moves work that ends by itself.
