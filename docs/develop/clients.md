# Talking to XY Forever

[← XY Forever](../../README.md)

While its menu runs, XY Forever answers a published serial protocol over the OP-XY's USB port. Tools use the protocol to
read and write files, manage the firmware library and sound packs, take screenshots, and boot firmware. The OP-XY's own OS
doesn't answer it. Open the menu first: hold ▶ PLAY while you turn on the OP-XY, or use `xyf menu`.

| Task | Use |
|---|---|
| Boot and manage firmware builds from a terminal or script | [`xyf`](#xyf) |
| Build a web app or Node tool that connects to the OP-XY | [the TypeScript client](#typescript-client) |
| Write a client in another language | [the protocol](#the-protocol) |

## xyf

`xyf` comes with the [`xy-forever`](https://pypi.org/project/xy-forever/) package on PyPI. It can:

- boot builds
- add firmware `.tfw` files and Open-XY ZIPs
- copy logs
- change the OP-XY's settings
- restart the OP-XY into the menu

[Firmware development](firmware.md) shows how to use it. Its [reference](../../clients/python/README.md) explains the output
lines and what to do after each failure. It has a section for coding agents.

```sh
uv pip install xy-forever    # or: pipx install xy-forever, or run it once with uvx xy-forever …
```

To add a firmware file, run `xyf add opxy_firmware_1_2_6.tfw`. If the menu is ready, the OP-XY unpacks the file
immediately. If not, it unpacks it at the next start. To select it for that start, add `--startup`.

From Python, call `xy_forever.firmware_tfw.add_firmware(dev, data)` with the connected device and the bytes of the file. The
return value has `id` and `name`.

## TypeScript client

The [`xy-forever`](../../clients/ts/README.md) package on npm connects from a browser (Web Serial, in Chrome or Edge on a
computer) or from Node. It has typed commands and errors, and no runtime dependencies. The XY Forever website uses it for
every device call.

```sh
npm install xy-forever
```

```ts
import { connectWebSerial } from 'xy-forever';

const client = await connectWebSerial(); // from a click
console.log(client.info.version);
await client.close();
```

Its README explains the entries, files, firmware, packs, and settings, and which protocol versions each release supports.

## Releases and protocol versions

Each XY Forever release supports one version of the protocol, and `hello` reports it. A newer 1.x version adds commands and
may retire one (`mods.apply` at 1.46, `library.set_default` at 1.45, `packs.manage` at 1.39). A retired command is no longer
in `hello`'s `cmds`, and answers `unsupported`. Its number is never used again.

| XY Forever | Protocol |
|---|---|
| 0.1.0 | 1.29 |
| 0.2.0 | 1.38 |
| 0.3.0 | 1.41 |
| 0.4.0 | 1.42 |
| 0.5.0 | 1.48 |
| 0.6.0 | 1.56 |
| 0.7.0 | 1.58 |
| 0.7.1 | 1.58 |

## The protocol

The [protocol reference](../PROTOCOL.md) explains the transport, frames, rules, status codes, and every command.
[`protocol/v1.json`](../../protocol/v1.json) is the machine-readable specification. The reference, the firmware's header, and
both clients are generated from it. [`protocol/v1.conformance.json`](../../protocol/v1.conformance.json) has conformance
cases for a new client.

By default, the OP-XY doesn't ask its owner before a computer controls it. If the owner turned on **ask before control**, the
OP-XY asks them to allow the first command from a computer.

Writes, deletes, and changes to firmware or packs change a person's instrument. Your tool should say what it will do before
it does it.

## Without a device

A checkout of this repository can run the device simulator (`mise run sim`). The simulator answers the same protocol on a
local TCP port. It needs the stock files from your own OP-XY. See [contributing](../../CONTRIBUTING.md).
