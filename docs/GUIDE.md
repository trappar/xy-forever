# XY Forever user guide

This guide describes the XY Forever source preview, tested on one device. See the [serial protocol reference](PROTOCOL.md) for the current protocol.

## What it is

XY Forever is a firmware and mod manager for the OP-XY. It runs when you power on,
before the OP-XY software starts. It keeps a library of firmware files on the device,
lets you pick which one starts, and lets you turn open-xy mods on and off, building
the mod firmware on the device itself.

**This release has mods off** (#393; loadable mods are planned as an Open-XY feature): no
Mods row, mods setting or safe boot. An OP-XY with mods saved starts its stock firmware with
official content and keeps them. The mod sections below are for builds with mods on.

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
  (settings, menu at power-on, can open the menu instead). When what you saved is not in
  place yet (a mod flipped and never applied, a power cut, the first start after an
  install), the progress screen finishes it first, then the firmware starts.
- **Power on holding PLAY:** the XY Forever menu opens. Let go of PLAY once you see it.
- If the default firmware is missing or fails its checks, the menu opens by itself and
  says why, for example "Default opxy-125: file missing" or "content not installed".
- The first start after installing opens the menu, PLAY held or not, and sets XY Forever up there:
  it checks your OP-XY's own OS 1.2.1, adds it to the library with its content list, reads the
  add-ons on the device and saves the OS as the base ("first start, step n of 4"), asking nothing, and
  stays in the menu (later: hold PLAY at power-on). Until it ends, every start opens the menu and
  finishes the setup, also after a power cut. The OS you ran before (Open-XY, say) is kept
  with its content and starts by default; knob 2 on Firmware picks OS 1.2.1.

## Keys and knobs

Every page works like the OP-XY's own screens (#187).

| Control | Home | The other pages |
|---|---|---|
| Knob turn | Knob 1 moves through the rows. | Knob n turns column n: a list moves, a value changes. |
| Knob push | Knob 1 opens the row. | On a list: goes in. On a value: the next value. |
| m1 (first button under the screen) | Nothing. | Back. |
| m4 (last button) | Boots. | On Content and Firmware: marks a pack or a firmware to delete. On Changes: undoes a change. |
| SHIFT + m4 | The safe boot, or restore mods. | |
| − / +, PLAY, STOP | Nothing. | Nothing. |

The pages label m1–m4 (with SHIFT held, its actions).

## The home menu

A row per part of the setup, with its value: firmware (the next boot's), content (packs on), mods (on, or "safe
mode"), changes (only while there are any, an orange count) and settings. An orange dot after a row's name means the next boot changes
something there. Nothing asks for confirmation: a change takes effect as soon as it can.

### Firmware

The base firmwares in the library, in two columns: firmware and "running" or "boots next". Knob 1's push opens a
firmware's page: boots next, version, status, content. Knob 2 picks the selected one: it boots next (m4), with its
own content. On home, knob 2 on the firmware row steps through them. Add-on compatibility per base comes with #188.
m4 marks the selected firmware "delete" (an orange dot, a Changes row): the next boot deletes it and frees its space;
m4 again keeps it. The one that runs or boots next, the default and OP-XY 1.2.1 stay; m4 says why.
A custom firmware added on the web app's Device page is listed by its name and picked like any other. XY Forever
starts it exactly as it is: while it is the picked one, no content packs, mods or content changes run (pack changes
wait for another firmware); picking OP-XY 1.2.1 again puts back what it needs.

### Booting (m4)

m4 boots the saved setup, applying any changes first (below).

m4 refuses, and the bottom line says why, when the next boot cannot work; nothing changes:

- **The mods cannot be built**, for example "Too big for the mods memory: turn some mods
  off." The same line shows on home while it holds. In safe mode the stock firmware boots,
  so only Restore is refused.
- **The packs to unpack do not fit**: "Too little space for the packs: 120.0 MiB short."
  Every boot that applies changes is refused, safe mode included. Turn a pack off, or delete
  one, first.

While storage starts (the header says so, and a striped bar moves), the rows that need it are grey and m4
refuses; Settings still opens.
With no firmware the firmware row reads "none" and the bottom line says how to add one.

### The safe boot (SHIFT + m4)

With mods saved, SHIFT + m4 ("safe boot") puts the official content back, makes the stock firmware the
default and boots it. Your mod setup is kept. With no mods saved it says why and does nothing.

In safe mode the mods row reads "safe mode", m4 reads "boot safe" and SHIFT + m4 reads "restore mods": it puts
your mod firmware's content back, makes it the default and boots it. If the saved build is no longer intact, or
you changed mods in safe mode, it builds first.

Safe mode lasts until restore mods. Turning a mod on or off, or changing Mod memory,
saves the change and stays in safe mode: the changes row lists it, and it is built at
restore. m4 keeps booting the stock firmware. Content packs stay on in safe
mode, and pack changes apply at the next boot as usual.

Both show the progress screen (below) and never open the Mods page.

### Mods

The open-xy mod packages on the device, sent from a computer first (`mods push` below, and
[MODS-DEV.md](MODS-DEV.md): `xyf dev`). Three columns: kind, mod, on/off.

- **Kind (knob 1):** all, synths, drums, samplers, effects, players, extensions, on only. Its push
  opens that kind's own page (mod, on/off).
- **Mod (knob 2):** sorted by name within each kind. A mod not made for this firmware is grey and
  cannot be turned on. Its push opens the mod's page: on/off, RAM, runs on, version, by.
- **On/off (knob 3):** clockwise on, anticlockwise off; a push switches it.
- **SHIFT + m3:** every mod listed on, or off if they all are.
- **SHIFT + m1:** allows a base firmware XY Forever does not recognise for the next build; again:
  refused.

The header shows the RAM the mods on need against Mod memory ("1 644 / 2 032 KiB", an estimate), in
orange when over it; in safe mode it says "safe mode". The bottom line says why the choice cannot be
built ("Too big for the mods memory: turn some mods off.", "Turn on at least one machine first.").

A change is saved at once and built when you next boot (m4 on home). An orange dot after a mod, and
its kind, means the next boot turns it on or off (it is on the Changes page).

### Content

The sound packs, in two columns: pack and on/off. The header shows the disk free after the next boot,
in orange when the packs to unpack do not fit. To add one, copy its `.tfw` to `xy-forever/inbox/` over USB,
or use the web app: its name shows a moment after the page opens. A duplicate `.tfw` is removed.

- **Pack (knob 1):** its push opens the pack's page: on/off, size, runs on, version, by. A pack not made
  for this firmware is grey and cannot be turned on.
- **On/off (knob 2):** clockwise on, anticlockwise off; a push flips it.
- **SHIFT + m3:** every pack on, or off if they all are.
- **m4:** marks the selected pack "delete"; the next boot deletes it and frees its space. m4 again
  (or its row on Changes) undoes it. Packs installed without XY Forever cannot be deleted here.

Packs are the same on every base. A change is saved at once and applied at the next boot (orange dot).

### Changes

Knob 1's push on the changes row opens the list: one row per change, its new value on the right.

- **Firmware:** the new base firmware's name.
- **A sound pack deleted:** "delete".
- **A mod or a sound pack:** "on" or "off".
- **Mod memory:** "4 MiB" or "2 MiB".
- **Safe mode:** "on" or "off".
- **Other changes:** "apply", what the next boot sets up that no row names.

The list compares what is saved with what the last boot applied. If a boot stopped part
way (STOP, or a power cut), the list shows only what is still left to do.

m4 on a row undoes that one change: the input goes back to what is applied (for the firmware, the
one the last boot started) and is saved at once. In safe mode, mod changes wait for restore mods.
Settings' mod memory carries the orange dot while it has a change.

### Converging before boot

Every action that boots (m4, SHIFT + m4) runs only the steps that
differ, on a progress screen, then boots straight into the firmware. The steps are worked out first; when they only
save settings, there is no progress screen at all. It names what runs and its step ("step 2 of 4"),
a grid of dots for the run, lit up to a blinking orange dot, and the step's count ("120 of
400", "1.4 of 2.6 MiB"; "0 of ..." until its total is known). Steps get dots by expected
time (a big import: most). A boot waits for a save; leaving home cancels it. The steps:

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

STOP (or m1, "stop") stops the running step at once (a pack import, the build) and the menu stays: "Stopped.
The next start goes on from here." What is done stays done. The next start, held PLAY or
not, finishes the changes first. An import or a build goes on from where it
stopped, as after a power cut. From "adding to the library" on, the
bottom line says "almost done: stop waits for the end": STOP there lets the changes finish, then
the menu stays and nothing boots. The last screen before the OS reads "starting" and its name.

### After a failure or a power cut

- A failed build keeps the old setup. The Mods page says "Build failed:" and a reason.
- "Installing content failed: Boot again repairs it." Do that (m4, or the safe boot
  or restore mods again, as it says): the same install repairs it.
- After a power cut while content was being changed, nothing boots until it is
  repaired. The menu says "content needs repair". Do the same again. If the line says "Source missing. m4
  undoes: ...", m4 (it reads "undo" then) puts that entry back. The repair path was tested
  in the simulator; on a real power cut it is not verified.
- "Saving the settings failed: the previous setup is kept."

### Going back to stock

- To boot stock and keep your mods for later: the safe boot (SHIFT + m4).
- To leave mods for good: turn all mods off, then m4.
- To remove XY Forever: Settings → about → uninstall (knob 2's push), then hold m4 until the band fills, or
  start [Uninstall in the web app](../web/README.md#uninstall). It restores OS 1.2.1 and restarts. Your
  projects and sound packs stay.
- The last resort: hold COM at power-on to reach the stock recovery menu, and
  reinstall official 1.2.1 from there.

### Settings

Section, setting, value; a setting's own page lists its values and what the selected one does. A value applies
at once and saves itself a moment later; never a restart.

- **start-up, menu at power-on:** play held (default) or always.
- **usb, usb mode:** mtp + serial (default), mtp or serial. The computer always sees both; mtp turns serial
  off (the host tool and web app say so), serial turns MTP off.
- **usb, ask before control:** on (default): a computer's first command asks; m4 (allow) allows it until you
  unplug or restart, m1 (don't allow) refuses it. MTP never asks. Only the OP-XY's own keys change it.
- **screen, screen saver:** 1 (default), 2, 5 or 10 minutes idle, or off.
- **mods, mod memory:** 2 MiB or 4 MiB (experimental), built at the next boot; "not available": the
  packages have no 4 MiB layout.
- **about:** version, image, bootloader (1.2.1, never updated), firmware; uninstall, its own page (above).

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
