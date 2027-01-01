# Bluetooth storage rehearsal

Part of [Bluetooth update recovery](bluetooth-update.md) for [#33](https://github.com/trappar/xy-forever/issues/33).
**No Blackfin build can program the chip.** The separate `--xyf-ble-rehearsal` build exercises import, power,
the confirmation page and storage without UART1. The [mode check](bluetooth-probe.md) is a different build
and requires separate approval. The shipping product contains neither.

## What the import saves

A normal firmware import can also keep the Bluetooth application. In this build and the simulator,
the release fields must identify 1.2.5+0 or 1.2.6+0, the member must be exactly
`firmware/ble/bin/ble.bin` and the length 244,816 bytes. The package reader checks the local header
and extraction CRC. Before retaining the bytes, the importer compares their SHA-256 to the compiled
1.0.2+0 digest in `native/ble_image.cpp`. The package's own version and checksums alone never suffice.
This check authenticates the application against that pin. It makes no claim about the rest of the package.

`tfw.plan` includes the member's range in a partial upload if the device lacks an intact copy, including
when the OS and all factory files are present. An older partial archive can omit this member. The import
then skips it. A wrong image digest leaves an existing candidate alone. The file is separate from the
OS library and the factory lists. Neither startup selection nor importing an archive requests an update.

B borrows the OS buffer after storing the OS, closes the archive, then uses the same temporary write,
read-back and rename as the firmware importer. The result is `/yaffs2/xy-forever/bluetooth-102.bin`.
It is owner-writable. It is checked from scratch both on opening the page and after confirmation.

## First supervised storage test

Observe [device safety](../SAFETY.md) and the [device lease](../operating/device-lease.md).
Get independent review and approval for this experimental install with the maintainer present.
Use the same known-good build, dev-menu kit, stock 1.2.1 and powered conditions as the
[mode-check preflight](bluetooth-probe.md#before-touching-the-op-xy). Record the current image,
startup, saved packs and free space. Require a clean inbox, no pending changes, a saved factory list
and an installed official 1.2.5 or 1.2.6 with its stored files intact. Check these names under
`/yaffs2/xy-forever/` before installing, since startup can sweep `tmp/put-*` files. Stop on any existing
candidate, trial, job, unfinished upload or import. Preserve what was there.

- `bluetooth-102.bin`, `bluetooth.trial`, `bluetooth.job`
- `tmp/put-0003bc50-b10bcace` (candidate staging), `tmp/put-0003bcb0-54534554` (trial staging)
- `tmp/pkg-r-*` and `inbox/opxy-125.tfw` or `inbox/opxy-126.tfw`

1. From the checked commit, build, verify and inspect the plan offline. Use a fresh output directory.

   ```sh
   uv run -m xyf_dev.build.container run xyf-build --xyf-ble-rehearsal --out build/ble-rehearsal
   uv run -m xyf_dev.build.container run xyf-build --verify --out build/ble-rehearsal
   XYF_NO_DEVICE=1 uv run scripts/device/device_pass.py --plan --stages read --install build/ble-rehearsal
   ```

2. Confirm manifest mode `xyf-ble-rehearsal` and the candidate SHA-256. Follow
   [build and install](../operating/build-install.md). Require successful install read-back and check
   HELLO for the exact image and `mode=ble-rehearsal`. Use the official archive for the installed version.

   ```sh
   uv run xyf-host library-import FILE.tfw --ble-rehearsal --yes-write
   ```

   This requires a partial upload plus 8 MiB free. Only this build and the simulator with
   `set ble_trial 1` let `menu.converge` mode 4 unpack that duplicate in the menu. The normal client
   leaves it queued for the next start. The rehearsal checks the OS and factory list and skips
   repairs and live relinking. Expect “Bluetooth candidate staged”, an empty inbox, unchanged
   startup and packs and the menu still open. Stop on any discrepancy. Never boot to finish this test.
3. Open Settings, About, then button 2 (bluetooth). Expect “storage test” and “The chip stays unchanged.”
   Stop on a different page, an unrecognized build, or a missing or invalid file. A host key cannot confirm.
4. Release button 2 early once. No test should run. Hold it again for 1.2 seconds. B requires both
   settled power replies, each under ten seconds old, at least 30% charge, a nonnegative battery
   current and at least 500 mA input with no export. Keep the device on. Leave host traffic idle
   until the result. The three write closes can each block USB for up to 45 seconds.
5. Expect “Storage checked, chip unchanged”. Under the lease, collect `xyf-host menu-log` and look
   for “Bluetooth storage test” with elapsed milliseconds. The test writes an inert 96-byte TEST
   header (record and synthetic identity digest) and the image to `tmp/put-0003bcb0-54534554` below `/yaffs2/xy-forever/`. It closes
   the window, renames to `bluetooth.trial`, closes again, reopens and checks the complete CRC
   and image SHA-256, then deletes that trial and closes. Both scratch names must have been absent.
   Neither can resume a live job. No `bluetooth.job` should be created.
6. Failure ends the run. Preserve any unexpected file for inspection. Stop on suspected hangs and
   request a manual power cycle. After a clean run remove only the candidate this test created,
   restore the original verified build, check its install read-back, HELLO, startup, packs and
   dry-run boot, end hold and the lease,
   and record the evidence privately. The storage test measures time and read-back only.

## What the simulator does after the hold

In the simulator `set ble_trial 1` selects the storage test. Otherwise About uses the simulated chip.
It asks for the installed version before offering an update, refuses an unknown peer and leaves an
already-current chip alone. For a fresh update, it requires the official pin and original version,
checks the original application's identity, then returns to the loader and asks again before prepare.
Only an intact response from the known loader can authorize the original application's launch.
These actions are absent from the Blackfin rehearsal.

The storage rehearsal uses the same single-use decision and 96-byte public evidence
layout as the simulator. It exercises the decision a second time after read-back and
requires the second attempt to need fresh confirmation. The synthetic digest represents
no actual identity. TEST cannot resume an update.

Only the simulator implements [owner recovery](bluetooth-update.md#owner-recovery-through-about).
The [recovery evidence](bluetooth-identity.md) can hold an unsafe start for review.
No file is permission to erase. A failed or interrupted attempt needs another hold.
A target already present can instead need a separate hold to start and verify it.
A lost identity cannot be repaired from a digest. Even starting a complete application
can damage the identity page if power fails. No physical writer or restore path is
qualified. See [the remaining risks](bluetooth-probe.md#before-considering-a-first-write).
