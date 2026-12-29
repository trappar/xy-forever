# XY Forever documentation

[← XY Forever](../README.md)

## For OP-XY owners

| | |
|---|---|
| [Install](guide/install.md) | What you need, how to install from the website, and what the first start does |
| [The menu](guide/menu.md) | Keys and knobs, firmware, sound packs, mods, and settings |
| [The website](guide/website.md) | Firmware, content, mods, files, updates, and uninstall from your browser |
| [Open-XY](guide/open-xy.md) | How to use XY Forever with Open-XY, and how to install new Open-XY builds |
| [Troubleshooting](guide/troubleshooting.md) | How to repair a problem, go back to stock, uninstall, and report a problem |

## For firmware and tool developers

| | |
|---|---|
| [Firmware development](develop/firmware.md) | How to build Open-XY or your own firmware, start it with `xyf`, and test it live with `opxy-dev` |
| [Talking to XY Forever](develop/clients.md) | The `xyf` command line, the Python and TypeScript clients, and the serial protocol |
| [Keep a development build](persistent-boot.md) | `xyf dev --persist`: a build that starts at each power-on |

## For contributors

Start with [Contributing](../CONTRIBUTING.md). The rest of this folder is the reference for contributors and their coding
agents. Agents start with [AGENTS.md](../AGENTS.md).

| | |
|---|---|
| [Architecture](ARCHITECTURE.md) | Design, the boot flows, and where the code is |
| [Hardware](HARDWARE.md) | Stock addresses, keys, display, storage, `.tfw`, and reverse-engineering tools |
| [Storage](STORAGE.md) | The files XY Forever keeps on the OP-XY, and their formats |
| [Protocol](PROTOCOL.md) | The serial protocol, command by command |
| [Safety](SAFETY.md) | The rules for anything that touches a device |
| [Operating](OPERATING.md) | Tools, checks, device sessions, and installs |
| [Goals](GOALS.md) | Product scope and decisions |
