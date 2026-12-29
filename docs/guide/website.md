# The website

[← XY Forever](../../README.md)

[xy-forever.trappar.com](https://xy-forever.trappar.com) installs XY Forever and manages it after that. It runs in Chrome
or Edge on a computer and connects to the OP-XY over USB. It installs nothing on your computer.

## Connect

1. Hold ▶ (PLAY) while you turn on the OP-XY. The XY Forever menu opens.
2. Connect the OP-XY to your computer by USB.
3. Select **Connect device**.
4. If the OP-XY asks whether to allow this computer, press m4 (allow).

If a browser connected to your OP-XY before, it connects automatically when the menu opens.

While you are connected, the sidebar shows:

- the pages, with the number of firmware versions, and how many packs and mods are on
- the battery
- the free space on the OP-XY's two storages, **system** and **user** (the same names as on [Files](#files))
- **Disconnect**

If **Powering your computer** shows below the battery, the OP-XY charges your computer and uses its own battery to do it.
Disconnect USB, then connect it again.

If your OP-XY has XY Forever 0.4.0 or older, the website shows only the Device page, with **Update**. Update it first. The
[uninstall](troubleshooting.md#uninstall) in its menu still works.

## Device

This page shows the startup firmware and the version of XY Forever.

- **Update:** the page offers a newer XY Forever when there is one. The update writes the new version, restarts into the
  menu, and checks the version. One progress bar shows all the steps.
- **Uninstall:** the page checks which OS your OP-XY can restore, and shows its name before you confirm. Before you
  uninstall, read [what you keep and what you lose](troubleshooting.md#uninstall).

### Stock recovery

To go back to stock, XY Forever needs the original OS 1.2.1 and its factory files. If they are on your OP-XY, **Device →
Uninstall** goes directly to the confirmation. The OP-XY then checks the files before it changes anything.

If a file is missing, the website offers to add the original firmware. It does this during the setup, and when you select
**Uninstall**. During the setup, you can skip this and use XY Forever.

To add the original firmware:

1. Use your own copy of the official 1.2.1 `.tfw`, or select **Download 1.2.1 from teenage engineering**. Keep a copy on
   your computer. You don't need teenage engineering's updater.
2. Select **Select firmware file** and open the `.tfw`. The website checks the file on your computer, then sends it
   directly to your OP-XY over USB.
3. Turn your OP-XY off, then on, to unpack the file. This adds OP-XY 1.2.1 to your firmware library if it was missing.
   Your startup firmware and an existing 1.2.1 entry stay the same.

XY Forever doesn't uninstall itself automatically. To continue with the uninstall:

1. Go back to the XY Forever menu. If your usual firmware started, turn off the OP-XY. Then hold **PLAY** while you turn
   it on.
2. Connect to the website again and select **Device → Uninstall**.
3. If files are still missing, look in `xy-forever/inbox/`. It has the name of
   [a damaged or waiting file](troubleshooting.md#the-menu-says-something-needs-repair).

If you select **Continue without restoring to stock**, look at the OS and the files that the OP-XY can restore before you
confirm. This option shows only if the OP-XY has an OS that it can use instead. If it has none, you can cancel and add the
original firmware later.

If only the OS is missing, **Select firmware file** also accepts a checked OS 1.2.1 `.ldr` backup. The OP-XY saves this OS
for recovery immediately. The backup doesn't add a firmware that you can start, and it has no factory files.

Older versions can't show what the uninstall will restore, but they still offer uninstall. To check it before you confirm,
update XY Forever to a build with protocol 1.51 or later.

## Firmware

**Use XY Forever to add official updates.** An update with teenage engineering's updater can permanently remove your
ability to run custom firmware.

Keep official OS versions, Open-XY, and custom builds together in your library. Select one under **Startup**, and your
OP-XY uses it the next time it starts. The 1.2.1 bootloader stays in place for all versions.

The library holds up to 16 firmware versions. If the website asks you to update XY Forever, do that first.

Use **Firmware** for OS files and **Content** for sound packs. Both have names that end in `.tfw`. Mods (`.xymod`) go on
**Mods**.

### Add a firmware

Drop a file on the page, or select one.

**An OP-XY firmware `.tfw`.** The website sends the file. The OP-XY checks it, unpacks it immediately, and names it by its
version. When the page says that it is ready, select it under **Startup** to start it.

- Your startup firmware doesn't change when you add a version. If your OP-XY has no firmware, it starts the first one that
  you add.
- The first version takes about 20 seconds longer, because the OP-XY saves its factory files first.
- If the OP-XY can't unpack the file yet, the page shows it as **queued**, and the OP-XY unpacks it at the next start. This
  occurs if the OP-XY is busy, or if the file is the original 1.2.1.
- The OP-XY deletes the upload after a successful installation.
- If the version is already installed, the page tells you.
- If an installed version has missing or damaged files, add its `.tfw` again. The OP-XY repairs it at the next start.
- If your OP-XY 1.2.1 entry is damaged or changed, add the original 1.2.1 `.tfw` here. The OP-XY replaces the entry at the
  next start.

XY Forever keeps factory files that you changed. They stay in place, or go to `xy-forever/edited-121/`. They go there if
another firmware uses that place now, or if the library had no 1.2.1.

**An Open-XY `.zip`** from the open-xy.com builder. XY Forever adds it with its content and gets its name from the build
([Open-XY](open-xy.md#install-a-new-open-xy-build)). If the build has loadable mods, XY Forever adds them and turns them
on. Mods that you turned off stay off ([loadable mods](open-xy.md#builds-with-loadable-mods)). A build that loads mods
updates the Open-XY that you have.

**A bare `os.ldr`.** XY Forever adds it as a custom firmware. Give it a name and read the warning. Then the website sends
it. A custom firmware starts exactly as it is, with no content changes.

### Change or delete a firmware

- **Replace** or **Rename** an Open-XY build or a custom firmware. To replace it, drop the new file on its row. Official
  firmware always has its version as its name.
- **Delete** marks a firmware for deletion. The OP-XY deletes it at its next start. **Keep** clears the mark.
- You can't select a firmware that is marked for deletion. If you delete the startup firmware and don't select another
  one, the OP-XY opens the menu.
- On builds with stock recovery, the installed OP-XY 1.2.1 entry stays available for recovery.

## Content

This page shows your sound packs, on or off, with their sizes. All firmware shares the packs.

- **Add a pack:** drop its `.tfw` file on the page, or select it. The website sends it, and the OP-XY unpacks it at its
  next start. The OP-XY doesn't add a pack that it already has. After the website checks the upload, you can add another
  pack while the OP-XY looks for duplicates.
- **Faster uploads:** on a Mac, select **Allow faster uploads** once. Files then use the OP-XY's file transfer connection,
  which is about four times faster. The website asks for the same permission when you add or replace a firmware.
- **On or off:** a pack that is off stays on the OP-XY, and you can turn it on again.
- **Delete** deletes a pack at the next start. **Keep** undoes that.

Changes for the next start are orange. The OP-XY holds up to 24 packs. This includes packs that are off and packs that
wait for import. The page tells you when the OP-XY is full.

## Mods

This page shows the mods that Open-XY loads from separate files (`.xymod`), for all your Open-XY builds
([builds with loadable mods](open-xy.md#builds-with-loadable-mods)). The website has no mods to download. Use your own
files.

The page shows only while the firmware under **Startup** is an Open-XY build that can load mods. At other times, your mods
and their settings don't change. If you added the build before XY Forever recorded this, the page shows when you have mods.

- **Add mods:** drop one or more `.xymod` files on the page, or select them. The website checks each file and sends it, and
  the mod is on. If the website can't use a file, it shows the reason and adds the others. If you already have the mod, the
  new file replaces it.
- **All, On only, Synths, Drums, Samplers, Effects, Players, Extensions** select what the list shows. The list is in order
  of kind, then name. If you turn off a mod under On only, it stays in the list until you select another kind.
- **On or off** applies the next time Open-XY starts, and is orange until then. The change is also on the OP-XY's
  [changes](menu.md#changes) page. There you can undo it, or apply it and stay in the menu.
- **Delete** (the bin) asks first. It then turns the mod off and deletes its file immediately. It also works for a damaged
  file. If you add the mod again, the projects that use it find it.

If a mod is on but Open-XY didn't load it at its last start, the page shows the reason. For example, there may not be
enough memory for it with the other mods. The reason disappears after you replace the file or change the cause.

If Open-XY doesn't finish two starts, its next start loads no mods. If it crashes twice with mods on, it keeps all mods
off. The page tells you this. Turn off the mods that may cause it, then select **Let mods load again**.

If a newer Open-XY wrote the mod settings, you can't change or delete mods here. Mods that you add stay off.

### Old mod files

An Open-XY that you installed before XY Forever may leave the presets, screens, and samples of its mods. If no firmware in
your library uses them, a line at the bottom of the page offers to delete them.

This deletes only files that are exactly as Open-XY published them. Files that you changed or added stay, and so do your
sound packs. If you have a custom firmware in the library, the page doesn't offer this, because that firmware starts with
the files as they are.

## Settings

This page has the same settings as the OP-XY's own Settings pages, with the same names, and a short text for each value. A
new value applies immediately, and the OP-XY saves it automatically. If you change a setting on the OP-XY, the page shows
that too.

- **USB → USB mode → MTP** turns serial off, so the website asks first. After that, the website can't connect until you
  select **MTP + serial** or **serial** on the OP-XY itself.
- With **serial**, you can still upload files, but uploads are slower.

## Files

You can open the OP-XY's two storages:

- **system:** XY Forever, your firmware library, and the content
- **user:** your projects, samples, and presets

You can download, upload, copy, rename, move, and delete files, and make folders. The page asks before it deletes a file.
You can delete a folder only if it is empty.

You can't change `bootloader.dev` or the `upgrade/` folder on the system storage. Folders on the system storage can be at
most six levels deep. If you select files to upload and one has a protected name in that folder, the page sends none of
the files.

While the XY Forever menu is open, MTP apps such as OpenMTP also show both storages. For this, set **Settings → USB → USB
mode** to **MTP + serial** or **MTP**.
