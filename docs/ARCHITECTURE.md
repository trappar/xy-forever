# XY Forever architecture

How XY Forever boots, how its two halves talk, and where the code is. Product
goals: [GOALS.md](GOALS.md). On-device files: [STORAGE.md](STORAGE.md). Addresses
and stock-code facts: [HARDWARE.md](HARDWARE.md). Roadmap: GitHub issues.

Status marks: **proven** (ran on the device), **built** (offline, verified, not
device-tested), **planned**.

## Contents

- [Boot](architecture/boot.md): the boot chain, the memory map (product), the processors, boot flows, boot model v3, writes
- [The link between the processors](architecture/link.md): the stock SPI request protocol, reopened at cold time
- [Simulator](architecture/simulator.md): the offline simulator
- [Simulator control](architecture/simulator-control.md): the simulator's control port: faults, power, device time, status
- [Bluetooth sender](architecture/bluetooth-sender.md) covers the two builds for an update over UART1, their last gate and every line on the page.
- [Bluetooth sender: question, uninstall and page](architecture/bluetooth-sender-page.md): when it asks for the version, the uninstall's rule, the page's lines
- [The line to the Bluetooth chip](architecture/bluetooth-line.md) has what was measured on a real OP-XY: a reopened port and the chip's times.
- [Bluetooth identity and owner decisions](architecture/bluetooth-identity.md) describes single-use holds, backups and interrupted first starts.
- [Bluetooth journal durability](architecture/bluetooth-durability.md) covers cached writes, interrupted publication and physical confirmation.
- [Terminal eMMC status](architecture/emmc-status.md) covers the isolated one-request diagnostic and physical confirmation.
- [Supervised eMMC snapshot](architecture/emmc-probe.md) covers passive controller observation, preflight and return to the menu.
- [Simulated eMMC flush](architecture/bluetooth-flush.md) explains how the journal checks card responses and why the stock call is unsuitable.
- [Supervised Bluetooth mode check](architecture/bluetooth-probe.md) covers the diagnostic build, cache observation and test procedure.
- [Bluetooth update simulation](architecture/bluetooth-simulator.md): the simulated chip, its controls and power-cut tests; [recovery](architecture/bluetooth-update.md): what the updater stores and does at each start
- [Self-update and build modes](architecture/build.md): self-update and uninstall, build modes (`xyf_build.py`), feature switches
- [Code map](architecture/code-map.md): where the code lives
- [Safety rules](architecture/code-rules.md): the rules for all code, versioned formats, native codec limits
