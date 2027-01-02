# Bluetooth sender

Part of [Bluetooth update recovery](bluetooth-update.md) for [#33](https://github.com/trappar/xy-forever/issues/33).
Two test builds can carry out the update from 1.0.1 to 1.0.2 over UART1. They differ in one switch:

| Build | Sending | Use |
|---|---|---|
| `--xyf-ble-sender` | off | everything up to the erase, then it stops, leaves the session and says so |
| `--xyf-ble-sender-emulator` | on | the emulator's made-up chip only. `xyf-host install` refuses it |

With sending on, any chip that isn't the emulator's is refused before a session opens. The product contains none of this.
[What a first write needs](bluetooth-probe.md#before-considering-a-first-write) is not met by either build.

## The parts

- `native/ble_flow.ipp`: the updater, the same one the [rehearsal](bluetooth-rehearsal.md) and the simulator run.
- `target/ui/ble_sender.cpp`: its port to UART1, the progress file and the page, and what follows a stop.
- `native/ble_gate.hpp`: the last gate.
- `target/ui/ble_uart.cpp`: opening, reading and closing UART1, shared with the [mode check](bluetooth-probe.md).
- `target/link/ble_journal.cpp`: the two files.

## The last gate

`Port::send` holds the only call of the stock serial send, and the gate is asked right before it. The gate doesn't
know what the updater thinks. It keeps its own place in the transfer, reads the chip's answers itself and has its own
copy of the image, checked against the pinned SHA-256 right before the erase. It builds the one frame allowed at that
point and compares every byte of what is about to be sent, sequence and checksum included. Any difference refuses the
frame and ends the run.

Prepare, header, data and finish pass only through `Gate::programming`. Its first line is the sending switch. After that
it needs the emulator's chip, the RAM marker, an open session, an unused hold and fresh power. Prepare names type 0xb0 and nothing
else. The header needs the loader's word that the version record is empty. Each chunk needs the answer to the one before.
Finish needs the SHA-256 of the bytes that were sent. A greeting after prepare means that the chip restarted: nothing
more is programmed.

After a stop only frames that leave a session pass. The exit command passes only if the loader just confirmed a whole
application: 1.0.2, or 1.0.1 when no prepare was sent. Otherwise the session command restarts the loader.

A session opens over 1.0.1, over no application, or over a 1.0.2 that doesn't start. For the last the gate must have seen
it in this run: the loader greets and says 1.0.2, the exit goes out, nothing comes from the application, then the loader
says 1.0.2 again.

A loader can't say which chip it is. Then the gate takes the digest from either saved file.

Verify (`xyf_dev/build/ble_audit.py`) checks the linked image: the serial send has one caller, every path in it gets
a yes from the gate first and each answer is tested. With sending off, `programming` must be a plain refusal with no
call in it and the frame comparison must have no other callers. The sender's code may name only UART1's four
stock calls, its state and the marker, and call only a reviewed list: no SPI, keyboard or power controller firmware.

## Saved progress

Both files are in `/yaffs2/xy-forever/`. They are written under a temporary name, closed and renamed like a firmware
import, then read back and compared. **This is not proof against a power cut**: nothing makes the card store its cache.

- `bluetooth-original.txt`: the original application's whole answer, saved before the first erase.
- `bluetooth.job`: the progress, a digest that names the chip, and the image. The image is used if the staged file is
  gone. After the transfer it holds none.

Both are removed after a verified run, or when the loader still says 1.0.1. It erases that version first, so then nothing
was erased.

If a save fails before the erase, the chip is unchanged. While `bluetooth.job` is there and not complete, or can't be
read, XY Forever starts no OS and refuses installs and uninstall. The same gates as in the
[simulator](bluetooth-update.md#while-an-update-is-unfinished) do this. Start-up only looks at the file. It sends the chip nothing.

## The page

Settings, About, button 2. A press reads the file, asks the chip for its version and sends nothing else. A hold is one
attempt. The [power rule](../hardware/battery.md#bluetooth-update-power) applies when the hold starts and again right
before prepare. During the run keys do nothing and USB requests wait. At its end those that only report are answered.
Every other one that came meanwhile gets `busy` and is never carried out, key presses included. A session that an
earlier restart left open is left by the same hold.

| Line | Meaning |
|---|---|
| Ready, hold button 2 | the file and the chip's version are right |
| Stopped before the erase, as planned | sending is off |
| Bluetooth 1.0.2 is running | the loader, then the application confirmed 1.0.2 and the same chip |
| This build is for the emulator only | another chip, before a session |
| Power changed: check it, then try again | the power rule failed after the hold |
| Can't save the progress | a file could not be written or read back |
| Bluetooth stopped answering | no usable answer |
| Bluetooth didn't answer as expected | a wrong, late or missing answer during the update |
| Bluetooth 1.0.2 doesn't start | its loader started it and nothing came |
| This is not the chip the update began on | a whole answer that differs from the saved one |
| Stopped by the last check | the gate refused a frame |

The second line says what is next: “Bluetooth is still 1.0.1.”, “Press button 2 to check again.” or “Turn the OP-XY off and
on, then open this page.” The last also comes when the loader didn't leave its session. Nothing is tried again by itself.
A new hold, also after a restart, starts over if the loader has no application.

If the loader has 1.0.2 and either file is there, a hold starts and checks it. After two failed starts the next hold
tries once more, then writes 1.0.2 again. An application that hangs ends after 10 s, by the loader's watchdog.

## Installing another build meanwhile

An unfinished update refuses installs. The way out:

1. Delete `/yaffs2/xy-forever/bluetooth.job` over USB (`uv run xyf-host rm`).
2. Switch off, then on with PLAY held. Without PLAY the startup firmware starts beside the unfinished chip.
   Check that the file is gone (`uv run xyf-host ls /yaffs2/xy-forever`). If it is back, delete it again and repeat
   this step. In the emulator with the card's write cache on it came back. What a real card does isn't known.
3. Install as usual. Leave `bluetooth-original.txt`: with it the new build's page goes on.

Or hold COM at power-on and [install with Track 5](../operating/at-the-device.md#dev-menu). Stock may then start the
unfinished application: switch off and on afterwards.

## Limits

- A 1.0.2 that runs but never says anything keeps its watchdog fed. It is not written again.
- Nor is a 1.0.2 that greets and then crashes.
- With both files lost after the erase there is no repair: nothing says which chip it is.
- A repair saves first: full or failing storage blocks it.
- A damaged version record (“Unknown Bluetooth version”) is refused, though the loader could be written.
- If a send never drains, UART1 stays open and only the page's text holds back an OS.

## Timing

- Answers get 1 s, prepare and finish 5 s, a greeting 2.5 s.
- A frame is at most 256 bytes and waits for an empty send buffer (0x2000 bytes), so it never holds two.
- Files are written only before prepare and after finish. Outside a session the loader sends about 80 bytes a second,
  so the receive buffer (0x1000 bytes) holds about 50 s of it.
- Every wait keeps processor A's link alive. The page is drawn four times a second at most.

## Tests

`tests/test_ble_sender.py` runs this on the simulated chip, `host/test/ble_gate.cpp` the gate alone.
