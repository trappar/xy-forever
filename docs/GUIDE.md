# XY Forever user guide

This guide describes the XY Forever source preview, which has been tested on one
device. See the [serial protocol reference](PROTOCOL.md) for the current protocol.

## What it is

XY Forever is a firmware and mod manager for the OP-XY. It runs when you power on,
before the OP-XY software starts. It keeps a library of firmware files on the device,
lets you pick which one starts, and lets you turn open-xy mods on and off, building
the mod firmware on the device itself.

What it keeps intact:

- **The real bootloader.** It stays at version 1.2.1 and is never written. Holding COM
  at power-on still opens the stock recovery menu.
- **The 1.2.5 bootloader.** It is never installed.
- **The companion chips** (keyboard and Bluetooth). XY Forever does not program them yet.
- **The file `bootloader.dev`**, which keeps the stock dev menu working. Nothing in
  XY Forever can delete it.
- **The stock updater inbox** in `/upgrade/`. XY Forever can read it for stock setup.

## Getting into the menu

- **Plain power-on:** the default firmware starts, close to stock speed, writing nothing
  (Settings, Menu at power-on, can open the menu instead). When what you saved is not in
  place yet (a mod flipped and never applied, a power cut, the first start after an
  install), the progress screen finishes it first, then the firmware starts.
- **Power on holding PLAY:** the XY Forever menu opens. Let go of PLAY once you see it.
- If the default firmware is missing or fails its checks, the menu opens by itself and
  says why, for example "Default opxy-125: file missing" or "content not installed".
- With no bootable firmware at all, "No firmware found" shows one row: About.
- The first start after installing opens the menu, PLAY held or not, and sets XY Forever up there:
  it checks your OP-XY's own OS 1.2.1, adds it to the library with its content list, reads the
  add-ons on the device and saves the OS as the base. Then it asks what power-on does (Menu at
  power-on: PLAY held, or Always) and stays in the menu. Until it has asked, every start opens the
  menu and finishes the setup, also after a power cut. If the OS file is missing or not official
  1.2.1, the menu says so: reinstall official OS 1.2.1, then start again.

## Keys and knobs

| Control | What it does |
|---|---|
| − / + | Move up and down. Hold to repeat (after 0.4 s, then every 0.08 s). |
| Any of the four knobs | Turn to move (clockwise moves down; Settings can reverse it). Push to select, as PLAY; on Mods and Content, knob 1's push opens the item's page. |
| PLAY | Select the row. |
| STOP | Back. |
| SHIFT + PLAY | The second action of a row, where there is one (shown in the hint line). |
| TRACK 1 to 4 | Jump to the first three rows and Settings. |

The bottom line of each screen lists the keys that work there.

## The home menu

Six rows, top to bottom: the first row (Continue), Boot without mods, Mods, Content, Changes,
Settings. Nothing asks for confirmation: a change takes effect as soon as it can.

### The first row (Continue)

It shows what PLAY will boot. Usually that is the default firmware's name. Once you
have used the Mods page, it reads like "Open-XY - 3 mods - 1.2.1", or the stock
firmware's name when all mods are off or in safe mode. In safe mode "(safe mode)" follows:
the stock firmware boots and your mods are kept (below).

With nothing to change (the Changes row reads "No changes"), PLAY boots. Otherwise PLAY
applies the changes first (below).

PLAY refuses to start, and the bottom line says why, when the next boot cannot work. Nothing
starts and nothing changes:

- **The mods cannot be built**, for example "Too big for the mods memory: turn some mods
  off." The same line shows while the row is selected. In safe mode the stock firmware boots,
  so only Restore Open-XY is refused.
- **The packs to unpack do not fit**: "Too little space for the packs: 120.0 MiB short."
  Every boot that applies changes is refused, safe mode included. Turn a pack off, or delete
  one, first.

### Boot without mods (safe mode)

With mods saved, PLAY puts the official content back, makes the stock firmware the
default and boots it. Your mod setup is kept. With
no mods saved the row is grey and PLAY says why.

In safe mode the row reads "Restore Open-XY (3 mods)". PLAY puts your mod firmware's
content back, makes it the default and boots it. If the saved build is no longer
intact, or you changed mods in safe mode, it builds first.

Safe mode lasts until Restore Open-XY. Turning a mod on or off, or changing Mod memory,
saves the change and stays in safe mode: the Changes row lists it, and it is built at
Restore. The first row keeps booting the stock firmware. Content packs stay on in safe
mode, and pack changes apply at the next boot as usual.

Both show the progress screen (below) and never open the Mods page.

### Mods

This page lists the open-xy mod packages on the device. It needs packages sent from a
computer first (see `mods push` below, and [MODS-DEV.md](MODS-DEV.md): `xyf dev`). It shows
"Reading mod packages..." while it reads them, and "No mod packages on this OP-XY."
if there are none.

The title bar shows the filter and how many of the mods it shows are on, for example
"Mods - Synths 3/57", then the package set's profile and version. Under it:

- **The memory meter:** a bar along the title bar's edge, and the line under it:
  "Memory N of M KiB, K free" ("S shared" instead: shared services, counted once). M is 2032, or 4080 with
  Mod memory at 4 MiB. Over it the bar and text turn red ("K over"). An estimate from package sizes.
- **Status (same line, on the right):** for example "3 mods on: saved", or "All off:
  saving..." just after a change. When the choice cannot be built it shows why, in red: "Too large: turn something off", "Turn on at least one
  machine first.", "At most 64 machines in one build.", "At most 8 extensions in one
  build.". A message (reading, a result, an error) takes the whole line until you next
  turn a mod on or off.
- **Package rows:** a box, the name, the kind and the size. PLAY (or a knob push)
  turns it on or off. Rows are sorted by kind (synths, drums, samplers, effects,
  players, extensions), then by name. A thin line separates the kinds. Nine rows show.

Keys (the bottom line names the SHIFT ones):

- **- / +** or **turning a knob:** move. SHIFT + - / +: the first / last row.
- **SHIFT + turn any knob:** the filter, one step per click: All, Synths, Drums,
  Samplers, Effects, Players, Extensions, On only (clockwise: next; it wraps). Kinds
  with no packages are skipped.
- **SHIFT + PLAY** or **SHIFT + a knob push:** turns every mod the filter shows on, or
  off if they are all on already.
- **SHIFT + STOP:** allows a base firmware XY Forever does not recognise, for the next
  build ("Unknown mod bases allowed for the next build."); again: refused.

Turning a mod on or off is saved at once (a moment after your last change, in one
write). It is built when you next boot from the first row. A dot after a mod's name
means the next boot turns it on or off (it is on the Changes page). STOP goes back.

A mod's page (knob 1's push): on/off, RAM, the firmware it runs on, version and author. PLAY
turns it on or off, - / + shows the next one. A mod not made for the running firmware is grey and
cannot be turned on.

### Content

The sound packs: each one's name and on/off; the title bar shows the disk free after the next
boot. A `.tfw` copied to `xy-forever/inbox/` shows its name a moment after the page opens. PLAY
turns a pack on or off, SHIFT+PLAY all of them, SHIFT+M4 deletes one (its space is freed at the
next boot). Knob 1's push opens a pack's page: on/off, size, runs on, version, author. The next
boot applies the changes; a pack the next boot changes is marked (accent).

### Changes

The row shows how many changes the next boot makes ("Changes: 3"), or "No changes". PLAY
opens the list: one row per change, with its new value on the right.

- **Firmware:** the new base firmware's name.
- **A sound pack deleted:** "delete".
- **A mod or a sound pack:** "on" or "off".
- **Mod memory:** "4 MiB" or "2 MiB".
- **Safe mode:** "on" or "off".

The list compares what is saved with what the last boot applied. If a boot stopped part
way (STOP, or a power cut), the list shows only what is still left to do.

PLAY on a row undoes that one change: the input goes back to what is applied and is saved
at once, and the bottom line says so ("Acid Rain stays off."). A firmware change is undone
from a computer. In safe mode, mod changes wait for Restore Open-XY (the bottom line says
so). STOP goes back. The Mod memory row on the Settings page is marked while it has a change.

### Converging before boot

Every action that boots (the first row, the safe-mode row) runs only the steps that
differ, on a progress screen, then boots. The steps:

1. **Checking.** If the same mods were already built from the same packages and that
   build is still intact, it is reused and no build runs.
2. **Building.** The OP-XY assembles the mod firmware itself into a spare library
   slot ("Building: Linking", "Patching", and so on).
3. **Installing content.** The mod firmware's files are written into
   `/yaffs2/content/`. The original official files are saved first.
4. **Saving settings.** The choice is written to `config.json`, and the default is set.
5. The new firmware boots.

With all mods off it skips the build and puts the official content back. Content packs
turned on, off or deleted on the Content page are applied first, before the build.

STOP stops the running step at once (a pack import, the build) and the menu stays: "Stopped.
The next start goes on from here." What is done stays done. At the next start, held PLAY or
not, the OP-XY finishes the changes first. An import or a build goes on from where it
stopped, and a power cut is handled the same way. From "Adding to the library" on, the
footer says "Almost done: STOP stops at the end": STOP there lets the changes finish, then
the menu stays and nothing boots.

### After a failure or a power cut

- A failed build leaves the old setup as it was. The Mods page says "Build failed:"
  and a reason.
- "Installing content failed: Continue again repairs it." Do that (or Boot without
  mods or Restore Open-XY again, as it says): the same install repairs it.
- After a power cut while content was being changed, nothing boots until it is
  repaired. The menu opens and says "content needs repair". Do the same again. If the line says "Source missing. PLAY on the first row
  undoes: ...", PLAY on the first row puts that entry back. The repair path was tested
  in the simulator; on a real power cut it is not verified.
- "Saving the settings failed: the previous setup is kept."

### Going back to stock

- To boot stock and keep your mods for later: Boot without mods.
- To leave mods for good: turn all mods off, then PLAY on the first row.
- To remove XY Forever, see [Uninstall in the web app](../web/README.md#uninstall).
- The last resort: hold COM at power-on to reach the stock recovery menu, and
  reinstall official 1.2.1 from there.

### Settings

PLAY opens a row. A picked value applies at once and saves itself a moment after your last change, without
leaving the page; never a restart.

- **Mod memory:** "2 MiB" or "4 MiB (experimental)", saved at once and built when you boot, like
  the mods. "Not available with these mod packages": the set has no 4 MiB layout.
- **Menu at power-on:** "PLAY held" (default) or "Always" (the menu opens at every power-on).
- **USB mode:** "MTP + Serial" (default), "MTP" or "Serial". The computer always sees both; "MTP" turns
  serial off (the host tool and web app say so until you change it back here), "Serial" turns MTP off.
- **Ask before USB control:** "On" (default): a computer's first command asks; PLAY allows it until you
  unplug or restart, STOP refuses it. MTP never asks.
- **About:** the version, the real bootloader (1.2.1, never updated), how to open the menu.

A settings file from a newer XY Forever reads as the defaults and is kept unchanged.

## The host tool: `uv run xyf-host`

Connect over USB with XY Forever running, then `uv run xyf-host --help`: every command, with an example
(`uv run xyf-host COMMAND --help`: its flags). Boot-changing commands are dry runs without their `--yes-…`
flag. File commands can change `user/` and most of the drive.

`mods set` saves the mods the OP-XY runs, as turning them on in the Mods page does: the OP-XY
checks that it can build them and keeps them, or says why not, and builds them the next time it
starts; `mods set` with no mods turns them all off. Boot without mods stays on the device. For
developers, `mods apply` only builds into library entry `mods-a` or `mods-b` (`--memory expanded`:
the 4 MiB layout; `mods cancel` stops it); making it the default boots it until the next plain power-on.

`--sim HOST:PORT,CONTROL` talks to the device simulator (`mise run sim`: `--sim 127.0.0.1:7341,7342`, its USB endpoint and control port) instead of the USB port.

## Planned (not in this build)

- Safe mode by itself when a firmware fails at start-up.
- Choosing which base firmware a mod build uses.
- Companion chip updates (keyboard and Bluetooth), from official update files.
