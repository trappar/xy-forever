# xy-forever

Boot your [Open-XY](https://github.com/etcetc000/open-xy) build, or any other full firmware image, on an OP-XY with
[XY Forever](https://xy-forever.trappar.com). You don't need to clone XY Forever. `xyf` checks the image, uploads it with its
content, and boots it once by default.

To make a build the startup firmware, use `xyf dev --persist BUILD`. To add a ZIP from open-xy.com to the library, use
`xyf add open-xy.zip`. To go back, hold PLAY while you turn on the OP-XY, and select another firmware on the menu's
Firmware page.

## Add OP-XY firmware

Run `xyf add opxy_firmware_1_2_6.tfw` to add an official firmware file. If the menu is ready, the OP-XY checks the file
and unpacks it immediately. If not, it does this at the next start. To select the firmware for that start, add
`--startup`. You can also select it later on the menu's Firmware page.

This needs XY Forever 0.6.0 or later. The file sets its own name, so `--name` and `--replace` apply only to ZIPs.

## Stock recovery

`xyf recovery` checks the OS 1.2.1 and the factory files that an uninstall needs to go back to stock, and keeps a copy
of each. It needs XY Forever 0.6.0 or later.

To add missing files:

1. Run `xyf recovery opxy_firmware_1_2_1.tfw`.
2. Restart the OP-XY.
3. Run `xyf recovery` again.

`xyf stock-os backup.ldr` saves only the checked OS. To add that backup, run `xyf recovery backup.ldr`. Keep the original
`.tfw` for its factory files. These commands don't change the startup firmware.

## What you need

- An OP-XY with XY Forever 0.5.0 or later, connected over USB. To update it, go to https://xy-forever.trappar.com and select
  **Connect device**, then **Update**.
- macOS, Linux, or Windows.
- Python 3.11 or later in a virtual environment. A stock Mac has only `python3` 3.9 and no `python`, but
  [uv](https://docs.astral.sh/uv/) installs its own Python.
- An Open-XY checkout with its toolchain (`python sdk.py toolchain fetch`) and your machine (`python sdk.py new`). Open-XY's
  `sdk.py` runs in the same environment.

## Install

In your Open-XY checkout:

```sh
uv venv --python 3.12 .venv && source .venv/bin/activate    # or: python3.11 -m venv .venv (Windows: .venv\Scripts\activate)
uv pip install xy-forever                                    # with python3.11 -m venv: pip install xy-forever; the command is xyf
```

You can also run it without an installation: `uvx xy-forever dev BUILD` (or `pipx run xy-forever …`). The command is then
`xy-forever`, not `xyf`.

## The loop

In the checkout, with the environment active:

```sh
xyf stock-os            # once: prints "xyf stock-os: STOCK (2373336 bytes, SHA-256 checked, ...)"
python sdk.py build --machine ../mymachine --stock-os "STOCK" --out ../builds/mine-001
xyf dev ../builds/mine-001
```

`STOCK` is the path that `xyf stock-os` printed. It is the os.ldr itself, in Open-XY's private folder. Put the path in
quotation marks. The folder is:

- macOS: `~/Library/Application Support/OPXY-SDK/private/stock-1.2.1/os.ldr`
- Linux: the same path under `~/.local/share/`
- Windows: the same path under `%LOCALAPPDATA%`

After an edit, build into a new folder. Open-XY's build needs the machine numbers of the last build:

```sh
python sdk.py build --machine ../mymachine --stock-os "STOCK" --layout ../builds/mine-001/layout.json \
    --out ../builds/mine-002
xyf dev ../builds/mine-002
```

You can also keep `xyf dev --watch ../builds` running, which boots each new build once. If more than one build finishes
between checks, only the newest boots. With `--watch --persist`, that build becomes the startup firmware.

### Other firmware

You can also use `xyf dev FOLDER`, `xyf dev path/to/os.ldr`, or `xyf dev open-xy.zip`. A ZIP runs with only its own mods. The
next start uses the mods on your OP-XY again. With `--persist`, `xyf` adds the ZIP's mods to yours.

The line that starts with `xyf dev: pushed` shows the type of the image:

- **`open-xy`** is an exact Open-XY build on the stock OS. `xyf` compares it with the stock os.ldr and your checkout's
  profile. A build with full or fast memory must be in the `manifest.json` that `sdk.py build` wrote next to it. Only an
  `open-xy` image may have a `content/` folder. Without that folder, it boots with the official content.
- **`custom`** is any other image. It boots as it is, with no content, packs, or mods. `xyf` refuses a `content/` folder next
  to it. `xyf` also refuses the folder if it can't tell what the image is.

### Logs and restart

`xyf logs` copies the OS's logs and XY Forever's reports of the last boot to `./xyf-logs`. It prints the end of the newest OS
log ([what it prints](https://github.com/trappar/xy-forever/blob/main/docs/operating/xyf-commands.md#xyf-logs)).

On macOS and Windows (with `python-rtmidi`), `xyf menu` and `xyf dev` can restart OP-XY 1.2.1 and Open-XY builds into the menu
over USB MIDI. See [automatic restart](https://github.com/trappar/xy-forever/blob/main/docs/operating/menu-restart.md).

## Settings

`xyf settings` lists the OP-XY's settings and what each value does. `xyf settings set saver off` changes one immediately.
`usb mtp_only` needs `--yes`, because it turns serial off until you change it back on the OP-XY.
[All output lines](https://github.com/trappar/xy-forever/blob/main/docs/operating/xyf-commands.md#xyf-settings).

## For AI agents

Run every step in a terminal and read its output. Only the power cycle needs the person at the OP-XY.

Run `xyf stock-os` once first. `STOCK` is the path that it prints. Then repeat these steps in the Open-XY checkout, with its
Python 3.11+ environment active:

1. Edit the machine.
2. Run `python sdk.py build --machine M --stock-os "STOCK" --layout LAST/layout.json --out NEW_FOLDER`. Don't use `--layout`
   the first time.
3. Run `xyf dev NEW_FOLDER`.
4. If it prints the power line, ask the person to do exactly that.
5. Read the result.
6. Run `xyf menu`, then `xyf logs`, to read what the OS logged during that run.

Each command waits up to `--wait` (600 s) for the menu. Don't make this shorter, because the person needs time for the power
cycle.

Output lines:

| Line | Meaning |
|---|---|
| `xyf menu: the OP-XY is booting its startup firmware: waiting for its OS` | A boot that started in the menu is still running. `xyf` waits for the OS, then restarts it into the menu. |
| `xyf menu: looking for the OP-XY's OS on USB MIDI` | The OS is still starting, or the OP-XY is off. The power line follows after 15 s. |
| `xyf dev: power the OP-XY off, then on holding PLAY (let go at the logo)` | The OP-XY is off or running its OS. Ask the person to do this. `xyf` waits up to `--wait` (600 s). |
| `xyf dev: restarting the OP-XY into the XY Forever menu over USB MIDI (...)` | `xyf dev` or `xyf menu` asked the OS to restart, and waits for the menu. If the OS starts again (not 1.2.1 or Open-XY), or nothing answers, the power line follows. |
| `xyf dev: pushed xyf-dev: open-xy, os.ldr 2318 KB, 2 of 2 content files sent` | The build is on the OP-XY as library entry `xyf-dev` (`the official content` when it has none; `custom, os.ldr ... KB, boots as given: no content, packs or mods` for another image). |
| `xyf dev: recorded the 1.2.1 content (once)` | This occurs only once on an OP-XY. The OP-XY read its content as it was, and showed "Reading OS 1.2.1 content". |
| `xyf dev: xyf-dev started once; ...` | The content is installed and the build is starting. Try it now. The exit code is 0 only if the build booted. |

Failures (`--verbose` adds the time of each step):

| Output | What to do |
|---|---|
| `refused: ... holds no candidate/os.ldr or os.ldr` | Use the folder that `sdk.py build --out` wrote, or an os.ldr. |
| `refused: the os.ldr is ...` (not an OS image, its size, where it starts or writes) | XY Forever can't boot this image. Correct the build. |
| `custom` (or a refusal of `content/`) where you expected `open-xy` | Run `xyf stock-os`. Then run `xyf dev` in the Open-XY checkout, or add `--sdk DIR`, so that `xyf` can compare the image. |
| `the OP-XY speaks XY Forever protocol X; xyf needs Y ... Update XY Forever at ...` | Ask the person to update XY Forever as the line says. If the line says to update xyf, update xyf. |
| `the XY Forever menu did not answer within N s (--wait)` (or `XY Forever USB service not found ...`) | The menu didn't answer in time. Check the USB cable. Ask the person to turn the OP-XY off, then on while they hold PLAY. Then run the command again. |
| `failed: ...` | The OP-XY refused a step of the copy. The reason follows. Run the command again. If it fails again, report it. |
| `refused: ...` when booting, or `the OP-XY stayed in its menu: ...` | The build didn't start. The reason follows, for example a content file that would replace an official one. Run `xyf logs`. |
| `No OS log since the xyf dev boot of ...` | The build stopped before the OS's log opened, which occurs when the storage mounts. It crashed or hung early. |
| `..., the OS's newest log (a later start than the xyf dev boot ...)` | The OP-XY started again after your dev boot, for example at a power-on without a key. `xyf` also names and copies the log of the dev boot. |
| `connection lost (...)` | Run the same command again. |
| `stopped` (exit 130) | Someone pressed Ctrl-C. |

If the build crashes the OP-XY or doesn't start:

1. Ask the person to turn off the OP-XY, then hold PLAY while they turn it on. The XY Forever menu always opens.
2. Run `xyf logs`. Read its output and the files that it saved.

At the next power-on without a key, the OP-XY boots the saved setup.

## Compatibility

All commands need XY Forever 0.5.0 (protocol 1.48) or later. If your version is older, `xyf` asks you to update XY Forever on
the website first. `xyf --version` shows the protocol version.

The package and XY Forever have separate version numbers. For a release, use `pip install xy-forever`. For a development build,
use `pip install --pre xy-forever`.
