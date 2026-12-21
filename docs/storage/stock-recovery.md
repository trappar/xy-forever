# Stock recovery

Part of [content state](content-state.md).

Setup and the upgrade of an existing configuration's factory list check local recovery sources.
The owner can repeat the check with **m3** on Firmware or a client using
[`boot.recovery`](../protocol/cmd-boot-write.md#0x23-bootrecovery). Normal startup skips the scan.
The device runs the check in the content job slot and reports progress through `job.status`.
The last result lives in RAM for this boot and external file changes invalidate it.

The two checks are independent.

- An image must match both the stock 1.2.1 size and SHA-256. The device checks the preserved
  image, an owner-supplied backup, the installed stock entry, upgrade, root, previous OS and
  other installed images. It verifies the saved copy before publication.
- The complete, sorted path and hash list must match the pinned 1.2.1 list digest. The device
  can use the same list from another version. It verifies each of the 839 blobs, using a matching
  live file or saved catalog to supply missing data. Recovery and the library share the sealed
  blobs. The collector reads the recovery list independently of the selected firmware. A second
  list under `pack-records/.stock-recovery/` also keeps them reachable for older collectors.
  It has no sound pack manifest or library entry.

An original 1.2.1 archive in `inbox/recovery-121.tfw` follows normal on-device verification
and extraction on the next boot. An existing 1.2.1 slot can have a different OS or edited
factory files. The repair leaves that slot and the startup choice intact. A successful import
removes the archive. A failed validation of an explicit recovery upload moves it to
`recovery/rejected-<timestamp>.tfw` when possible so the boot plan can continue. STOP and
storage errors keep the inbox file for retry.
