# Bluetooth mode check on the OP-XY

[Issue #33](https://github.com/trappar/xy-forever/issues/33) is a risky device item. **No device test has
qualified this build.** This is a procedure for review with the maintainer present. The maintainer must
approve the mode change at the time of the test. Programming needs a separate decision and a different
build. The [safety rules](../SAFETY.md) always apply.

The [transfer rehearsal](bluetooth-rehearsal.md) is a separate, transmit-free test. Use it first
to check the package and storage path without any mode change.

## What can run

Only `--xyf-ble-probe` and the two [sender](bluetooth-sender.md) builds link the UART1 binding. The product has no Bluetooth update code.
The Blackfin build refuses the writer at compile time. The verifier checks the diagnostic's four
raw serial calls, their callers and seven stock spans. The stock dispatcher, updater and metadata
writer remain forbidden. UART0 stays with the menu. No new USB command can start the test.

On the diagnostic's ordinary PLAY boot, A reports the cache fields from the last stock EXT_CSD
read in RAM. It reads no controller registers and sends no card command. Stock 1.2.1 at
`88a07e4a` alternates two 512-byte buffers. The observation accepts the two fixed pointers in
either order, checks the revision and cache size against the previous copy and reports byte 33 and
bytes 249–252, or unknown. CACHE_SIZE is in kilobits (JESD84-B51 §7.4.30).
Older probes printed the same raw number with an incorrect KiB suffix. A value of 1024 means
1024 Kbit (128 KiB). An eight-byte trailer follows the catalog in this build only. B strips it
before decoding and puts the observation in the menu log. Even consistent copies can be stale.
No observation authorizes a write or proves that the card flushed.

## Before touching the OP-XY

1. Review the branch, especially `native/ble_session.hpp`, `target/ui/ble_uart.cpp`,
   `target/boot/ble_cache.hpp` and the [recovery limits](bluetooth-update.md#limits-for-review).
   Run the [offline tests](bluetooth-simulator.md#run-the-checks) and confirm the PR check receipt.
2. Build in a fresh directory and recheck it at the same commit. Keep the output private.

   ```sh
   uv run -m xyf_dev.build.container run xyf-build --xyf-ble-probe --out build/ble-probe
   uv run -m xyf_dev.build.container run xyf-build --verify --out build/ble-probe
   ```

3. With the maintainer, take the [lease](../operating/device-lease.md). Record the current image,
   startup and packs, check the known-good restore image and dev-menu kit, confirm stock 1.2.1,
   a healthy original Bluetooth application, no pending upgrade or repair, and stable external power.
   Stop on any discrepancy. Close other USB clients. The standing routine install approval does
   not cover this test.
4. With approval for this diagnostic install, follow [build and install](../operating/build-install.md).
   Require successful read-back and the expected image and mode. Leave SHIFT up. Power on with PLAY
   alone. Read `xyf-host menu-log` under the lease. Record the eMMC result privately. Expect no
   Bluetooth mode check. This is a useful stopping point. Restore the original build if stopping.

## Supervised mode change

1. **Stop for an explicit yes for this one attempt.** Record it. No unattended runs. From power off,
   hold PLAY and SHIFT together, switch on and release both at the logo. Do not hold COM. The
   diagnostic samples the stock boot key bitmap. A hand-over after install cannot arm it.
2. Leave USB power connected and the menu idle. Pause host traffic for the first five seconds in the
   menu and until the result appears. The check runs once. It requires a working storage link and
   idle menu, a clear RAM marker and settled readings under ten seconds old, at least 30% battery,
   nonnegative current, input limit at least 500 mA and no power export. These are test thresholds.
3. The only successful command sequence is a version query, session entry, session query,
   version query, one exit, version query. Before entry require OP-XY in loader mode, loader
   1000.0.10+0, application 1.0.1+0 and a loader greeting. Require an open session and the same
   version before exit. Require a new loader greeting and the original version again afterwards.
   No second exit to launch the application. No prepare, header, data, finish or RAM marker write.
4. Expect “Bluetooth mode check passed” and an answering menu. Capture the live menu log, image
   and status. Missing confirmation, unexpected activity, power changes or a failed check end the
   experiment. Never guess that a timed-out command failed to arrive. No resend or extra exit.
   For a hang or an uncertain chip state, stop traffic and have the maintainer power off and on
   with PLAY alone. Never restart just one processor.
5. Restore the original verified build, check its install reply, HELLO, startup and pack choices and a
   dry-run boot. End hold and the lease. Record results and any mismatch in the private session log.
   If the menu is lost, follow the [recovery ladder](../SAFETY.md#recovery-ladder) with the maintainer.

## Before considering a first write

All of these, for the exact build that writes:

- The file is the official 1.0.2 application, by its SHA-256.
- The chip's application and loader versions are confirmed on that OP-XY.
- Both loaders in the official packages have updated to it in emulation.
- Enough power, a warning not to switch off or unplug, and one hold for one attempt.
- The [rehearsal](bluetooth-rehearsal.md) passed on the OP-XY (2027-01-01).
- The [sender](bluetooth-sender.md) passed on the OP-XY with sending off (2027-01-01).
- It is shown to write only the Bluetooth application: neither loader, nor any other chip.
- A repair build exists that doesn't depend on saved progress.
- Someone independent reviewed it.
- The maintainer says yes right before it.

A power cut during the write is an accepted risk. Never use the official updater as an experiment.
