# Bluetooth sender: question, uninstall and page

Part of the [Bluetooth sender](bluetooth-sender.md).

## The question

`ask()` asks the chip for its version and sends nothing else. It runs by itself at most once a start, while nothing else
works, and only with an image file, an unfinished install or the saved answer there.

## Uninstall

OS 1.2.1 has Bluetooth 1.0.1. An uninstall is refused, for a host and for the page, while the chip has another version or
an install is unfinished. `boot.uninstall` (`xyf-host write-stock-os`) has the same rule. If the chip doesn't answer, it
goes on and logs that, unless `bluetooth-original.txt` is there: an uninstall would remove what a repair needs.

## The page

It reads the file, then asks. A hold is one attempt, for the version the page showed. A host's key starts a run only in
the build with sending off; verify checks that. The [power rule](../hardware/battery.md#bluetooth-update-power) applies
when the hold starts and again right before prepare. During the run keys do nothing and USB requests wait. At its end
those that only report are answered. Every other one gets `busy` and is never carried out, key presses included. A
session that an earlier restart left open is left by the same hold.

| Line | Meaning |
|---|---|
| Bluetooth 1.0.x is installed | the loader, then the application confirmed it and the same chip |
| The test stopped before the erase | sending is off |
| This build is for the emulator only | another chip, before a session |
| The power changed | the power rule failed after the hold |
| XY Forever can't save the progress | a file could not be written or read back |
| Bluetooth does not answer | no usable answer |
| Bluetooth gave a wrong answer | a wrong, late or missing answer during the installation |
| Bluetooth 1.0.x does not start | its loader started it and nothing came |
| The installation began on a different chip | a whole answer that differs from the saved one |
| The Bluetooth installation did not finish | another version was chosen: finish the first |
| XY Forever stopped the installation | the gate refused a frame |

The second line says what the chip has or what to do. Nothing is tried again by itself. A new hold, also after a restart,
starts over if the loader has no application.

If the loader has the new version and either file is there, a hold starts and checks it. After two failed starts the next
hold tries once more, then writes it again. An application that hangs ends after 10 s, by the loader's watchdog.
