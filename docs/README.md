# XY Forever documentation

[← XY Forever](../README.md)

## For OP-XY owners

| | |
|---|---|
| [Install](guide/install.md) | What you need, installing from the website, and what the first start does |
| [The menu](guide/menu.md) | Keys and knobs, picking firmware, sound packs, settings |
| [The website](guide/website.md) | Firmware, sound packs, files, updates and uninstall from your browser |
| [Open-XY](guide/open-xy.md) | Using XY Forever alongside Open-XY, and installing new Open-XY builds |
| [Troubleshooting](guide/troubleshooting.md) | When something goes wrong, going back to stock, uninstalling, reporting a problem |

## For firmware and tool developers

| | |
|---|---|
| [Firmware development](develop/firmware.md) | Build Open-XY or your own firmware and boot it with `xyf`; live testing with `opxy-dev` |
| [Talking to XY Forever](develop/clients.md) | The `xyf` command line, the Python and TypeScript clients, and the serial protocol |
| [Keep a development build](persistent-boot.md) | `xyf dev --persist`: a build that starts by itself |

## For contributors

[Contributing](../CONTRIBUTING.md) is the place to start. The rest of this folder is the reference, written for
contributors and their coding agents; [AGENTS.md](../AGENTS.md) is the agents' entry point.

| | |
|---|---|
| [Architecture](ARCHITECTURE.md) | Design, the boot flows, where code lives |
| [Hardware](HARDWARE.md) | Stock addresses, keys, display, storage, `.tfw`, reverse-engineering tools |
| [Storage](STORAGE.md) | The files XY Forever keeps on the OP-XY, and their formats |
| [Protocol](PROTOCOL.md) | The serial protocol, command by command |
| [Safety](SAFETY.md) | The rules for anything that touches a device |
| [Operating](OPERATING.md) | Tools, checks, device sessions and installs |
| [Goals](GOALS.md) | Product scope and decisions |
