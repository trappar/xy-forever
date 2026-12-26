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

## What the owner's set takes from a test

`state.json` comes back as it was, unknown fields included, but for the mods it has no entry for
(`open_xy::own_state`): theirs are copied from the test's, since [projects name a mod by its number](../../operating/open-xy-zip.md#mod-files).
A mod the owner's file holds keeps the owner's numbers, whatever the test did: Open-XY's loader moves a mod whose number
the build's own firmware uses. An entry with a number of the owner's (one the test had freed that way) is not copied: the
owner's loader gives that mod new numbers once it is installed. The file stays as it is when either one is damaged or
newer, when both together are more than Open-XY reads, or when there is no room to write it.

A project saved in the test may then hold other numbers than the owner's. Its `.oxy` file says which mod each one meant,
so Open-XY finds synths, drums and effects by their ID ([companions](https://github.com/etcetc000/open-xy/blob/595be63b/docs/projects.md),
read at `595be63b`). Not note players, which that file doesn't list there: a track with one opens whichever player has its
number. Nor a project without its `.oxy`.

Everything else of the test (settings, logs, unfinished starts, skipped mods) stays in its set, and `xyf` clears its
records before the next run. A crash is in neither yet: Open-XY keeps it in SDRAM, and its next start writes
`crash.json`, then skips the mod it blames or keeps all off. That start is the owner's, so each processor clears its
record as the owner's set comes back (`target/content/open_xy_crash.hpp`). A record from before the test is the owner's
and stays when the test did not start; when it did, the test's start has read it.

## Limits

- A project opened in the test finds only the ZIP's mods.
- A build folder, an `os.ldr` and `--persist` have no set of their own: they run on, and `--persist` adds to, the owner's.
- Before protocol 1.59 the ZIP's mods are added to the owner's and stay; `xyf` says so.
- An older XY Forever put on the OP-XY while `open-xy-own/` is there doesn't know it: every firmware starts with the
  test's mods, and an uninstall deletes the owner's. A newer one's menu brings them back. Open the menu before going back
  to an older version.
