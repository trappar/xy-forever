# Hardware and stock-code facts: boot and memory

Part of [Hardware and stock-code facts](../HARDWARE.md).

## Versions and identities

| Item | Value |
|---|---|
| Real bootloader (SPI) | 1000.0.20+0 (1.2.1), SHA-256 `139459f2…f75d`, `STOCK_121/bootloader.ldr` (`xyf_dev/paths.py`) |
| 1.2.5 bootloader (never install) | 1000.0.23+0 |
| Stock 1.2.1 `os.ldr` | SHA-256 `60358afd…2b52f`, 2,373,336 B, `STOCK_121/os.ldr` |
| 1.2.5 `os.ldr` | SHA-256 `bed98a00…4283` |
| 1.2.1 → 1.2.5 companions | backplane 1.0.7 → 1.0.8, BLE 1.0.1 → 1.0.2; factory content identical |
| USB identities | stock OS: `2367:0021`, vendor class 0xFF (another mode `2367:8021`, class 01); XY Forever composite: `2367:0021`, device class EF/02/01, CDC plus MTP interface 2; stock CDC fallback: "OP_XY Boot", classes 02 + 0A; [transport](../protocol/transport.md), [USB identity](usb-identity.md) |
| SDRAM | 256 MiB (DMC_CFG `0x522`) |
| CCLK | 400 MHz (word `0x88a2ef28` = 400000000, written by `88a30fbc`); ms = cycles `*21 >> 13` |

## Boot and processors

- **How stock boots:** B reads `os.ldr` from A over SPI and sends op 7 to release
  A. Then each processor boots its own copy (both run `os.ldr`).
- **Role byte:** `0x8807cac4`: A = 0 (PORTA_DATA `0x12`), B = 1 (PORTA_DATA
  `0x6160`). The PA2 role strap reads 0 at cold time, because stock `88a1d510`
  enables PA0/2/8 inputs only while it samples them.
- **Interrupts:** the GPIO callback vector is at `0x11b00000` (L1 data scratch), not
  SDRAM. IMASK at cold entry is `0x881f` (IVG5, hardware errors, masked).
- **Exceptions:** core MMRs sit at `0x1fc00000`; the event vector table at `0x1fc02000` (EVT3, the
  exception vector, `+0xc`; stock `88a33b6a` reads and writes EVT[n]). The stock code holds no EXCPT
  instruction (the listing's EXCPT decodes all lie in data) and installs all its CPLB descriptors at
  start (14 data, 9 instruction), so an exception at cold time is a fault. Its exception dispatch
  tables are L1 data (`0x11b005d0` handlers, `0x11b00b30` EXCAUSE to slot). While B's menu has the
  screen, the product build's crash vector is in EVT3 (`target/ui/key_ui_crash.ipp`). Misaligned 32-bit and 16-bit
  data reads (SDRAM and L1 data, P- and I-register addressing) complete without an exception on B.
- **Data CPLBs:** the stock table at L2 `0x0803c0b4` (`{address, data}`, -1 ends; page 1 KiB * 4^PSIZE, data
  bits 16-19, start `11a008e6`): L2 `0x08000000..0x08040000`, boot ROM `0x04000000..0x04080000`, SDRAM
  `0x80000000..0x90000000`, `0x40000000..0x48000000`, 4 KiB at `0x70000000` and `0x38000000`. Nothing else is
  mapped for data (`0x90000000`: the crash trigger test build's unmapped read, `scripts/device/crash_trigger.py`).
  Instruction CPLBs (table at L2 `0x0803c12c`): the same L2 and boot ROM ranges, 256 MiB at `0x80000000`, and
  `0x40000000..0x48000000`.
- **SPI2 window:** `0x40000000..0x48000000` is the SPI2 memory-mapped window. The stock tables describe it
  as ordinary memory (data `0x0008109d`, instruction `0x00081005`), and nothing answers an access there while
  XY Forever runs. The core starts the accesses of a mispredicted path too: a load through a value that lies
  in the window (our link's command items are `0x434dxxxx`), or a return or jump to one, is never executed,
  but its bus access stays pending and no later SSYNC returns (A then stops in the stock block write of a
  storage close; B stops answering). One such load or return, placed behind a taken branch on purpose, stops
  either processor at once. Cold start (`xy_forever_guard_spi2_window`, `target/boot/cold.cpp`) therefore makes the
  window's data entries I/O device space (CPROPS, data bits 14..12, = 4: `0x0008409d`, no speculative read)
  and its instruction entries invalid (`0x00081004`), on both processors, before any link traffic; a booted
  image installs its own tables again. The 4 KiB pages at `0x70000000` and `0x38000000` answer such reads
  and are left alone. All these registers can be read over USB (`peek`, `0x1fc00004`, `0x1fc00100`,
  `0x1fc00200`, `0x1fc01004`, `0x1fc01100`, `0x1fc01200`).
- **Retained heap:** `0x88a65bf8..0x8aa65bf4` (allocator table at `0x88a2a4d0`).
- **Cold layout:** ROM trampoline at `0x11a00000`, RAM loader `0x88a3477a`; no build mode embeds the
  stock OS. Memory map below.
- **Reboot marker:** SDRAM `0x8bfff000` ("YXFR"; magic, ~magic, reason, crash
  restarts). SDRAM survives a soft reset, not a power cycle. As B starts the OS
  (`usb_menu::home_os_start`) it leaves "menu" (`0x401`, 0 restarts) after a boot once asked over USB
  (`library.boot`, `menu.converge` mode 2: `xyf dev`), so the OS's own restart (`xyf menu`) opens the menu.
  Any other start of an OS with a known greet site (`usb_menu.hpp` `greet_sites`: the image's bytes there, and its
  flag 0 at load; 1.2.1 and the Open-XY builds on it, in standard and full memory) leaves "OS started" (`0x800`, word 12: the flag's address). The
  next start then opens the menu only if the flag is 1 (`xyf menu` greets before the reboot,
  [stock contracts](stock-contracts.md)); otherwise it boots as after a power-on. Any other OS start clears the
  marker. STATUS `usb_service.boot_marker` says what this start found (`reason`, `greet`: none, unset, set, refused).
- **WDOG0** at `0x20046000`: the stock reset `11a03518` arms it with a short count. XY Forever
  does not use it ([no guard](../SAFETY.md#current-rules-from-device-failures)).
- **Timing:** read the current boot's timing fields. A full yaffs scan can take tens of seconds, a
  checkpoint less. A and B have different time origins.

## Memory map (product)

Same on A and B (separate SDRAM). Free gap and hand-off: [evidence](../architecture/boot/memory.md).

| Range | Owner, use | Evidence |
|---|---|---|
| `0x88000000..0x88a63bf8` | stock bootloader image, data, BSS | static segments (`check_boot_reservations`) |
| `0x88a65bf8..0x8aa65bf4` | stock allocator arena (yaffs device, caches) | allocator table `0x88a2a4d0` (build-checked) |
| `0x8a000000..0x8a800000` (+64 KiB margin) | stock stream buffer: the boot loader reads `os.ldr` here (8 MiB cap, `88a34a12`); our boot copy (staging -> here, <= `staging_bytes` 0x7e0000 B) for the RAM loader `88a3477a` | listing; `cold.cpp` protected |
| `0x8ab00000..0x8ab88000` | XY Forever code + data (544 KiB window) | linker `ASSERT`, `verify_elf` |
| `0x8ab88000..0x8ab8c000` | XY Forever stack (16 KiB; entry sets SP `0x8ab8c000`) | entry audit (P0.H/P0.L) |
| `0x8ab90000..0x8ac00000` | stage-2 window (dormant loader, B only) | `check_stage2_image` |
| `0x8ac00000..0x8ac08000` | A's table of blobs (`link/blob_table.hpp`); unused on B | `cold_layout.hpp`, `check_memory_map` |
| `0x8ac10000..0x8ac20000` | B's read-ahead buffer. A and B each use 16 KiB for stock copies | the same |
| `0x8ac20000..0x8ac40000` | B's Mods page: Open-XY's mods as read, their switches, and settings.json's text (`menu/usb_menu_open_xy.cpp`); unused on A | the same |
| `0x8ac40000..0x8ac7c000` | B's second [framebuffer](display.md); unused on A | the same |
| `0x8ac80000..0x8ac82000` | serial ring (B) | the same |
| `0x8ac90000..0x8ac92000` | B's practice tables (`ui/tutorial.hpp`) | the same |
| `0x8aca0000..0x8acc0000` | B's Sound packs page (`usb_menu_pack_list.hpp`) | same |
| `0x8acc0000..0x8ad80000` | B: MTP objects | the same |
| the rest from `0x8ac08000` to `0x8b000000` | unused | |
| `0x8b000000..0x8b800000` | B's job region: 256 KiB state, then the jobs' work; the menu log and the MTP session's state (64 KiB) at the top | `cold_layout.hpp`, `usb_menu_job_slot.hpp`, `check_memory_map` |
| `0x8b800000..0x8c000000` | our scratch, catalog, USB frames, staging (B 7 MiB image buffer), reboot marker `0x8bfff000` | |
| `0x8bfff800`, `0x800c1000` | not ours: Open-XY's crash record (standard, full memory), kept over a reset for its next start; cleared after [a test](../architecture/boot/dev-mods.md) | `content/open_xy_crash.hpp` |
| `0x8c000000..0x8c03c000` | B's stock framebuffer | |
