# Contributing to XY Forever

[← XY Forever](README.md)

XY Forever is developed with coding agents, and its repository is set up for them: [AGENTS.md](AGENTS.md) is
the entry point, and the reference under `docs/` (hardware, storage, the protocol, the boot path, the device safety
rules) is written for them. You can work by hand too; the commands are the same.

Work is tracked in [GitHub issues](https://github.com/trappar/xy-forever/issues) and lands through pull requests.

## Try the source

You need git and [mise](https://mise.jdx.dev/installing-mise.html), which installs every other pinned tool.

```sh
git clone https://github.com/trappar/xy-forever.git
cd xy-forever
mise trust && mise install
mise run test tests/test_setup.py tests/test_protocol_spec.py
```

## Set up with a coding agent

Make an empty workspace folder, open your coding agent in it and paste this prompt:

> Set me up to develop XY Forever in this folder. Clone https://github.com/trappar/xy-forever.git,
> read xy-forever/AGENTS.md, and follow xy-forever/ONBOARDING.md. Run each command and ask
> me only for what needs my hands or my decision. When setup is done, tell me how to
> start the next session, and whether to do the first device install now.

In later sessions, open the agent in the workspace folder and say "Continue development". If your agent doesn't load
`AGENTS.md` by itself, ask it to read that file first.

## Set up by hand

[ONBOARDING.md](ONBOARDING.md) lists every step and the supported hosts. In short, on macOS:

```sh
xcode-select --install
brew install mise libusb && brew install --cask docker
git clone https://github.com/trappar/xy-forever.git && cd xy-forever && mise trust && mise install
mise run setup
gh auth login
```

`mise tasks` lists every command. The ones you'll use most:

| Command | What it does |
|---|---|
| `mise run test-changed` | The tests that cover what you changed |
| `mise run check` | The full pull request check: lint, the firmware build, every test tier but the sweeps |
| `mise run build` | Build the firmware (`os.ldr`) in the pinned Linux container |
| `mise run web` | The website's dev server (`pnpm dev` does the same; `pnpm test`, `pnpm lint`, `pnpm typecheck` also work from the root) |
| `mise run sim` | The device simulator, for the website and clients without an OP-XY |

## What needs your own OP-XY

Firmware builds run in a pinned container and need no device: the same tree builds the same `os.ldr` everywhere.
The simulator, the device tests and installing your build need the stock 1.2.1 files from your own OP-XY, which are
never distributed or committed. Tests that need them skip when they're missing. The
[first device install](docs/operating/first-install.md) copies them off the device, and
[SAFETY.md](docs/SAFETY.md) sets the rules for anything that touches it.

## Where things are

| Path | What |
|---|---|
| `target/` | The firmware: the boot path, the menu and the USB service (C++) |
| `native/` | Shared C++: file formats, hashing, content handling |
| `host/` | C++ built for the computer: the device simulator, the tests' bindings, host tools |
| `xyf_dev/` | Python: the build, host tools, the simulator's driver and tests' helpers |
| `web/` | The website ([README](web/README.md)) |
| `clients/ts/` | The TypeScript client ([README](clients/ts/README.md)) |
| `clients/python/` | The Python client and `xyf`, `xy-forever` on PyPI ([README](clients/python/README.md)) |
| `protocol/` | The serial protocol's specification |
| `docs/` | The reference; the [code map](docs/architecture/code-map.md) goes file by file |
