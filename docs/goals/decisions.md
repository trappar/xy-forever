# XY Forever goals: decisions

Part of [XY Forever goals](../GOALS.md).

## Decisions

- **Name:** XY Forever is a "firmware and mod manager" ("firmware & mod manager" only in
  headings and tight blurbs). Never call it a bootloader or boot manager: those terms stay
  with teenage engineering's stock bootloaders and the community's replacement-bootloader
  project, a different layer.
- **The real bootloader stays at 1.2.1 forever.** Uninstall restores a
  stock OS but keeps the 1.2.1 bootloader.
- **No OS is embedded in XY Forever.** It boots firmware from a file every
  time.
- **If the startup firmware can't boot, XY Forever opens its menu**,
  like a normal bootloader/BIOS: the user picks firmware with the keys. No
  silent fallback to another entry. The USB service stays available for repair,
  and the stock dev menu (hold COM) remains the last resort.
- **Shape:** one file engine in XY Forever's main loops, with
  timeouts, behind two doors: our own MTP responder and a published serial
  protocol. Stock MTP and its watchdog recovery are abandoned.
- **Link failure:** no automatic restart scheme; fix the causes of
  link loss at their source. A boot that loads no image shows why and halts
  until a power cycle.
- **Boot transfers carry no SHA-256**: size and CRC-32 from
  `manifest.json` identify the image.
- **MTP and file features:** allow anything recoverable without external
  hardware ([SAFETY.md](../SAFETY.md)).
- **Companion chips are deferred** until everything else is stable (a planned feature).
- **Logo:** a simple XY Forever logo, drawn for the project.

- **Protocol:** the specification is published in this repository; the screenshot
  command is a product command and is documented. Commands used only for testing
  (memory peek, key injection, hang test) stay in every build but are left out of the
  published documentation.
- **Destructive host commands:** on-device confirmation policy remains undecided in
  [issue #56](https://github.com/trappar/xy-forever/issues/56); the setting is tracked in #21.
  The web app targets Chrome.
- **A manager for Open-XY, never a mod builder:** XY Forever installs and boots Open-XY like any firmware.
  Loadable mods are an Open-XY feature (Open-XY owns loading and the on-device contract); XY Forever will turn
  them on or off for the next boot and take `.xymod` files a user uploads on the website (#428, planned). It
  never builds mods and never reads Open-XY's catalog: the Open-XY website hosts that. XY Forever launched
  without mods (#393), and on-device mod building is removed (#402).
- **open-xy facts** come from a fresh copy of upstream, with its commit cited; a fork or
  working checkout shows only what that fork does.
- **One image, not two stages:** one larger image now; stage 2 only if needed later
  (then: 2 tries, the previous stage 1 kept, escape key PLAY + STOP).
- **Content:** XY Forever acts as a package manager for `content/`: it installs the
  content folder for the firmware it boots, tracks what it installed and cleans up after itself; it may rewrite `content/`
  when the startup firmware changes, replacing it as stock does (keeping packs). No backup
  first: official content is re-creatable from the `.tfw`. Unknown files in `content/`
  are left and reported; a full reinstall removes them. Unsigned content packs (plain
  folders) may be installed.
- **Packages:** leaving a trial of an entry with other content is Undo in the
  menu, never a write during a normal boot; a `.tfw` is deleted after install; stock's
  `upgrade/` folder is never deleted automatically (its size is shown, removal offered).
- **No recovery for a lone-processor restart:** prevent hangs with bounded waits
  instead. A real hang needs a manual power cycle.
- **Keys on the device need no protection** (no peek exclusion, no key hiding in the
  firmware); keys stay out of the repository, commits and published files.
- **The owner's files are in scope** (#513): MTP shows `/fat32` (projects, samples, presets) as the
  `user` storage next to `system` (`/yaffs2`), read and write, and A's own code may use it (#508's
  workspaces). Never formatted. **Not planned:** a fix for projects that use a mod which is off (at most
  a notice before boot).
- **Per-firmware workspaces (#508):** on by default (Settings → start-up → workspaces). When booting another
  library entry (startup change or Boot Once), XY Forever parks `/fat32/projects/workspace.{xy,oxy}` into
  `/fat32/xy-forever/workspaces/<id>/` and restores the target entry's copies by pure `rename` (zero data
  duplication), journaled cut-safely in `/yaffs2/xy-forever/workspace-state.json`. Only those two workspace
  files and `/fat32/projects` (mkdir) are touched outside `/fat32/xy-forever/`; user projects are never
  modified. Uninstall restores the target OS's workspace into `/fat32/projects/` before deleting
  `/fat32/xy-forever/`.
- **Stock code stays a driver layer.** File-engine stock calls are scoped and audited; see
  [code rules](../architecture/code-rules.md). A first A-side boot write needs the developer's
  explicit yes and a dev-menu recovery kit.
