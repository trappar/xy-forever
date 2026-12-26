# Install XY Forever

[← XY Forever](../../README.md)

## What you need

- **An OP-XY on OS 1.2.1**, or running an Open-XY build installed over 1.2.1. Its bootloader must be the 1.2.1 one.
- **Never update to OS 1.2.5.** Its bootloader can't be taken back to 1.2.1, and XY Forever can't run on it. If your
  OP-XY is older than 1.2.1, update it with teenage engineering's 1.2.1 update first, not the newest one.
- **Desktop Chrome or Edge** on macOS or Windows (the website talks to the OP-XY over USB from the browser).
- **A USB data cable.** Some cables only charge.
- **A backup of your projects.** XY Forever keeps them, but back up first anyway.

## Install from the website

Open [xy-forever.trappar.com](https://xy-forever.trappar.com) and choose **Install**. The page is one checklist that
ticks each step as it sees it happen:

1. **Switch on the dev menu.** Connect the OP-XY by USB, hold COM and switch it on: a list appears. If "3. dev menu"
   isn't in it, choose **Switch on the dev menu**, then press 8 and 8 again on the OP-XY to refresh the list. If your
   browser asks about MIDI, allow it: that's how the page reaches the OP-XY. Once you see "3. dev menu", say so on the
   page.
2. **Open file transfer.** Press 3 (dev menu), then 2 (Mac) or 3 (Windows).
3. **Install XY Forever.** On a Mac, choose **Install XY Forever**: the page checks the OS files, keeps a copy of your previous firmware and
   verifies each copy. For manual file transfer, first save the top-level `os.ldr` and `previous-os.ldr` on
   your computer if present. Rename the original `os.ldr` to `previous-os.ldr` on the OP-XY, moving an older
   backup to your computer first if necessary. Keep a copy of `upgrade/firmware/blackfin/bin/os.ldr` too if
   present. Leave `upgrade` untouched. Drag the downloaded `os.ldr` to the top level.
4. **Finish on your OP-XY.** Press 2 to leave file transfer, 5 to write, then switch the OP-XY off and on.

If a step takes a while, the page opens help for it by itself.

## The first start

The first start opens the XY Forever menu and sets itself up there, asking nothing:

- your OP-XY’s own OS 1.2.1 is added to the firmware library if available,
- the OS you were running before, if it wasn't stock 1.2.1 (an Open-XY build, say), is kept with its content and
  stays the one that starts;
- your sound packs are found and kept.

When setup ends, the menu stays open and the website shows “XY Forever is installed”. If Open-XY’s site sent you here,
**Configure and install Open-XY** takes you back to it. If you have no firmware yet, use [Firmware](website.md#firmware) to add one and choose it for
startup.

On builds with [stock recovery](website.md#stock-recovery), setup also checks for OS 1.2.1 and its factory
files. If anything is missing, choose the original 1.2.1 `.tfw` to make a future return to stock possible.
You can **Skip for now** and supply it later through **Device → Uninstall**. If all the files are already
there, you won’t see this question.

From then on, a plain power-on starts your firmware as before. To open the menu, **hold ▶ (PLAY)
and switch the OP-XY on**.

## Next

- [The menu](menu.md): picking firmware, sound packs, settings.
- [The website](website.md): managing firmware and content from your browser.
- [Open-XY](open-xy.md): installing newer Open-XY builds once XY Forever is in place.
