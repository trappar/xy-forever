# XY Forever storage layout: the folder

Part of the [XY Forever storage layout](../STORAGE.md).

Everything XY Forever owns lives under `/yaffs2/xy-forever/` (processor A's yaffs volume). Nothing outside
it is changed, except the boot partition (`os.ldr`) and the components an official update names. The install page
leaves `/yaffs2/previous-os.ldr` (the OS it replaced), which the first start moves into entry `previous`.

```
/yaffs2/xy-forever/
  state-a.json, state-b.json  boot state, two power-safe slots (state.md)
  firmware/<id>/os.ldr      one library entry's firmware image
  firmware/<id>/manifest.json   its description
  firmware/<id>/files.sha256, content.sha256 + firmware.version   optional lists
  firmware/<id>/content/<path>   an entry's own content (the previous OS's, moved here by its first switch away)
  log/                      device reports, prod-a.bin / prod-b.bin, pfile-a.bin / pfile-b.bin
  stage2/main.xys2          stage 2: B loads it at the first HELLO of a boot; see below
  inbox/                    MTP drop folder for sound packs and firmware .tfw files
  inbox-packs.json          what each sound pack in inbox/ holds, as the Content page read it: kept, so each is read once
  packs/<id>/               retained imported pack: the pack folder alone (enabled: content/dlc/<id>/)
  pack-records/<id>/        its records, retained or enabled: xyf-pack.json (declared digest, source .tfw, runs_on official, unpacked bytes, files), xyf-pack-v1.sha256
  tmp/pkg-v1-<token>/       host package transaction; -old: detached old package, both swept
  tmp/pkg-mtp-<hex>/        a website upload (MTP) until its check and rename into inbox/ or firmware/; swept
  tmp/mtp-<hex>/            the same from an older website; swept
  tmp/rename-<hex>/         a firmware the website renames, copied until its rename into firmware/; swept
  tmp/pkg-r-<hex>/, .p0 .p1 the boot plan's pack import staging and progress records (kept for the resume while converged.json says plan running)
  tmp/adopt-<id>/           the stock entry's adoption until its rename into firmware/ (jobs.md); swept by the next one
  tmp/cset-<id>             a base's content.sha256 until its rename into firmware/<id>/ (content-set.md); replaced by the next
  recovery/os.ldr           verified OP-XY 1.2.1 OS image retained independently of the library
  recovery/backup.ldr       optional owner-supplied OS image, checked before use
  recovery/content.sha256   verified 1.2.1 factory file list pointing into blobs/
  edited-121/<path>         an owner's edited factory files that a replaced OP-XY 1.2.1 listed (stock-recovery.md)
  recovery/checked/         the menu's one check after an upgrade ended without that list (stock-recovery.md)
  recovery/retry/           a read or write error ended that check: the next start tries it once more
  recovery/restored         a stock restore began and no switch has finished since (uninstall.md)
  pack-records/.stock-recovery/xyf-pack-v1.sha256  compatibility copy of the recovery list for earlier collectors
  blobs/<sha256>            verified content referenced by firmware, recovery and imported sound packs (package-transactions.md)
  tmp/put-<size>-<tag>      an upload (file.write_*, MTP SendObject) until A renames it onto its name (/yaffs2 targets only: /fat32 uploads go through a temporary name in their own folder, docs/hardware/fat32.md); swept (below)
  job.json, job.json.old     content intent; menu/service replay or previous-entry undo (jobs.md)
  content-state.json        what /yaffs2/content/ matches, and what XY Forever installed there (below)
  content-official/         the official op1_factory.json and content.sha256, saved before the first content change
  config.json               the saved configuration: the base, the content packs (state.md)
  converged.json            the last convergence's fingerprint: inputs (SHA-256 of the saved configuration), default (state.md); plan running|failed: a plan not finished; plan once: a boot once's plan finished
  found.json                differs: whether OS 1.2.1's content differs from official, at the first start (content-set.md)
  onboarding.json           state running|done: the first start's setup (onboarding.md); absent: never ran (an update)
  settings.json             device settings (the Settings page; target/records/settings.hpp): power_on, usb, confirm (Ask before USB control), saver, workspaces (per-firmware workspace swapping, default true); written by the device only: the menu's Settings pages, or `settings.set` over USB (the website, `xyf settings`), each saved a moment after the last change; a file written over it is never read back; absent, unreadable or a missing field: the defaults; a newer schema version: the defaults, never rewritten
  workspace-state.json      per-firmware workspace state (target/content/workspace.hpp): active|parking|restoring; atomic .part/.old replacement
/fat32/xy-forever/
  workspaces/<id>/          parked workspace.xy and workspace.oxy for library entry <id> (same /fat32 volume as /fat32/projects/ for instant rename)
```

Every record is JSON, replaced through `.part` and `.old` as `config.json` is (state slots alternate instead):
[device records](native-json/device-records.md) has each one's fields.

Changes by hand (MTP, serial file commands; protocol 1.13; all of `/fat32` too: hardware/fat32.md) may touch all of `/yaffs2` except
`bootloader.dev` and `upgrade/` (the stock updater's inbox), both readable, never changed, renamed or
deleted, nothing written into or renamed onto either. Details and XY Forever's own narrower rules:
[SAFETY.md](../SAFETY.md).

The reporter never creates `log/` (create it over USB first). Report names carry no build: the next
boot of any build overwrites them. B's USB service block inside says which release version and image
wrote it (`uv run -m xyf_dev.host.census`: `usb_service.build`; the image only when the menu ran that boot).
Older builds wrote `prod-NNN-{a,b}.bin`.

`<id>`: 1–31 characters, lowercase letters, digits, `-` and `_`; also the folder name.

**Depth** (protocol 1.16): no file more than 6 folders below `/yaffs2` (`xy-forever/wt/a/b/c/d/x.txt`
is the deepest). The stock dev-menu MTP walks `/yaffs2` with 10-entry stacks (`889f1ff6`/`889f2200`/`889f22d8`).
On the device, after dev MTP has walked a file 7 folders deep (it lists, copies and deletes it), Track 5 in
that boot hangs at "looking for /os.ldr" and the next boot needs a storage repair; 8 cannot be read or
deleted, 9 crashes dev MTP at start. XY Forever refuses a deeper folder,
write, copy or move (`file_engine::decide_engine`; `file_client::rename` walks a folder moved deeper; the MTP
responder's `within_depth`; status `refused`); the host tools check first (`clients/python/src/xy_forever/depth.py`,
`clients/ts/src/depth.ts`). Reads, listing and deletes work at any depth: delete an older deeper tree through
XY Forever's file service (`uv run xyf-host rm`), never through dev MTP. The deepest paths XY
Forever makes: an entry's content, `firmware/<id>/content/presets/<id>/<file>` (6, the OS's own layout below the
entry).
