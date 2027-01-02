# Bluetooth transfer rehearsal

Part of [Bluetooth update recovery](bluetooth-update.md) for [#33](https://github.com/trappar/xy-forever/issues/33).
**This build cannot program the chip.** The separate `--xyf-ble-rehearsal` build exercises import, power,
the physical confirmation and a complete transfer to a simulated chip. All Bluetooth frames stay in RAM and
the real chip receives nothing. The [mode check](bluetooth-probe.md) is a different build and requires
separate approval, and so is the [sender](bluetooth-sender.md). The shipping product contains none of them.

## What runs after the hold

`native/ble_flow.ipp` is the updater, the same one the simulator runs. Only the simulator links its general
`Platform` entry. On Blackfin it is private to `target/ui/ble_rehearsal.cpp` and bound at compile time to the
simulated chip there (`Peer`). The menu can only request one install of the pinned official application: no
caller chooses a port, an action, a pin or a revision.

`Peer` accepts exactly 1,008 requests, in order: check the original 1.0.1, save its made-up identity, enter
the loader, one prepare, one header, all 988 chunks (40 bytes in the last), finish, both exits, and the same
identity under 1.0.2. Prepare needs fresh power and spends the hold's decision. Every frame passes the
regular codec in both directions. `Peer` checks each one's sequence, route, command and payload, copies the
chunks into simulated flash and compares the resulting 244,816 bytes with the pinned SHA-256. The journal and
the marker are its own variables. Input, journal payload and simulated flash are three separate spans of
the import scratch. Every 32 requests and at the end it checks the processor link and a limit of five seconds.

The build's verify (`xyf_dev/build/ble_audit.py`) requires that only the menu enters, that the codec is called
from the rehearsal alone, that the clock is the only call by register and that direct calls stay within a
reviewed list. UART1, the general updater, the live journal and stock's installer stay forbidden.

A pass covers the frame sequence and the data. It says nothing about wire timing, flash, power loss or
the real chip.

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

## Running it on an OP-XY

Observe [device safety](../SAFETY.md) and the [device lease](../operating/device-lease.md), with the maintainer
present and their approval for this install. Record the current image, startup, saved packs and free space.
Require no pending changes, a saved factory list and an installed official 1.2.5 or 1.2.6 with its stored files
intact. Stop if one of these exists under `/yaffs2/xy-forever/`, and leave it alone:

- `bluetooth-102.bin`, `bluetooth.trial`, `bluetooth.job`
- `tmp/put-0003bc50-b10bcace` (candidate staging), `tmp/pkg-r-*`, anything in `inbox/`

1. From the checked commit, build, verify and inspect the plan offline. Use a fresh output directory.

   ```sh
   uv run -m xyf_dev.build.container run xyf-build --xyf-ble-rehearsal --out build/ble-rehearsal
   uv run -m xyf_dev.build.container run xyf-build --verify --out build/ble-rehearsal
   XYF_NO_DEVICE=1 uv run scripts/device/device_pass.py --plan --stages read --install build/ble-rehearsal
   ```

2. Follow [build and install](../operating/build-install.md). Require a successful read-back and check HELLO
   for the exact image and `mode=ble-rehearsal`. Stage the file from the official archive of the installed version:

   ```sh
   uv run xyf-host library-import FILE.tfw --ble-rehearsal --yes-write
   ```

   This needs the partial upload plus 8 MiB free. Only this build and the simulator with `set ble_trial 1`
   let `menu.converge` mode 4 unpack that duplicate in the menu. Expect “Bluetooth candidate staged”, an
   empty inbox, unchanged startup and packs and the menu still open. Never boot an OS to finish this.
3. Open Settings, About, then button 2 (bluetooth). Expect “rehearsal”, “The chip stays unchanged.”, “Do not switch
   off or unplug USB.” and “File verified, hold button 2”. There is no time limit. If the screen saver is on, the
   first press only ends it.
4. Hold button 2 until the bar is full. A host key cannot do it. The [power rule](../hardware/battery.md#bluetooth-update-power)
   applies as the hold starts and again right before the simulated erase. One hold gives one attempt.
5. Expect “Rehearsal passed, chip unchanged”. `xyf-host menu-log` then has “Bluetooth rehearsal | passed | 988 |
   chunks” and “Simulated 1.0.2 verified”. Nothing was written: no `bluetooth.trial`, no `bluetooth.job`.
6. Any other line ends the run. Keep unexpected files for inspection and ask for a power cycle on a suspected
   hang. After a clean run remove only the candidate this test staged.

## In the simulator

`set ble_trial 1` selects this rehearsal. `2` selects the older storage test, which exists only there: it writes an
inert record and the image to a scratch file, reads them back and deletes them. Otherwise About updates the
simulated chip: it asks for the installed version, refuses an unknown one and leaves a current one alone.

Only the simulator implements [owner recovery](bluetooth-update.md#owner-recovery-through-about).
The [recovery evidence](bluetooth-identity.md) can hold an unsafe start for review.
No file is permission to erase. A failed or interrupted attempt needs another hold.
A target already present can instead need a separate hold to start and verify it.
A lost identity cannot be repaired from a digest. Even starting a complete application
can damage the identity page if power fails. No physical writer or restore path is
qualified. See [the remaining risks](bluetooth-probe.md#before-considering-a-first-write).
