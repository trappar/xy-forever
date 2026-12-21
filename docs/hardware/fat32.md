# /fat32: the OS's user volume

The stock OS keeps projects, samples and presets on a FAT32 volume on the same eMMC user area as yaffs. XY Forever
serves it as MTP's second storage, `user`, next to `system` (`/yaffs2`), and A's own code can use it.

## Where it is (1.2.1 OS, read on the device 2026-12-20)

- The OS's disk layer (`fat_diskio.cpp`; map 8d4f9b40, read 8d4f9eb4, write 8d4fa0e0, ioctl 8d4f9bbc) is one disk
  of 0x1000000 sectors of 512 B. Its sector L is eMMC sector L + 0x1000000 when L < 0xcf8000, else L itself, so the
  disk fills eMMC sectors [0xcf8000, 0x1cf8000), far above yaffs (it ends at 0x480000).
  `native/fat_region.hpp` holds the mapping and the bounds.
- Disk sector 0 is an MBR with one partition: type 0x0c (FAT32, LBA), from sector 63, 0xffffc1 sectors, to the
  disk's end. The volume: "MSDOS5.0", 32 KiB clusters, 959 reserved sectors, 2 FATs of 2049 sectors, root at
  cluster 2, FSINFO at 1 (valid, a free count kept), backup boot sector at 6 (it matches). 8 GiB.
- Its root holds `projects`, `samples`, `presets`, `autosave`, `tmp` and `how_to_import.txt`. The OS's open
  workspace is `/fat32/projects/workspace.xy` with `workspace.oxy` next to it.
- The OS writes every timestamp as 2025-01-01 (no clock), and opening a project may rewrite `workspace.xy`.

## How XY Forever reaches it

- A registers its own provider for `/fat32` in the stock posix registry, after yaffs, so the stock executors serve
  B's `/fat32` requests as they serve yaffs's (`target/link/storage_server_fat.ipp`). Its methods run ChaN's FatFs R0.16
  (`third_party/fatfs`, `native/fat_volume.cpp`).
- Sectors go through the bootloader's own eMMC calls on A: 88a08558 one sector and 88a08574 a run (read),
  88a08566 and 88a08582 (write); arguments (sector, buffer[, count]), 0 done, a 32-byte aligned buffer, 128 sectors
  at most. `a_side::fat_sectors` is their only caller (the build checks it) and refuses any run outside the region.
  The code they reach must match its CRC spans before the first use in a boot.
- The 1.2.1 bootloader installs no eMMC lock: A's single loop makes every yaffs and FAT access one at a time.
- Never formatted: a failed mount is an error. The mount reads the MBR, the boot sector and FSINFO only; FSINFO is
  written back only after a change. No call while a boot partition is selected.
- MTP and the serial file commands (the website's Files page, `xyf-host`): the whole volume, read and write, none of
  `/yaffs2`'s write rules (marker, `upgrade/`, depth). `file.write_begin`'s streamed writes go into `.xyf-write`,
  MTP uploads into `.xyf-upload`, in the target's own folder; after the last check B unlinks the target and renames
  the file onto it (`file_client::replace`), and a failed or abandoned one is removed, the target untouched. A power
  cut between the unlink and the rename leaves the new file under the temporary name; one cut mid-write leaves a
  partial one there. Either is taken over by the next write of its kind into that folder. Renames never replace
  (EEXIST) and never cross volumes.
- `storage.space`'s user storage (protocol 1.44): B's statfs of `/fat32`, A's `fat::space()` (FatFs `f_getfree`,
  from FSINFO's free count once read).
- A's own code: the same API, every path through `fat::convergence_path`: `projects/workspace.xy`,
  `.oxy` and anything below `xy-forever/workspaces/`.
- The read-only build (`FAT_READ_ONLY` in `xyf_dev/build/xyf_build.py`) links the two reads only.

## Rules (binding, with docs/SAFETY.md)

- Never format `/fat32`; never touch an eMMC sector outside its region; no FAT access while a boot partition is
  selected. Changing `A_FAT_CALLS` (xyf_build.py) needs the developer's explicit yes.

## Hazards

- The stock OS formats `/fat32` if its mount fails: a damaged FAT can cost every project at the next boot.
- `f_rename` writes the new name, then removes the old one: a power cut in between leaves both names on the same
  clusters (never neither). Recovery must drop the stale name without freeing its clusters.
- A move between volumes is a copy and a delete by the caller; the copy can be cut.
- Measured over MTP: the whole tree (374 folders, 1438 files) walks in about 5 s, files read at about 10 MB/s.
