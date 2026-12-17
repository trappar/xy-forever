# The Device page

The web app's **Device** page (`src/pages/device.tsx`), in full; the summary is in
[the web app's README](../README.md#pages). It shows the build, what is running, what boots next, the saved mods
(`/yaffs2/xy-forever/config.json`) and the content state.

## Update

When a newer XY Forever release is available, the page shows its changes and an Update button. When the site has a
canary, the page offers a choice of Stable or Canary (experimental; kept in this browser). Clicking Update
shows five steps that tick themselves: it downloads and verifies the release, sends it, writes and reads it back
(a bar from the device's own progress, sectors written then read back), restarts straight into the XY Forever menu
and checks the running image. When the OP-XY stops answering for 2 s the bar says so; when it does not come back
after the restart, the page asks for a power-on holding PLAY and reconnects by itself. USB control uses the usual device trust prompt.

## Custom firmware

Choose an `os.ldr` (refused with the reason when XY Forever would not boot it: `xyf dev`'s check, at most
8,257,024 bytes), add it under a name or replace one added before, here or by `xyf dev --persist`, confirm one warning,
and it is sent as a library entry of kind `user` (`src/components/custom-firmware.tsx`, `clients/ts/src/firmware.ts`).
A new name is refused when another firmware has it, case aside, or it is Development A, B or C (`xyf dev --persist`'s),
and a new firmware when the library holds 16. A replace keeps the name. The OP-XY's Firmware page lists it by its
name and starts it exactly as it is ([package files](../../docs/storage/packages.md)). What boots next does not change.
