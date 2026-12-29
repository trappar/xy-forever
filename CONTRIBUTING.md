# Contributing to XY Forever

[← XY Forever](README.md)

I develop XY Forever with coding agents, and the repository is set up for them. Agents start with [AGENTS.md](AGENTS.md).
The reference in `docs/` is for them too: hardware, storage, the protocol, the boot path, and the device safety rules. You can
also work by hand, with the same commands.

[GitHub issues](https://github.com/trappar/xy-forever/issues) track the work. All changes go through pull requests.

## Try the source

You need git and [mise](https://mise.jdx.dev/installing-mise.html), which installs every other pinned tool.

```sh
git clone https://github.com/trappar/xy-forever.git
cd xy-forever
mise trust && mise install
mise run test tests/test_setup.py tests/test_protocol_spec.py
```

## Set up with a coding agent

Make an empty workspace folder and open your coding agent in it. Then paste this prompt:

> Set me up to develop XY Forever in this folder. Clone https://github.com/trappar/xy-forever.git,
> read xy-forever/AGENTS.md, and follow xy-forever/ONBOARDING.md. Run each command and ask
> me only for what needs my hands or my decision. When setup is done, tell me how to
> start the next session, and whether to do the first device install now.

In later sessions, open the agent in the workspace folder and say "Continue development". If your agent doesn't load
`AGENTS.md` automatically, tell it to read that file first.

## Set up by hand

[ONBOARDING.md](ONBOARDING.md) lists every step and the supported hosts. These are the main steps on macOS:

```sh
xcode-select --install
brew install mise libusb && brew install --cask docker
git clone https://github.com/trappar/xy-forever.git && cd xy-forever && mise trust && mise install
mise run setup
gh auth login
```

`mise tasks` lists every command. These are the most common ones:

| Command | What it does |
|---|---|
| `mise run test-changed` | The tests that cover what you changed |
| `mise run check` | The full pull request check: lint, the firmware build, and every test tier except the sweeps |
| `mise run build` | Build the firmware (`os.ldr`) in the pinned Linux container |
| `mise run web` | The website's dev server. `pnpm dev` does the same. `pnpm test`, `pnpm lint`, and `pnpm typecheck` also work from the root |
| `mise run sim` | The device simulator, for the website and clients without an OP-XY |

## What needs your own OP-XY

Firmware builds run in a pinned container and need no device. The same tree builds the same `os.ldr` on every computer.

You need the stock 1.2.1 files from your own OP-XY to run the simulator, run the device tests, or install your build. Never
distribute or commit these files. If they are missing, the tests that need them skip. The
[first device install](docs/operating/first-install.md) copies them from the device. [SAFETY.md](docs/SAFETY.md) has the
rules for all work on a device.

## Where things are

| Path | What |
|---|---|
| `target/` | The firmware: the boot path, the menu, and the USB service (C++) |
| `native/` | Shared C++: file formats, hashes, and content |
| `host/` | C++ for the computer: the device simulator, the bindings for the tests, and host tools |
| `xyf_dev/` | Python: the build, host tools, the simulator's driver, and test helpers |
| `web/` | The website ([README](web/README.md)) |
| `clients/ts/` | The TypeScript client ([README](clients/ts/README.md)) |
| `clients/python/` | The Python client and `xyf`, `xy-forever` on PyPI ([README](clients/python/README.md)) |
| `protocol/` | The serial protocol's specification |
| `docs/` | The reference. The [code map](docs/architecture/code-map.md) explains each file |
