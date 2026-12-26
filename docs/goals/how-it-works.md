# XY Forever goals: how it works

Part of [XY Forever goals](../GOALS.md). The design in full: [architecture](../ARCHITECTURE.md).

- **What stays and what changes.** The real 1.2.1 bootloader always loads `os.ldr` from the boot
  area, and that `os.ldr` is XY Forever. Firmware versions, mods and settings live in
  `/yaffs2/xy-forever/`.
- **Booting a firmware.** A reads and checks the chosen file and sends it to
  B, then both processors start it.
  - **No needless wear.** A start with nothing to change only reads. Storage is written when you
    install, update or change something, and when a start finishes such a change.
  - **Boot time close to stock.** A full OS file (2.4 MB) has been read in
    about 0.5–0.7 s. The stock bootloader already sends the OS from A to B
    over the internal link on every boot, so that part costs the same as now.
- **The two processors.** **A** owns storage; **B** owns the screen, keys and USB.
  XY Forever runs on both and coordinates them over their internal link, which works at startup.
- **Official update.** XY Forever opens the official `.tfw` and installs the OS, as a library entry, and
  the content. Native codecs decrypt it with the device's own keys; no keys are shipped.
- **Updates.** Packages reach the device through MTP or the serial protocol, which the web app uses. XY Forever keeps
  track of what is installed. A new official version is a new library entry, and the old one stays until you remove
  it, so you can always go back. An Open-XY that loads mods is updated in place, to a newer or an older one; another
  build you added can be replaced too.
- **Saved projects stay safe.** open-xy writes a small "companion"
  file next to each project, recording which machine each number meant, so
  projects open correctly after the machine set changes.
