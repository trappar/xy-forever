# Try a mod you are writing: `mods dev`

Part of [Operating the device](../OPERATING.md) (#204). A firmware developer's [`xyf dev`](../develop/firmware.md) (#284) boots Open-XY's own build instead, with the same converge once.

`mods dev` builds on the device: it needs firmware built with mods on (`XYF_MODS` 1, #414); the launch build answers
its mods.apply `unsupported`.

```sh
uv run xyf-host mods dev DIR/mods/opxy-1.2.1/<generation>/<mod>   # or the generation folder with --only ID
```

Run `modkit split` on your kit first. When the OP-XY is not at its XY Forever menu (off, or in its OS), `mods dev`
says once "Power the OP-XY off, then on holding PLAY (let go at the logo)" and waits for the serial port (with Settings
→ start-up → menu at power-on set to always, turning it on is enough). Then one line per phase, in order, with its time:

- **push:** the mod and its base as a development set, in `mods/dev-<generation>/` ("base: up to date",
  "navi: sent 3 of 23 files (12 KB)": only files whose content changed are sent; older development sets are removed). It never mixes with your saved mods, whatever kit generation it is from, and
  the Mods page does not list it ([the store](../storage/mods-store.md)).
- **build:** the mod alone, on the saved base and Mod memory, into `mods-a` or `mods-b` (the slot your saved
  mods are not in). Every new version builds again.
- **boot:** its content installed, then it boots once (`menu.converge` mode 2).

Nothing saved changes: the selection, Mod memory and the default stay. While the build is in use, the device's and the
web app's Mods pages and `mods status` say so. The next plain power-on goes back to your saved setup by itself
([convergence](../architecture/boot/convergence.md)); with menu at power-on set to always the menu opens instead (its
Changes row counts what the next boot changes), ready for the next `mods dev`. A device refusal is printed in plain words; a base
XY Forever does not know needs `--unverified`; `--base ID` names the stock entry when nothing is saved; `--verbose`
adds the connection, every package and the jobs.
