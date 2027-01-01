# Bluetooth update recovery

Part of [Bluetooth application updates in the simulator](bluetooth-simulator.md): what the updater stores, what it does
at each start, and what this doesn't show about a real OP-XY.

The [owner flow](bluetooth-rehearsal.md#what-the-simulator-does-after-the-hold) adds inventory, an
identity-bound record, and confirmation via About. The tables below describe the recovery harness.

## What is stored

`native/ble_update.cpp` implements the session, checks and recovery policy. `native/ble_wire.cpp`
frames the messages. The simulation supplies the serial peer, power and storage. Only the application
type 0xb0 is emitted. The two loader slots and the keyboard are outside this transport.

In the sidecar model the job beside the simulated boot partition (`.ble-job`) is one atomic file: a 64-byte record, then the target image.
The record stores XBLE, format 1, phase (1 writing, 2 written but not started, 3 complete), tries spent,
application type, product, byte length, four version words, image profile and reserved zeros. Its last
32 bytes are SHA-256 over the first 32 followed by the pinned image digest. Every load reconstructs
the record, and the image is checked against a compiled pin before each write. A complete job has no image. The sidecars
are trusted simulator inputs outside the MTP tree.

A replacement writes a temporary file, syncs it, renames it, syncs the parent and reads the result back.
The port is read meanwhile. Writes to simulated Nordic flash (`.ble-chip`) are separate.

## Journal on the two simulated processors

In `ble adapter` and `ble staged`, B waits for A's first catalog, then uses the file client to write
the same record and image to a temporary upload. A closes its write window and acknowledges a simulated
card flush. B renames the upload over `/yaffs2/xy-forever/bluetooth.job` and requires a second close and
flush. A normal close reply can't satisfy either check. B reads back the record and image before prepare.
UART waits poll the existing link and send keepalives even while the chip is silent. The adapter tests
delay frames past A's idle limit. The fast sidecar model advances the chip clock independently.

The file is writable over MTP. A checksum detects damage but gives nobody permission to program a chip.
In the adapter the simulator keeps a separate trusted copy of the 64-byte record beside the partition
(`.ble-job`). It publishes that copy after both flushes. A replay, a missing half or a cut between the two
publications blocks automatic writing. An owner can still ask for repair. A real device has no such trusted
store yet.

The card flush is a simulator acknowledgement with a fault switch. Stock 1.2.1 requests a write cache
at `88a3445e`. Its flush entry `88a08322` sends EXT_CSD 32 to `88a0826c`, which returns the command result
and discards the subsequent status and EXT_CSD read results. The status loop at
`88a08076..88a0809c` can wait indefinitely for the card's ready bit. No Blackfin build calls it for this job.
The [passive observation](bluetooth-probe.md) helps establish what card is fitted. Completion through
power loss still needs a qualified barrier and independent evidence.

## What each start does

The chip's answer decides. The job only says what was being done. Every start asks for the version first; a running
application is sent back to its loader when there is work, because only the loader knows what the flash holds.

Only the start of an answer counts: mode, product, version, and the loader's own version, in the order every official
application and loader writes them. An answer that starts otherwise is refused. The application's serial and the owner's
name come later and may hold anything, `;` or `sw_version:` too.

| The loader says | No job, or complete | Unfinished | Damaged job | The owner asks |
|---|---|---|---|---|
| 1.0.2+0 | nothing | start it; if that failed before: write, up to three tries | blocked, repair offered | write |
| No application (0.0.0+0, all ones) | blocked, repair offered | write, up to three tries | blocked, repair offered | write |
| 1.0.1+0 | nothing | write, up to three tries | blocked, repair offered | write |
| Another version | nothing | write, up to three tries | blocked, repair offered | write if the job is unfinished or damaged with something after its record, else refuse |
| No or another answer | nothing | blocked | blocked, repair offered | refuse |

A complete job has nothing after its record. So a damaged record with something after it was an unfinished update, and
another version can be a torn one. A damaged record alone could have been either, and the version a newer one.

1. **Write** needs the image's exact SHA-256, adequate power and a greeting: then no session is open. It stores the try
   before the first command that changes the flash, sets the simulated RAM word at 0x11b0128c to 0xab0d, opens the
   session, and sends prepare, header, 988 chunks and finish. Each reply is checked. From prepare on a greeting aborts,
   because it means that the chip restarted. Nothing is sent again inside a session.
2. **An open session** is the only one that answers the query 0x10 with 54 01. That comes before prepare and before the
   exit that ends the session. A Blackfin restart can leave a session open: then nothing greets. If 0x10 says so, one
   more session command restarts the loader, once per start.
3. After prepare the loader must say 0.0.0+0. If it still has a version, prepare reached the spare loader's slot, and
   nothing follows. Without a version before, the two can't be told apart: the finish then refuses.
4. **Start** is the only way to **complete**. The loader must answer 1.0.2+0 just before each exit, then the application
   must greet and say 1.0.2+0. If it doesn't, the job says so, and the next start writes.
5. Waiting is limited by time. Old greetings, log lines and damaged frames are skipped.
6. After three tries only the owner goes on: button 4 on Home where the line offers a repair, or `ble update`. Each time
   gives three new tries.

## While an update is unfinished

A failed recovery keeps the menu open. No key or USB request starts an OS, restarts
into it or uninstalls. The last gates are the boot loop (`file_boot_b_menu.ipp`) and the boot partition's only writer
(`write_staged`). A replacement build could predate recovery. Install and hand-over are blocked too. Restarting into
the same menu keeps the job and resumes it.

## Limits for review

The stock bootloader runs first. A file cannot prevent stock COM or missing-OS handling from issuing
an exit before XY Forever starts. Stock reloads the RAM flag from SPI on each start. XY Forever never
writes the SPI marker. Outside a session the loader can jump to mixed pages. Inside a session it can enter
System OFF. The official 1.2.1 reinstall can replace XY Forever before trying to restore Bluetooth 1.0.1
over 1.0.2. A cut then can remove the repair path. Do not count on an official reinstall to repair a partial
application. The switch tests on a healthy chip cannot establish recovery from either state.
The board model can inspect simulated flash independently. Actual hardware cannot rely on that check.
Host file barriers do not establish YAFFS durability or a protected device staging location. The virtual
peer models application startup, reset and power. It cannot qualify electrical power loss, UART timing,
real firmware execution, or recovery from System OFF. The [companion hazards](../hardware/tfw.md#companion-recovery-hazards-offline-findings-programming-is-not-built-yet)
and separate approvals for a mode change and a first application write still apply.
