# Hardware and stock-code facts

Reference for the OP-XY and its stock 1.2.1 bootloader, as used by XY Forever's
cold code. Addresses are processor addresses in the 1.2.1 bootloader image unless
noted. The full listing lives in the private folder (`LISTING_121` in
`xyf_dev/paths.py`); research evidence and decisions live in GitHub issues. Verify claims against the
raw listing: Ghidra's decompiler C is unreliable for parallel instructions and indirect jumps.

## Contents

- [Boot and memory](hardware/boot.md): versions and identities, boot and processors, the memory map (product)
- [Keys, storage](hardware/devices.md): keys (B, through the PSoC), storage (A, yaffs)
- [Display](hardware/display.md): framebuffers, sending a picture, moving screens, the refresh signal
- [Display timings](hardware/display-timings.md) during transfers, imports and the first setup
- [Battery, USB-C power, side LED](hardware/battery.md): the PSoC's messages for them, which way the power goes
- [Boot partition](hardware/boot-partition.md): the stock writer, its encryption, what it checks, the install check
- [eMMC controller](hardware/emmc-probe.md) covers the read-only observation and the limitations of stock command polling.
- [One eMMC status request](hardware/emmc-status.md) describes the separate CMD13 diagnostic and completion checks.
- [Boot partition and USB](hardware/usb.md): USB (B), forbidden targets, the stock USB function-driver API and ownership rules
- [USB identity](hardware/usb-identity.md): ids, names and the serial in each mode, who sets them, what a browser remembers a permission by
- [/fat32](hardware/fat32.md): the OS's user volume on the eMMC, its layout, how A serves it (MTP `user`), hazards
- [Stock storage server requests](hardware/storage-server.md): role 0 requests, as MTP uses them; protected inbox paths
- [Stored files](hardware/stored-files.md): `blobs/`, thousands of files in one folder: a row of stats, loading them while idle
- [The stock OS over USB MIDI](hardware/os-midi.md): SysEx framings, te-serial types, engine numbers, delivery, remote-mode key presses, what the device confirmed
- [Stock contracts](hardware/stock-contracts.md): restart order, B's fetch and request calls, WDOG0, the dev-menu marker, upgrade resume
- [Write bodies and concurrency](hardware/write-concurrency.md): shared buffers and stock write serialization
- [The stock OS's log](hardware/os-log.md): the OS's logger, its per-start file in `/yaffs2/logs`, what a restart keeps
- [Firmware packages](hardware/tfw.md): the `.tfw` format, keys, signatures, package contents, companion hazards
- [OTP and the package check](hardware/otp.md): the OTP boot-ROM table, XY Forever's reader, `tfw.check`, the pack import's reader
- [Reverse-engineering tools](hardware/tools.md): the listing scripts in `scripts/re/`, Ghidra
