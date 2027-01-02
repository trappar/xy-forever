<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/logo-dark.svg">
    <img alt="XY Forever" src="docs/assets/logo-light.svg" width="352">
  </picture>
</p>

<p align="center">
  <b>Keep your OP-XY open. Forever.</b><br>
  Dual boot stock firmware, Open-XY and your own builds, and manage your sound packs, from a menu that runs before
  the OS.
</p>

<p align="center">
  <img alt="The XY Forever menu on the OP-XY's screen: firmware Open-XY 0.0.8, sound packs, mods, device, settings, boot" src="web/src/assets/menu-open-xy.png" width="480">
</p>

<p align="center">
  <a href="https://github.com/trappar/xy-forever/actions/workflows/ci.yml"><img alt="CI" src="https://github.com/trappar/xy-forever/actions/workflows/ci.yml/badge.svg?branch=main"></a>
  <a href="https://github.com/trappar/xy-forever/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/trappar/xy-forever?label=release&color=ffa500"></a>
  <a href="https://pypi.org/project/xy-forever/"><img alt="PyPI" src="https://img.shields.io/pypi/v/xy-forever?label=xyf"></a>
  <a href="LICENSE"><img alt="MIT licence" src="https://img.shields.io/github/license/trappar/xy-forever"></a>
</p>

<p align="center">
  <a href="https://xy-forever.trappar.com"><b>Install from the website</b></a> ·
  <a href="docs/guide/install.md">Install guide</a> ·
  <a href="docs/develop/firmware.md">Firmware development</a>
</p>

---

XY Forever is a firmware manager for the teenage engineering OP-XY. It keeps a library of firmware on the device
and lets you pick which one starts. Choose an official OS from a `.tfw` file, an [Open-XY](https://open-xy.com) build, or a
custom image of your own. Each firmware gets the content it needs, and your sound packs stay installed whichever
one boots.

- **Normal start-up stays normal.** Power on and your chosen firmware starts at close to stock speed. Hold ▶ (PLAY)
  at power-on to open the menu.
- **The bootloader is never touched.** XY Forever is loaded by the OP-XY's own 1.2.1 bootloader, so holding COM at
  power-on still reaches teenage engineering's recovery menu.
- **Manage it from your browser.** The [website](https://xy-forever.trappar.com) installs XY Forever, adds and
  removes firmware, turns sound packs and Open-XY's mods on and off, updates XY Forever and uninstalls it.
- **Built for developers too.** `xyf` sends a firmware build to the OP-XY and boots it from your terminal, with no
  hands on the device.

## For OP-XY owners

| | |
|---|---|
| [Install](docs/guide/install.md) | What you need, installing from the website, and what the first start does |
| [The menu](docs/guide/menu.md) | Keys and knobs, picking firmware, sound packs, mods, settings |
| [The website](docs/guide/website.md) | Firmware, content, mods, files, updates and uninstall from your browser |
| [Open-XY](docs/guide/open-xy.md) | Using XY Forever alongside Open-XY, and installing new Open-XY builds |
| [Troubleshooting](docs/guide/troubleshooting.md) | When something goes wrong, going back to stock, uninstalling, reporting a problem |

## For developers

| | |
|---|---|
| [Firmware development](docs/develop/firmware.md) | Build Open-XY or your own firmware and boot it with `xyf`; live testing with `opxy-dev` |
| [Talking to XY Forever](docs/develop/clients.md) | The `xyf` command line, the Python and TypeScript clients, and the serial protocol |
| [Contributing](CONTRIBUTING.md) | Working on XY Forever itself |

## How it works

XY Forever is a second-stage `os.ldr`, not a bootloader. The real 1.2.1 bootloader loads it from the OP-XY's boot
partition, exactly as it would load the stock OS; XY Forever then starts the firmware you picked from its library
in `xy-forever/` on the device. Every guide and the deep reference (hardware, storage formats, the protocol,
the boot path, written for contributors and their coding agents) are listed in the
[documentation index](docs/README.md).

XY Forever is an independent project, not made or endorsed by teenage engineering. Back up your projects before you
install it.

## Licence

MIT ([LICENSE](LICENSE)).

If XY Forever is useful to you, you can [buy me a coffee](https://buymeacoffee.com/trappar).
