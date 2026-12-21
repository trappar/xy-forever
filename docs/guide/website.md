# The website

[← XY Forever](../../README.md)

[xy-forever.trappar.com](https://xy-forever.trappar.com) installs XY Forever and manages it afterwards. It runs in
desktop Chrome or Edge and talks to the OP-XY over USB; nothing is installed on your computer.

## Connecting

Power on holding ▶ (PLAY) so the XY Forever menu is open, plug in USB, and choose **Connect device**. The first
time a computer sends a command, the OP-XY asks whether to allow it: press m4 (allow). A browser that has connected
before connects by itself when the menu opens.

While connected, the sidebar shows the pages, the free space on each of the OP-XY's storages, **system** and
**user** (named as on [Files](#files)), and **Disconnect**.

An OP-XY on XY Forever 0.3.0 or older shows only the Device page, with **Update**: update it first. Its menu's
[uninstall](troubleshooting.md#uninstall) still works. On XY Forever 0.4.0 every page shows but Settings, the sidebar
shows the free space on **system** only, and you pick the startup firmware on the OP-XY (its Firmware page, knob 2).

## Device

Shows the startup firmware and the version of XY Forever.

- **Update:** when a newer XY Forever is out, the page offers it. The update writes the new version, restarts into
  the menu and checks it, with one progress bar for the whole thing.
- **Uninstall:** see [troubleshooting](troubleshooting.md#uninstall).

## Firmware

Your firmware library, one row each. Pick one under **Startup** to choose the one that starts: your OP-XY switches
to it the next time it starts.

- **Add a firmware:** drop or choose a file.
  - An **Open-XY `.zip`** from the open-xy.com builder is added with its content and named from the build
    ([Open-XY](open-xy.md#install-a-new-open-xy-build)).
  - A bare **`os.ldr`** is added as a custom firmware: give it a name, read the warning, and it is sent. A custom
    firmware starts exactly as it is, with no content changes.
- **Replace:** drop a newer file on a firmware you added; it keeps its name.
- **Rename** a firmware you added.
- **Delete** marks a firmware for deletion; the OP-XY deletes it at its next start. **Keep** takes the mark away.
  OP-XY 1.2.1 and the startup firmware can't be removed, and a firmware marked for deletion can't be picked.

The library holds up to 16 firmware.

## Content

Your sound packs, on or off, with their sizes. Packs are shared by every firmware.

- **Add a pack:** drop or choose its `.tfw` file. It is sent to the OP-XY and unpacked at its next start. A pack
  the OP-XY has already is not added twice: the page says so.
- **Faster uploads:** on a Mac, choose **Allow faster uploads** once and files go over the OP-XY's file transfer
  connection, about four times faster. Adding or replacing a firmware asks for the same permission.
- **On / off:** turning a pack off keeps it on the OP-XY, ready to turn back on.
- **Delete** removes a pack at the next start; **Keep** undoes that.

What will change at the next start shows in orange. The OP-XY holds up to 24 packs, on, off or waiting to be
imported; the page says when it is full.

## Settings

The same settings as the OP-XY's own Settings pages, under the same names, with a few words on each value (On listed first). A
pick applies at once and the OP-XY saves it by itself, as its knob does; a change made on the OP-XY shows here too.

- **USB → USB mode → MTP** turns serial off, so the website asks first: after it, the website can connect again only once
  you pick **MTP + serial** (or serial) on the OP-XY itself.
- With **serial**, files still upload, over the slower serial way.


## Files

Browse the OP-XY's two storages: **system** (XY Forever, your firmware library and the content) and **user** (your
projects, samples and presets). Download, upload, make a folder, rename or move, copy and delete; a delete asks
first, and a folder must be empty to delete. The OP-XY's `bootloader.dev` and the `upgrade/` folder on system are
read-only, and system takes folders at most six deep.

While the XY Forever menu is open, the OP-XY also shows both storages to MTP apps such as OpenMTP (with
**Settings → USB → USB mode** at **MTP + serial** or **MTP**).
