# Stock recovery

Part of [content state](content-state.md).

Setup checks local recovery sources. So does the first menu after an upgrade from a build without
stock recovery: `recovery/content.sha256` is absent. If a factory file is missing or changed, that check leaves the
folder `recovery/checked` and the menu never repeats it by itself. If one could not be read or saved, it leaves
`recovery/retry` and the next start tries once more, then leaves `recovery/checked` too. After an
error the menu's status line says so once, when the setup or the first menu's checks end. If storage stopped answering,
no folder can be left and the next start's check is due anyway; a setup that storage stops altogether says "Storage
doesn't answer." instead. The menu log always says why. An uninstall's or a client's check leaves neither folder.
An [uninstall](uninstall.md) runs the check too, once confirmed, and a client can repeat it with
[`boot.recovery`](../protocol/cmd-boot-write.md#0x23-bootrecovery). Normal startup skips the scan.
The device runs the check in the content job slot and reports its progress in bytes through `job.status`.
A client's request answers `busy` until setup or the boot plan has ended.
The last result lives in RAM for this boot and external file changes invalidate it.

The two checks are independent. A candidate that cannot be read counts as missing and the next one is
tried. A lost storage link or an error saving a file ends the check.

- An image must match both the stock 1.2.1 size and SHA-256. The device checks the preserved
  image, an owner-supplied backup, the installed stock entry, upgrade, root, previous OS and
  other installed images. It verifies the saved copy before publication.
- The complete, sorted path and hash list must match the pinned 1.2.1 list digest. The device
  can use the same list from another version. It verifies each of the 839 blobs, using a matching
  live file or saved catalog to supply missing data. Recovery and the library share the sealed
  blobs. The collector reads the recovery list independently of the selected firmware. A second
  list under `pack-records/.stock-recovery/` also keeps them reachable for older collectors.
  It has no sound pack manifest or library entry.

A missing blob is written once. With the write window open, A creates a new sealed scratch file, opens the
source read-only and copies up to four 4 KiB pieces per [request](../hardware/storage-server.md). A sends the
source bytes to B for hashing. B never sends them back. Close or op 9 closes both files. B reads the scratch
file back, hashes it again and only then gives it the blob's name. A link to the blob then replaces the live file in one
rename over it, so the live name is never missing.
A blob that reads with the wrong size or bytes is made again the same way, here, when the first
import saves the factory files, and when a switch installs a mod set's own files. Only a verified copy replaces one.

Don't rename the live file to its blob name and link the live name back to save the copy. yaffs writes the two names
one after the other, and a power cut between them leaves only the blob name. A new version could repair that at its
next start, but an older one installed first doesn't know about it: 0.5.0 starts the OS without the file, and its
uninstall to another OS (the `upgrade` entry) removes `xy-forever/` with the only copy.

An original 1.2.1 archive in `inbox/recovery-121.tfw` follows normal on-device verification
and extraction on the next boot. An existing 1.2.1 slot can have a different OS or edited
factory files. The repair leaves that slot and the startup choice intact. A successful import
removes the archive. A failed one follows the rule for [every firmware upload](packages.md#firmware-inbox),
and never stops the start, even when OP-XY 1.2.1 is the startup choice (unless this file is all there is of it).

The library's 1.2.1 can't be deleted. The same archive under any other inbox name, as the Firmware
page sends it, replaces that entry when its record, `os.ldr` or `content.sha256` is not the original.
The device hashes them once, at that import. The old folder leaves as `tmp/pkg-v1-delete-<n>` just
before the new one is renamed in, so a cut between them imports the archive as new.

An entry can be "not the original" because the owner had edited factory files before the first import
([adoption](content-state.md#managed-factory-sets) lists them at their own hashes). Before the entry is replaced,
each listed file that the original list lacks or has with other bytes is copied from its blob:

- Live in `content/`: an ordinary writable file in the same place. Every switch leaves it alone, and
  the factory file returns after the owner deletes it.
- Not live (another firmware's file has its place), or the catalog, which always follows the firmware:
  `xy-forever/edited-121/<path>`, or `<path>.2` when that has another file.

With no 1.2.1 entry to replace, those files can also be what an earlier release shipped. All of them then
go to `edited-121/`, and 1.2.1 starts with its own.

A writable file the owner put there after adoption was never in the list and is not touched.
