# Supervised eMMC snapshot

The separate `--xyf-emmc-probe` build takes one **passive** observation on A, sends seven
words to B and stops on a result screen. Its register and card fields are described in
[the hardware reference](../hardware/emmc-probe.md). Building or testing it offline does
not qualify it on the OP-XY. A device run needs separate approval with the maintainer present.
The [device safety rules](../SAFETY.md) apply throughout.

## What can run

The diagnostic adds no card command. It cannot flush, change the partition, send a Bluetooth
command, authorize programming or run the [simulated command transport](bluetooth-flush.md).
Normal boots still use XY Forever's standard storage, menu, install and recovery paths.

On B, stock 1.2.1 refreshes the key bitmap for a normal startup (`88a357a0` calls `88a20852`).
B checks the 0x42 reply, exactly ten bytes, only PLAY and STOP down (bits 51 and 52). This
excludes both stock menu combinations. A hand-over, either magic half of the restart marker
or a software menu request rules it out. This check comes before the menu starts. Neither USB
nor an injected key can request a snapshot. The stock [boot reason](../hardware/stock-contracts.md)
alone cannot distinguish a cold power-on from a warm reboot. Use a real power-on.

A begins its normal read-only mount and library scan before dispatching B's first request.
The snapshot is a dedicated first item (0x16, sequence 1). It takes the place of fetching
the catalog. Only the diagnostic and simulator know it. A requires a successful single mount
and scan with no repair, denied write, open handle, boot partition selection, install mode,
file request or open write window. Otherwise it returns a refusal without sampling the MSI
registers. There is no second mount. Sampling before the scan would require a change to
startup ordering or speculative register reads on ordinary boots. It would also put a storage
operation after a potentially unsafe reading.

The report is an EMM1 blob, 32 bytes including its four-byte magic. The existing peer
protocol checks the CRC. B clears the destination magic first and requires the exact size
and magic. A sends only this reply. Neither side goes through a boot commit, a storage
unmount, a menu log write or a reset. After ending the peer link both take the existing
no-image halt. Only B presents the result, using the checked display path. XY Forever does
not start its USB service on this path. Running it would bring up the ordinary menu's
settings and trust paths. The stock bootloader can already have started USB during its
battery wait. Electrical silence is neither required nor guaranteed.

The verifier checks MSI references in every mode against the existing cold-storage callers.
Only this mode may add the six [fixed register addresses](../hardware/emmc-probe.md#what-a-can-observe).
It checks the observer's call chain from A, the linked sampler and reader instructions against
reviewed hashes, and the padded reads required by anomaly 19000058. A compiler or source
change that alters those instructions needs fresh review before changing a pin.

## Offline preflight

Use a clean reviewed commit, the [pinned build container](../operating/dev-tools.md#docker)
and a new output directory. RESTORE below is the original verified build directory.

```sh
mise run doctor
mise run test tests/test_emmc_probe.py tests/test_smmr_reads.py
mise run check
mise run check --confirm
uv run -m xyf_dev.build.container run xyf-build --xyf-emmc-probe --out build/emmc-probe
uv run -m xyf_dev.build.container run xyf-build --verify --out build/emmc-probe
XYF_NO_DEVICE=1 uv run scripts/device/device_pass.py --plan --stages read --install build/emmc-probe
XYF_NO_DEVICE=1 uv run scripts/device/device_pass.py --plan --stages read --install RESTORE
```

Inspect the plan, `verification.json`, manifest mode `xyf-emmc-probe`, candidate size and
SHA-256. Recheck RESTORE from its own commit. In the simulator, `set emmc_probe 1` selects
the observer, `set emmc_keys 1` adds STOP for one startup and `power play` supplies PLAY.
Case 8 leaves a data read in CMD, so RESP0 is skipped. Cases 2–7 cover pending events, START,
a nonready retained status, transfer error, invalid buffer pointers and non-user partition.
The tests also cover an unclean scan, a missing link reply, extra keys, a marker with stock USB,
and returning to the menu. The simulator's control port still answers when both cores halt.

## If a device run is approved

1. With the maintainer present, take the [device lease](../operating/device-lease.md) and
   close other USB clients and updaters. Record approval, image, startup, packs and power.
   Require stable external power, a charged battery, the original 1.2.1 bootloader, no pending
   installation, repair or changes, and a healthy storage link. Keep the original verified
   restore build, known-good dev-menu kit, stock 1.2.1 and [recovery ladder](../SAFETY.md#recovery-ladder)
   ready. Stop on any discrepancy.
2. Follow [build and install](../operating/build-install.md). Require the verified install reply
   and check HELLO for `mode=emmc-probe` and the exact image. Confirm choices are unchanged.
   Let writes settle and close, end hold, then stop host traffic.
3. From power off, hold **PLAY first**, add **STOP** before switching on, then keep both
   down until the logo. Release both. Use no other key, especially COM. Missing STOP alone
   leaves PLAY to open the menu. Missing PLAY may start the normal OS. Do not expect an
   XY Forever USB connection. The first mount can take tens of seconds. B allows up
   to 300 seconds for the first reply and 15 seconds for the blob after handshake.
4. Photograph the **entire** screen privately. A completed reading says “eMMC snapshot”,
   “Read-only snapshot complete.” and shows zero flags. “Check stopped with warnings.”
   indicates a refusal or anomaly. Zero fields after a warning may be unobserved. A missing
   report, another screen, a changed power source or a suspected hang ends the attempt.
   Never infer completion from a static logo. Do not retry, send host commands or reset one
   processor. For a suspected hang request a manual power cycle.
5. After recording the result, power off, then power on holding **PLAY alone** to return
   to the USB menu. Restore the original verified build, require read-back, verify HELLO,
   startup, packs and dry-run boot. End hold and the lease. Record results privately. If
   the menu cannot be reached, follow the recovery ladder with the maintainer.

Read the [field map](../hardware/emmc-probe.md#reading-the-report) before interpreting a
photo. A final CMD17, for example, leaves the card's current ready state **unknown**. Only
a recognized retained CMD13 permits classifying the old response. Even then the reading
has no freshness guarantee. A clean snapshot cannot prove persistence, interrupt ownership
or safety of a live status request, a flush or a Bluetooth application write.
