# Device safety (binding)

**Never brick an OP-XY.** Any action that can change what the device boots
needs the highest bar of confidence. These rules are binding and override convenience.

## Never

- **Never write the real SPI bootloader.** It stays at 1.2.1. COM at power-on (dev
  menu, official 1.2.1 `.tfw`) then always remains a recovery path.
- **Never install the 1.2.5 bootloader.** Reasons (1000.0.23+0 vs 1.2.1's 1000.0.20+0):
  - Its dev-marker check (`0x88a1e0b0`) always returns 0, and the enabler command
    0xac is gone.
  - The new command 0x3a is a signed service unlock (P-224 ECDSA, `TEUNLOCK`).
  - Bootloader downgrade is rejected (`0x88a28e12`, status 7). It cannot be undone:
    teenage engineering's built-in updater cannot downgrade a 1.2.5 device either, so
    XY Forever does not support devices on 1.2.5.
- **Never write OTP.** It holds TE's firmware-signature key and the `.tfw` AES key; a write can
  never be undone and could stop the real bootloader accepting any firmware, beyond any recovery.
  XY Forever only reads OTP ([how](architecture/code-rules.md)).
- **Never run the official updater or TE tools near the device.** An unmodified
  official OS in the library keeps its own updater, which can stage a bootloader
  flash.
  - Official 1.2.5 and 1.2.6 may be imported and started from the library, OS and
    content: the maintainer has run both on an OP-XY.
  - The importer never installs their bootloader.
- **Never write SPI metadata** (the record at SPI `0xc000`: upgrade marker, `factory`
  field). This one gives way only to the maintainer's explicit, separate yes for that exact operation.

## Enforced by the firmware

What XY Forever's code guarantees; changing one is a design change.

- **Only the uninstall removes `/yaffs2/bootloader.dev`,** last, once stock 1.2.1 is written and
  read back with its complete factory set (`file_engine::remove_marker`). The 1.2.1 bootloader enables its
  dev menu (recovery step 2) when it exists (`88a1d7e6`). Step 3 works without it; the install page puts
  it back ([`0xac`](hardware/tfw.md)).
  Else `file_engine::decide_engine` refuses to remove or rename it away, on A for every request and on B
  before sending. It is never written, replaced or renamed onto by hand (MTP, serial). Spelling is
  not enough (yaffs follows links): A also stats the marker around every unlink and
  rmdir, refuses a path that resolves to it, and re-creates (lowercase) a marker that
  existed before the operation and is gone after it; never one that was absent.
- **Never let storage reach a boot partition by accident.** While install mode has a boot
  partition selected, A refuses every engine request, the read-write window and the state
  write; B selects partition 0 after every install, failed or not. A failed
  select of a boot partition counts as selected until a select of 0 succeeds.
- **Close the read-write window before any reset; never boot with it open** (a reset then
  is a power cut for yaffs). Every way out closes it first,
  from A's loop between requests or as op 9, never inside an executor: reboot, the session's end,
  B's bootloader seen, B silent past A's idle window, 10 s without a request and every command
  item but reads and writes. B closes it with op 9 before install, set default, CONTINUE and REBOOT. If that close
  fails, the window stays mounted and the restart paths still reset (by design: the next
  mount scans fully); CONTINUE never boots then. A silent B only ends A's session: no restart.

- **What may be changed by hand** (MTP and the serial file commands): everything on
  `/yaffs2` is writable, `user/` and the root included, except (1) `/yaffs2/bootloader.dev`: never
  changed, replaced, renamed or deleted, nothing renamed onto it; (2) `/yaffs2/upgrade/` (the stock
  updater's inbox): nothing written, created, renamed into or deleted inside it, `upgrade` itself never
  removed or renamed, no folder renamed to it. Both stay readable; both names any ASCII case.
  Enforced by `file_engine::decide_engine` on B before sending and on A for every request, by A's
  `reaches_protected` and `final_link_reaches_inbox` (writable opens; for files A creates or stores through
  `managed_blob_link` create and adopt, `outside_inbox` may replace the walk in `reaches_protected`; without
  proof the walk decides) ([how](hardware/storage-server.md#protected-inbox-paths)), by the MTP responder (`xyf_core::mtp::writable`:
  ProtectionStatus 1, refusals) and early in the clients (`xyf_host.in_write_area`, `clients/ts inWriteArea`).
  Own jobs are narrower (`storage_server::own_area`: `user/` only in an [uninstall](storage/uninstall.md); `firmware.version`; `open-xy/settings.json`; deletes of marked mods, pause records). Content jobs write only
  listed paths, never `dlc/` or `user/`. A factory switch removes a previous asset only when its live
  name still aliases the recorded blob. Collection checks unreferenced aliases the same way,
  the factory catalog too ([content state](storage/content-state.md)). The clients delete a file XY Forever didn't
  create only when asked: an [old Open-XY mod's](storage/old-mod-files.md), byte for byte as published.
- **Depth**: no file over 6 folders below `/yaffs2`; deeper hangs Track 5 after dev MTP.
  Deletes: any depth ([details](storage/layout.md)).

## What MTP mode may do

**Allow anything that can be recovered from without external hardware.** We are not
here to protect users from themselves, only from bricking the device. Apply this test
to every feature, not only MTP.

MTP behaves like the stock dev-menu MTP for every file-level request: users may
delete or overwrite anything, including XY Forever's own files, and recover through
the dev menu. Do not add protective refusals for convenience. What stays closed:
the raw partition layer (boot partition; MTP never sends it), the real bootloader
(no SPI write is linked; the stock upgrade resume is gated by the SPI marker
`0xab0d`, not by files), and removing the dev-menu marker above.

## Host access

Host tools reach the device via XY Forever's USB service (`uv run xyf-host`), standard MTP (stock OS,
stock dev menu, XY Forever's MTP mode), and the dev menu by hand (recovery). Over MTP they may
write under the rules above (protected names, depth).

## Recovery ladder

1. **XY Forever's USB service:** reinstall a build, or `uninstall` (verified: stock 1.2.1, else previous OS).
   If that can't run: `xyf-host write-stock-os` (the boot partition alone).
2. **Dev menu.** Hold COM at power-on, then Track 5 installs `/os.ldr`.
   Kits (`RECOVERY` in `xyf_dev/paths.py`):
   - `known-good-<image>/os.ldr` (your known-good build; keep older kits)
   - `stock-1.2.1/os.ldr` (stock)
   - Procedure: [operating/at-the-device.md](operating/at-the-device.md#dev-menu).
3. **Official 1.2.1 `.tfw` through the normal updater** (proven once after a dev-MTP
   crash; the dev bootloader survived). It may rewrite the companions with their
   1.2.1 versions. File: the official `opxy_firmware_1_2_1.tfw`, kept in the private
   `firmware/` folder.

Keep a known-good build and its dev-menu kit ready at all times.

## Current rules from device failures

- **There is no guard (watchdog).** No processor arms WDOG0, and no host command or pass step
  turns one on: `diag.guard` (0x33) and `diag.hang` (0x60) are retired; never send `diag.guard` to a
  build that still answers it. Nothing recovers a hang but a manual power cycle: stop on a suspected
  hang and request one. Restarting B alone freezes the device; never send REBOOT after a suspected
  lone A restart.
- **A fault on B while its menu has the screen** shows the crash screen (cause, addresses) and B halts until a
  power cycle; no reset, no storage write (`key_ui_crash.ipp`). Outside the menu the stock vector runs.
- **Never leave hold on with no host attached.** Hold and the old guard together caused a
  repeated self-reboot. A held restart with no HELLO boots normally; held restarts wait 30 s
  for the host.
- **Prevent hangs; do not recover from lone restarts.** Use time-limited waits and simple main loops.
  A restart of B completes only if A restarts at about the same time or after it. B never resets
  itself on a lost link: the menu stays with USB, commands that need A answer `link`, and a power
  cycle recovers. A real hang needs a power cycle; that is accepted. Do not propose new device
  experiments for lone-restart recovery; prefer removing such machinery.
- **The stock Track-5 writer** erases the old partition's block 0 even when its own verify fails.
  It retries forever if A leaves mid-install. Check stock return conventions before any boot write.
- **USB:** replies up to 4 KiB on our composite, 1 KiB on stock fallback (4 KiB hung B).
  `begin()` refuses session caps over 600 s. Detach the stale stock CDC callback
  `11a03e04`, which drains the host's HELLOs.
  Start USB once per boot as one composite device; stopping and restarting functions inside a boot
  froze B. Compare descriptor layouts against stock, including the full 0x18-byte config record.
- **Register reads can hang B:** SEC SCTL/SSTAT reads over sources 0..127 hung B; the BF707 most
  likely does not implement the upper sources. Read only registers the stock bootloader itself uses
  (`mmr_allowed` in `target/menu/usb_menu_files.cpp`). Any new probe needs review and bounded operations:
  nothing but a power cycle recovers a hung B.
- **No embedded OS:** a boot whose link fails shows "Storage doesn't answer" and both halt until a power
  cycle. A build that breaks the link on every boot needs dev-menu recovery: qualify warm checks,
  a real boot and a PLAY power-on before making it the known-good kit.
- **Timing:** use `clock.hpp` for wrap-safe timing. Size boot waits for a full yaffs scan, which
  can take tens of seconds after a dev-menu MTP copy; do not assume the fast checkpoint mount.
- **Module size:** shared code can push another mode past its reservation. Run `mise run neutral`
  (it builds every mode) after shared-code changes.
- **L1 instruction SRAM:** data loads from it stall the boot at the logo; never read it as data.
- **Never leave the device in the OS** unnecessarily: pick OP-XY 1.2.1 as startup and boot it, back with
  `xyf menu`, then restore the startup pick ([at the device](operating/at-the-device.md)). End keepalive
  sessions; dry-run boot paths.
