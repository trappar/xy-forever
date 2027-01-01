# Terminal eMMC status diagnostic

The `--xyf-emmc-status` mode can issue a single CMD13 after two physical gates.
**This image is experimental and has no hardware qualification.** Do not install it
without fresh independent review, explicit approval for this diagnostic and the maintainer
present. The [device safety rules](../SAFETY.md) apply. This does not authorize any other
command or a Bluetooth write.

## Scope

The normal stock boot and initial read-only library scan run first. The diagnostic is separate
from the [passive snapshot](emmc-probe.md). It adds no USB command or storage executor.
Its [controller transport](../hardware/emmc-status.md) can mask MSI interrupts, set the one
known RCA argument and issue SEND_STATUS once. No card write, CMD6, Bluetooth UART, updater
or live journal is available through this diagnostic.

- B requires the exact same [stock startup key reply](emmc-probe.md#what-can-run) as the
  passive diagnostic. A hand-over, a software menu request or either restart magic half
  rules it out. Stock refreshes the snapshot at startup. The boot reason cannot on its own
  distinguish a cold power-on from a warm restart.
- Only item `17` hex, sequence 1, as A's first request can enter this exchange. A requires
  the first read-only mount and scan to have succeeded, no open handles, denied writes,
  repair, installation, partition change, active transfer or file request. An unready A
  replies with a refusal instead of asking for a decision.
- B checks the exact first reply (peer CRC, length and magic). It opens the same checked
  PSoC key link as the menu. It must display the release page and get releases of both
  startup keys within 2.5 seconds of opening the link. The question appears only after
  at least half a second. For each page B requires evidence that the frame was sent
  and DMA finished and drains any queued input before accepting the answer. A key already queued, an injected key, a different
  press or a second press cancels the request. Only a fresh m2 press and release lasting
  at least 150 ms and less than 2 seconds, within the displayed five-second window, qualifies.
  B also limits the entire poll loop to 7.5 seconds or 2,500 passes.
- A waits up to 9 seconds after the first response (within its normal ten-second idle
  timeout). Only the exact second item `b8` hex, sequence 2, after the first blob was
  restored can request a status. A checks the storage conditions again. There is no retry.
- A returns only the fixed-size report. It never unmasks, acknowledges events, unmounts,
  repairs storage, serves files or tries to boot after this check. B never starts XY Forever
  USB or its usual menu. Stock may already have started USB during battery wait. Both end
  at the existing stop until power-off. A dropped request or missing result is inconclusive.

The build verifier checks the caller chain, the existing cold storage register users and
the added register users separately. It verifies the linked controller instructions including
the three fixed stores. The only relocation pair must refer to the zeroed one-use latch. A
new compiler, new stores or a new call site require fresh disassembly review. The physical
image does not link the simulated flush path or accept a caller-provided address or opcode.

## Offline qualification

Use a new output folder. RESTORE is the original verified image's build directory.

```sh
mise run doctor
mise run test tests/test_emmc_status.py tests/test_emmc_probe.py tests/test_smmr_reads.py
mise run check
mise run check --confirm
uv run -m xyf_dev.build.container run xyf-build --xyf-emmc-status --out build/emmc-status
uv run -m xyf_dev.build.container run xyf-build --verify --out build/emmc-status
XYF_NO_DEVICE=1 uv run scripts/device/device_pass.py --plan --stages read --install build/emmc-status
XYF_NO_DEVICE=1 uv run scripts/device/device_pass.py --plan --stages read --install RESTORE
```

In an isolated simulator use `set emmc_status 1`, `set emmc_keys 1`, `power play`, advance
until the first instruction, then `realkey 51 0` and `realkey 52 0`. After the question,
press realkey 7 for 300 ms and release it. Values 2–9 instead of
1 simulate DONE too early, timeout, nonready R1, lost mask, error with DONE, error before
submission, error during readback and a stale completion before takeover, respectively.
The mock fails on any other store, retry or premature response read. Its scripted timing
cannot establish physical controller timing or IRQ exclusion.

## If a supervised run is separately approved

Use the [same preflight and recovery kit](emmc-probe.md#if-a-device-run-is-approved).
Record the exact status mode, SHA-256 and image, and verify the actual restore candidate
from its own commit. Check successful install read-back, HELLO for the expected image and
`mode=emmc-status`, startup and packs. End hold and host traffic once storage is closed.

From power off hold PLAY first and add STOP before switching on, with no other keys.
Keep both held until “Release PLAY and STOP now.”, then release both promptly. The
release window is 2.5 seconds. An early release can cancel the test. If “Send CMD13 once?”
is missing or anything differs, stop.
Only with the maintainer's approval for this exact attempt, hold m2 for about half a second
then release. Waiting cancels. Never send a key from the host or try a second time.

Photograph the entire terminal screen privately. Check all six words using the
[report description](../hardware/emmc-status.md). A warning, no report, another screen or
a suspected hang ends the test. Even a ready reply cannot authorize a cache flush or prove
persistence. Do not send commands or attempt a reset. For a hang, request a manual power
cycle. To return from the terminal screen switch off, then power on holding PLAY alone.
Restore the original verified image, check install read-back, HELLO, startup, packs and
dry-run boot. End hold and lease. Follow the [recovery ladder](../SAFETY.md#recovery-ladder)
with the maintainer if the menu does not return.
