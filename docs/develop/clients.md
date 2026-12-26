# Talking to XY Forever

[← XY Forever](../../README.md)

While its menu runs, XY Forever answers a published serial protocol over the OP-XY's USB port. Tools use it to read
and write files, manage the firmware library and content packs, take screenshots and boot firmware. The OP-XY's own
OS doesn't answer it: open the menu first (power on holding ▶ PLAY, or `xyf menu`).

| You want to | Use |
|---|---|
| Boot and manage firmware builds from a terminal or script | [`xyf`](#xyf) |
| Build a web app or Node tool that talks to the OP-XY | [the TypeScript client](#typescript-client) |
| Write a client in another language | [the protocol](#the-protocol) |

## xyf

The [`xy-forever`](https://pypi.org/project/xy-forever/) package on PyPI. `xyf` boots builds, adds firmware `.tfw` files and Open-XY ZIPs,
fetches logs, changes the OP-XY's settings and restarts the OP-XY into the menu; [firmware development](firmware.md) walks through the loop. Its
[reference](../../clients/python/README.md) lists every output line and what to do about each failure, with a section for
coding agents.

```sh
uv pip install xy-forever    # or: pipx install xy-forever, or run it once with uvx xy-forever …
```

Run `xyf add opxy_firmware_1_2_6.tfw` to add a firmware file. The OP-XY unpacks it at once at the menu, else at the
next start. Add `--startup` to choose it for that start. From Python, call `xy_forever.firmware_tfw.add_firmware(dev, data)`
with the connected device and the file bytes. Its return value has `id` and `name`.

## TypeScript client

The [`xy-forever`](../../clients/ts/README.md) package on npm: connect from a browser (Web Serial, desktop Chrome or
Edge) or from Node, with typed commands and errors and no runtime dependencies. The XY Forever website uses it for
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

Its README covers the entries, files, firmware, packs, settings and which protocol versions each release speaks.

## Releases and protocol versions

Each XY Forever release speaks one version of the protocol, which `hello` reports. A newer 1.x adds commands and may
retire one (`mods.apply` at 1.46, `library.set_default` at 1.45, `packs.manage` at 1.39): a retired command leaves `hello`'s `cmds`, answers
`unsupported`, and its number is never reused.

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

The [protocol reference](../PROTOCOL.md) describes the transport, frames, rules, status codes and every command.
The machine-readable specification is [`protocol/v1.json`](../../protocol/v1.json); the reference, the firmware's
header and both clients are generated from it, and
[`protocol/v1.conformance.json`](../../protocol/v1.conformance.json) holds conformance cases for a new client.

The OP-XY doesn't ask its owner before a computer controls it, unless they turned **ask before control** on (off by
default): then it asks them to allow a computer's first command. Writes, deletes and firmware or pack changes change
someone's instrument, so a tool should say what it will do before it does it.

## Without a device

A checkout of this repository runs the device simulator (`mise run sim`), which answers the same protocol on a local
TCP port. It needs the stock files from your own OP-XY; see [contributing](../../CONTRIBUTING.md).
