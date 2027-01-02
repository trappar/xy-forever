# Bluetooth application updates in the simulator

Part of [simulator control](simulator-control.md). [#33](https://github.com/trappar/xy-forever/issues/33)
is under review. What the updater stores and does at each start: [Bluetooth update recovery](bluetooth-update.md).
The writer refuses a Blackfin build. A [separate diagnostic](bluetooth-probe.md) can check the mode only.
The controls below run only on the simulator's control port. Each `ble` action is a simulated power cycle.

## Run the checks

- `mise run test tests/test_ble_update.py` exercises the protocol with a synthetic application and,
  where stock fixtures are present, the two processors, files, restart, boot refusal and repair.
- `uv run python scripts/dev/ble_sweep.py` runs every cut, in parallel parts on temporary boards.
  Add `--official` to use the local 1.2.5 `firmware/ble/bin/ble.bin`. Both require the simulator fixtures.
  The native harness alone also runs without private files (`xyf_hosttest.program('ble_cuts')`, arguments
  `--all 0 1`; `--case N`: one of the recovery cases). A sweep throws away its virtual chip and journal between cases.
  It keeps both across a cut.
- `uv run python scripts/dev/ble_sweep.py --packages` imports the complete private 1.2.5 and 1.2.6
  packages on fresh boards, then runs the simulated
  update from its page. `mise run test tests/test_ble_staging.py` covers file changes, power and confirmation.
- `uv run python scripts/dev/ble_sweep.py --owner` requires the pinned image and a simulated
  button hold for every erase or interrupted launch. Unknown versions stay blocked.
  Cuts -14 and -15 precede identity capture and leave no job.
- Add `--adapter` to the sweep for the two-processor journal path and UART driver. This covers all 988
  chunks and 17 other boundaries. The six temporary-file boundaries are specific to the sidecar. The tests
  above cover refusal between the adapter's two publications and on either flush failure.

For journal cuts, card faults, cache loss and fresh-process tests see
[Bluetooth journal durability](bluetooth-durability.md#reproduce-the-failures).

## Controls

Start from a disposable board at the menu, with no open write window. Use `Simulator.control`.
The operation is synchronous at the next simulated boot. Advance the clock before reading the result.

| Line | What it does |
|---|---|
| `ble probe` | Require loader 1.0.1+0, enter, query, exit once and verify the loader again. No prepare, flash operation or journal. |
| `set ble_trial N` | 0, the default: the page updates the simulated chip by the owner flow. 3: the [sender](bluetooth-sender.md)'s own code, sending off. 4: on. 5: on, with another chip's address and serial. |
| `set ble_fresh 2` | A new simulated chip has 1.0.2 (else 1.0.1). |
| `ble uart` | Supply the diagnostic boot chord and exercise the target driver with split UART replies. |
| `ble adapter` | Simulate an update through the target file client, storage server and UART with the synthetic image. |
| `ble staged` | Same path with the pinned official input from `ble official`. |
| `set ble_flush_fail N` | Fail the Nth adapter flush. Odd flushes commit temporary data, even flushes commit a rename. |
| `set ble_delay_ms N` | Delay each receive frame on the adapter by N ms on the board clock. |
| `ble update` | The owner asks for the update or a repair, with the fixed, synthetic 244,816-byte image. |
| `ble official` | Use the exact official 1.0.2+0 application placed beside the simulated boot partition as `<bootpart>.ble-input`. |
| `ble status` | Last result, prepares, chunks, exits and the simulated pending word. Counts are for the last boot. |
| `set ble_off_at N` | Inject a [switch-off notice](bluetooth-identity.md#pending-shutdown) during an owner action. `ble status` reports `off`. |
| `set ble_cut N` | Once, cut after data chunk N reached the chip and before its reply (1..988), or use a negative stage below. |
| `set ble_fault N` | Persistent fault, cleared by setting 0. See `Fault` in `host/sim/ble_model.hpp`. |
| `power plain` | Restart and let the saved journal decide, before normal startup. |

Use a fresh simulator for each model. The protocol controls require an explicit
`Simulator(..., ble_harness=True)` or `--ble-harness` at process start. Only this model retries writes.
The [owner flow](bluetooth-identity.md) preserves identity evidence across simulator restarts.
Allow 12 s of simulated time for `ble uart`, and longer with delayed frames. The mode check takes the
menu's real battery readings from the simulated PSoC. The adapter's update uses simulated power inputs.

Results in order from 0 are idle, mode check passed, verified, storage error, invalid record or image,
tries used up, power insufficient, peer not recognized, transfer failed, application unconfirmed,
update not possible, power cycle needed, no application on the chip, original version, current version, identity mismatch, new erase decision, legacy repair without identity
and new launch decision. A new command reports -1 until processed.
Faults 7, 8 and 9 lose the prepare, chunk 494 and finish replies. Fault 6 restarts the chip at chunk 494, fault 19
sends one more greeting just as the session opens, and with fault 20 one flash bit never programs. With faults 21 and 22
the session command is lost or arrives twice. Fault 23 addresses the spare loader and fault 24 changes the
reported serial after the update. Fault 28: silent until reopened.
The [update power check](../hardware/battery.md#bluetooth-update-power) differs from the
[mode diagnostic](bluetooth-probe.md), which retains its own thresholds.

Negative cuts in order from -1 through -23 select the following boundaries (the table in
`host/sim/ble_board.cpp`).

| N | Event, in order |
|---|---|
| -1 to -3 | First journal replacement halfway written, synced, renamed |
| -4 to -6 | RAM marker set, application record erased, header accepted |
| -7 to -9 | Page 30 erased, half programmed, finish received |
| -10 to -12 | First 4, 8, 16 bytes of the validity record written |
| -13 to -15 | Exit within the session, application jump, application greeting |
| -16 to -19 | Receipt halfway written, synced, renamed, RAM marker cleared |
| -20 to -21 | Session opened, prepare received |
| -22 to -23 | Inside the record's erase, inside its version: the loader says a version that never was |

## Which restarts reset the chip

On the OP-XY only the power switch restarts the Nordic. In the simulator `power`, `cut`, `ble_cut`, every `ble`
action and a new process do. `reset a|b`, `os reboot` and XY Forever's own restarts (`device.reboot`, after an
install) keep its RAM: an open session stays open and sends no greetings. A reply on its way is lost.

## The simulated chip

`host/sim/ble_model.cpp` follows the packaged loader where recovery depends on it:

- Outside a session it greets every 100 ms. What nobody reads waits in its 1024-byte buffer, which starts over when
  full, so the first frame is damaged. Each start reads the port 1.6 s after the chip started.
- The query 0x10 gets 54 01 in an open session, 54 00 in one that is closing, and no answer outside. A session command
  inside a session restarts the loader after 111 ms. Until then it still takes commands, and one more session command
  makes it start in a session.
- The application's answer ends with an address, a serial, a name and a product code, unescaped.
- Prepare for the spare loader's slot leaves the application and its record. The chunks are taken, the finish refused.
- A cut inside an erase or a word leaves any bits.
- The finish compares a checksum of the bytes received. It doesn't read the flash.
- Exit outside a session jumps into the flash without a check. Inside one without a record it turns the chip off until
  a power cycle. An application that hangs ends after 10 s, by the loader's watchdog.
- The test fails when the updater itself sends an exit without the loader's answer just before, or without a valid
  record.
