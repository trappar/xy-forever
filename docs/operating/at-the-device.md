# Operating the device: at the device

Part of [Operating the device](../OPERATING.md).

The rules in [SAFETY.md](../SAFETY.md) are binding for everything here.

## Taking control of the device (no dev menu needed)

1. Start a listener first: `uv run xyf-host --timeout 3600 status` (or a session
   script). Only then ask the person at the device to **power on holding PLAY and let go when the
   logo appears** (holding it longer is fine).
2. The PLAY boot opens the boot menu (home) with USB; it answers the tool's HELLO and,
   once a host said HELLO, never times out. `hold on` keeps home across restarts
   (every non-OS restart from home comes back home anyway).
3. Keep it held: `scripts/device/keepalive.sh STATEDIR` (a status call every ~2 s; stop
   with `touch STATEDIR/stop-keepalive`). Use a folder under
   `../private/xy-forever/sessions/` as STATEDIR.
4. Test boot paths with `continue --dry-run`. When a check needs the stock OS, note the startup firmware
   (`uv run xyf-host packs saved`, its `base:`), pick OP-XY 1.2.1 as startup, then boot it:
   `uv run xyf-host startup opxy-121`, then `uv run xyf-host continue` (its content switch runs first). A boot
   once (`xyf-host boot opxy-121`) answers `no_content` while another firmware's content is installed. Back to
   the menu right after the check with `uv run xyf menu`, then restore the startup firmware:
   `uv run xyf-host startup ID --prepare`. Never `continue` before the pick: the startup firmware may be one the
   user added, from which `xyf menu` cannot return ([menu restart](menu-restart.md)). Don't leave the device in
   the OS (no screen saver there).
5. A misbehaving build: see the recovery ladder in [SAFETY.md](../SAFETY.md).

## Timing

- Boots are not stopwatch-timed by hand. Estimate from device data:
  the dry-run result's `start_cycles` (B's entry since reset, ×1024/400 MHz),
  `link_ms`, the timing block and the transfer detail (`dry_run_file_boot.detail`),
  interpreted with [hardware/boot.md](../hardware/boot.md). After a dry run,
  `status` shows that boot's phases in `dry_run_file_boot.timing` (`boot_timing` is
  the current boot). `null` means not measured; A and B have different time origins,
  and `end_ms` includes time spent in the menu.
- `scripts/device/usb_timeline.py` logs when OP-XY USB devices appear and disappear
  (read-only), e.g. to confirm a real boot reached the OS.

## Reports

- **Evidence capture:** `scripts/device/capture_session.py --out DIR --state`
  prints a plan; add `--capture` to run it (HELLO, STATUS and the boot-state slots only;
  HELLO marks a host as present, so not for host-free menu tests).
- **Fetch a file:** `uv run xyf-host read PATH --all --out FILE`, or dev MTP (below).
- **Storage:** keep captures in `../private/xy-forever/reports/<test>/`.

## Dev menu

1. Stop every host tool, including keepalive, before the person at the device enters the stock dev menu.
   They hold **COM** at power-on.
2. **MTP:** Track 3 opens the dev menu, then Track 2 starts Mac MTP. Use OpenMTP on
   the Mac.
3. **Copy:** copy `os.ldr` to `/os.ldr`. Check the copied file is not 0 bytes, then
   exit MTP.
4. **Write:** Track 5 writes the OS to the boot partition. Wait for "firmware
   written ok!", then power-cycle.

Copying `/os.ldr` alone installs nothing; the Track 5 step does. For a stock OP-XY the web app's Install page
(`web/README.md`) leads an owner through these steps as one checklist (first the
dev menu, switched on over Web MIDI unless it is on already); the first power-on after Track 5 then opens the XY Forever menu and [sets up there](../storage/onboarding.md). Files such as
`/yaffs2/xy-forever/log/menu.txt` can be fetched through dev MTP without the USB service. `/logs` survives
an OS reinstall, so crash logs can be fetched from it.

## Working with the person at the device

- Give brief, simple hardware instructions, one short request at a time, and ask first whether they
  have time. Ask only whether it booted or what the screen shows, and read the reports
  yourself. Don't ask them to read files back by hand, and never ask them to repeat a crash.
- After stopping keepalive, wait 2 s before the next host operation.
- **Power cycles:** start the listener first, then just say "power cycle it" (no pause needed). To
  take control, they power on holding PLAY and release at the logo; PLAY is only for reaching the menu.
- **Ambiguous requirements:** restate them as a situation → behaviour table and
  confirm before building.
- **Hardware time is limited.** Pack more information into each test, plan boots
  carefully, and leave no junk on the device.
- **Uninstall runs on the OP-XY.** Settings → about → uninstall, held m4, or start the same job
  from the web app or `uv run xyf-host uninstall --yes-uninstall` (without the flag: what it would do). To iterate on it with no hands, install the
  rehearsal build (`mise run build-rehearsal`): its uninstall skips only the stock boot write, then the first start
  runs; `scripts/device/uninstall_rehearsal.py` loops uninstall → first start → checks and refuses any other build. The real
  write is covered by the simulator (`tests/test_sim_device_uninstall.py`) and one hands-on uninstall per
  release.
- **The person at the device boots test firmware.** When a test needs a library entry booted (the device
  leaves XY Forever), prepare everything over USB, then name the entry exactly as the menu shows
  it and what to look for; they boot it, check it, power cycle back and report in
  their own words. Uploads, checks and cleanup stay automated.
- **Commands, not key presses.** Anything a script needs the device to do goes through a protocol
  command; injected keys (`key K`) are only for tests of the user interface itself. If a command
  is missing, add it rather than script the menu.
- **Waits sized to the outcome.** Every wait in a device script is the time the result is known
  plus a few seconds (a probe answers within 3 s; a freeze shows within seconds), polled rather
  than one long wait. Report the moment the result is clear ("frozen: power cycle it"); never
  leave them waiting out a long timeout.
- **Browser tests run by automation.** On the OP-XY: `node scripts/device-browser-test.ts --out DIR
  --serial` in `web` drives the web app in the system Chrome (Playwright), no human step;
  `mise run web-e2e` covers the simulator. Chrome's serial port chooser
  cannot be clicked by automation: a Chrome profile holding a grant gets past it, made once by hand with
  `--grant` (`web/docs/testing.md`). Never ask them to click through a page; they are needed
  only for physical actions (power, keys, the OP-XY's own screen).
- **Keys** are read from `../private/keys/opxy-update-keys.json`. Never print or
  commit them.
