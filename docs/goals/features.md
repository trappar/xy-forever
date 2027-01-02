# XY Forever goals: features

Part of [XY Forever goals](../GOALS.md).

1. **Normal startup unchanged.** With no key held, the startup firmware starts
   at close to stock speed.
2. **A pleasant UI.** It has the XY Forever logo and a clean full-screen menu.
   Hold PLAY at power-on to open it.
3. **Firmware library.** Several firmware versions and builds are stored on
   the device. The menu, the web app and the host tools set the startup firmware; the host tools also boot one once.
4. **File access over USB** while the menu is open, through MTP and a published serial protocol
   ([the shape](decisions.md#shape-and-stock-code)): add, update or remove firmware, mods and
   other files.
5. **Official updates without losing anything.** Installing an official
   firmware file such as 1.2.5 or 1.2.6 updates the OS and the content (Bluetooth on its own page after a hold; the keyboard/backplane: planned). It runs on
   the 1.2.1 bootloader, so XY Forever and the dev menu stay available.
6. **Everything the stock bootloader does,** including installing content packs (new in 1.2.5).
7. **Mods,** as [a manager for Open-XY](decisions.md#open-xy-and-mods): the web app lists, adds and switches loadable
   mods; the menu lists and switches them.
8. **Update manager.** One place, the web app, to update everything:
   - XY Forever itself;
   - firmware (official and open-xy builds);
   - content;
   - individual mods and the keyboard/backplane chip: planned. Bluetooth: on the OP-XY.

   It shows what is installed and what a package would change, then installs
   with confirmation and a way back. Later goal: a package index and dependency rules.
9. **Uninstall.** Restore a stock OS 1.2.1 OP-XY from its Device page or the web app. Restore official
   content and the root `os.ldr`, write and verify the boot partition, remove the
   `xy-forever/` folder and restart.
10. **Info.** Versions and storage use.
11. **Safety:**
    - **XY Forever is home.** If there is no bootable firmware anywhere on
      the device, or the chosen one is missing or fails its checks, XY
      Forever opens its menu. From there you can pick another firmware or
      add one over USB. Users should never need to go further than this.
    - **The real bootloader is the ultimate safety net.** Holding COM at power-on still allows
      reinstalling official 1.2.1, or using the dev menu if it was left enabled.
    - Images are checked before they boot.
    - Nothing is lost to one press: a delete in the menu is a mark, undone until the changes are applied; uninstall
      needs m4 held, and the website asks before it deletes a file or uninstalls.
