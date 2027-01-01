# Hardware and stock-code facts: OTP and the package check

Part of [Hardware and stock-code facts](../HARDWARE.md). The `.tfw` format and its keys:
[firmware packages](tfw.md).

## OTP and the package check

- **OTP (read from the 1.2.1 listing).** Boot-ROM jump table, 4-byte entries:
  `0x04000008` ROM loader (via `88a3477a`); `0x04000048` read (R0 selector, R1 buffer; R0 the
  answer); `0x0400004c` (only `88a2123c`: selector 0x13, a 16-byte buffer filled before the call
  and read after; a challenge-response, not a key read [I]); `0x04000050` never called;
  `0x04000054` init (R0 = 0). Stock wrappers: init `11a05a32` (once per boot, guard byte
  `0x11b01650`), read `11a05a1e`; public key `11a05b22` (sel 9, answer != 0, 0x38 B; sel 10 for
  index 1), AES key `11a05c9c` (sel 3 to scratch, sel 4 to scratch+0x10, each answer == 1, 0x20 B;
  5/6 for index 1). Scratch: SDRAM `0x8803d8c4` (0x200 B, cleared before, not after).
  Callers: the boot fetch `88a07240` on both processors when the boot image is encrypted
  (`88a06a0c`: AES key to `0x88072de0`), the Track-5 writer `88a06a7e` on B every install, update
  mode on B (`88a18cae`, `88a17f2a`: sel 9). So sel 3/4 already run in XY Forever's context on B;
  sel 9 never has. XY Forever's reader: `target/platform/otp_keys.cpp` (A or B; callers: the shared `tfw_check_run`,
  and `install_key`, which opens the image an install wrote: [boot partition](boot-partition.md); on A before a
  [start without a restart](../architecture/boot/hand-over.md)).
- **Reader audit and probe:** `xyf_dev/build/otp_audit.py` confines the provider to those two,
  rejects the old update-key reader, and rejects ROM-table or provider pointers in aligned words of
  `.data` and `.rodata`. The keys were read on both processors once (A through a probe since removed); `tfw.check`
  runs the complete native signature/AES/directory check on B with its own OTP. The simulator models the
  keys and a ROM hang/fault (`otp_fail` = 5/6).
- **The sound pack import's reader** holds an inbox path under exclusive storage ownership. It
  checks size and EOF when opening and decrypts with B's AES key (index 0); it checks neither the
  signature nor the ciphertext hash, since every member's CRC-32 and SHA-256 are checked.

## Hardware acceleration

B uses the BF707 packet engine for AES-256-CBC and SHA-256 (`target/platform/packet_engine.cpp`): imports, `file.hash`,
the stock file check, first-time setup, content checks and uninstall. When its menu starts, it checks both operations
against known answers and compares longer runs with the software codecs, in the empty staging. If that fails, everything
runs in software until the next start, and the menu log says so. Processor A always works in software.

Each operation has a bounded wait. If the engine stops, B retries the hash from its unchanged input state
or reads the same ciphertext again for software decryption. The engine then stays off until the next start.

Each operation resets the engine and decryption clears the key registers. The stock key poll and the boot
partition writer reserve the engine while they run. Before the writer starts, XY Forever disables acceleration
until restart, including for the [install check](boot-partition.md).
