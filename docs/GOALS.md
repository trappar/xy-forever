# XY Forever: goals

XY Forever is a firmware manager, with sound packs, that runs before the OP-XY
software. Once it is installed, the user never needs the stock bootloader or
the dev menu again. Trying out firmware and mods should be easy.

XY Forever is a manager for Open-XY: it installs and boots Open-XY like any firmware, and (planned, #428) turns
loadable mods on or off for the next boot and takes `.xymod` files a user uploads on the website. It never builds
mods and never reads Open-XY's catalog; the Open-XY website hosts that (decisions below).

It supports OP-XYs on 1.2.1 only: it is installed from the 1.2.1 bootloader's dev menu,
and a device updated to 1.2.5 cannot be downgraded with the built-in firmware updater.

## Contents

- [Features](goals/features.md): the features: normal startup, UI, firmware library, USB file access, official updates, mods, update manager, uninstall, safety
- [How it works](goals/how-it-works.md): what stays and what changes, no embedded OS, the two processors, stock code as a driver layer, booting, updates, mods
- [Roadmap](goals/roadmap.md): the roadmap; the shape (decided by the maintainer); the biggest unknowns
- [Decisions](goals/decisions.md): the decisions: the name, the 1.2.1 bootloader, no embedded OS, the protocol, mods, content,
  packages, what is not planned
