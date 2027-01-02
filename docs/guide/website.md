# The website

[← XY Forever](../../README.md)

[xy-forever.trappar.com](https://xy-forever.trappar.com) installs XY Forever and manages it afterwards. It runs in
desktop Chrome or Edge and talks to the OP-XY over USB; nothing is installed on your computer.

## Connecting

Power on holding ▶ (PLAY) so the XY Forever menu is open, plug in USB, and choose **Connect device**. If the
OP-XY asks whether to allow this computer, press m4 (allow). A browser that has connected before connects by itself when
the menu opens.

While connected, the sidebar shows the pages, with how many firmwares you have and how many packs and mods are on, the
battery, the free space on each of the OP-XY's storages, **system** and **user** (named as on [Files](#files)), and
**Disconnect**. **Powering your computer** under the battery means the OP-XY
is charging your computer and emptying itself: unplug USB and plug it in again.

An OP-XY on XY Forever 0.4.0 or older shows only the Device page, with **Update**: update it first. Its menu's
[uninstall](troubleshooting.md#uninstall) still works.

## Device

Shows the startup firmware and the version of XY Forever.

- **Update:** when a newer XY Forever is out, the page offers it. The update writes the new version, starts it
  and checks it, with one progress bar for the whole thing.
- **Uninstall** checks which OS your OP-XY can restore and shows its name before you confirm.
  Read [what you keep and what you lose](troubleshooting.md#uninstall) before uninstalling.

### Stock recovery

To return to stock, XY Forever needs the original OS 1.2.1 and its factory files. When they’re already
on your OP-XY, **Device → Uninstall** goes straight to confirmation, then checks them before changing anything. If anything is missing, the website
offers to add the original firmware when you choose **Uninstall**.

1. Use your own copy of the official 1.2.1 `.tfw` or choose **Download 1.2.1 from teenage engineering**.
   Keep a copy on your computer. You won’t need to use the manufacturer’s updater.
2. Select **Choose firmware file** and open the `.tfw`. The website checks the file locally, then sends it
   directly to your OP-XY over USB.
3. Switch your OP-XY off and back on to unpack it. This adds OP-XY 1.2.1 to your firmware library if it
   was missing. Your startup choice and any existing 1.2.1 entry stay the same.
4. Nothing is uninstalled automatically. To continue with uninstall, return to the XY Forever menu.
   If your usual firmware has started, switch off and hold **PLAY** while switching on again.
   Reconnect to the website and choose **Device → Uninstall** again.
   If files are still missing, look in `xy-forever/inbox/`:
   [a damaged or waiting file](troubleshooting.md#the-menu-says-something-needs-repair) is named there.

If you choose **Continue without restoring to stock**, review the OS and files the OP-XY can restore
before you confirm. This option appears only when the device has a usable fallback. Without one, you
can cancel and add the original firmware later.

If only the OS is missing, **Choose firmware file** also accepts a verified OS 1.2.1 `.ldr` backup. This
saves the OS for recovery immediately. It doesn’t add a bootable entry or include factory files.

Older versions without an uninstall preview still offer uninstall. Update XY Forever to a build with
protocol 1.51 or later to check the restore target before confirming.

## Firmware

**Use XY Forever’s firmware import for official updates.** Updating through teenage engineering’s updater can
permanently remove your ability to run custom firmware.

Keep official OS versions, Open-XY and custom builds together in your library. Pick one under **Startup** and
your OP-XY switches to it the next time it starts. The 1.2.1 bootloader stays in place whichever version you pick.

- **Add a firmware:** drop or choose a file.
  - An **OP-XY firmware `.tfw`** is sent, checked and unpacked at once, named by its version. When the page says it
    is ready, pick it under **Startup** to boot it. Adding a version leaves your startup choice alone (an OP-XY with
    no firmware starts the first you add). The first one takes about 20 seconds longer: the OP-XY saves its factory
    files before it.
    If the OP-XY can't unpack it yet (it is busy, say, or the file is the original 1.2.1), it shows as **queued** and
    is unpacked at the next start. The upload is deleted after a successful install.
    If a version is already installed, the page says so.
    If an installed version has lost or damaged files, adding its `.tfw` again repairs it at the next start.
    If your OP-XY 1.2.1 entry is damaged or changed, adding the original 1.2.1 `.tfw` here replaces it at the
    next start. Factory files you changed are kept: in place, or in `xy-forever/edited-121/` if another firmware
    uses that place now or the library had no 1.2.1.
  - An **Open-XY `.zip`** from the open-xy.com builder is added with its content and named from the build
    ([Open-XY](open-xy.md#install-a-new-open-xy-build)). Its loadable mods, if it has any, are added and turned on too, except those you had turned off
    ([loadable mods](open-xy.md#builds-with-loadable-mods)), and it updates the Open-XY you have that loads mods.
  - A bare **`os.ldr`** is added as a custom firmware: give it a name, read the warning, and it is sent. A custom
    firmware starts exactly as it is, with no content changes.
- **Replace** or **Rename** an Open-XY build or a custom firmware. To replace it, drop the new file on its row.
  Official firmware keeps its version as its name.
- **Delete** marks a firmware for deletion; the OP-XY deletes it at its next start. **Keep** takes the mark away.
  A firmware marked for deletion can't be picked. If you delete the startup firmware without picking another,
  the OP-XY opens the menu. On builds with stock recovery, the installed OP-XY 1.2.1 entry is kept for recovery.

The library holds up to 16 firmware versions. If the website asks you to update XY Forever, do that first.
OS files go on **Firmware** and sound packs on **Sound packs**. Both end in `.tfw`. Mods (`.xymod`) go on **Mods**.

## Sound packs

Your sound packs, on or off, with their sizes. Packs are shared by every firmware.

- **Add a pack:** drop or choose its `.tfw` file. It is sent to the OP-XY and unpacked at its next start. A pack
  the OP-XY has already is not added twice. Once the upload is verified, you can add another pack while the
  OP-XY checks for duplicates.
- **Faster uploads:** on a Mac, choose **Allow faster uploads** once and files go over the OP-XY's file transfer
  connection, about four times faster. Adding or replacing a firmware asks for the same permission.
- **On / off:** turning a pack off keeps it on the OP-XY, ready to turn back on.
- **Delete** removes a pack at the next start; **Keep** undoes that.

What will change at the next start shows in orange. The OP-XY holds up to 256 packs, on, off or waiting to be
imported; the page says when it is full.

## Mods

The mods Open-XY loads from files of their own (`.xymod`), whatever build of it you start
([builds with loadable mods](open-xy.md#builds-with-loadable-mods)). The website has no mods to download: bring your
own files. The page is there only while the firmware picked under **Startup** is an Open-XY build that can load mods; your
mods and their settings stay as they are meanwhile. For a build added before XY Forever noted that, it shows once you have
mods.

- **Add mods:** drop or choose one or more `.xymod` files. Each is checked, sent and turned on. A file that can't be
  used says why, and the others are still added. A mod you have already is replaced.
- **All, On only, Off only, Synths, Drums, Samplers, Effects, Players, Extensions** pick what the list shows, sorted by
  name. A mod you turn off under On only, or on under Off only, stays listed until you pick another.
- **Click a mod** to see its version, size and description, and how to use it when its file says so: beside the list, or
  under the mod in a narrow window.
- **On / off** waits for the next time Open-XY starts, and shows in orange until then. The OP-XY lists it on its
  [review](menu.md#review) page, where you can undo it or apply it without booting.
- A mod that is on but didn't load the last time Open-XY started says why, for example that there wasn't enough memory
  beside the other mods. The reason goes away once you replace the file or change what it depends on.
- After two starts it didn't finish, Open-XY starts once without mods; after two crashes with mods on, it keeps every
  mod off. The page says so: turn off any mod you suspect, then choose **Let mods load again**.
- **Delete** (the bin) turns a mod off and removes its file at once, after asking. It works for a damaged file too. Projects
  that use the mod find it again if you add it back. A mod you [marked on the OP-XY](menu.md#mods) is struck through until
  Open-XY starts; **Keep** takes the mark away.

An Open-XY installed before XY Forever may have left its mods' presets, screens and samples behind. When no firmware in
your library uses them, a line at the bottom offers to remove them. Only files exactly as Open-XY published them go:
anything you changed or added stays, and so do your sound packs. While a custom firmware is in the library nothing is
offered, because it starts with the files as they are.

If a newer Open-XY wrote the mod settings, mods can't be switched or deleted here, and mods you add aren't
turned on.

## Settings

The same settings as the OP-XY's own Settings page, under the same names, with a few words on each value (On listed first). A
pick applies at once and the OP-XY saves it by itself, as its knob does; a change made on the OP-XY shows here too.

- **USB → USB mode → MTP** turns serial off, so the website asks first: after it, the website can connect again only once
  you pick **MTP + serial** (or serial) on the OP-XY itself.
- With **serial**, files still upload, over the slower serial way.

**Start the tutorial** teaches XY Forever again: [the tutorial](menu.md#the-tutorial). It shows when the XY Forever on
your OP-XY has this tutorial.

## Files

Browse the OP-XY's two storages: **system** (XY Forever, your firmware library and the content) and **user** (your
projects, samples and presets). Download, upload, make a folder, rename or move, copy and delete; a delete asks
first, and a folder must be empty to delete. The OP-XY's `bootloader.dev` and the `upgrade/` folder on system are
read-only, and system takes folders at most six deep. If any file you select for upload has a read-only name
in that folder, the page sends none of the files.

While the XY Forever menu is open, the OP-XY also shows both storages to MTP apps such as OpenMTP (with
**Settings → USB mode** at **MTP + serial** or **MTP**).
