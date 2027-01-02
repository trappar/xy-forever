# The display (B)

Part of [hardware and stock-code facts](../HARDWARE.md). Stock 1.2.1 addresses. The code: `target/ui/key_ui_present.ipp`.

## Framebuffers

- 480 columns, stored right to left, of 256 RGB565 pixels each (216 visible): `0x3c000` bytes.
- **Two, drawn in turn:** the stock one at `0x8c000000` and ours at `0x8ac40000` (`cold_layout.hpp`). A transfer sends
  the buffer it is given, so the stock pointer word `0x8803dc58` stays on the stock one (the stock text console
  `889eeab2` draws there).
- Nothing draws into a buffer while its transfer runs, and every line drawn is flushed from the cache before the next
  picture. Each buffer has its own record of what it holds, so a picture draws only what changed in it.
- **An OS finds the last picture in `0x8c000000`:** its display start sends that buffer before it draws anything.
  `display_finish` copies it there, flushed, with the DMA done and the busy flag clear.
- The crash and fault screens wait for the running transfer, then use `0x8c000000`.
- `screen.read` returns the buffer sent last.

## Sending a picture

Like stock `88a1de7c`, but without waiting for the picture's own DMA:

1. draw into the other buffer, flush it
2. bounded DMA-idle check (`0x200a3030 & 0x700`): the last picture is out
3. `889eed4c`, then clear the stale busy flag (`smc_dma_active` `0x11905cc0`)
4. `889efa6a(fb, 0)`: starts the DMA and returns (1: also waits for it, loop `889efc12`); with the busy flag set it
   sends nothing, so the buffers swap only once the flag says that it started

**Times** (`uv run xyf-host frames`, `key_ui.hpp` `Frames`): a transfer takes 15.1 ms, a full redraw with its flush
2.2 to 2.5 ms (build `efb07ddc`). The transfer runs beside B's loop.

## Moving screens

The uninstall's hold, the progress, the pictures of dots, the screen saver (`target/ui/motion.hpp`). Each picture shows where things are at its own time: the hold and the saver between pixels,
with soft edges.

- **A picture made of dots keeps its grid** (`frame.hpp` `light`): no dot moves or changes its shape, dots only fade in
  and out. They move on "almost there", "checking storage", the USB question and the pages without sound packs, mods or
  firmware. A page drawn with one of them moves without more code. A new one is a function (how bright is the dot at
  x, y at the time t) and its loop's length, in the list in `frame.cpp`.
- **Both buffers hold the same page:** a moving picture whose buffer holds an older page takes a copy of the other one,
  never a page drawn again, whose marks may be newer.
- **Pace** (`key_ui_pace.ipp` `moving_pace`) follows the [panel](#the-refresh-signal) when idle. A plan's progress
  gets up to 50 updates a second as the bar moves and 30 when only the lamp pulses. "Almost there" keeps its
  full pace over setup. Progress changes behind it no longer redraw the page.
- **Only what changed** is drawn and flushed, and a picture with nothing new isn't sent.
- **The USB and MTP marks** blink about four times a second while a computer works: they are drawn over the page
  (`host_marks`), never the whole page for them.
- **While a computer sends or reads files** (`files_moving`), animations get up to 30 updates a second within
  the time budget below. The tutorial keeps its full pace.

### What runs under a moving screen

The work goes first (`key_ui_pace.ipp`; `operation` says when something runs):

- **All pictures together get 2 percent of its time**, plus 5 ms saved up before it: drawing, flushing, sending, and
  0.2 ms a picture for the memory the transfer reads. The next one waits until that is earned, so the pace falls by
  itself. A changed screen (a key, the next step) may go 10 ms into debt, which the moving pictures then wait for.
- **The Bluetooth install gets 3 percent** (`install_share`): it mostly waits for the chip, and its pictures come in those waits.
- **The tutorial is outside the limit** while visible. Its keys and its waiting page's picture take priority even over transfers and imports.
- **"almost there" is outside the limit** (`picture_first`): its owner is on the way to the computer, and nobody waits
  for the setup. Once a computer says hello, or sends or reads files, the limit is back, with no debt.
- **While a picture is being sent the next one is left out.**
  The exceptions that wait for a transfer to finish are the
  crash and fault screens, a start's screens, the last picture before a boot, and a question's first picture and the
  first one after its answer. A press answers it only from 400 ms after its picture is on the display (`gate_ms`),
  and until it is answered no key or knob reaches the page beneath.
- **Waits come first.** During work the faster rates can give B another 20 ms to reach a wait for A.
  A loop that asks for pictures (`job_frame`) looks every 2 ms, or every 0.25 ms during "almost there" and the
  tutorial's waiting page. Serial bursts give the tutorial and moving pages turns between requests.

| Screen | What can run | Where the pictures come from |
|---|---|---|
| progress | a plan's steps: pack import (B unpacks, A writes), copies, deletes, checks, content switch, records; a first start's setup; the uninstall | the menu loop's passes, B's waits for A, the import's and copy's checkpoints |
| "checking storage" | A's mount with its full scan, then its check of the startup firmware | B's two waits for A's answer (`file_boot_b_link.ipp`, `file_boot_b_menu.ipp`); B has nothing else to do, so at full pace: the answer waits for one picture at most |
| "almost there" | the first start's setup; a computer connecting | the menu loop, B's waits for A |
| the empty pages, the USB question | reading the packs, a computer's requests and transfers, saves | the menu loop, B's waits for A |
| the hold on Uninstall | reading the packs, a save of settings, the menu log's write | the menu loop, B's waits for A |
| the tutorial's waiting page | a computer's requests and transfers; a firmware's import a computer asked for; its own practice needs no storage | the menu loop, B's waits for A, the import's checkpoints |
| the Bluetooth install | the sender, alone with the chip | `bluetooth_frame`, where the sender finds nothing on the line; no keys, no waits for the display ([page](../architecture/bluetooth-sender-page.md#the-page)) |
| screen saver | the same as on the empty pages; a job, a plan or a computer's request ends it | the menu loop only |

A works on a memory of its own, so a picture slows it only where it waits for B.

[Display timings](display-timings.md) give the measured frame rates and the cost to transfers and imports.

## The refresh signal

- The panel refreshes at about 60 Hz (its defaults: 60.06) and holds port A pin 7 high between two refreshes: the
  bootloader's panel start `889ef580` turns that on (command `0x35`).
- The stock callback on it (`889efc3a`) never runs on a normal boot because it is never registered: `889ef580` does
  that only with argument 1, and a normal boot passes 0. The same block installs the DMA-done handler, so
  `smc_dma_active` stays 1. The held dev menu passes 1.
- **Full-rate motion** (`XYF_DISPLAY_SYNC`, `display_sync.hpp`) aims to start the transfer on the pulse. This includes
  PLAY over an import, "almost there" over setup, and holds, dots and the screen saver when idle. B checks the
  input enable (`0x20040024` bit 7) and polls the pin (`0x2004000c` bit 7) as in the [panel test](../operating/paces.md#the-refresh-signal).
  A new screen or hold can wait up to 18 ms for the rising edge. Later frames have 18 ms from the previous one,
  drawing and work included. A late frame goes out immediately. A disabled input or four missed pulses switch
  to the menu clock. A new screen or hold can retry a pin that worked before.
