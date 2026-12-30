# XY Forever and Open-XY

[← XY Forever](../../README.md)

[Open-XY](https://open-xy.com) builds custom OP-XY firmware with new machines and extensions. XY Forever keeps
Open-XY builds in its firmware library next to the official OS, so you can switch between them and each one gets
its own content.

## Already running Open-XY? Install XY Forever

Nothing special is needed: [install XY Forever](install.md) as usual. The install keeps the Open-XY build you were
running, and the first start adds it to the library with its content, as the firmware that starts by default. The
official OS 1.2.1 is added beside it, ready to pick.

## Install a new Open-XY build

Once XY Forever is installed, add new Open-XY builds through XY Forever, not with open-xy.com's own install steps.

1. Build your firmware with the [open-xy.com](https://open-xy.com) firmware builder.
2. At **Ready to install**, download the build as a ZIP:
   - **On a Mac:** click **Change computer**, choose **Windows**, then download the ZIP.
   - **On Windows:** download the ZIP.
3. Open the XY Forever menu (power on holding ▶ PLAY) and connect to it from
   [xy-forever.trappar.com](https://xy-forever.trappar.com).
4. Go to **Firmware** and drop the `.zip` onto the page.

XY Forever checks the build, adds it to the library, and installs its content whenever it boots. Pick it under
**Startup** to start it. A build that [loads mods](#builds-with-loadable-mods) updates the one you have. To replace another
build you added before, drop the new ZIP on its row: it keeps the name you gave it. Older builds can be
removed from the same page.

Keep the ZIP as it is: XY Forever checks every file in it against the build's own list.

### Builds with loadable mods

Some builds keep mods in files of their own (`.xymod`) instead of inside the firmware. Adding such a ZIP also puts those files
in `open-xy/modules/` on your OP-XY and turns them on in `open-xy/settings.json`. A mod with the same ID is replaced by
the one in the ZIP, and stays off if you had turned it off. Your other mods, and all their settings, stay as they are.

- Add more mods and turn them on or off on the website's [Mods page](website.md#mods), or turn them on or off in [the menu](menu.md#mods).
- Your OP-XY has one Open-XY that loads mods. Adding a newer or older one, a beta too, updates it: its name, your startup
  choice and your other mods stay, and mods it kept off after a crash get another try. Deleting it leaves the mod files in
  place.
- Going back to an older Open-XY that can't read the newer one's mod settings starts new ones, with the same mods on or off.
  The newer settings are kept in `open-xy/settings.newer.json`.
- If the cable comes out during an update, your OP-XY still starts, or opens the menu. Add the same ZIP again to finish.

### If you used open-xy.com's install by mistake

Open-XY's own install writes its firmware where XY Forever's start file is, so the OP-XY starts that build
directly and XY Forever's menu no longer opens. It also leaves its catalog in your content.

1. Install XY Forever again from the website. Your library and settings are kept, and the next start puts your
   firmware's own catalog back.
2. To run that build, add it as a ZIP as above and pick it under **Startup**.
3. Its mods' files stay in your content. The website's [Mods page](website.md#mods), there while the startup firmware can
   load mods, offers to remove them.

## Switching between Open-XY and stock

Pick the firmware on the menu's Firmware page or on the website. Each switch puts the right content in place:
an Open-XY build gets its machines and presets, and OP-XY 1.2.1 gets the official content back. Your sound packs
and saved projects stay as they are. The project that opens is the one you last had open in that kind of firmware:
stock versions share one, and so do Open-XY versions.
