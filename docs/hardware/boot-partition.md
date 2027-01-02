# Hardware and stock-code facts: the boot partition and its writer

Part of [Hardware and stock-code facts](../HARDWARE.md). USB and the forbidden targets:
[boot partition and USB](usb.md).

- **Boot partition:** written only by the stock `mmc_tools` writer `88a06a7e`
  (commit-last A/B). Verify failure can still erase the old partition; see [SAFETY](../SAFETY.md).
  XY Forever's INSTALL allows A exactly the
  Track-5 ops, with read-back verification and a confirm token.
- **Writer ABI (1.2.1):** `R0` is writable, word-aligned staging with `(size >> 9) + 1` sectors;
  `R1` is plaintext size; `R2` is an optional callback (XY Forever passes 0). Encryption mutates
  padded staging in place. Success returns size; mismatch returns 0; initial select failure returns
  its raw error (`88a06b74`). The later storage operations retry without a bound. Capacity/select/read
  wrappers `889f65f0`/`889f683c`/`889f6a6a`/`889f6abe` use local MMC on A and synchronous RPC on B
  (role byte `8807cac4`). The [simulator model](../architecture/simulator.md#stock-boot-writer-model)
  preserves the failure/commit ordering and encrypts the same way, with a made-up key and IV.
- **What the writer checks, and what it doesn't (1.2.1):** it encrypts the staging in place (`11a02170`), and its
  read-back compares the flash with that, so an image encrypted with a wrong key passes; of the mismatches
  only the last sector's counts (R7 is cleared for each, `88a06f22`). After the "finally, write sector 0" log line
  (`88a06fac`) it commits (`88a06fc8`) and erases block 0 of the other partition, so the version before is gone when
  it returns. The next start's reader `88a07240` takes the first active partition, decrypts it (`88a07438`) and
  compares its CRC-32 with the header's (`88a07480`). On a mismatch it returns 0 without trying the other partition,
  and no OS starts. B can stay in the stock bootloader (`88a3590a`) with just the logo showing. It can
  still answer a Bluetooth greeting with an exit before XY Forever runs
  ([recovery limits](../architecture/bluetooth-update.md#limits-for-review)).
- **The encryption (1.2.1):** the key (OTP selectors 3 and 4) and the IV (`11802908`) are loaded once an image
  (`88a06a0c`). `11a02170` runs per batch of 128 sectors; its fifth argument is a stride in words, and the writer
  passes 2 (`88a06e08`): only words 0, 2, 4, ... are encrypted, as one AES-256-CBC stream through all batches, and the
  odd ones stay plain. The reader's stride is 2 for header version 3 and 1 for version 2 (`88a07428`); a `.tfw`'s is 1.
- **XY Forever's own check:** at that log line, `install_commit` checks the header the writer is about to write
  (`11802920`), reads the new partition back, decrypts it in code and compares its CRC-32 with the sent image's. On a
  mismatch it never returns to the writer: it selects partition 0 and restarts, with the version before still active.
  The same at the writer's first "verify failed at" for the body (`88a0719e`): after a mismatch it still erases the
  other partition (`88a070fc`). A sector 0 that can't be read (8 tries), or never reads the same three times in a
  row, is not an inactive one: before the writer the install stops with nothing written, and at the log line the
  refusal stands.
- **No whole version left:** an install can still fail past that point (a wrong sector 0, `88a07178`, or a log line that
  never came: then the check runs on the staging afterwards). The writer's result doesn't tell, so XY Forever reads which
  partition the reader would take before and after it, and `verify` accepts only that one, with version 3 and byte 13 as
  the writer meant them. When neither the version before nor the new one is whole (`boot_whole` 0), the menu, which runs
  from RAM, refuses every restart and OS start, its own refusal above included, until an install or uninstall checks
  (`install_again`, `uninstall_again`), and every page says so in its bottom line. A crash or a lost link between the processors in that state still needs a power
  cycle, and the OP-XY may then not start: only the dev menu helps.
