# The start of an installed version without a restart

Part of [boot architecture](../boot.md). Code: `target/boot/hand_over.{hpp,cpp}`, `hand_over_stub.s`, `file_boot_hand_over.ipp`.

After an install of XY Forever (`boot.install`, answered ok), the host's `device.reboot` to the menu starts the new
version on both processors without a restart: the picture stays until the new version knows the firmware, the sound packs
and the mods (1.5 s at most; a key ends it), and USB is away for about a second. Nothing else starts this way: uninstall, an OS start, a crash, a refused install and any other
`device.reboot` restart as ever. It writes no storage, no SPI flash and no OTP.

## Sequence

1. **B**, after `device.reboot`'s answer, closes the write window and checks itself: the stock code under the RAM loader
   has the CRCs of this start, and the stock heap is sound and ends below `0x8a000000`.
2. **A** (command item `0x14`) unmounts and checks the same. It reads the boot partition back as the stock reader
   `88a07240` would (the active partition, header version 3, the sectors decrypted, the CRC-32), each read tried 8 times
   at most, never through the stock reader, which repeats without a limit. The image must have the shape below. Partition
   0 is selected again and confirmed; the image is copied to `0x8a000000` and checked there. A answers with a reason. These checks count
   toward the 50 ms B leaves for the USB reply before stopping USB.
3. **B** ends the menu, stops USB, writes the reboot marker (menu, installed) and sends item `0x15`. A serves the image as
   it serves an OS's. B checks shape and CRC and copies it to `0x8a000000`; then the link's release (op 7) is the
   **commit**, as before an OS start.
4. Each copies the stub to `0x8ac08000` and jumps to it. It runs on its own stack, loads the image with the boot ROM's
   loader, clears the instruction cache and the branch predictor, and jumps to `0x11a00000`.
5. **The new start** (`arrive`) knows from the record that it was handed over: A empties the list of file providers, which
   point into the old module, and adopts the unmounted yaffs device; B skips the five words that a USB start changes in
   the stock code's check. B waits 50 ms before opening the link. A waits 150 ms to give B a head start.
   The two waits run in parallel.

## What goes wrong

| When | What happens |
|---|---|
| Steps 1 and 2: anything | the normal restart; USB had not stopped |
| Step 3, before the commit: a refusal, a wrong byte, the link dead after item `0x15`'s answer | A restarts 3.5 s after item `0x15`, B 0.1 s after A ([why](../../hardware/stock-contracts.md)): both count from that answer, so neither needs the link |
| Step 3: no answer to item `0x15`, or none to the release | "Internal link lost. Turn the OP-XY off and on.": B cannot know whether A restarts, and alone it would freeze |
| The new start: the USB timer is open but does not tick, USB is off, storage does not mount | one normal restart |
| After the commit: a processor stands still, or A does not answer B | a power cycle (in the second case the screen says so); the boot partition holds the new version |

The menu log of the next start says `started without a restart`, or `restarted after the install, reason N` (`Reason` in
`hand_over.hpp`).

## Rules between versions

The old version starts the new one, so these stay as they are. A version that cannot keep one raises `warm_level`
(`cold.hpp`): a different level is the normal restart. A level missing (0: every version before this) is too, so the first
update that brings this, and a downgrade to a version before it, restart.

- **Image:** two load records only, the jump at `0x11a00000` (8 bytes) and the module inside `0x8ab00000..0x8ab88000`;
  entry `0x11a00000`.
- **Descriptor:** the 7 words in the module (magic, version 1, payload size 0, `warm_level`, three CRCs of the stock
  helpers) equal the old version's.
- **Record:** `0x8ac0e000`, 64 bytes, one for each processor, in `hand_over.hpp`'s order (`Record`). State 3 with a jump less than 100 ms
  ago is a hand-over; anything else is a restart. The new start marks it taken at once, so a later restart never reads it.
- **Memory:** `0x8ac08000..0x8ac10000` belongs to the stub, its stack and the record.
- **The state left behind:** storage unmounted with its one device on the stock list, partition 0 selected, the link closed,
  USB stopped and its timer 7 closed (`88a34fec(1)`; the new start opens it, or finds it ticking), the stock exception vector, the reboot marker written, the cycle
  counter running on.

## Tests

`tests/test_sim_hand_over.py`: each fallback, a hang after the commit, updates in a row, an OS start. The simulator models
neither the stub nor the caches. `scripts/device/start_without_restart.py`: on the device, and with the failure test build
(`--xyf-hand-over-faults`, `diag.hand_over_fault` 0x66) each step made to fail once.
