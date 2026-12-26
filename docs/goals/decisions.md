# XY Forever goals: decisions

Part of [XY Forever goals](../GOALS.md).

## Product

- **Name:** XY Forever is a "firmware manager" for the OP-XY, with sound packs. Never call it a
  bootloader or boot manager: those terms stay with teenage engineering's stock bootloaders and the
  community's replacement-bootloader project, a different layer.
- **Logo:** a simple XY Forever logo, drawn for the project.
- **The real bootloader stays at 1.2.1 forever.** It is never modified or updated past 1.2.1, and the 1.2.5
  bootloader, which has no dev menu, is never installed. Uninstall restores a stock OS and drive but keeps the 1.2.1 bootloader.
- **No OS is embedded in XY Forever.** It boots firmware from a file every
  time.
- **If the startup firmware can't boot, XY Forever opens its menu**,
  like a normal bootloader/BIOS: the user picks firmware with the keys. No
  silent fallback to another entry. The USB service stays available for repair,
  and the stock dev menu (hold COM) remains the last resort.
- **Companion chips are deferred** until everything else is stable (a planned feature). Stock update routines can
  reach SPI metadata and are not an approved driver layer.

## Shape and stock code

Decided by the maintainer; changing it needs the maintainer.

- **Shape:** one file engine (list, read, write, delete, make folder over `/yaffs2`, minus the brick paths in
  [SAFETY.md](../SAFETY.md)) in XY Forever's main loops, with timeouts, behind two doors: our own MTP responder, for any
  MTP client, and a published serial protocol, for commands, installs, automation and the web app. Firmware, mods and
  content packs are "put a file, send install" through either door, or installed from the on-device menu.
- **Stock MTP and its watchdog recovery are abandoned**: its interrupt handler blocks on storage without a timeout. Do
  not continue them.
- **Stock code is a driver layer, nothing more.** The stock 1.2.1 bootloader's hardware drivers stay in use (storage,
  USB controller, link, screen, keys, writing the boot area), each checksum-verified before use and called as plain
  functions from our own loops. We do not run stock features, drive stock state machines or patch stock state.
  File-engine stock calls are scoped and audited; see [code rules](../architecture/code-rules.md). A first A-side boot
  write needs the developer's explicit yes and a dev-menu recovery kit.
- **Processor B never waits on processor A without a time limit** (hard rule).
- **Link failure:** no automatic restart scheme; fix the causes of
  link loss at their source. A boot that loads no image shows why and halts
  until a power cycle.
- **No recovery for a lone-processor restart:** prevent hangs with bounded waits
  instead. A real hang needs a manual power cycle.
- **Boot transfers carry no SHA-256**: size and CRC-32 from
  `manifest.json` identify the image.
- **One image, not two stages:** one larger image now; stage 2 only if needed later
  (then: 2 tries, the previous stage 1 kept, escape key PLAY + STOP). A future two-part update design would put a small,
  rarely changed starter in the boot area and the main XY Forever in a file, which updates like any other library entry
  and keeps the previous version; if a new version fails, the starter falls back to it
  ([build modes](../architecture/build.md)).

## USB and files

- **Protocol:** the specification is published in this repository; the screenshot
  command is a product command and is documented. Commands used only for testing
  (memory peek, key injection) stay in every build but are left out of the
  published documentation.
- **Destructive host commands:** on-device confirmation is off by default, and owners who want it turn it on
  (Settings → USB → ask before control). The web app targets Chrome.
- **MTP and file features:** allow anything recoverable without external
  hardware ([SAFETY.md](../SAFETY.md)).
- **Keys on the device need no protection** (no peek exclusion, no key hiding in the
  firmware); keys stay out of the repository, commits and published files.
- **The owner's files are in scope**: MTP shows `/fat32` (projects, samples, presets) as the
  `user` storage next to `system` (`/yaffs2`), read and write, and A's own code may use it
  (workspaces). Never formatted.

## Open-XY and mods

- **A manager for Open-XY, never a mod builder:** XY Forever installs and boots Open-XY like any firmware.
  Loadable mods are an Open-XY feature (Open-XY owns loading and the on-device contract); XY Forever turns
  them on or off for its next start (website and menu) and takes `.xymod` files a user uploads on the website. It
  never builds mods and never reads Open-XY's catalog: the Open-XY website hosts that.
- **Testing inside the running OS is not XY Forever's job:** it boots the OS and does nothing inside it. Open-XY's
  developer tools (`extensions/dev`) make a build testable over USB; `opxy-dev` is a command line for them.
- **One Open-XY that loads mods, updated in place:** the library holds at most one. A newer or older one takes its place,
  from whichever site or ZIP (stable or beta), and going back always works. Mods, their settings and the machine numbers
  that projects find them by are shared by all firmware, so two of them could not be kept apart. Numbers are never changed
  or removed, and a mod its owner turned off stays off. Stock, custom firmware, all-in-one Open-XY builds and `xyf dev` slots stay entries of their own.
- **Not planned:** a fix for projects that use a mod which is off (at most a notice before boot).
- **open-xy facts** come from a fresh copy of upstream, with its commit cited; a fork or
  working checkout shows only what that fork does.

## Content and packages

- **Content:** XY Forever acts as a package manager for `content/`: it installs the content folder for the firmware it
  boots, tracks what it installed and cleans up after itself; it may rewrite `content/` when the startup firmware
  changes, replacing it as stock does (keeping packs). No backup first: official content is re-creatable from the
  `.tfw`. Unknown files in `content/` are left and reported; a full reinstall removes them. Unsigned content packs
  (plain folders) may be installed.
- **Packages:** after a trial of an entry with other content, the next plain power-on puts the startup firmware's
  content back before it boots (with Menu at power-on set to Always, the menu opens and m4 does it). A `.tfw` is
  deleted after install. Stock's `upgrade/` folder is never deleted automatically (showing its size and offering
  removal: not built).
- **Per-firmware workspaces:** on by default (Settings → start-up → workspaces). When booting another
  library entry (startup change or Boot Once), XY Forever parks `workspace.xy`, `workspace.oxy` and
  `workspace@players.oxy` from `/fat32/projects/` into `/fat32/xy-forever/workspaces/<id>/` and restores the target entry's copies by pure `rename` (zero data
  duplication), journaled cut-safely in `/yaffs2/xy-forever/workspace-state.json`. Only those three workspace
  files and `/fat32/projects` (mkdir) are touched outside `/fat32/xy-forever/`; user projects are never
  modified. Uninstall restores the target OS's workspace into `/fat32/projects/` before deleting
  `/fat32/xy-forever/`.
