# XY Forever and Open-XY

[← XY Forever](../../README.md)

[Open-XY](https://open-xy.com) builds custom OP-XY firmware with new machines and extensions. XY Forever keeps Open-XY
builds in its firmware library with the official OS. You can change between them, and each one gets its own content.

## If you already use Open-XY

[Install XY Forever](install.md) as usual. The installation keeps the Open-XY build that you use. The first start adds that
build to the library with its content, and it stays your startup firmware. The first start also adds the official OS 1.2.1,
so that you can select it.

## Install a new Open-XY build

After you install XY Forever, add new Open-XY builds through XY Forever. Don't use the install steps on open-xy.com.

1. Build your firmware with the [open-xy.com](https://open-xy.com) firmware builder.
2. At **Ready to install**, download the build as a ZIP:
   - **On a Mac:** select **Change computer**, then select **Windows**. Then download the ZIP.
   - **On Windows:** download the ZIP.
3. Hold ▶ PLAY while you turn on the OP-XY. The XY Forever menu opens.
4. Connect to the OP-XY from [xy-forever.trappar.com](https://xy-forever.trappar.com).
5. Go to **Firmware** and drop the `.zip` on the page.
6. To start the build, select it under **Startup**.

XY Forever checks the build and adds it to the library. It installs the build's content each time that you start it.

- A build that [loads mods](#builds-with-loadable-mods) updates the one that you have.
- To replace a different build, drop the new ZIP on its row. The build keeps the name that you gave it.
- You can delete older builds on the same page.

Don't change the ZIP. XY Forever checks each file in it against the build's own list.

### Builds with loadable mods

Some builds keep mods in separate files (`.xymod`) instead of inside the firmware. If you add such a ZIP, XY Forever also
puts those files in `open-xy/modules/` on your OP-XY. It turns them on in `open-xy/settings.json`. If you already have a
mod with the same ID, the mod from the ZIP replaces it. If you turned that mod off, it stays off. Your other mods and all
mod settings don't change.

- To add more mods, use the website's [Mods page](website.md#mods). You can turn mods on or off there or in
  [the menu](menu.md#mods).
- Your OP-XY has one Open-XY that loads mods. If you add a newer or older one, or a beta, it updates that Open-XY. Its
  name, your startup firmware, and your other mods stay the same. Open-XY tries again to load mods that it kept off after a
  crash.
- If you delete that Open-XY, the mod files stay.
- An older Open-XY may not be able to read the mod settings of a newer one. In that case, XY Forever makes new settings
  with the same mods on or off. It keeps the newer settings in `open-xy/settings.newer.json`.
- If the cable disconnects during an update, your OP-XY still starts, or opens the menu. To finish the update, add the same
  ZIP again.

### If you used open-xy.com's install by mistake

Open-XY's own installation writes its firmware in the place of XY Forever's start file. The OP-XY then starts that build
directly, and the XY Forever menu doesn't open. The installation also leaves its catalog in your content.

1. Install XY Forever again from the website. Your library and settings stay. The next start restores your firmware's own
   catalog.
2. To use that build, add it as a ZIP (see above) and select it under **Startup**.
3. The files of its mods stay in your content. To delete them, use the website's [Mods page](website.md#mods). The page
   shows while the startup firmware can load mods.

## Change between Open-XY and stock

Select the firmware on the menu's Firmware page or on the website. XY Forever installs the correct content each time. An
Open-XY build gets its machines and presets, and OP-XY 1.2.1 gets the official content.

Your sound packs and saved projects don't change. Each firmware keeps its own workspace, unless you turn
[workspaces](menu.md#settings) off.
