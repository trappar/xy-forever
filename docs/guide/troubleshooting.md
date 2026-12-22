# Troubleshooting

[← XY Forever](../../README.md)

## A firmware won't start or crashes

Power on holding ▶ (PLAY): the XY Forever menu opens whatever the firmware did. Pick another firmware on the
Firmware page and boot it (m4). If the firmware you picked is missing or fails its checks, the menu opens by itself
and says why.

## The menu says something needs repair

- **"Installing content failed: Boot again repairs it."** Boot again (m4); the same install repairs it.
- **"content needs repair"** after a power cut while content was changing: boot again (m4) to finish. If it says
  "Source missing: m4 undoes …", m4 puts that file back. **"An earlier content change is not finished."** means
  the same.
- **"Too little space for the packs"**: turn a pack off, or delete one, then boot.
- **"too many content packs"**: the OP-XY holds 24 packs, those waiting in `xy-forever/inbox/` included. Remove
  some `.tfw` files from there (the website's Files page, or file transfer), then boot.
- **A firmware you added is not in the list:** look in `xy-forever/inbox/` on the OP-XY. A `.tfw` that could not be
  added is renamed to end in `.tfw.failed`. Delete it and add the original file again. A file still named `.tfw` is
  tried again at the next start: free some space if the OP-XY is full.
- **No startup firmware** on the first start? Add firmware on the [Firmware page](website.md#firmware).
  Use [stock recovery](website.md#stock-recovery) to provide missing originals for uninstall.
  If an older build stops at “No OS found”, install a build with stock recovery.

## The website can't find the OP-XY

- Use desktop Chrome or Edge, and a USB cable that carries data.
- Open the XY Forever menu first (power on holding ▶ PLAY): the OP-XY's own OS doesn't talk to the website.
- Close other apps that hold the OP-XY's USB connection (Field Kit, OpenMTP, Android File Transfer).
- If the OP-XY asked "Allow this computer?", press m4 (allow).
- If **Settings → USB → USB mode** is **MTP**, set it back to **MTP + serial**.
- If only the Device page shows, with **Update**, the OP-XY runs XY Forever 0.4.0 or older: update it first. The
  menu's uninstall still works.

## Uninstall

Either:

- **On the OP-XY:** Settings → about → uninstall, then hold m4 until the band fills.
- **On the website:** Device → **Uninstall** (on XY Forever 0.4.0 or older, update first, or use the menu).

Uninstall restores OP-XY 1.2.1, which XY Forever keeps in the library. If its OS or factory files are missing or
damaged, [add your original 1.2.1 `.tfw`](website.md#stock-recovery) and restart before uninstalling. Without a verified copy, XY Forever tries the OS it kept from before your first install.
If neither is available, uninstall stops.

The OP-XY restores the OS and its content, removes XY Forever and its firmware library, and restarts. Your projects and sound packs stay. Firmware in the library (Open-XY builds included) is removed with
it, so keep a copy of any build you want back. The workspace the restored OS last used comes back; the workspaces
other firmware kept aside are deleted, so copy any you want from `xy-forever/workspaces/` on the user storage first
(the website's Files page, or MTP from the menu).

## The last resort

XY Forever never touches the OP-XY's bootloader. Hold COM at power-on to reach teenage engineering's recovery menu,
and reinstall the official OS 1.2.1 from there.

## Report a problem

[Open an issue](https://github.com/trappar/xy-forever/issues/new?template=bug.yml). The form asks
for your XY Forever version (Settings → about → XY Forever), the firmware that was booted, what the screen says and
the steps. If you use [`xyf`](../develop/clients.md#xyf), power on holding ▶ (PLAY) and add what `xyf logs` prints.
