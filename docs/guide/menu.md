# The XY Forever menu

[← XY Forever](../../README.md)

## Open the menu

- **Turn on the OP-XY without a key:** your startup firmware starts, at close to stock speed. If a change is not
  complete, for example after a power cut, a progress screen completes it first.
- **Hold ▶ (PLAY) while you turn on the OP-XY:** the menu opens. Release PLAY when you see the menu.
- **If the startup firmware is missing or fails its checks,** the menu opens automatically and shows the reason.

To open the menu at every power-on, set **Settings → start-up → menu at power-on** to **always**.

## Keys and knobs

The menu works like the OP-XY's own screens. Each page shows what the four buttons below the screen do.

| Control | Home | Other pages |
|---|---|---|
| Turn a knob | Knob 1 moves through the rows. | Knob *n* changes column *n*: it moves through a list, or changes a value. |
| Push a knob | Knob 1 opens the row. | On a list, it opens the item. On Firmware, it selects the startup firmware. On a value, it shows the next value. |
| m1 (first button below the screen) | | Go back. |
| m4 (last button) | Start the firmware. With SHIFT: apply the changes and stay in the menu. | On Firmware and Content, mark the item for deletion. On Changes, undo a change. |

## Home

Home has one row for each part of your setup:

- **firmware:** the startup firmware.
- **content:** how many sound packs are on.
- **mods:** how many of Open-XY's mods are on. This row shows only while the startup firmware can load mods.
- **changes:** the changes that wait for the next start. This row shows only if there are changes.
- **settings**

An orange dot after a row means that the next start changes something there.

After power-on, Home may show **checking storage** until it knows your packs. When the firmware row shows its value, you
can start the firmware. After a power cut or a file transfer, the check can take up to about 20 seconds. The screen shows
the check before the menu opens or your firmware starts.

If there is no startup firmware, the firmware row shows **select a firmware**. Turn knob 2 on that row to select one.
Until you select one, m4 starts nothing, and the menu opens at each power-on. If your OP-XY has no firmware, the first one
that you add becomes the startup firmware.

The menu saves each change immediately and doesn't ask you to confirm it. You can undo a change until the OP-XY applies
it. Only uninstall asks you to hold m4.

- **m4** applies the changes, then starts the firmware. The next power-on does the same.
- **SHIFT + m4** only applies the changes.

### Battery and USB

The battery is in the top right corner of every page. It shows the charge in six steps, and a bolt while it charges. It
is red when the charge is low.

To the left of the battery, **USB** and **MTP** show while a computer uses them. **shift** shows while you hold SHIFT.
Home shows none of these while it checks storage.

If a page shows **powering your computer: replug USB**, the OP-XY charges your computer and uses its own battery to do
it. The menu corrects this automatically when nothing uses USB, up to 3 times. USB disconnects for a moment each time. If
the message stays, disconnect the USB cable and connect it again. The screen saver shows the message too.

The OS controls the light on the side. It is orange while the battery charges. It is green from 90% or when the battery
doesn't charge, and red below 15%.

## Firmware

This page shows the firmware in your library, one for each row.

- A check mark (✓) shows the startup firmware.
- A dot shows what the next start changes: a new startup firmware, a firmware to **install**, or a firmware to
  **delete**.
- A firmware that can't start is grey and shows **can't boot**.

| Control | What it does |
|---|---|
| Knob 1 | Turn it to move through the list. Push it to select the startup firmware. |
| Knob 2 | Turn it or push it to select the startup firmware. On Home, knob 2 on the firmware row does the same. |
| m4 | Mark the firmware for deletion. Press m4 again to keep it. |

The menu saves your selection immediately. The OP-XY changes to that firmware at the next start.

### Delete a firmware

The next start deletes the marked firmware and frees its space. It also deletes the content that only that firmware used.

- You can't select a firmware that is marked for deletion.
- If you delete the startup firmware, select a new one. If you don't, the OP-XY opens the menu at power-on.
- On builds with stock recovery, the installed OP-XY 1.2.1 entry stays available for recovery.

### Add a firmware

Add an official firmware on the [website](website.md#firmware), which unpacks it immediately. You can also copy its `.tfw`
to `xy-forever/inbox/` on the system storage. The OP-XY then installs it at the next start, even if you keep your current
startup firmware. You can select it before the OP-XY unpacks it. The OP-XY deletes the `.tfw` after the installation.

XY Forever shares identical factory files between versions. When you change the version, it changes only the factory files
that are different. Open-XY builds get their own content. A bare `.ldr` starts with the content that is already there.

XY Forever doesn't change the bootloader or the companion chips. If a newer firmware needs changes to those chips, it
might not work. In that case, hold PLAY while you turn on the OP-XY, and select another version.

## Content

This page shows your sound packs, each on or off. All firmware shares the packs. The header shows the free space after the
next start. It is orange when there isn't enough space to unpack the packs.

| Control | What it does |
|---|---|
| Knob 1 | Turn it to move through the packs. Push it to open a pack's page (size, version, author). |
| Knob 2 | Turn it clockwise to turn the pack on, or counterclockwise to turn it off. Push it to change between on and off. |
| SHIFT + m3 | Turn all packs on. If all packs are on, turn them all off. |
| m4 | Mark the pack for deletion. Press m4 again to keep it. The next start deletes it. |

You can also delete packs that were installed without XY Forever.

To add a pack, use the [website](website.md#content), or copy its `.tfw` file to `xy-forever/inbox/` on the OP-XY. The
OP-XY holds up to 24 packs, and this includes the packs in the inbox. A pack that is off stays on the OP-XY.

## Mods

This page shows the mods that Open-XY loads from separate files ([`.xymod`](open-xy.md#builds-with-loadable-mods)), each
on or off. Home shows the **mods** row only while the startup firmware is an Open-XY build that can load mods. At other
times, your mods and their settings don't change. If you added the build before XY Forever recorded this, the row shows
when you have mods.

You can show the mods by kind: **all**, **on only**, **synths**, **drums**, **samplers**, **effects**, **players**, or
**extensions**.

| Control | What it does |
|---|---|
| Knob 1 | Turn it to select the kind. Push it to open that kind's page. The menu remembers the kind. |
| Knob 2 | Turn it to move through the mods. Push it to open a mod's page (kind, version). |
| Knob 3 | Turn it clockwise to turn the mod on, or counterclockwise to turn it off. Push it to change between on and off. |
| SHIFT + m3 | Turn all mods in the list on. If they are all on, turn them all off. Other kinds don't change. |

On a kind's own page, knob 1 moves through the mods and knob 2 turns them on or off. If you turn off a mod under **on
only**, it stays in the list until you select another kind.

The change waits for the next start. Until then, the mod and its kind have an orange dot, and the change is on the
**changes** page. To undo it, use that page or turn the mod back. If the startup firmware can't load mods, the change
waits until a firmware that can load mods starts.

### Mods with a problem

- **didn't load:** the mod is on, but Open-XY didn't load it at its last start. The mod's page shows the reason.
- **bad file:** the file is damaged or has the wrong name. The mod's page shows the reason. You can't turn this mod on.
- **kept off:** Open-XY keeps the mod off after a crash. The page tells you this.

If Open-XY doesn't finish two starts, its next start loads no mods. If it crashes twice with mods on, it keeps all mods
off. Turn off the mods that may cause this. Then let the other mods load again on the [website](website.md#mods).

To add or delete mods, use the [website](website.md#mods). You can also copy files to `open-xy/modules/` on the OP-XY. The
menu never deletes a mod. If a newer Open-XY wrote the mod settings, the page shows them, but you can't change them there.

## Changes

This page shows what the next start will change:

- the firmware to change to
- the packs to turn on, turn off, or delete
- the mods to turn on or off, only while the startup firmware is an Open-XY build

Press **m4** on a row to undo that change. If a start was stopped before the end, the page shows only the changes that
remain.

## Start and progress

If there are changes, m4 shows a progress screen with the name of each step. Then the firmware starts.

To stop, press **STOP** or m1. The menu stays open. Completed steps stay completed, and the next start continues from
there. The same occurs after a power cut.

If there are changes, m4 shows **apply** while you hold **SHIFT**. It makes the same changes, then goes back to Home. The
next start then has nothing to change.

If there isn't enough space to unpack the packs, m4 doesn't start the firmware. It shows how much space is missing. Turn a
pack off or delete one first.

## Settings

Each setting's page shows its values and what each value does. A new value applies immediately, and the OP-XY saves it
automatically. Nothing restarts. You can change the same settings on the website's [Settings page](website.md#settings)
and with `xyf settings`. The menu shows those changes immediately.

| Setting | Values |
|---|---|
| start-up → menu at power-on | **play held** (default) or always |
| start-up → workspaces | **on** (default): each firmware opens the project that you last used with it. off: all firmware opens the same project |
| USB → USB mode | **MTP + serial** (default), MTP, or serial |
| USB → ask before control | **off** (default): any computer can control the OP-XY immediately. on: the first command from a computer asks you to allow it (m4) or not (m1). This applies until you disconnect or restart |
| screen → screen saver | **1** (default), 2, 5, or 10 minutes without use, or off |
| about | versions, and **uninstall** ([troubleshooting](troubleshooting.md#uninstall)) |

### Workspaces

A workspace is the project that is open on your OP-XY: `projects/workspace.xy`, `workspace.oxy`, and
`workspace@players.oxy`. If **workspaces** is on and you change the firmware, XY Forever saves the current workspace. It
then restores the workspace that the other firmware last used. Stock and Open-XY never open each other's workspace.

If a firmware has no saved workspace, it starts with a new one. All firmware shares your saved projects.
