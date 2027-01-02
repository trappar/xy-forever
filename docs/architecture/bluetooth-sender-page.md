# Bluetooth sender: question, uninstall and page

Part of the [Bluetooth sender](bluetooth-sender.md).

## The way to it

Home's Device page has a row for the chip, always: beside it the version, nothing while that isn't known, or "install again"
after an install that did not finish. It opens the two versions, or the install page of the one that did not finish, if a
file says which. A version without a file says which OP-XY version to add. From there, or from Uninstall, the install page
opens. The versions and Uninstall lead back to Device. The install page leads back to where it was opened from, or to Home
after an unfinished install.

After an unfinished install XY Forever opens on that page by itself, if a saved file tells and it was not
open in this start. Every way to an OS stays closed.

## The question

`ask()` asks the chip for its version and sends nothing else. It runs by itself when Device or
Uninstall first opens in a start, while nothing else works, and only with an image file, an unfinished install or the saved
answer there. So it does before the page opens by itself (below). The versions ask without those too. Once the chip was asked, it isn't asked again in that start, except by
the install page. In the emulator the pages stand still for it for 14 ms with the chip in its loader, 4 ms with its application
running, and 2.0 s if it doesn't answer: then it is asked a second time, in a session of its own, and not again.

## The page opens by itself

After an official firmware was added (`bluetooth_brought`, also when its Bluetooth file was there before), the install page opens
as a question if that version is newer than the chip's and its file is there. Not for the same or an older one, a chip that
doesn't answer or an unfinished install. Nothing is saved about it, and the next firmware asks again.

- **In the menu** (`offer_step`): over an ordinary page after 1.2 s without a press or a turn. Never over the tutorial, a
  job, a transfer, the USB question or a held button. Several firmwares in a row give one question. Back leads to that page.
- **Before a start** that added it (`offer_holds`): "not now" starts what would have started, also a boot once. After an
  install m4 starts it and m1 leads to Home. If the chip can't be asked within 3 s, the start goes on. A start that a computer asked for
  is never held up: `device.reboot` to the OS leaves a marker that says so.
- A press counts from 400 ms after the question is on the display. A computer may press m1 ("not now"), as on every page, but
  not m2. It can also start a firmware meanwhile.
- If the page's own look at the chip gets no answer, the page stays with its text and nothing starts by itself. The same if the
  serial port can't be closed after that look or after the first question: then the page opens with that text.

## Uninstall

OS 1.2.1 has Bluetooth 1.0.1. An uninstall is refused, for a host and for the page, while the chip has another version or
an install is unfinished. The page then offers that install first, and back leads to Uninstall. `boot.uninstall`
(`xyf-host write-stock-os`) has the same rule. The website and `xyf-host uninstall` then say that Bluetooth 1.0.1 comes
first: a refusal while the restore check's token still holds can only be this. If the chip doesn't answer, it goes on and logs that, unless
`bluetooth-original.txt` is there: an uninstall would remove what a repair needs. The page then says so and asks for a
power cycle.

## The page

It reads the file, then asks. A hold is one attempt, for the version the page showed: if it changed since, nothing is sent
("Open this page again."). A host's key starts a run only in the build with sending off; Verify checks that. The
[power rule](../hardware/battery.md#bluetooth-update-power) applies when the hold starts and again right before prepare.
During the run keys do nothing and USB requests wait. At its end those that only report are answered. Every other one gets
`busy` and is never carried out, key presses included. Only the release of a key that was pressed before is taken: the
press that opened the page or started the run is answered before the chip is asked, and its release normally too. A session that an earlier restart left open is left by the same hold.

Everything keeps its place from the hold to the end. The picture's waves go on until the result. Both
screen buffers get the whole page before the serial port opens. From then on `bluetooth_frame` draws only the dots and the bar's
new columns, where the sender finds nothing on the line or is about to check the whole image, and waits for no answer. Pictures get 3
percent of the time: a slow one puts the next ones off by 33 times what it took. The bar glides to what the chip has confirmed, never
past it. The line comes first: a picture is left out while the display is busy. So a display that stops doesn't stop an install.
In the emulator that is about 46 pictures a second. Each check of the whole image takes about 55 ms, and nothing moves during it: they all
come before the first block.

Before and during the run the title is "Install Bluetooth 1.0.x", then "Installing Bluetooth 1.0.x". At the end it is one
of these:

| Line | Meaning |
|---|---|
| Bluetooth 1.0.x is installed | the loader, then the application confirmed it and the same chip |
| The test stopped before the erase | sending is off |
| The power changed | the power rule failed after the hold. Before it, the same advice stands under the title |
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
