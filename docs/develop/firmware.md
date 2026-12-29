# Firmware development with XY Forever

[← XY Forever](../../README.md)

With XY Forever, you can test custom firmware on an OP-XY: Open-XY machines and extensions, or your own full `os.ldr`.
`xyf` (the [`xy-forever`](https://pypi.org/project/xy-forever/) package) checks a build, sends it with its content, and
boots it from your terminal.

- **You don't use the dev menu.** `xyf` sends builds to XY Forever's firmware library over USB. It never writes to the boot
  partition.
- **A build boots once by default.** The next power-on without a key starts your saved setup, so you can always leave a
  broken build.
- **On macOS and Windows, you don't touch the device.** `xyf dev` asks the running OS over USB MIDI to restart into the XY
  Forever menu. Then it sends the next build and boots it.
- **You can always go back.** If a build hangs or crashes, turn off the OP-XY. Then hold ▶ (PLAY) while you turn it on. The
  menu opens and is ready for the next `xyf dev`.

An agent can do every step except a power cycle.

## What you need

- An OP-XY with the latest [XY Forever](../guide/install.md). To update it on the website, select **Connect device**, then
  **Update** on the Device page.
- macOS, Linux, or Windows, and the tools in Open-XY's
  [build guide](https://github.com/etcetc000/open-xy/blob/staging/docs/build.md).
- Python 3.11 or later in a virtual environment. Open-XY's `sdk.py` and `xyf` share it. A stock Mac has only `python3`
  3.9, but [uv](https://docs.astral.sh/uv/) installs its own Python.

## Set up once

```sh
git clone https://github.com/etcetc000/open-xy && cd open-xy
uv venv --python 3.12 .venv && source .venv/bin/activate   # Windows: .venv\Scripts\activate
uv pip install xy-forever                                    # the command is xyf
python sdk.py toolchain fetch
python sdk.py new --repository --id mymachine --name "My Machine" --out ../mymachine
xyf stock-os                                                 # prints the path of the stock OS 1.2.1 image
```

`xyf stock-os` copies stock OS 1.2.1 from your OP-XY's own library, checks it, and prints its path. Use that path for
`STOCK` below. Put it in quotation marks, because it may contain spaces.

## The loop

In the Open-XY checkout, with the environment active:

```sh
python sdk.py build --machine ../mymachine --stock-os "STOCK" --out ../builds/mine-001
xyf dev ../builds/mine-001
```

After an edit, build into a new folder. Use the layout of the last build, so that the machine keeps its numbers:

```sh
python sdk.py build --machine ../mymachine --stock-os "STOCK" --layout ../builds/mine-001/layout.json \
    --out ../builds/mine-002
xyf dev ../builds/mine-002
```

`xyf dev` prints one line for each step: `xyf dev: pushed ...`, then `xyf dev: ... started once`. It exits 0 only if the
build booted. If it refuses a build, it prints the reason.

- `--verbose` adds the time of each step.
- `--persist` saves the build as the startup firmware.
- `--watch ../builds` watches for new builds until you press Ctrl-C. If more than one build finishes between checks, only
  the newest boots.
- `--sdk OPEN_XY` tells `xyf` where the checkout is, if you run it from another folder.

## Other ways to boot a build

| Command | What it does |
|---|---|
| `xyf dev BUILD` | Boot a build once. The next power-on without a key starts your saved setup. |
| `xyf dev --persist BUILD` | Save a build as the startup firmware, check it, then boot it ([details](../persistent-boot.md)). |
| `xyf add open-xy.zip` | Add a builder ZIP from open-xy.com to the library (`--name`, `--replace ID`). A build that loads mods updates the one in the library. |
| `xyf dev open-xy.zip` | Boot a builder ZIP once, with only its own mods. The next start uses the mods on the OP-XY again. |
| `xyf dev path/to/os.ldr` | Boot any full firmware image. If it isn't an Open-XY build, it boots as it is, with no content changes. |
| `xyf menu` | Restart the OP-XY into the XY Forever menu. |
| `xyf logs` | Copy the OS's logs and XY Forever's reports to `./xyf-logs`, and print the end of the newest OS log. |
| `xyf settings` | List the OP-XY's settings. `xyf settings set saver off` changes one, as its knob does. |

Boot unfamiliar firmware once before you use `--persist`. [The `xyf` reference](../../clients/python/README.md) explains the
output lines.

## Test live with opxy-dev

[`opxy-dev`](https://github.com/trappar/opxy-dev) controls the OP-XY's running OS from your computer, so you can
check a build without touching the device. `synth` and `note` work on any OS 1.2.1. `screenshot`, `state`, `pattern`, and
`key` need Open-XY's [developer tools](https://github.com/etcetc000/open-xy/blob/staging/docs/dev-tools.md) in the build.
To add them, use `--extension extensions/dev` in an Open-XY checkout on `staging`.

```sh
uv tool install git+https://github.com/trappar/opxy-dev
python sdk.py build --machine ../mymachine --extension extensions/dev --stock-os "STOCK" --out ../builds/mine-003
xyf dev ../builds/mine-003
opxy-dev synth --track 1 --engine organ     # select a track's synth engine
opxy-dev note --channel 1 --note 60         # play a note
opxy-dev key --key KSeq --key KStep3        # press keys
opxy-dev screenshot shot.png                # save the screen as a PNG
opxy-dev state                              # the OS's UI state
```

In the Open-XY checkout, `python sdk.py dev` has the same commands. With `xyf dev` and `opxy-dev`, a script or a coding
agent can build, boot, play, and look at the result with no help.

## Limits

- **Memory:** machines and extensions share one region of fixed size. `sdk.py build` refuses a build that is too large for it.
- **Content:** a build may replace the catalog, `op1_factory.json`, but not the official content files.
- **Upload:** `xyf` sends the full `os.ldr` (about 2.3 MB) each time it changes.
- **First run:** the first `xyf dev` on an OP-XY records its official content once (`recorded the 1.2.1 content`). This
  takes about 45 s.
- **Stability:** `xyf` doesn't check that a build is stable. If a build crashes or hangs the OS, hold PLAY while you turn on
  the OP-XY.
- **Linux:** you need a power cycle to go back to the menu after each OS start.
- **Base firmware:** you build against stock OS 1.2.1.
