# The mods of a build tried once

Part of [boot architecture](../boot.md).

Open-XY keeps its mods, their settings and what it knows of them in one folder, `/yaffs2/open-xy/`. `xyf dev open-xy.zip`
starts a build once with a set of its own there: exactly the ZIP's mods, all on, with the owner's options. The owner's set
is back at the next start, whatever ended the test: a power-off, a crash, the OS's restart into the menu.

| Folder | What |
|---|---|
| `open-xy/` | what the firmware that starts next reads |
| `xy-forever/open-xy-own/` | the owner's set: there only while the test's is in, or after a cut in a swap |
| `xy-forever/open-xy-test/` | the test's set, as `xyf` sent it, then as the test left it: the next run sends only what changed |

`target/menu/usb_menu_test_mods.cpp` swaps whole folders by renames, as a job (kind 4, the workspace's). Which folders are
there says how far it got, so nothing records it and every step can run again after a cut.

- **To the test**, the last step before the boot: only for a boot once of `xyf-dev` whose manifest says `loader: yes`, with
  a test set there. The owner's is parked first, and its `state.json` copied into the test's.
- **Back**: at the menu's start, before a computer or the Mods page can read or change the mods (`recovery_turn`); before
  every other boot (`mods_save.ipp` `test_mods_step`); before an uninstall removes `xy-forever/`. At a plain power-on A
  sets `doubt_mods` when `open-xy-own/` is there, so B converges first. A test that fails to start is taken back at once.

## What both sets share

Projects name a mod by its number in `state.json`, so [no number is dropped](../../operating/open-xy-zip.md#mod-files): on
the way back the test's `state.json` takes the place of the owner's, with the owner's `skipped` in it (`open_xy::own_state`).
The owner's own file stays when the test's is damaged, newer or lacks a number the owner's has. Everything else of the test
(its crash records, unfinished starts, settings) stays in its set, and `xyf` clears the records before the next run.

## Limits

- A build whose own firmware uses a number that a mod has makes Open-XY's loader move that mod. The moved number stays.
- Open-XY writes `crash.json` at the start after a crash, so a crash of the test can be recorded in the owner's set. A
  crash it blames on a mod skips only that file of it; one it can't place keeps the mods off for a start.
- A project opened in the test finds only the ZIP's mods.
- A build folder, an `os.ldr` and `--persist` have no set of their own: they run on, and `--persist` adds to, the owner's.
- Before protocol 1.59 the ZIP's mods are added to the owner's and stay; `xyf` says so.
