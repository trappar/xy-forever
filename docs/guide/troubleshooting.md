# Troubleshooting

[← XY Forever](../../README.md)

## A firmware won't start or crashes

Power on holding ▶ (PLAY): the XY Forever menu opens whatever the firmware did. Pick another firmware on the
Firmware page and boot it (m4). If the firmware you picked is missing or fails its checks, the menu opens by itself
and says why.

## The menu says something needs repair

- **"… is incomplete: add its .tfw again"**: add the same firmware `.tfw` on the website's Firmware
  page (or with `xyf add`), then boot (m4). It puts back what is missing. Your settings, packs and projects stay.
- **"Installing content failed: boot again to repair it"**: boot again (m4); the same install repairs it.
- **"… can't start: its content needs repair"** after a power cut while content was changing: boot again (m4) to
  finish. **"The last content change isn't finished"** means the same. If it says "Files are missing: m2 goes back
  to …", m2 returns to that firmware.
- **"Not enough space"**: turn a pack off, or delete one, then boot.
- **"Too many packs"**: the Sound packs page lists 256, those turned on first. The rest stay as they are: delete some
  (m2), then boot, and they show.
- **A firmware you added is not in the list:** look in `xy-forever/inbox/` on the OP-XY. A `.tfw` that could not be
  added is renamed to end in `.tfw.failed`. Delete it and add the original file again. A file still named `.tfw` is
  tried again at the next start: free some space if the OP-XY is full.
- **No startup firmware** on the first start? Add firmware on the [Firmware page](website.md#firmware); the first one becomes the startup
  firmware.
  Use [stock recovery](website.md#stock-recovery) to provide missing originals for uninstall.
  If an older build stops at “No OS found”, install a build with stock recovery.

## "Install failed: do not turn off, install again"

Writing the new version went wrong after the old one was gone, so the OP-XY has nothing whole to start. An uninstall
can end the same way.
Leave it on: the menu still works. Install XY Forever again on the website (or uninstall again, if that is what it
says) until the line goes. **"Install failed: the old version is still installed"** needs no hurry: try again when you like.

## The website can't find the OP-XY

- Use desktop Chrome or Edge, and a USB cable that carries data.
- Open the XY Forever menu first (power on holding ▶ PLAY): the OP-XY's own OS doesn't talk to the website.
- Close other apps that hold the OP-XY's USB connection (Field Kit, OpenMTP, Android File Transfer).
- If the OP-XY asks "Let this computer control your OP-XY?", press m4 (allow).
- If **Settings → USB mode** is **MTP**, set it back to **MTP + serial**.
- If only the Device page shows, with **Update**, the OP-XY runs XY Forever 0.4.0 or older: update it first. The
  menu's uninstall still works.

## Uninstall

Open **Settings → uninstall** on the OP-XY, or **Device → Uninstall** on
the website. Check which OS the device offers before confirming. On the OP-XY,
hold **m2** until the bar fills to confirm. It then checks every file it needs before
changing anything. If one is damaged, it stops, says so and shows what it can restore instead.

- **OP-XY 1.2.1** comes back with its original factory files. This
  discards edits to factory files and removes extra files in the factory area,
  Open-XY’s mods and their settings, and the logs. The developer menu is switched
  off. The system drive is then like an unmodified OP-XY’s.
- **Some factory files may not be original** means OP-XY 1.2.1 comes back with the
  factory files it has now. Edits may survive. A missing file or a catalog it can’t
  repair can stop uninstall.
- **OP-XY 1.2.1 files missing or damaged** means it can’t restore OP-XY 1.2.1. You get the OS kept at installation, or else the one kept from the upgrade
  folder. Check the name shown.
- **OP-XY 1.2.1's factory files are missing** means the original OS is present but the files
  needed to switch back are gone. Choose **Device → Uninstall → Choose firmware file**
  on the website and [supply the original 1.2.1 `.tfw`](website.md#stock-recovery).
  A damaged upload stays in `xy-forever/inbox/` as `recovery-121.tfw.failed`.
  Delete it and try again with a fresh copy.
- **Install Bluetooth 1.0.1** means the Bluetooth chip has another version than OP-XY 1.2.1 needs. Install it there first,
  then go back to uninstall.
- **Not enough space**, or **the last content change isn't finished**: do what the line under it says, then
  open the page again to recheck.
- **Some system files are missing or wrong** means uninstall stopped before changing anything. Reinstall the
  official OS 1.2.1 from [teenage engineering's recovery menu](#the-last-resort) instead.
- **There is no OS to restore** means uninstall can’t proceed. You can keep using XY Forever
  and [add missing recovery files](website.md#stock-recovery) later.

Back up anything you want to keep before uninstalling. You keep your projects,
active sound packs and the workspace of the restored OS. You lose other
firmware, parked workspaces, disabled packs, queued uploads and edited factory
files kept in `xy-forever/edited-121/`. To back up the parked workspaces, copy
`xy-forever/workspaces/` from user storage using Files on the website or MTP
from the menu.

Keep the OP-XY powered until it restarts. If power is lost before the new OS takes over, hold PLAY at
power-on to return to XY Forever and retry. After the OS takes over, a power
loss can leave some XY Forever files behind. If the screen says that the OS is **installed** and some files are
left, it worked: turn the OP-XY off and on. The developer menu stays on unless
the uninstall was a full, verified stock restore. To install XY Forever again,
use the website: it switches the developer menu back on.

## The last resort

XY Forever never touches the OP-XY's bootloader. Hold COM at power-on to reach teenage engineering's recovery menu,
and reinstall the official OS 1.2.1 from there.

## Report a problem

[Open an issue](https://github.com/trappar/xy-forever/issues/new?template=bug.yml). The form asks
for your XY Forever version (Settings → about), the firmware that was booted, what the screen says and
the steps. If you use [`xyf`](../develop/clients.md#xyf), power on holding ▶ (PLAY) and add what `xyf logs` prints.
