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
- **Pace** (`key_ui_pace.ipp` `moving_pace`): a picture each 1/60 s where nothing else runs; at most every 20 ms while
  a plan's progress moves and 40 ms while only its lamp pulses. "almost there" keeps 1/60 s over the setup.
- **Only what changed** is drawn and flushed, and a picture with nothing new isn't sent.
- **The USB and MTP marks** blink about four times a second while a computer works: they are drawn over the page
  (`host_marks`), never the whole page for them.
- **While a computer sends or reads files** (`files_moving`) its speed comes first: a picture of dots then has at most 20
  steps a second, a progress or a held key's bar one every 100 ms.

### What runs under a moving screen

The work goes first (`key_ui_pace.ipp`; `operation` says when something runs):

- **All pictures together get 2 percent of its time**, plus 5 ms saved up before it: drawing, flushing, sending, and
  0.2 ms a picture for the memory the transfer reads. The next one waits until that is earned, so the pace falls by
  itself. A changed screen (a key, the next step) may go 10 ms into debt, which the moving pictures then wait for.
- **"almost there" is outside the limit** (`picture_first`): its owner is on the way to the computer, and nobody waits
  for the setup. Once a computer says hello, or sends or reads files, the limit is back, with no debt.
- **Nothing in it waits for the display.** While a picture is being sent the next one is left out. Exceptions: the
  crash and fault screens, a start's screens, the last picture before a boot, and a question's first picture and the
  first one after its answer. A press answers it only from 400 ms after its picture is on the display (`gate_ms`),
  and until it is answered no key or knob reaches the page beneath.
- **Waits come first:** in the middle of B's own work a picture comes up to 20 ms later, so that B's next wait for A
  takes it. A loop that asks for pictures (`job_frame`) looks only every 2 ms.

| Screen | What can run | Where the pictures come from |
|---|---|---|
| progress | a plan's steps: pack import (B unpacks, A writes), copies, deletes, checks, content switch, records; a first start's setup; the uninstall | the menu loop's passes, B's waits for A, the import's and copy's checkpoints |
| "checking storage" | A's mount with its full scan, then its check of the startup firmware | B's two waits for A's answer (`file_boot_b_link.ipp`, `file_boot_b_menu.ipp`); B has nothing else to do, so at full pace: the answer waits for one picture at most |
| "almost there" | the first start's setup; a computer connecting | the menu loop, B's waits for A |
| the empty pages, the USB question | reading the packs, a computer's requests and transfers, saves | the menu loop, B's waits for A |
| the hold on Uninstall | reading the packs, a save of settings, the menu log's write | the menu loop, B's waits for A |
| the tutorial: PLAY held | a computer's requests and transfers; a firmware's import a computer asked for (within the limit); its own practice needs no storage | the menu loop, B's waits for A, the import's checkpoints |
| screen saver | the same as on the empty pages; a job, a plan or a computer's request ends it | the menu loop only |

A works on a memory of its own, so a picture slows it only where it waits for B.

Measured on the OP-XY (medians; an 8 MiB pack, files of 4 and 16 MiB under "almost there"), against nothing moving:

| Work | With the limit | At full pace without it |
|---|---|---|
| the import step of a pack | +0.2 %, 24 pictures a second | +1.0 %, 56 a second |
| a file to the OP-XY, serial / MTP | -0.2 % / -0.2 % speed, 17 a second | -3.1 % / -3.0 %, 41 a second |
| a file from it, serial / MTP | +0.5 % / -0.2 % | -0.9 % / -2.9 % |

"almost there" over a whole first setup: 33 to 48 pictures a second by step, a look at most every 25 ms. With the limit it had 5 to
28, with gaps up to 0.7 s. The setup took 95, 99 and 103 s, not 94 (twice).

A picture of dots takes 0.2 to 0.4 ms to draw and flush, a whole screen up to 6 ms. With nothing else running, in
pictures a second: the heartbeat, "no sound packs" and PLAY held in the tutorial 60, the screen saver about 53, "no firmware" 47, "almost there" 43,
"no mods" 40, the USB question 23 (none while nothing in them changes). Not measured: "checking storage" during a full
scan.

A single answer from A sometimes takes 0.7 to 1 s, or eight in a row 70 ms each, with moving and still screens alike (3 of
60 files each): compare medians.

## The refresh signal

- The panel refreshes at about 60 Hz (its defaults: 60.06) and holds port A pin 7 high between two refreshes: the
  bootloader's panel start `889ef580` turns that on (command `0x35`).
- The stock callback on it (`889efc3a`) never runs on a normal boot because it is never registered: `889ef580` does
  that only with argument 1, and a normal boot passes 0. The same block installs the DMA-done handler, so
  `smc_dma_active` stays 1. The held dev menu passes 1.
- **In step with the display** (`XYF_DISPLAY_SYNC`, `display_sync.hpp`): a transfer started while the pin is high stays
  ahead of the refresh, so no picture tears. The pin is polled (`0x2004000c` bit 7, through `smmr.hpp`), nothing is
  written, a wait ends after 20 ms, and four misses in a row end the waiting until the next start. Off in the product
  until [its test](../operating/paces.md#the-refresh-signal) has run on an OP-XY.
