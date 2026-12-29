# Troubleshooting

[← XY Forever](../../README.md)

## A firmware doesn't start, or it crashes

1. Turn off the OP-XY. Then hold ▶ (PLAY) while you turn it on. The XY Forever menu opens, even if the firmware crashed.
2. Select another firmware on the Firmware page.
3. Press m4 to start it.

If the firmware that you selected is missing or fails its checks, the menu opens automatically and shows the reason.

## The menu says something needs repair

- **"… has a bad or missing file: add its .tfw again":** add the same firmware `.tfw` on the website's Firmware page, or
  with `xyf add`. Then press m4. This restores the missing files. Your settings, packs, and projects stay.
- **"Installing content failed: boot again to repair it":** press m4 again. The same installation repairs the content.
- **"… can't start: its content needs repair":** this can occur after a power cut during a content change. Press m4 again to
  finish the change. **"The last content change isn't finished"** has the same meaning and the same solution. If the
  message says "files are missing: m4 goes back to …", m4 goes back to that firmware.
- **"Not enough space for the packs":** turn a pack off or delete one. Then press m4.
- **"Too many sound packs":** the OP-XY holds 24 packs. This includes the packs that wait in `xy-forever/inbox/`. Delete
  some `.tfw` files from that folder with the website's Files page or file transfer. Then press m4.

### A firmware that you added isn't in the list

Look in `xy-forever/inbox/` on the OP-XY.

- If the OP-XY couldn't add a `.tfw`, the name of the file now ends in `.tfw.failed`. Delete that file and add the original
  file again.
- If the name still ends in `.tfw`, the OP-XY tries again at the next start. If the OP-XY is full, delete files to free some
  space.

### There is no startup firmware

If the library has firmware, select one on the menu's Firmware page. If the library is empty, add one on the website's
[Firmware page](website.md#firmware). It becomes the startup firmware. If original files are missing for an uninstall,
add them with [stock recovery](website.md#stock-recovery).

## "Install failed: do not turn off, install again"

The old version is gone and the new version isn't complete, so the OP-XY has nothing that it can start. An uninstall can
end the same way.

1. **Don't turn off the OP-XY.** The menu still works.
2. Install XY Forever again on the website. If the message is about an uninstall, uninstall again.
3. Repeat this until the message disappears.

**"Install failed: the old version is still installed"** isn't urgent. You can try again at any time.

## The website can't find the OP-XY

- Use Chrome or Edge on a computer, and a USB data cable.
- Open the XY Forever menu first: hold ▶ PLAY while you turn on the OP-XY. The OP-XY's own OS doesn't connect to the
  website.
- Close other apps that use the OP-XY's USB connection (Field Kit, OpenMTP, Android File Transfer).
- If the OP-XY asked "Allow this computer?", press m4 (allow).
- If **Settings → USB → USB mode** is **MTP**, set it to **MTP + serial**.
- If the website shows only the Device page, with **Update**, the OP-XY has XY Forever 0.4.0 or older. Update it first. The
  uninstall in its menu still works.

## Uninstall

**Before you uninstall, back up the files that you want to keep.**

| You keep | You lose |
|---|---|
| your projects | other firmware |
| the sound packs that are on | the sound packs that are off |
| the project that is open in the restored OS | the project that is open in each other firmware |
| | queued uploads |
| | edited factory files in `xy-forever/edited-121/` |

To back up those open projects, copy `xy-forever/workspaces/` from the user storage. Use Files on the website, or MTP
from the menu.

1. Open **Settings → about → uninstall** on the OP-XY, or **Device → Uninstall** on the website.
2. Look at the name of the OS that the OP-XY will restore.
3. Confirm. On the OP-XY, hold **m4** until the band is full.
4. Keep the OP-XY on until it restarts.

The OP-XY checks all the files that it needs before it changes anything. If a file is damaged, it stops, tells you, and
shows what it can restore instead.

### What the OP-XY can restore

- **OP-XY 1.2.1:** the OP-XY restores this OS with its original factory files. You lose your edits to factory files, extra
  files in the factory area, Open-XY's mods and their settings, and the logs. The dev menu is turned off. The system
  storage is then like that of an unmodified OP-XY.
- **Some factory files may not be original:** the OP-XY restores OP-XY 1.2.1 with the factory files that it has now. Your
  edits may stay. A missing file, or a catalog that it can't repair, can stop the uninstall.
- **OP-XY 1.2.1 files are missing or damaged:** the OP-XY can't restore OP-XY 1.2.1. It restores the OS that the
  installation saved. If there is none, it restores the OS from the upgrade folder. Look at the name on the screen.
- **OP-XY 1.2.1's factory files are missing:** the original OS is there, but the files to go back to it are missing. On the
  website, select **Device → Uninstall → Select firmware file** and
  [add the original 1.2.1 `.tfw`](website.md#stock-recovery). A damaged upload stays in `xy-forever/inbox/` as
  `recovery-121.tfw.failed`. Delete it and try again with a new copy.

### If the uninstall can't start

- **Not enough space**, or **the last content change isn't finished:** follow the line below the message. Then open the page
  again to repeat the check.
- **Some system files are missing or wrong:** the uninstall stopped before it changed anything. Reinstall the official OS
  1.2.1 from [teenage engineering's recovery menu](#the-last-resort) instead.
- **There is no OS to restore:** you can't uninstall now. You can continue to use XY Forever and
  [add the missing recovery files](website.md#stock-recovery) later.

### If the power fails

If the power fails before the new OS is in place, hold PLAY while you turn on the OP-XY. XY Forever opens, and you can try
again. If the power fails later, some XY Forever files may stay on the OP-XY.

If the screen says that the OS is **installed** and some files are left, the uninstall was successful. Turn the OP-XY off,
then on.

### After the uninstall

The dev menu stays on, unless the uninstall was a full, checked stock restore. To install XY Forever again, use the
website. It turns on the dev menu again.

## The last resort

XY Forever never changes the OP-XY's bootloader. Hold COM while you turn on the OP-XY to open teenage engineering's
recovery menu. Then reinstall the official OS 1.2.1 from there.

## Report a problem

[Open an issue](https://github.com/trappar/xy-forever/issues/new?template=bug.yml). The form asks for:

- your XY Forever version (Settings → about → XY Forever)
- the firmware that ran
- the text on the screen
- the steps

If you use [`xyf`](../develop/clients.md#xyf), hold ▶ (PLAY) while you turn on the OP-XY. Then add the output of `xyf logs`.
