# Firmware development with XY Forever

[← XY Forever](../../README.md)

XY Forever turns an OP-XY into a test bench for custom firmware: Open-XY machines and extensions, or any full
`os.ldr` of your own. `xyf` (the [`xy-forever`](https://pypi.org/project/xy-forever/) package) checks a build,
sends it with its content and boots it, all from your terminal:

- **No dev menu, no reflashing.** Builds go into XY Forever's firmware library over USB; the boot partition is
  never written.
- **Try once by default.** `xyf dev` boots a build one time. The next plain power-on goes back to your saved
  setup, so a broken build can't strand you.
- **No hands on macOS and Windows.** With the OP-XY in its OS, `xyf dev` asks it over USB MIDI to restart into the
  XY Forever menu, then pushes and boots the next build.
- **Always a way back.** If a build hangs or crashes, power on holding ▶ (PLAY): the menu opens, ready for the next
  `xyf dev`.

An agent can run every step but a power cycle.

## What you need

- An OP-XY with [XY Forever installed](../guide/install.md) and up to date (on the website: **Connect device**, then **Update** on the Device page).
- macOS, Linux or Windows, and what Open-XY's
  [build guide](https://github.com/etcetc000/open-xy/blob/staging/docs/build.md) asks for.
- Python 3.11 or later in a virtual environment, shared by Open-XY's `sdk.py` and `xyf`. A stock Mac has only
  `python3` 3.9: [uv](https://docs.astral.sh/uv/) brings its own Python.

## Set up once

```sh
git clone https://github.com/etcetc000/open-xy && cd open-xy
uv venv --python 3.12 .venv && source .venv/bin/activate   # Windows: .venv\Scripts\activate
uv pip install xy-forever                                    # the command is xyf
python sdk.py toolchain fetch
python sdk.py new --repository --id mymachine --name "My Machine" --out ../mymachine
xyf stock-os                                                 # prints the path of the stock OS 1.2.1 image
```

`xyf stock-os` copies stock OS 1.2.1 from your OP-XY's own library, checks it and prints its path. That path is
`STOCK` below; quote it, as it may hold spaces.

## The loop

From the Open-XY checkout, with the environment active:

```sh
python sdk.py build --machine ../mymachine --stock-os "STOCK" --out ../builds/mine-001
xyf dev ../builds/mine-001
```

After an edit, build into a new folder, passing the last build's layout so the machine keeps its numbers:

```sh
python sdk.py build --machine ../mymachine --stock-os "STOCK" --layout ../builds/mine-001/layout.json \
    --out ../builds/mine-002
xyf dev ../builds/mine-002
```

`xyf dev` prints one line per step (`xyf dev: pushed ...`, then `xyf dev: ... started once`; `--verbose` adds each
step's time) and exits 0 only when the build booted. A refusal says why. `xyf dev --watch ../builds` watches for
new builds until you press Ctrl-C. If several finish between checks, only the newest boots. By default it boots
once. Add `--persist` to save it as the startup firmware. From outside the checkout, add `--sdk OPEN_XY`.

To tell a build apart in the menu, name it: `xyf dev ../builds/mine-002 --name "With Morph32"`. Give the name on
every push ([the rules](../../clients/python/README.md#the-loop)).

## Other ways to boot a build

| Command | What it does |
|---|---|
| `xyf dev BUILD` | Boot once; the next plain power-on returns to your saved setup. |
| `xyf dev --persist BUILD` | Save it as the firmware that starts, verify it, then boot it ([details](../persistent-boot.md)). |
| `xyf add open-xy.zip` | Add a builder ZIP from open-xy.com to the library (`--name`, `--replace ID`); one that loads mods updates the one there. |
| `xyf dev open-xy.zip` | Try a builder ZIP once with only its own mods; the ones on the OP-XY are back at the next start. |
| `xyf dev path/to/os.ldr` | Any full firmware image. One that isn't an Open-XY build boots as given, with no content changes. |
| `xyf menu` | Restart the OP-XY into the XY Forever menu. |
| `xyf logs` | Copy the OS's logs and XY Forever's reports into `./xyf-logs` and print the newest OS log's tail. |
| `xyf settings` | List the OP-XY's settings; `xyf settings set saver off` changes one as its knob does. |

Try unfamiliar firmware once before you persist it. Every flag and output line:
[the `xyf` reference](../../clients/python/README.md).

## Live testing with opxy-dev

[`opxy-dev`](https://github.com/trappar/opxy-dev) drives the OP-XY's running OS from your computer, so you can check
a build without touching the device. `screenshot`, `state`, `pattern` and `key` need Open-XY's
[developer tools](https://github.com/etcetc000/open-xy/blob/staging/docs/dev-tools.md) in the build: add
`--extension extensions/dev`, from an Open-XY checkout on `staging`. `synth` and `note` work on any OS 1.2.1.

```sh
uv tool install git+https://github.com/trappar/opxy-dev
python sdk.py build --machine ../mymachine --extension extensions/dev --stock-os "STOCK" --out ../builds/mine-003
xyf dev ../builds/mine-003
opxy-dev synth --track 1 --engine organ     # pick a track's synth engine
opxy-dev note --channel 1 --note 60         # play a note
opxy-dev key --key KSeq --key KStep3        # press keys
opxy-dev screenshot shot.png                # save the screen as a PNG
opxy-dev state                              # the OS's UI state
```

In the Open-XY checkout, `python sdk.py dev` has the same commands. Put together, `xyf dev` then `opxy-dev` gives a
build, boot, play and look loop that a script or a coding agent can run end to end.

## Limits

- **Memory:** machines and extensions share one region of fixed size; `sdk.py build` refuses a build over it.
- **Content:** a build may replace the catalog, `op1_factory.json`, but not official content files.
- **The push** sends the whole `os.ldr` (about 2.3 MB) each time it changes.
- **The first `xyf dev`** on an OP-XY records its official content once (`recorded the 1.2.1 content`, about 45 s).
- **No stability checks** before a build boots. A build that crashes or hangs the OS needs a power-on holding PLAY.
  On Linux, every OS start needs a power cycle to get back to the menu.
- **Base firmware:** builds are made against stock OS 1.2.1.
