# The XY Forever menu

[← XY Forever](../../README.md)

## Opening it

- **Plain power-on:** the XY Forever logo shows, and your startup firmware starts, at close to stock speed. If a change you
  made isn't in place yet (after a power cut, say), a progress screen finishes it first.
- **Power on holding ▶ (PLAY):** the menu opens. Let go once you see it.
- If the startup firmware is missing or fails its checks, the menu opens by itself and says why.

To have the menu at every power-on, set **Settings → menu at power-on** to **always**.

## The tutorial

The tutorial teaches XY Forever on your computer, in eight steps, while you use the knobs and buttons of your OP-XY. It
opens after the first setup. Later, start it on the website ([Settings](website.md#settings)), or on the OP-XY with
**Device → tutorial**: connect the USB cable and open `xy-forever.trappar.com/tutorial` in Chrome or Edge. If the website
is open and connected already, it goes to the tutorial by itself.

You practice on examples, so your own setup stays as it is, and nothing boots. To end it, press **STOP** twice.

## Keys and knobs

The four buttons under the screen do the same kind of thing on every page, and the screen labels what each one does now.

| Control | What it does |
|---|---|
| Dark grey knob | Moves through the rows. On Mods it picks what is listed, and the mid grey knob moves through the mods. |
| Mid grey knob | Changes the value with the dark fill: the startup firmware on Home, the selected setting on Settings. |
| Pushing a knob | Home: the dark grey knob opens the row. Lists: the knob that moves through them does what **m3** does. |
| m1 | Back. On Home: **review**, the list of what the next boot changes, while there is something. |
| m2 | Deletes, or undoes. |
| m3 | Switches: on or off, or the startup firmware. |
| m4 | Boots, from any page. On Firmware it can boot another firmware once; on Mods it can resume paused mods. |

Hold **SHIFT** and the labels show what the buttons do with it; a knob then moves six rows at a time.

**Orange** is what the next boot changes. **Red** is what gets deleted, or what is wrong. A box at the bottom of the page says
what is going on, or why something can't be done.

## Home

One row per part of your setup, with its value: **firmware** (the startup firmware), **sound packs** and **mods** (how many are
on; mods only while the startup firmware can load them), then **device** and **settings**.

After power-on, Home may say **checking storage, one moment** until it knows your packs. Once the firmware row has its value, you can
boot anyway. After a power cut or a file transfer the check can take up to about 20 seconds; the screen shows it before
the menu opens or your firmware starts.

With no startup firmware chosen, the firmware row says **choose one**: turn the mid grey knob on it to pick one. Until you
do, m4 starts nothing (but for [boot once](#firmware)) and a plain power-on opens the menu. The first firmware you add to an OP-XY that has none is
chosen for you.

Nothing asks for confirmation: a change is saved at once and can be undone until it is applied.
**m4** boots, applying any changes first; so does the next start. **SHIFT + m4** only applies them. Only uninstall asks you to
hold a button.

The battery is in the top right corner of every page: how full it is in six steps, a bolt while it charges, red when it
is low. **USB** and **MTP** show left of it while a computer uses them, then **SHIFT** while you hold it. Home shows none
of them while it checks storage. If a page says **The OP-XY is charging your computer: replug USB**, that empties its own battery. The menu corrects that by itself once nothing uses USB, up to 3 times; USB goes away for a
moment each time. If the line stays, unplug the USB cable and plug it in again. The screen saver says it too.

The light on the side is the OS's: orange while charging, green from 90% or when not charging, red below 15%.

## Firmware

The firmware in your library, one per row. The filled circle is the startup firmware: the one the OP-XY starts at
power-on. One that can't start is red, with an exclamation mark. The size on the right is the firmware's own, without the
factory files that versions share.

- The **dark grey knob** moves through the list; **m3**, or a push on the dark grey knob, makes the selected firmware the startup firmware.
  On Home, the mid grey knob on the firmware row steps through them.
- **m2** marks the selected firmware for deletion; the next boot deletes it and frees its space. m2 again keeps it.
  On builds with stock recovery, the installed OP-XY 1.2.1 entry stays available for recovery.
  If you delete the startup firmware, choose another: until then m4 only starts a firmware once (SHIFT + m4 still applies your
  changes), and the OP-XY opens the menu on startup.
  You can't pick a firmware marked for deletion. Deleting a version frees the content only that version used.
- **m4** boots the startup firmware. On any other one it says **boot once**: the OP-XY starts that firmware this one time,
  and the next power-on starts your startup firmware again. Changes you made are applied first.

A pick is saved at once; the OP-XY switches to it at the next boot.

Add an official firmware on the [website](website.md#firmware), which unpacks it at once, or copy its `.tfw` to
`xy-forever/inbox/` on the system storage. A copied file is queued: it says **installs at the next boot**. You can pick
it before it unpacks, and the OP-XY installs it at the next start, even if you keep your current startup choice. It removes each upload after installation.

XY Forever shares identical factory files across versions. Switching versions changes only the factory files
that differ. Open-XY builds get their own content. A bare `.ldr` starts with the content already in place.

XY Forever leaves the bootloader and the keyboard's chip alone. If a newer firmware needs changes to those,
it might not work. Power on holding PLAY and pick another version.

## Sound packs

Your sound packs, each on or off. Packs are shared by every firmware. The top of the page shows the free space after the next
boot, in red when the packs to unpack won't fit.

- The **dark grey knob** moves through the packs; **m3**, or a push on the dark grey knob, turns the selected one on or off.
- **SHIFT + m3** turns every pack on, or off if they all are.
- **m2** marks the selected pack for deletion, packs installed without XY Forever too; m2 again keeps it. The next
  boot deletes it.

To add a pack, use the [website](website.md#sound-packs), or copy its `.tfw` file into `xy-forever/inbox/` on the OP-XY.
The page lists up to 256 packs, those in the inbox included.
Turning a pack off never deletes it.

## Mods

The mods Open-XY loads from files of their own ([`.xymod`](open-xy.md#builds-with-loadable-mods)), each on or off, by
kind: **all**, **on only**, **off only**, **synths**, **drums**, **samplers**, **effects**, **players** or
**extensions**. The row is on Home only while the startup firmware is an Open-XY build that can load them; your mods and their
settings stay as they are meanwhile. For a build added before XY Forever noted that, the row shows once you have mods.

- The **dark grey knob** picks what is listed. The page opens again on the one you left.
- The **mid grey knob** moves through the mods. The right side shows the selected mod: its kind, version, size and description.
- When **push knob 3 for guide** appears below the description, push the third knob from the left to read the guide.
  Press **m1** or push the same knob again to return. If the mod has no guide, pushing knob 3 briefly shows
  **This mod has no guide.**
- **m2** deletes the selected mod at the next boot; until then **m2** again keeps it.
- **m3**, or a push on the mid grey knob, turns the selected mod on or off.
- **SHIFT + m3** turns every mod listed on, or off if they all are. It leaves the other kinds alone.

A mod you turn off under **on only**, or on under **off only**, stays listed until you pick another list.

A switch waits for the next boot, as a pack's does: until then the mod is orange and listed under **review**, where you can undo
it; turning the mod back does the same. If the startup firmware can't load mods, the switch waits until one that can starts.

A mod that is on but wasn't loaded the last time Open-XY started is red, and so is one whose file is damaged or misnamed. Select
it and the box at the bottom says why. A bad file can't be turned on.

After two crashes with mods on, or two starts that didn't finish, Open-XY pauses your mods: it starts without them. Home
then says **paused**, and the page says why. Turn off any mod you suspect, then press **m4** (**resume**): the others load
again at the next boot. The [website](website.md#mods) can do this too.

Deleting a mod turns it off and removes its file. Its options stay, and so does the number your projects know it by: they find
it again if you add it back. If you put another file in its place before the boot, that file stays.

To add mods, use the [website](website.md#mods); you can also copy files into `open-xy/modules/` on the OP-XY.
If a newer Open-XY wrote the mod settings, the page shows them but changes nothing.

## Review

**m1** on Home, while the next boot changes something. It lists the firmware to switch to, firmware and packs to delete, packs
and mods to delete, turn on or turn off. **m2** undoes the selected change, **m3** all of them; the page then says that nothing changes. Mods are listed only while the startup firmware
is an Open-XY. If a boot was stopped part way, only what's left is listed.

## Booting and progress

When there are changes, m4 shows a progress screen naming each step before the firmware starts. **STOP** (or m1)
stops and stays in the menu; what's done stays done, and the next start goes on from there. A power cut is handled the same way.

Hold **SHIFT** and m4 reads **apply** when there is something to do: it makes the same changes, then returns to Home.
The next boot starts straight away.

If the packs to unpack won't fit, m4 refuses and says how much space is missing: turn a pack off or delete one first.

## Device

Pick a row with the dark grey knob, then push it or press **m3** to open it.

| Row | What it opens |
|---|---|
| bluetooth | the [Bluetooth versions](#bluetooth); beside it, the one on your OP-XY |
| tutorial | the [tutorial](#the-tutorial) |
| about | this XY Forever's version |
| uninstall | removes XY Forever ([troubleshooting](troubleshooting.md#uninstall)) |

### Bluetooth

The OP-XY's Bluetooth chip has a version of its own. OP-XY 1.2.5 and 1.2.6 bring 1.0.2; 1.1.33 and 1.2.1 bring 1.0.1.
Starting another firmware doesn't change the chip.

When you add a firmware with a newer Bluetooth version than your OP-XY has, XY Forever asks whether to update it. Hold **m2** to
update, or press **m1** for not now: you can do it later here.

Open the row, pick a version, then hold **m2** until the bar is full. Keep the OP-XY on until it says that the version is
installed, about 15 seconds. If the installation stops halfway, the row says **install again**: do what its page says, then
hold m2 again.

XY Forever saves a Bluetooth version when you add a firmware that has one. If the page asks you to add a firmware that you
already have, you added it with an older XY Forever: add it again.

## Settings

The dark grey knob picks the setting, the mid grey knob changes its value; **m3** goes to the next one. The text beside the list says what the
selected value does. A change applies at once and is saved by itself; nothing restarts. The same settings
can be changed from the website's [Settings page](website.md#settings) and with `xyf settings`; a change made there shows here at once.

With **workspaces** on, switching firmware puts the current workspace (`projects/workspace.xy`, `workspace.oxy`
and `workspace@players.oxy`) aside and brings back the one the other firmware last used, so stock and Open-XY
never open each other's workspace. A firmware with none set aside yet starts with a fresh one. Your saved
projects are shared by every firmware.

| Setting | Values |
|---|---|
| menu at power-on | **play held** (default) or always |
| USB mode | **MTP + serial** (default), MTP or serial |
| ask before control | **off** (default): any computer controls it at once; on: a computer's first command asks you to allow it (m4) or not (m1), until you unplug or restart |
| screen saver | **1** (default), 2, 5 or 10 minutes idle, or off |
| workspaces | **on** (default): each firmware reopens the project you left it on; off: every firmware opens the same project |
