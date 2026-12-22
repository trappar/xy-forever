# XY Forever goals: features

Part of [XY Forever goals](../GOALS.md).

1. **Normal startup unchanged.** With no key held, the startup firmware starts
   at close to stock speed.
2. **A pleasant UI.** It has the XY Forever logo and a clean full-screen menu.
   Hold PLAY at power-on to open it.
3. **Firmware library.** Several firmware versions and builds are stored on
   the device. The host tool and web app boot one once or set the startup firmware.
4. **File access over USB,** through our own MTP responder and a published serial protocol
   ([the shape](decisions.md#shape-and-stock-code)): add, update or remove firmware, mods and other files with any MTP
   client. It replaces the dev-menu MTP mode. Leaving it returns to the menu without a restart.
5. **Official updates without losing anything.** Installing an official
   firmware file such as 1.2.5 updates the OS, the companion chips and the content. XY Forever and the
   dev menu stay available.
6. **Everything the stock bootloader does,** including installing content packs (new in 1.2.5; a later goal).
7. **Mods (planned),** as [a manager for Open-XY](decisions.md#open-xy-and-mods). Today the menu and the web app show no mods.
8. **Update manager.** One place to update everything:
   - XY Forever itself;
   - firmware (official and open-xy builds);
   - individual mods;
   - companion chips (keyboard/backplane, Bluetooth);
   - content.

   It shows what is installed and what a package would change, then installs
   with confirmation and a way back. Later goal: a web app as package manager
   (over the serial protocol), with a package index and dependency rules.
9. **Uninstall.** Restore a stock OS 1.2.1 OP-XY from Settings or the web app. Restore official
   content and the root `os.ldr`, write and verify the boot partition, remove the
   `xy-forever/` folder and restart.
10. **Info.** Versions and storage use.
11. **Safety:**
    - **XY Forever is home.** If there is no bootable firmware anywhere on
      the device, or the chosen one is missing or fails its checks, XY
      Forever opens its menu. From there you can pick another firmware or
      use MTP mode to add one. Users should never need to go further than this.
    - **The real bootloader is the ultimate safety net.** Holding COM at power-on still allows
      reinstalling official 1.2.1, or using the dev menu if it was left enabled.
    - Images are checked before they boot.
    - Nothing is lost to one press: a delete in the menu is a mark, undone until the next boot; uninstall
      needs m4 held, and the website asks before it deletes a file or uninstalls.
