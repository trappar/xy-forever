# Bluetooth sender

Part of [Bluetooth update recovery](bluetooth-update.md) for [#33](https://github.com/trappar/xy-forever/issues/33).
Two test builds install Bluetooth 1.0.2 over 1.0.1, and 1.0.1 over 1.0.2, through UART1. One switch differs:

| Build | Sending | Use |
|---|---|---|
| `--xyf-ble-sender` | off | everything up to the erase, then it stops, leaves the session and says so |
| `--xyf-ble-writer` | on | erases and programs the chip. `xyf-host install` takes it only with `--writes-bluetooth` |

Releases and Canary are made of the product build alone. Only a hold on the OP-XY starts a run of the writer, and it needs
[all of this](bluetooth-probe.md#before-considering-a-first-write) first.

## Only the application is written

- The gate lets one prepare through: type 0xb0, the application. 0xb1, a loader, is refused like any other byte.
- Verify holds the linked sender to UART1's four stock calls. SPI, the keyboard and the power controller are out of its reach.
- After each case the emulator bench compares every flash page of the chip, and the OP-XY's SPI flash.

## The parts

- `native/ble_flow.ipp`: the updater, the same one the simulator runs.
- `target/ui/ble_sender.cpp`: its port to UART1, the progress file and the page, and what follows a stop.
- `native/ble_gate.hpp`: the last gate.
- `target/ui/ble_uart.cpp`: UART1, shared with the [mode check](bluetooth-probe.md). Every opening first sends
  [three zeros](bluetooth-line.md#opening).
- `target/link/ble_journal.cpp`: the saved files.
- `native/ble_image.cpp`: the two versions: size, SHA-256, file. Nothing else can be installed.

## The image files

`/yaffs2/xy-forever/bluetooth-101.bin` and `-102.bin`. Adding OP-XY 1.1.33 or 1.2.1 saves the first, 1.2.5 or 1.2.6 the
second. An idle menu also copies the stock updater's `/yaffs2/upgrade/firmware/ble/bin/ble.bin`, once a start, if it is
one of the two and ours is missing. It never changes that file. With full storage it only writes a log line.

## The last gate

`Port::send` holds the only call of the stock serial send, and the gate is asked right before it. After an opening it
lets the three zeros through, once. It keeps its own place in the transfer, reads the chip's answers itself and has its own
copy of the image. What may be sent comes from its own table, by the version chosen: never from the caller. The image is checked against the pinned SHA-256 right before the erase. It builds the one frame allowed at that
point and compares every byte of what is about to be sent, sequence and checksum included. Any difference ends
the run.

Prepare, header, data and finish pass only through `Gate::programming`. Its first line is the sending switch. After that
it needs the RAM marker, an open session, an unused hold and fresh power. Prepare names type 0xb0 and nothing
else. The header needs the loader to say that it holds no application. Each chunk needs the answer to the one before.
Finish needs the SHA-256 of the bytes that were sent. A greeting after prepare means that the chip restarted: nothing
more is programmed.

After a stop only frames that leave a session pass. The exit command passes only if the loader just confirmed a whole
application: the new version, or the earlier one when no prepare was sent. Otherwise the session command restarts the loader.

A session opens over the earlier version, once it ran and gave an OP-XY's whole answer, over no application, or over a new
one that doesn't start. For the last the gate
must have seen it in this run: the loader greets and names it, the exit goes out, nothing comes from the application,
then the loader names it again.

Verify (`xyf_dev/build/ble_audit.py`) checks the linked image: the serial send has one caller, every path in it gets
a yes from the gate first and each answer is tested. With sending off, `programming` must be a plain refusal with no
call in it and the frame comparison must have no other callers. A run has one way in: the page's hold. The sender's code may name only UART1's four
stock calls, its state and the marker, and call only a reviewed list: no SPI, keyboard or power controller firmware.

## Saved progress

Both files are in `/yaffs2/xy-forever/`. They are written under a temporary name, closed, renamed, then read back
and compared. **Not proof against a power cut**: nothing makes the card store its cache.

- `bluetooth-original.txt`: the original application's whole answer, saved before the first erase.
- `bluetooth.job`: the progress, the version being installed, a digest that names the chip, and the image. The image is used if the staged file is
  gone. After the transfer it holds none.

Both are removed after a verified run, or when the loader still names the earlier version. It erases that version first,
so then nothing was erased.

If a save fails before the erase, the chip is unchanged. While `bluetooth.job` is there and not complete, or can't be
read, XY Forever starts no OS and refuses installs and uninstall. It is finished as the version it began with.
Without `bluetooth.job` the saved answer still tells: the install is unfinished if the loader has no application, or the
other version and never ran it. A damaged record counts as none: only the saved answer then names the chip.

A loader can't say which chip it is, and with both files gone nothing can. Without an application a hold then installs
either version, and the log says that the chip wasn't compared. `examine()` decides this for the page and for the question.
The [same gates](bluetooth-update.md#while-an-update-is-unfinished) do this. Start-up sends the chip nothing.

The version question, the uninstall's rule and the page's lines: [bluetooth-sender-page.md](bluetooth-sender-page.md).

## Installing another build meanwhile

An unfinished update refuses installs. The way out:

1. Delete `/yaffs2/xy-forever/bluetooth.job` over USB (`uv run xyf-host rm`).
2. Switch off, then on with PLAY held. Without PLAY the startup firmware starts beside the unfinished chip.
   Check that the file is gone (`uv run xyf-host ls /yaffs2/xy-forever`). If it is back, delete it again and repeat
   this step. In the emulator with the card's write cache on it came back.
3. Install as usual. Leave `bluetooth-original.txt`: with it the new build's page goes on.

Or hold COM at power-on and [install with Track 5](../operating/at-the-device.md#dev-menu). Stock may then start the
unfinished application: switch off and on afterwards.

## Limits

- A version that runs but never says anything keeps its watchdog fed. It is not written again.
- Nor is one that greets and then crashes.
- With both files lost after the erase a start with the startup firmware isn't held back: only the page asks the chip.
- A repair saves first: full or failing storage blocks it.
- A damaged version record (“Unknown Bluetooth version”) is refused, though the loader could be written.
- If a send never drains, UART1 stays open and only the page's text holds back an OS.

## Timing

- Answers get 1 s, prepare and finish 5 s, a greeting 2.5 s ([measured times](bluetooth-line.md#times)).
- A frame is at most 256 bytes and waits for an empty send buffer (0x2000 bytes), so it never holds two.
- Files are written only before prepare and after finish. Outside a session the loader sends about 80 bytes a second,
  so the receive buffer (0x1000 bytes) holds about 50 s of it.
- Every wait keeps processor A's link alive. The page is drawn four times a second at most.

## Tests

`tests/test_ble_sender.py` runs this on the simulated chip, `host/test/ble_gate.cpp` the gate alone.
