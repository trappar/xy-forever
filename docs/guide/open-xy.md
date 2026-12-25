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

XY Forever checks the build, adds it to the library named after its version, and installs its content whenever it
boots. Pick it under **Startup** to start it. To replace a build you added before, drop the new ZIP on its row instead: it
keeps its name. Older builds can be removed from the same page.

Keep the ZIP as it is: XY Forever checks every file in it against the build's own list.

### Builds with loadable mods

Some builds keep mods in files of their own (`.xymod`) instead of inside the firmware. Adding such a ZIP also puts those files
in `open-xy/modules/` on your OP-XY and turns them on in `open-xy/settings.json`. Mods you already have, and their
settings, stay as they are; a mod with the same ID is replaced by the one in the ZIP.

- Add more mods and turn them on or off on the website's [Mods page](website.md#mods), or turn them on or off in [the menu](menu.md#mods).
- All your Open-XY builds that load mods share these files. Deleting a build leaves them in place.
- If a newer Open-XY wrote `open-xy/settings.json`, XY Forever leaves it alone and tells you the new mods
  weren't turned on.

### Builds with a core of their own

Some builds keep most of Open-XY in one more file, its core (`core.xymod`). Adding the ZIP installs it too. To update
the core alone, drop the new `core.xymod` on **Firmware**. A core made for another Open-XY firmware is refused: add that
Open-XY's whole ZIP instead.

If the menu opens with **core missing**, **core damaged** or **core doesn't match**, drop your Open-XY's ZIP on its row again.

### If you used open-xy.com's install by mistake

Open-XY's own install writes its firmware where XY Forever's start file is, so the OP-XY starts that build
directly and XY Forever's menu no longer opens. It also leaves its catalog in your content.

1. Install XY Forever again from the website. Your library and settings are kept, and the next start puts your
   firmware's own catalog back.
2. To run that build, add it as a ZIP as above and pick it under **Startup**.
3. Its mods' files stay in your content. The website's [Mods page](website.md#mods) offers to remove them.

## Switching between Open-XY and stock

Pick the firmware on the menu's Firmware page or on the website. Each switch puts the right content in place:
an Open-XY build gets its machines and presets, and OP-XY 1.2.1 gets the official content back. Your sound packs
and saved projects stay as they are. Each firmware keeps its own workspace, unless you turn
[workspaces](menu.md#settings) off.
