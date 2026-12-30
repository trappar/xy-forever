# xy-forever

Boot your [Open-XY](https://github.com/etcetc000/open-xy) build, or any other full firmware image, on an OP-XY running
[XY Forever](https://xy-forever.trappar.com), without cloning XY Forever. `xyf` checks the image for the
library, uploads it with its content and boots it once by default. Use `xyf add open-xy.zip` (from open-xy.com) or `xyf dev --persist BUILD` to make a build the startup
firmware; hold PLAY at power-on to switch back in Firmware.

## Add OP-XY firmware

Run `xyf add opxy_firmware_1_2_6.tfw` to add an official firmware file. The OP-XY checks and unpacks it at
once at the menu, else at the next start. Add `--startup` to pick it for that start, or choose it later in Firmware. Run the command
again with another file to add more versions. This needs XY Forever protocol 1.49 or later. The
package sets its own name, so `--name` and `--replace` apply only to ZIPs.

## Stock recovery

On protocol 1.50 and later, `xyf recovery` checks and preserves OS 1.2.1 and its factory files independently.
To supply missing files, run `xyf recovery opxy_firmware_1_2_1.tfw`, restart the OP-XY and run `xyf recovery`
again. `xyf stock-os backup.ldr` saves the verified OS alone. Supply it with `xyf recovery backup.ldr`.
Keep the original archive for its factory files. Neither action changes the startup choice.

## Needs

- An OP-XY running XY Forever 0.5.0 or later, connected over USB (to update: **Connect device** on
  https://xy-forever.trappar.com, then **Update**).
- macOS, Linux or Windows, and Python 3.11 or later in a virtual environment (a stock Mac has only `python3` 3.9 and
  no `python`; [uv](https://docs.astral.sh/uv/) brings its own Python).
- An Open-XY checkout with its toolchain (`python sdk.py toolchain fetch`) and your machine (`python sdk.py new`).
  Open-XY's `sdk.py` runs in the same environment.

## Install

In your Open-XY checkout:

```sh
uv venv --python 3.12 .venv && source .venv/bin/activate    # or: python3.11 -m venv .venv (Windows: .venv\Scripts\activate)
uv pip install xy-forever                                    # with python3.11 -m venv: pip install xy-forever; the command is xyf
```

Or without installing: `uvx xy-forever dev BUILD` (or `pipx run xy-forever …`) runs `xyf` as `xy-forever`.

## The loop

In the checkout, with that environment active:

```sh
xyf stock-os            # once: prints "xyf stock-os: STOCK (2373336 bytes, SHA-256 checked, ...)"
python sdk.py build --machine ../mymachine --stock-os "STOCK" --out ../builds/mine-001
xyf dev ../builds/mine-001
```

`STOCK` is the path `xyf stock-os` printed: the os.ldr itself, under Open-XY's private folder
(`~/Library/Application Support/OPXY-SDK/private/stock-1.2.1/os.ldr` on macOS, the same under `~/.local/share/` on
Linux and `%LOCALAPPDATA%` on Windows); quote it. After an edit, build into a new folder with the last build's machine
numbers, as Open-XY's build asks: `python sdk.py build --machine ../mymachine --stock-os "STOCK" --layout
../builds/mine-001/layout.json --out ../builds/mine-002`, then `xyf dev ../builds/mine-002`. Or leave `xyf dev --watch
../builds` running to boot new builds once. If several finish between checks, only the newest boots.
With `--watch --persist`, the chosen build becomes the startup firmware.

In the menu the build is **Development build (xyf)**, or **Development A**, **B** or **C** with `--persist`. To call
it something else, add `--name`: `xyf dev ../builds/mine-001 --name "With Morph32"`. A name is 1 to 47 plain
letters, digits, spaces and signs (no `=`), and not one another firmware has. Each push writes the name anew, so give
it every time: a push without it goes back to the usual name. Saved builds take turns in three entries, so earlier
saves can keep the same name.

Any other firmware works too: `xyf dev FOLDER`, `xyf dev path/to/os.ldr`, or `xyf dev open-xy.zip` (the build
runs with only the ZIP's mods, and the mods on your OP-XY are back at the next start; `--persist` adds them to yours). The push line says
`open-xy` for exactly Open-XY's build on the stock OS (compared with the stock os.ldr and your checkout's profile, or,
for a build with full or fast memory, listed in the `manifest.json` that `sdk.py build` wrote beside it): only it may ship `content/`, and without it boots with the official content. Any other image is `custom`: it boots as
given (no content, packs or mods), and `content/` beside it is refused, as it is when `xyf` can't tell. `xyf logs` copies the OS's logs and XY Forever's reports of the last boot into `./xyf-logs` and prints the newest OS log's tail ([what it prints](https://github.com/trappar/xy-forever/blob/main/docs/operating/xyf-commands.md#xyf-logs)). On macOS and Windows (with `python-rtmidi`), `xyf menu` and `xyf dev` can restart OP-XY 1.2.1
and Open-XY builds into the menu over USB MIDI. See [automatic restart](https://github.com/trappar/xy-forever/blob/main/docs/operating/menu-restart.md).

## Settings

`xyf settings` lists the OP-XY's settings and what each value does; `xyf settings set saver off` changes one at once.
`usb mtp_only` needs `--yes`: it turns serial off until changed back on the OP-XY.
[Every line](https://github.com/trappar/xy-forever/blob/main/docs/operating/xyf-commands.md#xyf-settings).

## For AI agents

Run every step in a terminal and read its output; only the power cycle needs the person at the OP-XY.

The loop, in the Open-XY checkout with its Python 3.11+ environment active: edit the machine → `python sdk.py build
--machine M --stock-os "STOCK" --layout LAST/layout.json --out NEW_FOLDER` (no `--layout` the first time) → `xyf dev
NEW_FOLDER` → if it prints the power line, ask the person to do exactly that → read the result → `xyf menu` → `xyf
logs` to read what the OS logged during that run. Run `xyf stock-os` once first; `STOCK` is the path it prints. Each command waits up to
`--wait` (600 s) for the menu: leave it at that, the power cycle takes the person a while.

What each line means:

| Line | Meaning |
|---|---|
| `xyf menu: the OP-XY is booting its startup firmware: waiting for its OS` | A boot started in the menu is still running: `xyf` waits for the OS, then restarts it into the menu. |
| `xyf menu: looking for the OP-XY's OS on USB MIDI` | The OS is still starting, or the OP-XY is off: the power line after 15 s. |
| `xyf dev: power the OP-XY off, then on holding PLAY (let go at the logo)` | The OP-XY is off or running its OS. Ask the person to do this; `xyf` waits (up to `--wait`, 600 s). |
| `xyf dev: restarting the OP-XY into the XY Forever menu over USB MIDI (...)` | `xyf dev` or `xyf menu` asked the OS to restart; `xyf` waits for the menu. If the OS starts again (not 1.2.1 or Open-XY), or nothing answers, it ends with the power line. |
| `xyf dev: pushed xyf-dev: open-xy, os.ldr 2318 KB, 2 of 2 content files sent` | The build is on the OP-XY as library entry `xyf-dev` (`the official content` when it has none; `custom, os.ldr ... KB, boots as given: no content, packs or mods` for another image). |
| `xyf dev: recorded the 1.2.1 content (once)` | Only once on an OP-XY: it read its content, as found (the OP-XY shows "Reading OS 1.2.1 content"). |
| `xyf dev: xyf-dev started once; ...` | Its content is installed and it is starting: try it now. Exit code 0 only when the build booted. |

What to do on each failure (`--verbose` adds each step's time):

| Output | Do |
|---|---|
| `refused: ... holds no candidate/os.ldr or os.ldr` | Give the folder `sdk.py build --out` wrote, or an os.ldr. |
| `refused: the os.ldr is ...` (not an OS image, its size, where it starts or writes) | XY Forever would not boot it either: fix the build. |
| `custom` (or a refusal of `content/`) where you expected `open-xy` | Run `xyf stock-os` and run from the Open-XY checkout (or add `--sdk DIR`) so it can be compared. |
| `the OP-XY speaks XY Forever protocol X; xyf needs Y ... Update XY Forever at ...` | Ask the person to update XY Forever as the line says (or, when it says so, update xyf). |
| `the XY Forever menu did not answer within N s (--wait)` (or `XY Forever USB service not found ...`) | The menu never answered in time: check the USB cable, ask for the power cycle holding PLAY again and run it again. |
| `failed: ...` | The OP-XY refused a step of the copy (the reason follows). Run it again; if it repeats, report it. |
| `refused: ...` when booting, or `the OP-XY stayed in its menu: ...` | The build did not start; the reason follows (a content file that would replace an official one, say). Run `xyf logs`. |
| `No OS log since the xyf dev boot of ...` | That build never got as far as the OS's log (it opens once storage mounts): it crashed or hung early. |
| `..., the OS's newest log (a later start than the xyf dev boot ...)` | The OP-XY started again after your dev boot (a plain power-on, say); the dev boot's own log is named and copied. |
| `connection lost (...)` | Run the same command again. |
| `stopped` (exit 130) | Ctrl-C. |

If the build crashes the OP-XY or does not start, ask for the power cycle holding PLAY (the XY Forever menu opens,
whatever was booted), then run `xyf logs` and read what it printed and saved. A plain power-on boots the saved setup
again.

## Compatibility

Every command needs XY Forever 0.5.0 (protocol 1.48) or later; on an older one it asks you to update XY
Forever from the website first. `xyf --version` names the protocol version. The package has separate versions. Use `pip install xy-forever` for a release or
`pip install --pre xy-forever` for a development build.
