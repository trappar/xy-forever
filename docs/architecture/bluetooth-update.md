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

In `ble adapter` and `ble staged`, B waits for A's first catalog and uses the file client for
`/yaffs2/xy-forever/bluetooth.job`. UART waits poll the existing link and send keepalives even
while the chip is silent. The adapter tests delay frames past A's idle limit.

The file is writable over MTP. It can never authorize a write on its own. The simulator keeps a
[separate record of the authorized job and the state of the card](bluetooth-durability.md).
Real storage and a protected authorization store still need independent qualification.

## Owner recovery through About

Only an authorized phase 1 job can resume an erase automatically. Before starting 1.0.2, the updater
saves phase 4 (checking) with byte 25 counting starts reserved, including this one. This record and
the new owner phase 2 record need no image. An interrupted launch spends one start. At three, the
menu waits for the owner. No further erase is automatic, even if stock restores another version.

- A matching identity permits the phase 3 receipt. A mismatch or missing identity reply leaves phase
  4 in place. A repair on 1.0.2 checks again without erasing.
- If the application fails to greet or confirm its version, phase 2 requires an explicit repair
  before another write. That also applies to earlier owner phase 2 records with an image.
- A torn public file with an intact private grant requires an explicit repair. On 1.0.2 this checks
  the application against the grant. Without the grant a chip reporting 1.0.2 stays blocked for
  review. If the loader reports no application, the owner can still request a
  [repair without identity](bluetooth-rehearsal.md#what-the-simulator-does-after-the-hold).

## What each start does

In the protocol harness the chip's answer decides. Every start asks for the version first. A running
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
