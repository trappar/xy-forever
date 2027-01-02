# XY Forever architecture: simulator control

Part of [XY Forever architecture](../ARCHITECTURE.md); the simulator itself: [simulator](simulator.md).

The control port (its own setting, never derived from the endpoint's: `--control`, 7342 by default; with `--port 0`, or a test's `Simulator`, a port the system picks; a host names both, `--sim HOST:PORT,CONTROL`) takes one line in and gives a JSON reply out. Tests: `tests/test_simulator.py`.

## Status

`status` reports A's `partition`; `boot_writes`, yaffs changes on a boot partition; `rw_open`/`unclean_mounts`,
read-write mounts never unmounted, and mounts without a checkpoint (each a full scan on the device); `rw_at_reset`, `rw_open` as A's last reset found it (-1: none);
`os_scans`, OS starts whose own mount finds no checkpoint;
`to_a`, link messages relayed to A; `held`, `steps`, `work`, `idle`:
the clock's state; `pid`: the board's; `led`: the side LED's last colour (r << 16 | g << 8 | b; -1: none sent).

`partition` opens the one active boot partition as the stock reader does and gives its `slot`, `size`, header `crc`
and the image's `sha256`; neither the key nor the image leaves the simulator.

## Power, cable and resets

`power [play|plain|fast]` (fast: plain with SDRAM kept, as a quick off and on may leave it), `cut`; `unplug` (the
cable out and in: the connection closes and the bus-reset count that ends a connection's `trust` moves); `reset a|b`; `os reboot`
(both processors in the OS restart, SDRAM kept: the OS's own reboot); `os greet` (a host's greet: the greet flag B's
marker names set; every OS start clears it); `set a_boot_ms|a_stall_now`. `peek a|b ADDR` (decimal): four SDRAM
words of that processor (the reboot marker after the OS started); `poke a|b ADDR WORD` (decimal) sets one, as a crash
handler leaves its record.

`battery PERCENT MA [SUPPLIES [LIMIT_MA]]` sets what the PSoC answers about the battery (MA: into it, negative while it
empties; SUPPLIES 1: the OP-XY powers the computer) and says USB changed, so the menu reads it within half a second;
`battery none`: it answers no more. At the start: `82 640 0 1200`. `set battery_turns N`: the Nth `0x96` from now makes
the OP-XY take power (0: none does); each one is a bus reset. Tests: `tests/test_sim_battery.py`.

[Bluetooth update simulation](bluetooth-simulator.md) covers the offline Nordic peer, its crash recovery journal,
`ble` controls and power-cut sweeps.

## Faults

`set NAME N` with:

- **Link:** `a_silent` (status `a_silenced`: B's class requests kept from A or A's answers to them dropped),
  `a_slow_ms`, `drop_request`, `drop_body`, `cable_pull` (bytes), `stall_replies` (while set, no reply leaves B, as
  an IN urb that never completes).
- **Storage** (storage operations, then a power cut and a PLAY power-on): `space`, `fail_write` (the Nth write,
  boot partition too), `fail_mount`, `vanish_marker`, `cut_after`, `hold_after` (A stands still
  there instead, status `hold_after` -1, any `advance` answered at once, the disk as a cut leaves it, until it is set again), `fail_select` (switches, then fails),
  `fail_unmount` (while set), `fail_dlc_list` (content/dlc's
  opendir: EMFILE), `full_path` (240 B, no NUL).
- **A start without a restart** (`target/boot/hand_over.hpp`): `hand_over_fault` (the `Fault` that fails),
  `hand_over_halt` 1 or 2 (A or B stands still after the commit), 3 or 4 (the link dies at B's GO, or after its release).
- **Delays**, in device time: `rw_mount_ms`, `scan_ms` (a mount without a checkpoint), `unmount_ms`, `a_stall_now`.
- **Ask before USB control:** `set ask 1` (or `--ask`: the setting as settings.json says, or as `settings.set`
  changes it, so requests answer `not_ready` until settings.json is read; else it reads Off, and hosts here
  wait on it at most `XYF_ASK_LIMIT_S`).

## Files

`hardlink FILE NAME` (from the root): NAME becomes a yaffs hardlink of FILE. The simulator keeps which name is the file's
own and which are hardlinks, through renames and deletions as yaffs does; a link a test makes on the host has none of it.

## Stock calls and A's requests

`swap PATH` (stock path buffer); `inject CLASS OP ARG0 ARG2 [HEX]` sends A a raw request past B's checks (class
0: generic), `injected TAG` reads A's answer (`Simulator.ask_a`).

## Device time

`advance MS` moves device time ahead, so a device time-out (A's idle window, a held window) passes unwaited
(`Simulator.advance`: in the clock's idle steps, answered once there and idle again); `settle` answers once the
clock stands still (`Simulator.settle`). `advance MS reply READ` goes 1 ms at a time and ends early once B has sent
the host more than the READ bytes it has read on its connection (`Driver.held`). `set hold_clock 1`: only `advance` moves it, not B's waits or work, nor a board event
(`a_slow_ms`, a reset's delay): a test that acts while B waits on device time or on a slow A, so that the wait never
ends at the host's pace.

## Keys

`knob ID DELTA [COUNT]`, `realkey K P`.
