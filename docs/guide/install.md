# Install XY Forever

[← XY Forever](../../README.md)

## What you need

- **An OP-XY on OS 1.2.1**, or running an Open-XY build installed over 1.2.1. Its bootloader must be the 1.2.1 one.
- **Never install OS 1.2.5 or later with TE Boot.** It replaces the bootloader, which can't be undone, and XY Forever
  can't run after it. If your OP-XY is older than 1.2.1, update it with teenage engineering's 1.2.1 update first, not
  the newest one. XY Forever adds newer versions without TE Boot.
- **Desktop Chrome or Edge** on macOS or Windows (the website talks to the OP-XY over USB from the browser).
- **A USB data cable.** Some cables only charge.
- **A backup of your projects.** XY Forever keeps them, but back up first anyway.

## Install from the website

Open [xy-forever.trappar.com](https://xy-forever.trappar.com) and choose **Install**. The page is one checklist that
ticks each step as it sees it happen:

1. **Switch on the dev menu.** Connect the OP-XY by USB, hold COM and switch it on: TE Boot appears. In TE Boot, the
   numbers are the track buttons, below the knobs. If it has no "3. dev menu", choose **Switch on the dev menu**, then
   press track button 8 two times to refresh TE Boot. If your browser asks about MIDI, allow it: that's how the page
   reaches the OP-XY. Once you see "3. dev menu", say so on the page.
2. **Copy XY Forever.** Press track button 3 (dev menu), then track button 2 (Mac) or 3 (Windows). On a Mac, choose
   **Copy XY Forever**: the page keeps a copy of your previous firmware and verifies each copy. On Windows, rename an
   `os.ldr` that is there already to `previous-os.ldr`, then download `os.ldr` and drag it to the top folder. Leave
   the `upgrade` folder untouched.
3. **Write XY Forever.** Press track button 2 to leave file transfer, then track button 5 to write. Wait for "firmware
   written ok!" and say so on the page, which can't see it. TE Boot sometimes freezes here: switch the OP-XY off, hold
   COM and switch it on, then press track buttons 3 and 5. Don't open file transfer this time. **It's stuck** on the
   page shows the same.
4. **Switch your OP-XY off and on.** Hold no key this time. When it says "almost there", choose **Connect**, then pick
   the OP-XY in the browser's list: "OP-XY (XY Forever)" or "OP-XY Boot". A browser that connected to it before does
   this by itself.
5. **XY Forever sets itself up.** The page shows how far it is. While you wait, you can add OP-XY 1.2.6, teenage
   engineering's newest OS: download it with the page's link, then drop the file on the page or choose it. XY Forever
   adds it to your library beside 1.2.1, and your startup firmware stays the same. **Skip 1.2.6** goes on without it.
6. **Learn XY Forever.** The [tutorial](menu.md#the-tutorial): the page says what to do, you do it on your OP-XY. In its
   last step you open XY Forever again with ▶ (PLAY). OP-XY 1.2.6 is added meanwhile. If the OP-XY stops answering, the
   page waits and goes on at the same step. **Skip the tutorial** ends it on the OP-XY too.

Each step has a **Need help?** for when something doesn't look right.

## The first start

The first start opens the XY Forever menu and sets itself up there, asking nothing:

- your OP-XY’s own OS 1.2.1 is added to the firmware library if available,
- the OS you were running before, if it wasn't stock 1.2.1 (an Open-XY build, say), is kept with its content and
  stays the one that starts;
- your sound packs are found and kept.

If the OP-XY says "almost there", it is setting itself up while it waits for the page: choose **Connect** there. Without a
computer, press m4 (**skip connecting**).

When the tutorial ends, the website shows “XY Forever is installed”, with where to add firmware, sound packs and mods. If Open-XY’s site sent you here,
**Configure and install Open-XY** takes you back to it. If you have no firmware yet, use [Firmware](website.md#firmware) to add one and choose it for
startup.

From then on, a plain power-on starts your firmware as before. To open the menu, **hold ▶ (PLAY)
and switch the OP-XY on**.

## Next

- [The menu](menu.md): picking firmware, sound packs, settings.
- [The website](website.md): managing firmware and sound packs from your browser.
- [Open-XY](open-xy.md): installing newer Open-XY builds once XY Forever is in place.
