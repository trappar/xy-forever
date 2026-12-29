# Keep a development build across restarts

`xyf dev --persist` saves a build as the startup firmware. It needs XY Forever 0.5.0 or later on the OP-XY.

```sh
xyf dev --persist ../builds/mine-001
```

Connect only the OP-XY that you want to use. `--persist` looks for other units before an automatic restart, and again before
the upload.

## What to pass

Wait until the build finishes. Then pass one of these:

- **The full Open-XY build folder.** The catalog, display assets, and presets then go with the image. The CLI checks the image
  and content against the SDK manifest and verification record, even if you give it the build's `candidate/` folder.
- **A standalone folder** with its own content.
- **A single Open-XY `os.ldr`.** It uses official content.
- **An image that isn't an Open-XY build.** It boots as it is: no content, packs, or mods. The save doesn't change the
  content. The CLI refuses such an image if it has a `content/` folder.

The CLI may not be able to tell what an image is, if there is no `xyf stock-os` copy or `--sdk` profile. In that case, a bare
image boots as it is, and the CLI refuses an image with `content/`.

## What starts next

The command never changes settings. The result depends on **Settings → start-up → menu at power-on**:

- **play held** (the default): the saved image starts at power-on without a computer. Hold PLAY to open the menu.
- **always**: the menu opens at every power-on, and boot (m4) starts the saved build. The CLI tells you this after the save.

A deliberate [`xyf menu` request](operating/menu-restart.md) also opens the menu on supported operating systems.

## How the save works

The CLI uses three library entries in turn: **Development A**, **B**, and **C**. It uploads the next entry and checks it
before it asks the device to save it. If a second package session starts, or a file changes over USB or MTP, the save request
is no longer valid. Upload again to check the files again.

XY Forever refuses to save while configuration or pack changes wait. Packs apply to every base. Boot the saved setup first to
apply your changes.

XY Forever then does these steps:

1. It uses its content journal and saves the base.
2. It sets the startup firmware and records the configuration fingerprint.
3. It stays in the menu while the CLI checks the saved selection, image, and live content.
4. The CLI requests a boot, only after these checks.

A successful request can't show that the running OS is stable. Boot unfamiliar firmware once before you save it.

## Go back or try something else

- **To go back to the previous build:** hold PLAY while you turn on the OP-XY and open **Firmware**. Turn knob 1 to the
  previous entry, push it to select it as the startup firmware, and press m4. The menu reinstalls the content of that entry.
  The CLI prints the previous selection during the upload.
- **To delete a saved build:** open **Firmware**, turn knob 1 to the build, and press m4. The menu shows **delete**, and the
  next boot deletes the build and frees its space. To keep it, press m4 again, or press m4 on its **Changes** row. You can't
  delete the startup firmware or OP-XY 1.2.1, and m4 shows the reason. A later `xyf dev --persist` uses the free entry.
- **To try another build once:** run `xyf dev ../builds/mine-002` without `--persist`. The next power-on without a key
  restores your saved build and its content.
- **With `--watch --persist`,** new builds become the startup firmware. If more than one build finishes between checks, the
  CLI saves and boots only the newest. Don't use these flags to test one image once.

Keep important build folders on your computer, because later saves use the older entries again.

## If a save fails

If an upload fails, the previously selected entry doesn't change. If the connection drops during the save, the device may
finish without the computer. Check **Firmware** before you try again. If a content recovery isn't complete, let it finish.

These conditions can prevent a save:

- Changes wait. Apply or undo them first.
- The library is full.
- An unrelated entry uses the free entry's place.
- Another firmware has the same name as the entry.
- The saved configuration isn't valid.

The website's Firmware page can replace the image of a saved entry. The entry keeps its name, so a later save can still use
it.
