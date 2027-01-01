# Bluetooth journal durability

Part of [Bluetooth recovery](bluetooth-update.md). Only the simulator implements this provider.
It uses the [bounded flush model](bluetooth-flush.md). No Blackfin build can send these commands.

## What becomes durable

On the two simulated processors, the menu and `ble adapter` share the same file client, server,
card model and authorization checks. The host directory represents the live YAFFS view. A read
from it can succeed before any of the bytes would survive loss of power. The simulator keeps
three independent files beside its boot partition, outside MTP.

- `.ble-chip` contains simulated Nordic flash. An existing job with missing flash stops recovery.
- `.ble-owner` contains the authorized 64-byte record and original identity, when available.
  The protocol adapter uses `.ble-job` for its 64-byte grant without an identity.
- `.ble-card` records the committed grant digest and whether a publication is in flight.
  Its 80-byte BCD1 header records the profile, stage, fault choice, previous state, two lengths
  and the old and proposed grant digests. During publication the old and intended public bytes
  follow. A SHA-256 covers the header and payload. A stable checkpoint has no restorable data.

The board and private files are trusted simulator inputs. Checksums detect errors. They cannot
protect any of these files against someone who controls the host. This model assumes exclusive
access to the board directory. Neither the checkpoint nor the grant belongs on the user volume.

## Publishing a record

1. B checks the job, scratch and parent names and saves the transaction in the checkpoint.
   Ordinary files must have one link. B refuses an existing scratch name, including a dangling
   link. The job under `/yaffs2/xy-forever/` is `bluetooth.job`. The scratch is
   `tmp/put-0003bc90-454c4258` with an image or `tmp/put-00000040-454c4258` without.
2. B writes and closes the scratch, then requests a barrier. A must close the actual YAFFS
   write window with the user partition selected and pass the bounded card protocol. The
   simulator compares the visible bytes to the intended bytes, syncs the file and directories
   and advances the checkpoint. The data is durable, the new public name is not.
3. B renames over the job and requires another successful close and barrier. A checks the
   complete job and disappearance of the scratch. An ordinary close cannot acknowledge a barrier.
4. B reopens the job through A, checks the length and compares every byte. The simulator
   publishes the independent grant, reads it back and commits its digest. Each private
   replacement syncs the file before rename and its directory afterwards.
5. The updater reads the pair again, reconstructs the canonical record and checks the pinned
   image when required. Only then may the transfer begin. Each erase attempt and, for the
   [owner](bluetooth-update.md#owner-recovery-through-about), each launch check spends its own
   reservation first. Only a verified application and identity permit a completion receipt.

## Interrupted publication

On a power cycle or a new process, before either processor starts, the board resolves an active
checkpoint once. An unflushed rename can disappear. Before the first barrier, removing an
orphan requires the complete intended record and an exact prefix match for all surviving bytes.
After that barrier it requires the entire file. Once the rename is committed, any temporary
is a different file. An unknown temporary blocks further storage work, including the usual
startup sweep. Inspect and resolve it offline before starting the simulator again. The model
records uncertainty before injecting damage, so another restart cannot tear the same file twice.
A mixed file, a changed name, or a missing or
unmatched grant cannot authorize a write. An initial publication without its grant needs a new
owner decision. When a retry or receipt was interrupted before its new grant, a matching,
previously authorized pair can be restored. No new erase could have started under that grant.
A second cut during an explicit recovery retains a valid private identity for another explicit
check. A previously uncertain pair never becomes an automatic fallback.

Once a new grant was issued, only that grant can be selected. An older public job cannot refund a
try. The independent digest rejects replay of both older files. A stable checkpoint never
overwrites an edit made after publication. If either credential or the card metadata is unreadable,
inspect the private simulator state. An absent or empty user job can be repaired by an explicit
owner action when the chip state permits it.

A failed barrier latches uncertainty across processor restarts. The menu refuses further storage
work, retries, USB reboot, boot and install. HELLO, status, battery and screen requests remain
available. A simulated power cycle resets the card session. The initial catalog mount precedes
the first barrier. This does not control what the real stock bootloader would do at power-on.

## Reproduce the failures

Run `mise run test tests/test_ble_durability.py tests/test_ble_staging.py`. These include
actual simulator process restarts, loss of a job after both readbacks, stale grants, interrupted
retries, repeated cuts and alias checks. `uv run python scripts/dev/ble_sweep.py --durability`
injects both a failure and a cut at every listed boundary of writing and completion.
Add `--owner` for the official image, approval in About and the checking phase. The sweeps also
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
| 7 | Complete file read back before grant |
| 8 | Grant published before checkpoint commit |
| 9 | Checkpoint committed |
| 10 | Pair reread before native validation |
| 11, 12 | First or second barrier committed on A before B receives the reply |

`set ble_loss N` chooses the power-loss outcome at transaction start. Zero drops the cached rename,
1 keeps it, 2 tears a temporary or mixes sectors under the new name, and 3 brings back the prior
job after the new grant. `set ble_flush_fault N` selects switch error, permanent busy, no reply,
stale status, malformed reply, CRC error or generic error (1 through 7). `ble_flush_fail N`
fails the Nth barrier with no reply. Faults are deterministic examples. They do not model a
particular card's wear, ordering or electrical behavior. A card can lie about durable completion.
Even a correct readback cannot make that safe. Real hardware still needs a separately qualified
flush path, independent authorization and recovery through power loss.
