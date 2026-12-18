# Keep a development build across restarts

Use a CLI with `--persist` and XY Forever firmware that speaks protocol 1.41 or later in the 1.x series.
Both sides must support saving a startup image. Older firmware can still use the default one-time trial.

```sh
xyf dev --persist ../builds/mine-001
```

Connect only the intended OP-XY. `--persist` checks for other units before an automatic restart and again before upload.
Pass the whole Open-XY build folder so the catalog, display assets and presets travel with the image. The CLI
checks the image and content against the SDK manifest and verification record, even when you point it at the
build's `candidate/` folder. Wait for the build to finish. A standalone folder can supply its own content.
A single Open-XY `os.ldr` uses official content. An image that is not an Open-XY build boots as given: no content,
packs or mods; the save leaves the content as it is, and a build that ships `content/` with one is refused. When
the CLI can't tell (no `xyf stock-os` copy or `--sdk` profile), a bare image boots as given and one with `content/`
is refused. The command never changes settings. With **Menu at power-on** set to
**Play held** (the default), an ordinary start boots the saved image without a computer, and holding PLAY opens the
menu. With **Always**, the menu opens at every power-on and boot (m4) starts the saved build; the CLI says so after
the save. A deliberate [`xyf menu` request](operating/menu-restart.md) also opens the menu on supported operating systems.

The CLI rotates three library entries, **Development A**, **B** and **C**. It stages and verifies the next entry
before asking the device to save it. A second package session or an intervening USB or MTP file change
invalidates the upload's save request. Repeat the upload to verify the files again.
XY Forever refuses to save while configuration or pack changes are pending. Packs apply to every base.
Boot the saved setup first to finish applying your changes. XY Forever uses its content journal, saves the base, sets the default and
records the configuration fingerprint. It remains in the menu while the CLI checks the saved selection, image and
live content. Only then does the CLI request a boot. A successful request cannot establish
that the running OS is stable. Try unfamiliar firmware once before saving it.

## Roll back or try something else

- To switch back, hold PLAY at power-on, open **Firmware**, highlight the previous entry with knob 1, select it
  with knob 2 and press m4. The menu reinstalls the corresponding content. The previous selection is printed
  during upload. Keep important build folders on your computer because later saves reuse older slots.
- To delete a saved build, open **Firmware**, highlight it with knob 1 and press m4: it shows **delete**, and the
  next boot deletes it and frees its space. Press m4 again, or m4 on its **Changes** row, to keep it. The firmware
  that runs now, the one that boots next, the default and OP-XY 1.2.1 stay; m4 says why. The freed slot is reused by
  a later `xyf dev --persist`.
- To try another build once, run `xyf dev ../builds/mine-002` without `--persist`. The next plain power-on
  restores your saved build and its content.
- With `--watch --persist` each new build becomes the saved choice. Omit both flags to test one image once.

If an upload fails, the previously selected entry remains intact. If a connection drops during the save, the
device may finish independently. Check **Firmware** before retrying. Allow unfinished content
recovery to complete. Apply or undo pending changes first. A full library, an unrelated entry occupying the
spare slot, another firmware named like the slot or an invalid saved configuration can prevent a save. The web
app's Custom firmware can replace a saved slot's image; it keeps the slot's name, so the next save still rotates into it. On builds with on-device mod building enabled,
turn off selected mods before saving a complete firmware image.
