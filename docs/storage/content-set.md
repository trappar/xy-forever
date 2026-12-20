# The base's content set and what the first start keeps

Part of [content jobs](jobs.md). The adoption's job (`usb_service_adopt.ipp`, job kind 3) in its two other modes.

## The base's content set (#183)

The adoption writes no content set, and a mod build needs its base's `content.sha256`. So the first start's setup,
and every converge sequence but a boot once (its check: `xyf_mods_save.ipp` `cset_due`, #289), run the same job in its
content mode when the base is an OS 1.2.1 entry without `content.sha256` (`content_set_check`). A refusal there is
skipped and logged (`content set: skipped, error | <n> | <id>`); the build asks again and says why. At a plain
power-on A's `doubt_content_set` (that entry the default, the official state, no `content.sha256`) makes B converge
first, so an entry the earlier web install left without a set gets it at the next start, with no upload. Before each
build the sequence runs the job again, which ends at once when the base has one.

It lists `/yaffs2/content/` (`dlc/` and `user/` aside), sorts the official paths (`xyf_official_content.hpp`) bytewise
and hashes those files (phase 1, `done`/`total` in bytes, "Reading OS 1.2.1 content" on the menu): #407, the set is
the content as found, a changed file at its own hash, a missing one left out. A catalog Open-XY added to (#331) is put
back by keeping each official list's official entries and dropping every other member, only at the official SHA-256;
anything else stays as found. Then, in A's write window, it writes `firmware.version`, the list (`content.sha256`) and
the put-back catalog, each to an upload name, read back and renamed in, the list last (phase 7). In the official
state it also saves the list and that catalog to `content-official/` (#507). An older install's set without that
copy (`official_copy_due`: none saved, the official state) gets it from the same job at the menu's start: the list
read, and the live catalog copied only when it hashes to the list's line (another tool's: nothing). Errors (status
`refused`): 9 not an OS 1.2.1 entry, 7 more than the list holds. `detail` is `content <id>`. `config.set` refuses a
selection only when its base is not OS 1.2.1 and has no content set.

A boot once (`menu.converge` mode 2, `xyf dev`, #284) runs the job first too, on the base `mods.apply` would take, since
its content switch needs a stock entry's set; with mods' content installed the switch uses the saved official list.

## What the first start keeps (#407)

Nothing in `/yaffs2/content/` is removed or refused for not being official. The install page moves the root
`os.ldr` to `/yaffs2/previous-os.ldr` before writing ours, unless it is missing, stock 1.2.1 or an XY Forever
(its `/yaffs2/xy-forever/` text); Windows owners rename it by hand.

- **Previous OS** (`adopt_previous`, detail `adopt previous`): hashes `previous-os.ldr` (at most 16 MiB; error 4
  missing, 9 stock or XY Forever: no entry), then makes entry `previous`: `os.ldr` (moved in, not copied: nothing
  left at the root; a cut first start's is found in `tmp/adopt-previous/`), a `manifest.json` named "Open-XY
  <version>" (kind `open-xy`, from its `OPEN <version>-` boot label) or "Previous OS" (kind `custom`), with
  `"content":"found"`, and its own content: every regular non-official file in `content/` (`dlc/`, `user/` aside), at
  most two folders deep with a path a list holds, the first 4093 bytewise, hashed where it is and listed in
  `files.sha256`, plus `op1_factory.json` as found (copied: every switch writes over it). Kept once: the files stay
  only in `content/`, so a nearly full device sets up all the same; a switch away first moves each into
  `firmware/previous/content/` (`st_keep`, before the record changes; a file it cannot move refuses the switch), and a
  switch back links them from the blob store, as a mod set's. Links, deeper or longer paths and files past the bound
  stay in `content/`, shared by every entry. It writes `content-state.json` installed for `previous` (the content is
  already there) and makes the entry the default.
- **Content found** (`adopt_found`, detail `content opxy-121`): the stock entry's set as above, from the files found
  (a missing official file is left out; a put-back catalog is listed with its official hash); its catalog is put back
  only when content is official or installed for the stock entry. The official list and catalog are saved to
  `content-official/` for the switch back (from the official state, or when the previous entry holds the content). It writes `xy-forever/found.json`
  (`differs`: the list made is not the official one, its SHA-256 compared: a file changed or missing), which the base's
  page ("content: differs from official", else "official") and the install page show. An exact count would need every
  official file's SHA-256 in the firmware (8 KiB), which its module window has no room for.

An entry with `"content"` in its manifest is a base whose content is its own: usable when `content-state.json` is
installed for it (as a mod set), and the content switch installs its `files.sha256` like one. The first start's set
records the catalog as found, so stock boots with it. A catalog changed later, by another tool, is not kept: the switch
takes the saved official copy or puts it back (#507, [content state](content-state.md)).
On the device's Firmware page knob 2 picks the selected base (on home, knob 2 turned on the firmware row steps
through them); shown at once, it is saved as `config.json`'s base once the knob is quiet, and the next converge
boots it with its content. The mod build alone still needs OS 1.2.1's own catalog ("Build failed: mods need
OS 1.2.1's own op1_factory.json.").

## Uninstall

After the switch back to official content, `adopt_uninstall_tidy` removes non-official regular files and puts back
a changed catalog (each official list's official entries, the official SHA-256, else error 22). It refuses an
unfinished switch, installed mod content, or a missing official path. Links stay; a folder goes only when every entry
it had was removed, deepest first. Its detail is `tidy <id>`.
