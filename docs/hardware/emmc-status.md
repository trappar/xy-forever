# A single eMMC status request

The isolated diagnostic in `target/link/emmc_status.cpp` and `emmc_query.hpp` can issue
one SEND_STATUS (CMD13) on processor A. Its only entry takes a yes/no prerequisite from
the boot path. No caller supplies an opcode, RCA, argument, register address or data.
It has no cache flush, partition change, card write, UART or Bluetooth operation.
Every result is terminal. A real attempt requires separate approval and supervision
under [device safety](../SAFETY.md). The [passive observer](emmc-probe.md) is separate.

## Controller access

The first stock-backed read-only scan must have returned successfully. A must own the
mount, with no other issuer, repair, unclosed file, write window, installation or boot
partition. The command code additionally checks the retained handle, role, type, RCA,
partition and cache fields used by the passive observer. It reads the same six
[MSI registers](emmc-probe.md#what-a-can-observe) with the same padded read for
anomaly 19000058. It never reads MSI_STAT, a register with no confirmed stock access.

A requires CMD to be the exact retained stop after a read (`2000204c`) or the single
read (`20002251`). START must already be clear. The initial raw interrupt word must be
0 or 1. Bit 0 is latched card detect and must stay as found. A requires the expected
mask `ffc2`, controller enabled, DMA disabled, no transfer address or length, no pending
completion and no latched interrupt errors. A repeats these checks over two clock ticks
on either side of masking. The second interval requires the new mask of zero. Each
interval and the command wait stop independently at 100 ms or 65,536 polls. These bounds
limit the diagnostic. They do not prove that the card is idle or a command failed to arrive.

Only these stores are present in the diagnostic transport, each followed by SSYNC.

| MSI0 register | Fixed value | Stock 1.2.1 store site |
| --- | --- | --- |
| IMSK `20076024` | `00000000` | `88a0645c` |
| CMDARG `20076028` | `5a7e0000` | `88a06766` |
| CMD `2007602c` | `a000214d` | `88a06770` |

The argument is the 1.2.1 eMMC RCA shifted by 16. All low bits are zero, including HPI
and SQS. The command requests START, the existing hold register, wait for previous data,
a CRC-checked short response and index 13. The data, stop, clock-change and initialization
bits are clear. The command differs from stock's usual CMD13 by requiring CRC checking.
A verifies the controller again after writing the argument and before sending.

## Distinguishing a fresh completion

The [ADSP-BF70x hardware reference](https://www.analog.com/media/en/dsp-documentation/processor-manuals/BF70x_BlackfinProcessorHardwareReference.pdf)
describes the one-deep queue on page 33–7, response delivery on pages 33–18 and 33–19
and non-data commands on pages 33–36 and 33–37. These details matter together.

- START clear alone does not exclude an earlier command. In 1.2.1, the last CMD12
  of a multi-block read (`88a078d6`) goes through `88a07734`. That helper waits for
  the completion poll `88a067ac` to observe and acknowledge DONE. The CMD17 path
  (`88a0782e`) also waits for its data teardown. A card may still signal busy after
  its response. That is distinct from a second pending command completion.
- The stock handler `88a061d6` acknowledges masked events, sometimes before recording
  an error. It runs on A, so an interrupt which preempts the foreground must return
  before the foreground continues. With IMSK zero and synchronized, a later handler
  sees no enabled MSI events to acknowledge. The diagnostic checks the raw status,
  mask and error latch again. It never clears any event or restores IRQ delivery.
- Require a change to the exact CRC-enabled CMD13 with START clear (`2000214d`)
  and **no DONE yet**. The hardware can clear START before the first read. Even then
  A must see the new accepted command before DONE. Completion on the first observation,
  START reappearing or a change to any other command makes the result ambiguous.
- A short response with CRC checking also has hardware command-index checking.
  RESP0 is updated before DONE on a received reply. A timeout can leave old data there
  with raw status `104`. A requires a new DONE with only the original bit 0 alongside,
  no errors, mask zero and an unchanged command. Only then does it read RESP0. A
  rechecks the controller, retained context and deadline before reporting the value.
  No software tag is treated as an echo from the card.

These checks rely on the uninterrupted stock scan and exclusive command path. They cannot
distinguish an arbitrary fabricated clean completion from a real one. If another issuer
or an unfinished earlier command is possible, do not run this diagnostic.

## Result

Zero flags mean A observed the above sequence and R1 exactly `00000900` (ready in TRAN).
The other words show CMD, raw status, mask, IRQ error latch and R1. On success expect
`2000214d`, `00000004` or `00000005`, zero, zero and `00000900` respectively.
A response field of zero on an error can mean that the response was never sampled.

| Flags (hex) | Where the attempt stopped |
| --- | --- |
| 1, 2, 4 | Caller refused, initial checks failed, or unstable before masking |
| 8, 10 | Mask takeover or argument setup failed |
| 20, 40 | Ambiguous acceptance or unexpected command, event or ownership |
| 80, 100 | Poll bound reached or completion changed during validation |
| 200, 400 | Unexpected R1 or a second invocation refused |

No outcome is permission to issue another command or reuse the controller. Only a power
cycle ends this experiment. A successful status request cannot establish write durability.
A later [flush](../architecture/bluetooth-flush.md) would need independent qualification of
busy handling, error retention, repeated command identity and safe return to stock IRQ
ownership. A repeated CMD13 lacks this test's distinct transition from CMD12 or CMD17.
