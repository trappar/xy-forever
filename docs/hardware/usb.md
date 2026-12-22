# Hardware and stock-code facts: boot partition and USB

Part of [Hardware and stock-code facts](../HARDWARE.md).

## Boot partition and USB (B)

- **Boot partition:** written only by the stock `mmc_tools` writer `88a06a7e`
  (commit-last A/B). Verify failure can still erase the old partition; see [SAFETY](../SAFETY.md).
  XY Forever's INSTALL allows A exactly the
  Track-5 ops, with read-back verification and a confirm token.
- **Writer ABI (1.2.1):** `R0` is writable, word-aligned staging with `(size >> 9) + 1` sectors;
  `R1` is plaintext size; `R2` is an optional callback (XY Forever passes 0). Encryption mutates
  padded staging in place. Success returns size; mismatch returns 0; initial select failure returns
  its raw error (`88a06b74`). The later storage operations retry without a bound. Capacity/select/read
  wrappers `889f65f0`/`889f683c`/`889f6a6a`/`889f6abe` use local MMC on A and synchronous RPC on B
  (role byte `8807cac4`). The [simulator model](../architecture/simulator.md#stock-boot-writer-model)
  preserves the failure/commit ordering with explicitly artificial encryption.
- **What the writer checks, and what it doesn't (1.2.1):** it encrypts the staging in place (`11a02170`), and its
  read-back compares the flash with that, so an image encrypted with a wrong key passes; of the mismatches
  only the last sector's counts (R7 is cleared for each, `88a06f22`). After the "finally, write sector 0" log line
  (`88a06fac`) it commits (`88a06fc8`) and erases block 0 of the other partition, so the version before is gone when
  it returns. The next start's reader `88a07240` takes the first active partition, decrypts it (`88a07438`) and
  compares its CRC-32 with the header's (`88a07480`). On a mismatch it returns 0 without trying the other partition,
  and both its callers (`88a352b6`, `88a35c0a`) then idle for good: no OS, no message. Only the dev menu helps.
- **The encryption (1.2.1):** the key (OTP selectors 3 and 4) and the IV (`11802908`) are loaded once an image
  (`88a06a0c`). `11a02170` runs per batch of 128 sectors; its fifth argument is a stride in words, and the writer
  passes 2 (`88a06e08`): only words 0, 2, 4, ... are encrypted, as one AES-256-CBC stream through all batches, and the
  odd ones stay plain. The reader's stride is 2 for header version 3 and 1 for version 2 (`88a07428`); a `.tfw`'s is 1.
- **XY Forever's own check:** at that log line, `install_commit` checks the header the writer is about to write
  (`11802920`), reads the new partition back, decrypts it in code and compares its CRC-32 with the sent image's. On a
  mismatch it never returns to the writer: it selects partition 0 and restarts, with the version before still active.
  The same at the writer's first "verify failed at" for the body (`88a0719e`): after a mismatch it still erases the
  other partition (`88a070fc`). For sector 0 (`88a07178`) the new header is on the flash already, and the reader takes
  partition 1 whenever its active byte is set: no restart then; the install fails and can be repeated.
  Should the line not come, the check runs on the staging afterwards, and the install fails.
- **Reach audit:** a reach audit of 560 functions found no SPI-flash, metadata,
  updater or companion call.
- **USB:** CDC serial on B. smxUSBD start `88a35044` / stop `88a34fec`. The stale
  stock CDC callback `11a03e04` must be detached. USB stops before every reset (harmless,
  never shown needed). B's reset itself always completes; its next boot hangs unless A
  resets at most ~0.1-1.4 s before B or any time after.
- **Forbidden targets** (never reachable, enforced by the build):
  - SPI-NOR erase/write: `11a062c6`, `11a06376`, `11a06470`
  - SPI metadata: `11a05312`
  - updater: `88a2863c`, `88a2775e`, `88a2830e`
  - companion programming: `88a2742c`, `88a2756e`, `88a26f90`, `88a26a80`, `88a27278`
  - stock `.tfw` pipeline: `88a25d28`, `88a25c6c`, `88a2901a`, `88a28cfc`, `88a27d00`,
    `88a196cc`, `88a18cae`, `88a1871c`, RAM disk `88a14820`, `11a05340`, `88a21456`, `88a34ed0`
  - boot ROM: every entry but memcpy `040201c4` and the OTP read/init below

## Stock USB function-driver API

The implementation is `target/usb/mtp_usb.hpp`, `mtp_usb.cpp`, `mtp_usb_stock.cpp`; its host stack model
is `mtp_usb_test.cpp`. These contracts come from the 1.2.1 listing and are enforced by those tests;
USB timing and host enumeration still require device qualification.

- One writable driver slot `[0x11803af0]`: register `88a09d5c`, unregister `88a09d44`.
  Register before start `88a35044(0x200)`: bit 9 builds CDC functional descriptors without
  registering a stock class. One composite exposes CDC interfaces 0..1 and MTP interface 2;
  the stock CDC/MTP combination collides on endpoint numbers. Every USB mode starts this composite (a
  driver change within a boot froze B twice); the mode turns serial or MTP off in the USB service. See the
  [transport identities](../protocol/transport.md) for current VID:PID and fallback, and
  [USB identity](usb-identity.md) for the names and serial the stack sends.
- `ConfigDesc` is **0x18 bytes**, including `n_iads` at +0x10 (at most 4) and the IAD array at +0x14.
  The stack writes driver fields +0x10/+0x14/+0x1c. Layouts and endpoint numbers live beside the
  structures in `mtp_usb.hpp`; do not infer them from USB wire descriptor sizes.
- Start once per boot. Stop `88a34fec(0)` keeps GP timer 7 open; nonzero closes it. Controller init
  waits five timer ticks with no bound, so closing/reopening that timer inside a boot can hang B.
- `recv_setup` gets the static EP0 urb (`880732d0`, 640-byte buffer) after any data stage, whose bytes the stack
  has counted in `done`; it then sends `wanted - done`. End a request without a reply as the stock CDC class does
  (`88a1313a`): `done` 0, `wanted` 0, `zlp` 1; a reply is `wanted` bytes from `done` 0, at most `wLength`.
  A data stage's count left in `done` (`SET_LINE_CODING`, at every port open) makes the stack send buffer bytes in
  place of the status stage; under load that ended in a bad EP0 buffer pointer and a crash screen.
- Most callbacks run in the USB ISR; stop can also complete IN callbacks in the main loop.
  `recv_urb` returning 0 retains an OUT urb; nonzero requeues it. `urb_sent` returning nonzero frees
  the IN urb. Callbacks queue work; filesystem and MTP execution stay in the main loop.
- SET_CONFIGURATION, SET_INTERFACE, deconfigure/suspend and stop flush endpoints: queued/active OUT
  urbs are freed without callbacks; IN completes through `urb_sent` with status 2. Bus reset alone
  does not flush. Free only ring-held urbs; an urb from an old configuration must be freed, never
  recycled.
- Suspend and disconnect both raise event `0xa`, whose flush (`88a08ab4`) also takes the endpoints away (each
  endpoint's address word and controller slot cleared). Resume (`0xc`) restores nothing, the host sends no
  SET_CONFIGURATION after it, and the stack ignores one for the configuration it holds (`88a09c30`); only a bus
  reset clears that. Until then `88a092ee` allocates nothing: USB stays enumerated and nothing answers.
  After a resume the driver therefore raises the configuration event itself (`88a094fa(dev, 6)`, masked, from
  the main loop): the stack sets the endpoints up again (`88a08b16`; data toggles untouched) and calls event 6.
- A host resets the bus (event 4, `Stats::resets_bus`) before it addresses a newly attached device, and never
  for opening or closing the serial port: a connection's `trust` ends on it (`usb_menu_entry.cpp`). The stock serial
  service (the composite's fallback) reports no such event to us. Not yet seen on the device.
- Stock heap allocation/free is not reentrant with the USB ISR: mask interrupts around every main-loop
  heap call and ring ownership change. Submit IN `88a08f24`, recycle OUT `88a08f08`, allocate `88a092ee`,
  free `88a09418`, configuration event `88a094fa`; the builder scopes these calls and checks their CRC spans.
- OUT buffers must be multiples of 512: a packet exceeding the remaining space is truncated.
  Recycling only appends to the queue; a parked packet needs kick `88a094aa` and RX service `88a0ba08`.
  These interrupt-path calls need separate explicit approval; never service endpoint 0, and service
  only a parked bulk-OUT packet. Without the parked check, the call invents a ZLP completion.
- Reuse the successful boot-time USB identity check when MTP starts: the live serial service changes
  words inside `usb_spans.hpp`, so repeating it rejects valid code. Keep both MTP-specific span
  checks before registration (`mtp_usb_gate.hpp`); a mismatch refuses the start.
