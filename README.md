<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/logo-dark.svg">
    <img alt="XY Forever" src="docs/assets/logo-light.svg" width="352">
  </picture>
</p>

<p align="center">
  <b>Keep your OP-XY open. Forever.</b><br>
  Keep official firmware, Open-XY, and your own builds on one OP-XY. Select which one starts, and manage your sound
  packs, from a menu that opens before the OS.
</p>

<p align="center">
  <img alt="The XY Forever menu on the OP-XY's screen: firmware Open-XY 0.0.8, content, mods, settings, boot" src="web/src/assets/menu-open-xy.png" width="480">
</p>

<p align="center">
  <a href="https://github.com/trappar/xy-forever/actions/workflows/ci.yml"><img alt="CI" src="https://github.com/trappar/xy-forever/actions/workflows/ci.yml/badge.svg?branch=main"></a>
  <a href="https://github.com/trappar/xy-forever/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/trappar/xy-forever?label=release&color=ffa500"></a>
  <a href="https://pypi.org/project/xy-forever/"><img alt="PyPI" src="https://img.shields.io/pypi/v/xy-forever?label=xyf"></a>
  <a href="LICENSE"><img alt="MIT license" src="https://img.shields.io/github/license/trappar/xy-forever"></a>
</p>

<p align="center">
  <a href="https://xy-forever.trappar.com"><b>Install from the website</b></a> ·
  <a href="docs/guide/install.md">Install guide</a> ·
  <a href="docs/develop/firmware.md">Firmware development</a>
</p>

---

XY Forever is a firmware manager for the teenage engineering OP-XY. It keeps a library of firmware on the device, and
you select which one starts. You can add an official OS from a `.tfw` file, an [Open-XY](https://open-xy.com) build, or
your own image. Each firmware gets the content that it needs. Your sound packs stay installed for all of them.

- **Your OP-XY starts as usual.** Turn it on, and your startup firmware starts at close to stock speed. To open the
  menu, hold ▶ (PLAY) while you turn it on.
- **XY Forever never changes the bootloader.** The OP-XY's own 1.2.1 bootloader loads XY Forever. If you hold COM at
  power-on, teenage engineering's recovery menu still opens.
- **You manage it from your browser.** The [website](https://xy-forever.trappar.com) installs, updates, and uninstalls
  XY Forever. It also adds and deletes firmware, and turns sound packs and Open-XY's mods on or off.
- **It has tools for developers.** `xyf` sends a firmware build from your terminal to the OP-XY and starts it. You don't
  touch the device.

## For OP-XY owners

| | |
|---|---|
| [Install](docs/guide/install.md) | What you need, how to install from the website, and what the first start does |
| [The menu](docs/guide/menu.md) | Keys and knobs, firmware, sound packs, mods, and settings |
| [The website](docs/guide/website.md) | Firmware, content, mods, files, updates, and uninstall from your browser |
| [Open-XY](docs/guide/open-xy.md) | How to use XY Forever with Open-XY, and how to install new Open-XY builds |
| [Troubleshooting](docs/guide/troubleshooting.md) | How to repair a problem, go back to stock, uninstall, and report a problem |

## For developers

| | |
|---|---|
| [Firmware development](docs/develop/firmware.md) | How to build Open-XY or your own firmware, start it with `xyf`, and test it live with `opxy-dev` |
| [Talking to XY Forever](docs/develop/clients.md) | The `xyf` command line, the Python and TypeScript clients, and the serial protocol |
| [Contributing](CONTRIBUTING.md) | How to work on XY Forever itself |

## How it works

XY Forever is a second-stage `os.ldr`, not a bootloader. The 1.2.1 bootloader loads it from the OP-XY's boot partition,
exactly as it loads the stock OS. XY Forever then starts the firmware that you selected from its library, in
`xy-forever/` on the device.

The [documentation index](docs/README.md) lists all guides and the full reference: hardware, storage formats, the
protocol, and the boot path. The reference is for contributors and their coding agents.

XY Forever is an independent project. teenage engineering did not make it and does not endorse it. Back up your
projects before you install it.

## License

MIT ([LICENSE](LICENSE)).

If XY Forever is useful to you, you can [buy me a coffee](https://buymeacoffee.com/trappar).
