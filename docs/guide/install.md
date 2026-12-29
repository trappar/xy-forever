# Install XY Forever

[← XY Forever](../../README.md)

## What you need

- **An OP-XY on OS 1.2.1**, or on an Open-XY build that was installed over 1.2.1. It must have the 1.2.1 bootloader.
- **Chrome or Edge** on a Mac or Windows computer. The website connects to the OP-XY over USB from the browser.
- **A USB data cable.** Some cables only charge.
- **A backup of your projects.** XY Forever keeps your projects, but make a backup first.

**Never install OS 1.2.5.** You can't change its bootloader back to 1.2.1, and XY Forever can't run on it. If your OP-XY
is older than 1.2.1, install teenage engineering's 1.2.1 update first, not the newest one.

## Install from the website

Open [xy-forever.trappar.com](https://xy-forever.trappar.com) and select **Install**. The page is a checklist. It ticks
each step that it can see. If a step takes a long time, the page opens help for that step automatically.

### 1. Turn on the dev menu

1. Connect the OP-XY to your computer by USB.
2. Hold COM and turn on the OP-XY. TE Boot appears.
3. If TE Boot shows "3. dev menu", tell the page that you see it. Then go to step 2 of the checklist.
4. If you don't see "3. dev menu", select **Turn on the dev menu**. If your browser asks about MIDI, allow it. The page
   uses MIDI to turn on the dev menu.
5. On the OP-XY, press 8, then 8 again, to refresh TE Boot.
6. When you see "3. dev menu", tell the page.

### 2. Open file transfer, then install

1. Press 3 to open the dev menu.
2. Press 2 on a Mac, or 3 on Windows, to open file transfer.
3. On a Mac, select **Install XY Forever**. The page checks the OS files, saves a copy of your previous firmware, and
   checks each copy.

If the page asks you to copy the files yourself:

1. Copy the `os.ldr` in the top folder to your computer, if it is there.
2. If `previous-os.ldr` is in the top folder, move it to your computer.
3. On the OP-XY, rename the old `os.ldr` to `previous-os.ldr`.
4. Copy `upgrade/firmware/blackfin/bin/os.ldr` to your computer too, if it is there. Don't change the `upgrade` folder.
5. Drag the downloaded `os.ldr` to the top folder.

### 3. Write XY Forever

1. Press 2 to close file transfer.
2. Press 5 to write.
3. Wait for "firmware written ok!". Don't turn off the OP-XY before you see it.
4. Tell the page that you see it. The page can't see the OP-XY's screen.

### 4. Turn your OP-XY off, then on

Don't hold a key this time. Then select **It’s back on**.

### 5. Connect to your OP-XY

Select **Connect**. Then select the OP-XY in the browser's list. Its name is "OP-XY (XY Forever)" or "OP-XY Boot". If the
browser connected to this OP-XY before, it connects automatically.

### 6. XY Forever sets itself up

The page shows the progress.

## The first start

The first start opens the XY Forever menu and does the setup there. It asks you nothing.

- It adds the OP-XY's own OS 1.2.1 to the firmware library, if that OS is available.
- If you ran a different OS before, for example an Open-XY build, it keeps that OS with its content. That OS stays your
  startup firmware.
- It finds your sound packs and keeps them.

If the OP-XY shows "waiting to connect", the setup continues while the OP-XY waits for the page. Select **Connect** on
the page. If you don't use a computer, press m4 (**skip connecting**).

When the setup ends, the menu stays open and the website shows “XY Forever is installed”. If you came from Open-XY's
site, select **Configure and install Open-XY** to go back to it. If you have no firmware, add one on the
[Firmware](website.md#firmware) page and select it for startup.

On builds with [stock recovery](website.md#stock-recovery), the setup also looks for OS 1.2.1 and its factory files. If a
file is missing, the page asks for the original 1.2.1 `.tfw`. You need that file to go back to stock later. You can
select **Skip for now** and add it later with **Device → Uninstall**. If all the files are there, the page doesn't ask.

After the setup, your firmware starts as before when you turn on the OP-XY. To open the menu, **hold ▶ (PLAY) while you
turn on the OP-XY**.

## Next

- [The menu](menu.md): select firmware, manage sound packs, and change settings.
- [The website](website.md): manage firmware and content from your browser.
- [Open-XY](open-xy.md): install newer Open-XY builds with XY Forever.
