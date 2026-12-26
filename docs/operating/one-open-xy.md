# One Open-XY that loads mods

Part of [Operating the device](../OPERATING.md). The ZIP and its files: [Importing Open-XY builder ZIPs](open-xy-zip.md).

The library holds one build with the loader. `addOpenXyFirmware` and `xyf add` put another, newer or older, in its place: same id, name and startup choice. Which entry that is (`findOpenXy`, `find_open_xy`): `kind: open-xy` with `loader: yes`, no `source` (a `xyf dev` slot has one); of several, the startup one, else the first. When none says `loader`, an entry without the field counts once a loader has run (`open-xy/logs/status-audio.json` or `status-gui.json`): an Open-XY that setup took over. A build with the loader can't replace another entry while there is one.

`manifest.json` gets `version` from `build.json`, with ` beta` after it when its optional `channel` is `beta`, and its optional `interface` (`1.1`, which no reader uses yet).

- **Startup:** restoring official content makes that firmware the startup one, so the choice is made again right after it. The OP-XY stores a choice at a quiet moment, about a second later, and never during an upload, so the update waits for it (`config.get` `saving`, up to 30 s) before it sends the build. A delete mark on the entry is taken away.
- **Mods that are off:** a mod in the ZIP whose file is on the OP-XY and that is off (`enabled: false`, or a switch that waits says so, which goes before it) gets its new file and stays off. Every other one is turned on, also one that is off without its file: it was deleted. That one's file goes last, so that a cut never leaves it there and off. A page names the mods just chosen on it (`turnOn`), which are turned on in any case.
- **A cut** leaves the old entry, the new one, or none (the menu opens, and the next try adds it as a new one, which keeps the startup choice when its id is `user-open-xy` again). The same update again finishes it, and repairs a content switch that was cut. Only a cut between the restore and that write leaves OP-XY 1.2.1 as the startup firmware.
- **Once the new build is in place** its mods must be able to load, so [step 3](open-xy-zip.md#mod-files) also empties `skipped`, and then `logs/starting.json`, `logs/starting-gui.json` and `crash.json` go, and a `next-start.json` of a newer version, which an older loader follows at every start.
