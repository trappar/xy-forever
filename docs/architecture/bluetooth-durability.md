# Bluetooth journal durability

Part of [Bluetooth recovery](bluetooth-update.md). Only the simulator implements this provider.
It uses the [bounded flush model](bluetooth-flush.md). No Blackfin build can send these commands: the
[sender](bluetooth-sender.md#saved-progress) saves without a flush.

## What becomes durable

On the two simulated processors, the menu and `ble adapter` share the same file client, server,
card model and barriers. The host directory represents the live YAFFS view. A read
from it can succeed before any of the bytes would survive loss of power. The simulator keeps
private files beside its boot partition, outside MTP.

- `.ble-chip` contains simulated Nordic flash. An existing job with missing flash stops recovery.
- [Owner identity evidence](bluetooth-identity.md) uses `.ble-original` and `.ble-compared`.
  Only the separate protocol harness uses a grant file (`.ble-job`).
- `.ble-card` records the state of an in-flight publication. Its 80-byte BCD1 header
  records profile, stage, fault, previous state, two lengths and (only for the protocol
  harness) two grant digests. During publication the old and intended public bytes follow.
  A SHA-256 covers the header and payload. Stable checkpoints hold no restorable data.

The model trusts the simulator host and assumes exclusive access to the board directory.
Its private files must stay outside the user volume. Checksums alone cannot enforce this.

## Publishing a record

1. B checks the job, scratch and parent names and saves the transaction in the checkpoint.
   Ordinary files must have one link. B refuses an existing scratch name, including a dangling
   link. The job under `/yaffs2/xy-forever/` is `bluetooth.job`. The scratch is
   `tmp/put-0003bcb0-454c4258` with an image or `tmp/put-00000060-454c4258` without.
   The harness uses sizes `0003bc90` and `00000040` instead.
2. B writes and closes the scratch, then requests a barrier. A must close the actual YAFFS
   write window with the user partition selected and pass the bounded card protocol. The
   simulator compares the visible bytes to the intended bytes, syncs the file and directories
   and advances the checkpoint. The data is durable, the new public name is not.
3. B renames over the job and requires another successful close and barrier. A checks the
   complete job and disappearance of the scratch. An ordinary close cannot acknowledge a barrier.
4. B reopens the job through A, checks the length and compares every byte. A verified
   application with matching identity permits a separate comparison receipt. Only the
   protocol harness publishes a grant and remembers its digest.
5. B reads the job again, reconstructs the canonical record and checks the pinned image
   where required. Every owner erase must also consume a new physical decision.

## Interrupted publication

On a power cycle or a new process, before either processor starts, the board resolves an active
checkpoint once. An unflushed rename can disappear. Before the first barrier, removing an
orphan requires the complete intended record and an exact prefix match for all surviving bytes.
After that barrier it requires the entire file. Once the rename is committed, any temporary
is a different file. An unknown temporary blocks further storage work, including the usual
startup sweep. Inspect and resolve it offline before starting the simulator again. The model
records uncertainty before injecting damage, so another restart cannot tear the same file twice.
A stable checkpoint never overwrites an edit made after publication. An owner job can be
deleted, torn or replayed. Verification and repair use the current peer and an independent
identity backup. Ambiguous state stops. Neither the public job nor the card checkpoint can
authorize programming. Only the protocol harness can restore its previous matching pair
after a cut between rename and grant publication. After a newer grant, an old job cannot
refund a try.

A failed barrier latches uncertainty across processor restarts. The menu refuses further storage
work, retries, USB reboot, boot and install. HELLO, status, battery and screen requests remain
available. A simulated power cycle resets the card session. The initial catalog mount precedes
the first barrier. This does not control what the real stock bootloader would do at power-on.

## Reproduce the failures

Run `mise run test tests/test_ble_durability.py tests/test_ble_staging.py`. These include
actual simulator process restarts, loss of a job after both readbacks, stale grants, interrupted
retries, repeated cuts and alias checks. `uv run python scripts/dev/ble_sweep.py --durability`
injects both a failure and a cut at every listed boundary of writing and completion.
Add `--owner` for the official image, approval on the install page and the checking phase. The sweeps also
exercise all seven card faults.

For a single run, use `set ble_store_cut N`, `set ble_store_fail N` or `set ble_store_hold N`.
A hold pauses the processor at the boundary. `ble status` reports `held=-N`. Stop the simulator
and restart from the same directory to lose all RAM, or release with `set ble_store_hold 0`.
N is 100 times the record phase plus the step. Phases 1, 4, 2 and 3 mean writing, checking,
failed launch and completion respectively.

| Step | Boundary |
|---|---|
| 1 | Transaction checkpoint saved |
| 2 | Record written before any image |
| 3 | Temporary closed before the first barrier |
| 4 | First barrier acknowledged |
| 5 | Rename visible before second barrier |
| 6 | Second barrier acknowledged |
| 7 | Complete file read back |
| 8 | Before checkpoint commit, after comparison receipt or harness grant if any |
| 9 | Checkpoint committed |
| 10 | Job reread before native validation |
| 11, 12 | First or second barrier committed on A before B receives the reply |

`set ble_loss N` chooses the power-loss outcome at transaction start. Zero drops the cached rename,
1 keeps it, 2 tears a temporary or mixes sectors under the new name, and 3 brings back the prior
job after a completed rename. `set ble_flush_fault N` selects switch error, permanent busy, no reply,
stale status, malformed reply, CRC error or generic error (1 through 7). `ble_flush_fail N`
fails the Nth barrier with no reply. Faults are deterministic examples. They do not model a
particular card's wear, ordering or electrical behavior. A card can lie about durable completion.
Even a correct readback cannot make that safe. Real hardware still needs a separately qualified
flush path, independent identity protection and recovery through power loss.
