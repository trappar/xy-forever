# eMMC cache flush for the simulated Bluetooth journal

Part of [Bluetooth update recovery](bluetooth-update.md). The model in `target/link/ble_flush.hpp`
runs offline. A Blackfin build rejects this header. The separate [status diagnostic](../hardware/emmc-status.md)
can issue one CMD13 only.

## Why the stock path is insufficient

The 1.2.1 listing shows the cache enable request at `88a3445e`. A's
[passive observation](bluetooth-probe.md) reads cached EXT_CSD fields in RAM. These fields
can be stale. Reading a file back can hit the same volatile cache that accepted its writes.

- `88a08322` calls `88a0826c` with index 32 and value 1. The latter submits CMD6, returns
  its result and discards the results of status polling and reading EXT_CSD.
- The command helper `88a07734` loops at `88a07768..88a0777a` while its completion poll returns
  3. The status loop at `88a08076..88a0809c` submits CMD13, reads the response even if the
  command failed and tests only READY_FOR_DATA. Neither loop has a deadline.
- A timeout around either call cannot interrupt it. The normal
  [YAFFS checkpoint](../hardware/storage-server.md#read-only-and-read-write-without-a-new-mount)
  can independently hang in a media write. A bounded cache check alone cannot bound the whole close.

## What the model requires

A owns the user partition exclusively. The caller must exclude boot partitions and finish a
successful write-window close first. A flush belongs after the temporary file is closed and
again after the rename is closed. Only the second successful flush followed by a complete
read-back can establish that the model holds the intended file. Authorization remains separate.

1. Issue CMD13 with the card's nonzero relative address in bits 31..16. Require TRAN (4)
   and READY_FOR_DATA (bit 8).
2. Issue CMD6 exactly once with argument `0x03200100` (write byte 1 to EXT_CSD FLUSH_CACHE,
   byte 32). Require a clean response. The command completion alone says nothing about
   persistence. No cache-control change or partition selection is allowed.
3. Poll CMD13 while the card reports PRG (7) with ready clear. Require two consecutive fresh
   ready TRAN replies. A single spurious ready followed by busy fails. A fast flush need
   never show busy. Every R1 must be exactly `0x900` or `0xe00` where busy is allowed.
   Any other bit, including SWITCH_ERROR (7) or ERROR (19), fails the operation. Treat
   **all writes since the previous successful barrier** as uncertain on a flush error.

The model's port must reject an outstanding command, clear old completion, and report fresh
48-bit responses with the matching command and host submission number. A pending poll has
no response fields. A controller or CRC error ends the attempt even without completion.
The host number never wraps into reuse. It is bookkeeping inside the model. A physical card
does not echo it, so generating a number while reading a stale register cannot establish freshness.

The total budget is 30 seconds or 65,536 nonblocking polls, whichever ends first. The poll
cap bounds even a stalled clock. This is a refusal policy. No elapsed time guarantees a flush.
A timeout latches uncertainty even if the card later finishes. Stop storage operations until
the controller and card state have been established anew. Never reissue CMD6 to resolve
uncertainty, continue to a transfer, or treat a late success as confirmation.

For the card protocol see JESD84-B51 §6.6.31 and Linux v6.12's
[flush policy](https://github.com/torvalds/linux/blob/v6.12/drivers/mmc/core/mmc.c#L1958-L1976),
[command construction and polling](https://github.com/torvalds/linux/blob/v6.12/drivers/mmc/core/mmc_ops.c)
and [R1 definitions](https://github.com/torvalds/linux/blob/v6.12/include/linux/mmc/mmc.h#L121-L165).

## What remains before hardware

A new transport would need independent review under [device safety](../SAFETY.md). Verify the
controller is idle, the card address and partition are current, and every issue and poll is bounded.
Prove stale completion is cleared, response index and CRC are checked, and errors cannot be lost
between polls. Account for the busy interval of CMD6, the A/B link deadlines and how to block
all subsequent I/O if completion is uncertain. Do not route raw card requests through USB.
The stock status loop and EXT_CSD reread provide none of those guarantees.

`tests/native/ble_flush_test.cpp` covers the command sequence, stale or malformed completions,
host and card errors, time limits and reuse across barriers. The model cannot establish
electrical persistence. During a cut before a completed flush, cached writes can reach flash
out of order. Independent storage evidence on expendable hardware is still needed.

## Testing the controller boundary

`tests/native/ble_flush_msi_test.cpp` runs the same `barrier` against the scripted host-only
MSI adapter in `target/link/ble_flush_msi.hpp`. It shares the [passive checks](../hardware/emmc-probe.md)
with the diagnostic. No address is dereferenced. The fake models exclusive access and
a transfer engine known to be idle, prerequisites the physical observer cannot prove.
The mock temporarily masks controller interrupts, reads the mask back, and checks raw
events and the IRQ error latch throughout. Failure after taking control is terminal.
Only success allows it to restore the original mask and check ownership again.

From CMD12 or CMD17, raw 0 or 1 must stay as found except for CMDDONE. Require
the new command accepted with DONE still clear, then DONE. A changed command word
can show immediate acceptance. Repeated CMD13 has the same word, so the model must
also see START asserted. If that transition was too fast to see, the result is
ambiguous and cannot pass. No echoed tag is assumed. A stale ready value with raw
`0x104` (timeout and done) fails, as does done alone with the timeout latched.
A first ready R1 of `0x80900` stops the sequence even if the next would say `0x900`.

Acknowledge only DONE. Check for a stable clear state across two clock ticks after
each acknowledgement and mask change. A late event, even after the first clean
read, makes the controller unusable. These intervals test ordering under exclusive
access. They cannot distinguish a fabricated clean completion from a real one.

The 1.2.1 primitives under `88a07734` suggest where a driver could impose its own deadlines.
Their normal paths have no mandatory polling loop. Direct calls are unqualified.

- `88a065dc` selects the transfer mode. Mode 0 clears data flags and changes a DMA control bit.
  `88a066ce` clears nearly all pending events before writing CMDARG then CMD. The stock flag
  `0x100` suppresses response CRC checking. The mock uses a no-data short reply with
  CHKRESPCRC set and requires the controller idle before submission.
- `88a067ac` polls once. It returns 3 until command done, rereads raw events and acknowledges
  them. The error path can call the logger. Meanwhile the stock ISR at `88a061d6` clears
  masked events and can latch errors at handle +0xac. The mock rejects pending errors on
  either path, including an error arriving with completion or while reading the response.
- `88a0604c` returns RESP0 without validating its origin. The mock requires command start
  cleared and a fresh completion, consumes one response, acknowledges only command done and
  checks for leftover events. The MSI field names follow the ADSP-BF70x hardware reference,
  chapter 33, tables 33-26 and 33-38.

Still needed for a physical flush are independent evidence of command argument
delivery, IRQ exclusion and restoration, and a quiescent transfer engine on A.
Success in this model cannot qualify a physical flush.
