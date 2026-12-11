# XY Forever storage layout: `edits.bin`

Part of the [XY Forever storage layout](../STORAGE.md), in the base of the [mod packages](mods.md). The profile's
reviewed stock edits in binary form: `modkit split` and the web app write it (`encode_edits`), the device's patcher
reads it (`native/mod_patch.cpp`). An older kit's file stays byte for byte as it was: version 1 for kinds 1–5, 2 with
Open-XY v0.0.7's limit edits, 3 when a kit needs more (Open-XY v0.0.8).

## Layout (little-endian)

- Header: `XYFE`, u16 version (1, 2 or 3), u16 edits, u16 services, u16 string bytes.
- One u16 string offset per service (the profile's `services`, in order; at most 64), then the NUL-terminated strings.
- Per edit: u8 kind, u8 flags, u8 service (`0xff` none), u8 choice count, u32 address, u32 file offset, u16 length,
  u16 symbol string offset (`0xffff` none), `before`, then `after` when flagged, then the choices, then (flag 8) the
  shared symbols.
- Kinds: 1 heap, 2 table, 3 text, 4 hook, 5 startup; 6 `limit` (v2); 7 `move`, a data move (v3).
- Flags: 1 call, 2 profiling-off hook, 4 has `after` (every kind but hook and startup), 8 shared symbols (v3, hooks
  only): u8 count (1 to the service count), then per entry u8 service and u16 string offset, in the profile's order.
- Edit names, `events`, a move's name and a limit's `build` are not kept.

## What the patcher does with them

- An edit with a service applies only when the link uses that service; an inactive edit keeps `before`.
- A profiling-off hook applies only in the website's mode (profiling off).
- A hook's handler (core.mjs `hookSymbol`): the first shared symbol whose service the link uses, else its own symbol.
- `limit`: in v2 the service is `long_samples` or `release_floor`; in v3 any declared service or none (none: every
  build writes it, as the GUI log-sink byte at `0x8400ea65`). The 8-byte release-floor edit has 47 choices after
  `after`, each 8 bytes, from −20 to −66 dB: an active edit with a chosen floor writes that choice, else `after`.
- `move`: admitted, and the build is refused (`service`, "move N") if one is ever active: the OP-XY has no
  data-move fill step (core.mjs `dataFills`), and `modkit split` refuses a kit where a selection could activate one.
- The larger memory layout's sizes are whole 16 KiB steps (core.mjs `LAYOUT_STEP`; whole MiB before Open-XY v0.0.8).
