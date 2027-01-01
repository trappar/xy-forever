# Observing A's eMMC controller

Part of [hardware and stock-code facts](../HARDWARE.md). The diagnostic takes a passive
sample after A's first read-only scan. The [flush model](../architecture/bluetooth-flush.md)
runs on the host only. A Blackfin build refuses the model at compile time.

## What A can observe

The caller must own a successful read-only mount with no boot partition selected and no open
transfer or write window. `emmc_probe::observe` checks role 0, initialized storage, the known
controller handle and completion object, and a live reference. It checks the stock transfer
address, byte count, error latch and pending completion count. It never follows an arbitrary
pointer or touches a card sector.

The 1.2.1 initialization at `88a0848a` takes the eMMC branch for card type 3, assigns RCA
`0x5a7e` with CMD3 and stores it at `880730f4`. The status sender selects that halfword for
type 3 at `88a080a8`. The two retained EXT_CSD buffer pointers must name the stock pair
`11802f80` and `11803180`, in either order. Both must agree on revision and nonzero cache size.
The current copy supplies CACHE_CTRL and PARTITION_CONFIG. An old copy can refer to an earlier
partition. Even the newest copy cannot prove current partition selection or cache state.

Each system MMR read uses the aligned, padded load in `platform/smmr.hpp` for anomaly
19000058. The observer uses only the following offsets from MSI0 base `20076000`. The third
column gives a stock 1.2.1 read site.

| Offset | Field | Stock read |
| --- | --- | --- |
| 00 | CTL | `88a065e2` |
| 24 | IMSK | `88a064ba` |
| 2c | CMD | `88a06942` |
| 30 | RESP0, only for a retained CMD13 | `88a06052` |
| 44 | ISTAT | `88a067ba` |
| 80 | BUSMODE | `88a060ca` |

A checks the expected control and interrupt mask, disabled DMA, START clear and no pending
command, transfer completion or error. A clean first sample is repeated once. The two
summaries must agree. Nothing is acknowledged, masked or submitted. Neither success nor
failure permits a new operation through this interface.

## Reading the report

The seven words are flags, last command, raw interrupt status, interrupt mask, stock IRQ
error latch, card summary and raw CACHE_SIZE. A refusal may leave later fields zero.

- A zero flag word means only that both samples passed the checks above. Bits 0 through 9
  indicate unsafe caller context, wrong controller, unexpected card or RCA, non-user
  partition, activity, unexpected mask, error or pending event, differing samples,
  unexpected retained status, and inconsistent cache fields, respectively.
- The card word holds RCA in bits 15..0, partition access in 18..16 and revision in 22..19.
  Bits 23 and 24 indicate cache enabled and cache present. Bits 25 through 27 mean that
  CMD matched the expected CMD13 shape, RESP0 was exactly ready TRAN (`0x900`), and the
  command requested CRC checking, respectively. These are historical observations.
  Other commands do not cause a response read. No raw response or card serial number is exported.
- CACHE_SIZE is the little-endian value in EXT_CSD bytes 249..252, in kilobits
  (JESD84-B51 §7.4.30). A raw 1024 means 128 KiB. No timing or persistence guarantee follows.

## What blocks a live command

The [BF70x hardware reference](https://www.analog.com/media/en/dsp-documentation/processor-manuals/BF70x_BlackfinProcessorHardwareReference.pdf)
describes STARTCMD and CHKRESPCRC in table 33-26. Tables 33-37 and 33-38 explain that
CMDDONE can coincide with a bad response. RE includes command index mismatch and framing
errors. RCRC only helps if CRC checking was enabled. Table 33-45 places the previous
response index, command state and data busy indications in MSI_STAT at +48. No stock 1.2.1
access to that register was identified. The observer excludes it under [device safety](../SAFETY.md).

The stock ISR at `88a061d6` reads masked events then immediately acknowledges them in
ISTAT. A simultaneous data-over or card-detect event can bypass the error latch at handle
+0xac. A timeout can thus leave an old ready response beside an apparently clean CMDDONE.
Reading the latch twice cannot establish exclusive ownership.

Before any live trial, establish independently that no command, DMA or ISR is active or
pending. Demonstrate that changing the interrupt mask cannot lose errors or starve the
storage link. Prove that each accepted command owns its completion and that both response
and CRC checks are reliable. Reproduce early acceptance, delayed errors and missing replies
against an independent controller model. Review how to isolate storage after any uncertain
result and how to restore ownership after success. A timeout never means that the card is
idle. The separate [CMD13 diagnostic](emmc-status.md) ends with MSI interrupts masked. It never hands storage back.
