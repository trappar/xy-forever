# Operating the device: frame log and paces

Part of [Operating the device](../OPERATING.md). The rules in [SAFETY.md](../SAFETY.md) are binding.

## The frame log

A measuring build's menu loop keeps its own timing (`target/diag/frame_log.hpp`, `XYF_FRAME_LOG`, diag.status
block FRM1 version 3), in milliseconds on the menu log's clock. The product leaves it out (its verifier refuses
it). To measure, install the measuring
build, and the product again after:

```sh
mise run build-frames                                              # xyf-build --xyf-frames into build/frames
uv run xyf-host install build/frames --yes-install && uv run xyf-host reboot --yes-reboot --to menu
```

What it records:

- **frame interval:** from one frame sent to the next. A still screen sends none, so an idle wait is one long
  interval; a moving bar or a page's redraws are short ones.
- **input gap:** from one key poll to the next, the menu loop's pass: the longest a key waits to be read.
- a histogram of each (under 20, 33, 50, 100, 200, 500, 1000 ms, then 1000 ms and over), the **hitches** (input
  gaps over 50 ms), **key to frame** (from a press that changed something to the frame that showed it), and a ring of
  the last 32 intervals over 50 ms with the time each ended, as `menu-log` prints its lines.

`uv run xyf-host frames` prints it all; `--watch` prints each new long interval as it comes and a line a second
(frames, passes, the worst bucket of each, new hitches). Reading it is a diag.status call: about 2.5 KB a read.
On a build without it, both say so ("frame log not in this build") and paces stops before changing anything.

**Moving screens without waiting for them:** injected keys no real key has (`diag.key` 0 to 5) show "almost there" (1,
again: the next picture of dots that moves),
"checking storage" (2), or the screen saver after 3 s idle (3); with 4 nothing moves by itself, to time work without any
animation, and with 5 everything moves at full pace whatever runs; 0 goes back to the menu and the product's pace. Each
starts the longest and shortest drawing, sending and waiting times afresh. m2 held on Uninstall does nothing at its
end in this build, so its bar can be measured.

## The refresh signal

`mise run build-signal` makes a test build (`--xyf-signal`, `target/ui/key_ui_signal.ipp`): the measuring build with its
pictures sent in step with the [display](../hardware/display.md#the-refresh-signal). It only reads the signal's pin. Run
it with somebody at the OP-XY, who can turn it off and on. Injected keys:

- **1:** watches the pin for 50 ms, 20 times on a still screen and 5 times during a transfer, a second apart, then
  writes what it saw and what that means to the menu's log (`signal: ...`, `uv run xyf-host menu-log`).
- **2:** a moving bar, each transfer started in the display's pause: it should not tear.
- **3:** the same, each transfer 0.7 ms after the pause: it should tear. If both do, the panel scans the other way and
  sending in step can't help.
- **0:** back to the menu.

Every build uses the signal during the tutorial's PLAY hold. Only this test build has the two bars and the pin report.

## Paces: every operation timed

`scripts/device/paces.py` drives each operation with no hands and reads the frame log around it: per operation its
duration, the frames sent, the worst frame interval and input gap (exact from the ring when over 50 ms, else the
worst bucket), the hitches and key to frame. `--json` keeps the rows; the table prints as Markdown.

```sh
uv run -m xyf_dev.device_session --name 415-paces --wait 1800 --timeout 1800 -- \
  uv run scripts/device/paces.py --pack PATH/opxy_content_snaps_1_0_0.tfw --base opxy-121 --json build/paces.json
uv run scripts/device/paces.py --sim 127.0.0.1:7341,7342 --ops page-firmware,setting   # the simulator
```

- **Pages, a setting, the base pick:** injected keys from home's first row (SHIFT + m1 back, knob 1, knob pushes, knob 2 on
  the firmware row, knob 2 on the screen saver's value and back). m4 and PLAY are never sent.
- **Boot plans** (the base's content switch, a pack on, off) never boot: after the change is written, the plan's
  record (`converged.json`) says "running" and the device restarts into the menu, which finishes the plan as a
  resumed one and stays. Duration: from the menu log's `plan: unfinished` line to the read that saw it end.
- **Transfer and import:** the pack's `.tfw` written to the inbox (write speed), 4 MiB read back, then imported the
  user's way: turned on (a `config.set` save), then a boot plan imports and links it (its note: the import
  step's time). Everything it changes it puts back: the base, the pack deleted (a mark and a plan), the `.tfw` gone.
  `--base opxy-121` picks and switches to that base first, and back at the end. A pack whose folder is in
  `content/dlc/` already counts as installed: the import only removes its `.tfw`.
- **First start:** `--ops first-start` times this boot's own setup: the simulator started with `--fresh stock`, or a
  device just installed (supervised). `first-start-resume` (opt-in) sets the setup's record "running" and restarts
  into the menu; every step skips what is done. The simulator has no screen and its clock is its own: durations
  there are its device time, and it measures no frames.
