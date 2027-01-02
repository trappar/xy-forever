# XY Forever architecture: self-update and build modes

Part of [XY Forever architecture](../ARCHITECTURE.md).

## Self-update and uninstall

The shipping product is one larger image. Stage 2 is a dormant, offline-tested option,
not an installed dependency: a normal boot reads no stage-2 file. ABI 3's file format,
window, first-HELLO load and services are described in [package files](../storage/packages.md).
No trial counter or rollback flow is implemented in the shipping product.

**Uninstall** in Settings and USB `boot.uninstall_start` run the same device job. B stages the protected
OS 1.2.1 image locally, checks its size and SHA-256, restores official content and publishes the verified
root `os.ldr`. The shipping B writer commits and reads back the boot partition. Only then does the job remove
the manager directory and [everything else](../storage/uninstall.md#what-goes-after-xy-forevers-folder) a stock drive lacks, close storage and restart. A cut before boot commit leaves XY Forever bootable.
A cut during final cleanup can leave manager files alongside the bootable stock OS.
The stock writer’s independent media verification failure is described in [device safety](../SAFETY.md).
The low-level `boot.uninstall` writes only the boot partition (`xyf-host write-stock-os`, for recovery). The rehearsal build skips only the boot write,
then removes the tree and restarts into the menu's first start ([at the device](../operating/at-the-device.md)).

Stock MTP runs storage requests inside B's USB ISR with no bounded wait on A. It is
abandoned; our MTP responder uses the file engine from the main loop.

## Build modes (`xyf_build.py`)

| Flag | What | Use |
|---|---|---|
| `--xyf-product` | the product (boot model v3, USB service, menu, file/library boot, no embedded OS) | installs |
| `--xyf-crash-trigger` | device test: the product plus `diag.crash` (0x63), a fault on purpose for the crash screen (`scripts/device/crash_trigger.py`); never the product (its verifier refuses the trigger) | that test only |
| `--xyf-frames` | the product plus the frame log, for measuring (`xyf-host frames`, `scripts/device/paces.py`) | measuring |
| `--xyf-signal` | device test: the measuring build plus the [test of the display's refresh signal](../operating/paces.md#the-refresh-signal) | that test only |
| `--xyf-uninstall-rehearsal` | device test: the product whose uninstall skips the stock boot write (`scripts/device/uninstall_rehearsal.py`) | that test only |
| `--xyf-hand-over-faults` | device test: the product plus `diag.hand_over_fault` (0x66), a step of the [start after an install](boot/hand-over.md) that fails (`scripts/device/start_without_restart.py`) | that test only |
| `--xyf-ble-rehearsal` | [Bluetooth transfer rehearsal](bluetooth-rehearsal.md) using the firmware importer, no UART1 | that test only |
| `--xyf-ble-probe` | [Bluetooth mode check](bluetooth-probe.md) | that test only |
| `--xyf-ble-sender`, `…-emulator` | [Bluetooth sender](bluetooth-sender.md), sending off or on | that test only |
| `--xyf-emmc-probe` | [Passive eMMC snapshot](emmc-probe.md) on PLAY + STOP at startup | that test only |
| `--xyf-emmc-status` | [One terminal CMD13](emmc-status.md) with physical confirmation | diagnostic only |
| `--verify` | re-check an existing build dir (mode from its manifest) | every install |

`scripts/dev/neutral.py [REF]` builds every mode from a git ref and from the working tree and compares the
candidates (for changes that must not alter the firmware). Builds are deterministic. Only the modules in
`GC_MODULES` (`build_modules.py`) get section garbage collection, so unreferenced code in the others is
linked into the product. Never linked, run on the host only: `native/tfw_os` and
`native/package_policy`. The verifier re-checks every CRC span, every stock call target and every symbol rule
([safety rules](code-rules.md)).

### Empty buffers

The stock writer erases whole blocks and writes 128 sectors at a time. Keeping the image plus its header within
512 KiB saves an erase and a write on the OP-XY. Large empty buffers marked `XYF_BOOT_ZERO` stay in the ELF's
`.boot_zero` section after `.data`, inside the module reservation and below the stack. The flat image omits just that
section. The verifier checks every initializer is zero and both linker symbols match its bounds. On both processors,
`xy_forever_cold_run` clears those words before use on every start, including a hand-over. Implicit BSS is still forbidden.

### Stage-2 image audit

`xyf_dev/build/stage2_audit.py::check_stage2_image` checks the product's stage-2 image (ABI 3): no BSS, entry at the
window start, direct calls inside the image, no high-half load of a foreign address (stock code/data, L1, MMIO, core
MMRs, SDRAM outside the image), every aligned word of `.rodata` and `.data` free of one, and the packed `main.xys2`.
Not caught: an address inside a string, a `{hi, lo}` `uint16_t` pair, unaligned words, an address built in code
without a `.h =` immediate, register-call targets.

### Feature switches

The C++ is one source tree; every product feature is compiled in every build. Only diagnostic and test builds
add `-DXYF_…` switches; `xyf_build.py` and `sim.py` decide them.

| Switch | Builds | What it adds |
|---|---|---|
| `XYF_MTP_USB` | every device build, not the simulator | the composite MTP USB driver on the stock USB stack (`mtp_usb*.cpp`); the simulator has its own USB |
| `XYF_FRAME_LOG` | `--xyf-frames`, `--xyf-signal` | the frame log, never in the product (its verifier refuses it) |
| `XYF_DISPLAY_SYNC` | all | time full-rate motion to the display |
| `XYF_SIGNAL_PROBE` | `--xyf-signal` | the refresh signal's test |
| `XYF_UNINSTALL_REHEARSAL` | `--xyf-uninstall-rehearsal` | the uninstall without its stock boot write |
| `XYF_CRASH_TRIGGER` | `--xyf-crash-trigger` | `diag.crash`, a fault on purpose |
| `XYF_BLE_REHEARSAL` | `--xyf-ble-rehearsal` | RAM-only peer |
| `XYF_BLE_PAGE` | it, the senders | page, staging |
| `XYF_BLE_SENDER` | the senders | UART1 port |
| `XYF_EMMC_STATUS` | `--xyf-emmc-status` | one SEND_STATUS, then stop |
| `XYF_EMMC_PROBE` | `--xyf-emmc-probe` | A reads the controller and B shows the result |
| `XYF_BLE_PROBE` | `--xyf-ble-probe` | UART1 mode check and cached card fields |
| `XYF_HAND_OVER_FAULTS` | `--xyf-hand-over-faults` | `diag.hand_over_fault` |
| `XYF_SIM` | the simulator | its stand-ins for the hardware |

## Source layout

The USB service is translation units by command area (`target/menu/usb_menu_*.cpp`, listed in
`xyf_dev/build/build_modules.py` `USB_MENU_MODULES`, which the simulator's sources follow). Each has a small header
(`usb_menu_<area>.hpp`) for what other units use of it, and all include `usb_menu_internal.hpp` (the includes,
`namespace usb_service`, the stock call wrapper). What a unit keeps to itself is `static`; a header's helpers are
`static inline` (an inline or template function with external linkage is a weak symbol, called through a register on
Blackfin, which the builder's call audit refuses). `usb_menu_home.cpp` dispatches requests from one table (protocol
type, the gate it runs after, its handler). The units build as C++17 (`USB_MENU_FLAGS`), so a header constant
declared `XYF_SHARED_CONST` (`native/shared_const.hpp`) is one copy among them; a plain `static` one is a copy per
unit, at another address in each, so compare such text with `xt::same`, never by pointer.

Other modules include `*.ipp` parts in place as one translation unit; parts are never compiled alone. Keep each
source file under 32 KB with balanced braces, and no `#if` open across a file's end.
`tests/source_text.py::unit_text` expands parts for source-reading tests, `usb_menu_text` reads the USB service's
units and headers. The builder hashes `.ipp` and `.inc` inputs. Splitting a unit changes file-local state, define
routing, link order and firmware bytes: qualify such a change as a firmware change. For a neutral edit, every mode's
candidate must match.
