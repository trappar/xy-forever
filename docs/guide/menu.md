# The XY Forever menu

[← XY Forever](../../README.md)

## Opening it

- **Plain power-on:** your startup firmware starts, at close to stock speed. If a change you made isn't in place
  yet (after a power cut, say), a progress screen finishes it first.
- **Power on holding ▶ (PLAY):** the menu opens. Let go once you see it.
- If the startup firmware is missing or fails its checks, the menu opens by itself and says why.

To have the menu at every power-on, set **Settings → start-up → menu at power-on** to **always**.

## Keys and knobs

The menu works like the OP-XY's own screens. Each page labels what the four buttons under the screen do.

| Control | Home | Other pages |
|---|---|---|
| Knob turn | Knob 1 moves through the rows. | Knob *n* turns column *n*: a list moves, a value changes. |
| Knob push | Knob 1 opens the row. | On a list: goes in (Firmware: picks the startup firmware). On a value: the next value. |
| m1 (first button under the screen) | | Back. |
| m4 (last button) | Boots. With SHIFT: applies the changes without booting. | Firmware and Content: marks the selected item for deletion. Changes: undoes a change. |

## Home

One row per part of your setup, with its value: **firmware** (the startup firmware), **content** (packs on),
**mods** (Open-XY's mods on; only while the startup firmware can load them), **changes** (only while there are any) and
**settings**. An orange dot after a row means the next boot changes something there.

After power-on, home may say **checking storage, one moment** until it knows your packs. Once the firmware row has its value, you can
boot anyway. After a power cut or a file transfer the check can take up to about 20 seconds; the screen shows it before
the menu opens or your firmware starts.

With no startup firmware chosen, the firmware row says **choose a firmware**: turn knob 2 on it to pick one. Until you
do, m4 starts nothing and a plain power-on opens the menu. The first firmware you add to an OP-XY that has none is
chosen for you.

Nothing asks for confirmation: a change is saved at once and can be undone until it is applied.
**m4** boots, applying any changes first; so does the next start. **SHIFT + m4** only applies them. Only uninstall asks you to hold m4.

The battery is in the top right corner of every page: how full it is in six steps, a bolt while it charges, red when it
is low. **USB** and **MTP** show left of it while a computer uses them, then **shift** while you hold SHIFT. Home shows none
of them while it checks storage. If a page says **powering your computer: replug USB**, the OP-XY is charging your computer
and emptying its own battery. The menu corrects that by itself once nothing uses USB, up to 3 times; USB goes away for a
moment each time. If the line stays, unplug the USB cable and plug it in again. The screen saver says it too.

The light on the side is the OS's: orange while charging, green from 90% or when not charging, red below 15%.

## Firmware

The firmware in your library, one per row. A check mark (✓) marks the startup firmware: the one the OP-XY starts at
power-on. A dot marks what the next boot changes: a new startup firmware, one to **install** or to **delete**. One that
can't start is grey and says **can't boot**. The header shows the size of the selected firmware itself, without the
factory files that versions share.

- **Knob 1** moves through the list; its push picks the selected firmware as the startup firmware.
- **Knob 2** picks too, turned or pushed. On Home, knob 2 on the firmware row steps through them.
- **m4** marks the selected firmware for deletion; the next boot deletes it and frees its space. m4 again keeps it.
  On builds with stock recovery, the installed OP-XY 1.2.1 entry stays available for recovery.
  Pick a new startup firmware if you delete the current one. Otherwise the OP-XY opens the menu on startup.
  You can't pick a firmware marked for deletion. Deleting a version frees the content only that version used.

A pick is saved at once; the OP-XY switches to it at the next boot.

Add an official firmware on the [website](website.md#firmware), which unpacks it at once, or copy its `.tfw` to
`xy-forever/inbox/` on the system storage. A copied file is queued: you can pick it before it unpacks, and the OP-XY
installs it at the next start, even if you keep your current startup choice. It removes each upload after installation.

XY Forever shares identical factory files across versions. Switching versions changes only the factory files
that differ. Open-XY builds get their own content. A bare `.ldr` starts with the content already in place.

XY Forever leaves the bootloader and companion chips alone. If a newer firmware needs changes to those chips,
it might not work. Power on holding PLAY and pick another version.

## Content

Your sound packs, each on or off. Packs are shared by every firmware. The header shows the free space after the next
boot, in orange when the packs to unpack won't fit.

- **Knob 1** moves through the packs; its push opens a pack's page (size, version, author).
- **Knob 2** turns the selected pack on (clockwise) or off (anticlockwise); a push flips it.
- **SHIFT + m3** turns every pack on, or off if they all are.
- **m4** marks the selected pack for deletion, packs installed without XY Forever too; m4 again keeps it. The next
  boot deletes it.

To add a pack, use the [website](website.md#content), or copy its `.tfw` file into `xy-forever/inbox/` on the OP-XY.
The OP-XY holds up to 24 packs, those in the inbox included.
Turning a pack off never deletes it.

## Mods

The mods Open-XY loads from files of their own ([`.xymod`](open-xy.md#builds-with-loadable-mods)), each on or off, by
kind: **all**, **on only**, **synths**, **drums**, **samplers**, **effects**, **players** or **extensions**. The row is
on home only while the startup firmware is an Open-XY build that can load them; your mods and their settings stay as they
are meanwhile. For a build added before XY Forever noted that, the row shows once you have mods.

- **Knob 1** picks the kind; its push opens that kind's own page. The page opens again on the kind you left.
- **Knob 2** moves through the mods; its push opens a mod's page (kind, size, version).
- **Knob 3** turns the selected mod on (clockwise) or off (anticlockwise); a push flips it.
- **SHIFT + m3** turns every mod listed on, or off if they all are. It leaves the other kinds alone.

On a kind's own page, the mods are on knob 1 and their switches on knob 2. A mod you turn off under **on only** stays
listed until you pick another kind.

A switch waits for the next boot, as a pack's does: until then the mod has an orange dot, its kind too, and a row on
**changes**, where you can undo it; turning the mod back does the same. If the startup firmware can't load mods, the
switch waits until one that can starts.

A mod that is on but wasn't loaded the last time Open-XY started says **didn't load**, and a damaged or misnamed file
says **bad file**; the mod's page says why. A bad file can't be turned on.

After two starts it didn't finish, Open-XY starts once without mods; after two crashes with mods on, it keeps every mod
off. The page says so, and mods that are on say **kept off**. Turn off any mod you suspect, then let the rest load again on the
[website](website.md#mods).

To add or delete mods, use the [website](website.md#mods); you can also copy files into `open-xy/modules/` on the OP-XY.
The menu never deletes one. If a newer Open-XY wrote the mod settings, the page shows them but changes nothing.

## Changes

Lists what the next boot will change: the firmware to switch to, packs to turn on, off or delete, mods to turn on or
off. **m4** on a row undoes that change. Mods are listed only while the startup firmware is an Open-XY. If a boot was stopped part way, only what's left is listed.

## Booting and progress

When there are changes, m4 shows a progress screen naming each step before the firmware starts. **STOP** (or m1)
stops and stays in the menu; what's done stays done, and the next start goes on from there. A power cut is handled the same way.

Hold **SHIFT** and m4 reads **apply** when there is something to do: it makes the same changes, then returns to Home.
The next boot starts straight away.

If the packs to unpack won't fit, m4 refuses and says how much space is missing: turn a pack off or delete one first.

## Settings

Each setting's page lists its values and what each does. A value applies at once and is saved by itself; nothing
restarts. The same settings can be changed from the website's [Settings page](website.md#settings) and with
`xyf settings`; a change made there shows here at once.

With **workspaces** on, switching firmware puts the current workspace (`projects/workspace.xy`, `workspace.oxy`
and `workspace@players.oxy`) aside and brings back the one the other firmware last used, so stock and Open-XY
never open each other's workspace. A firmware with none set aside yet starts with a fresh one. Your saved
projects are shared by every firmware.

| Setting | Values |
|---|---|
| start-up → menu at power-on | **play held** (default) or always |
| start-up → workspaces | **on** (default): each firmware reopens the project you left it on; off: every firmware opens the same project |
| USB → USB mode | **MTP + serial** (default), MTP or serial |
| USB → ask before control | **off** (default): any computer controls it at once; on: a computer's first command asks you to allow it (m4) or not (m1), until you unplug or restart |
| screen → screen saver | **1** (default), 2, 5 or 10 minutes idle, or off |
| about | versions, and **uninstall** ([troubleshooting](troubleshooting.md#uninstall)) |
