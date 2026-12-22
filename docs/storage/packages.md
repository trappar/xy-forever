# XY Forever storage layout: package files

Part of the [XY Forever storage layout](../STORAGE.md).
Jobs, inspection and power-cut recovery: [Content jobs](jobs.md).
Adding, removing and keeping content by hash: [Package transactions](package-transactions.md).

## Package manifest

Packages use `manifest.json` with schema `xy-forever.package` and an independent
`schema_version`; there is no other manifest to read. The strict reader checks its fields
([records](state.md#records)). See [JSON encoding and typed fields](native-json/schemas.md).

| Key | Value (strict reader) |
|---|---|
| `type` | `firmware`, `mod-base`, `mod`; `companion` is read only to be refused; any other value is refused (stage 2 and vendor content packs have separate formats) |
| `name` | display name, at most 47 bytes, such as `OP-XY 1.2.5` |
| `version` | version text (display and equality only), at most 31 bytes |
| `kind` | `official` for stock releases and imported firmware archives, `open-xy` for managed Open-XY builds, `unverified` for an adopted OS without a verified identity, `custom` for a standalone image. Standalone and unverified images without a content set boot with the active files. The previous OS keeps the set saved during setup. Content packs are global across all bases |
| `bytes` | size of `os.ldr`: unsigned integer below 2^32 |
| `machines` | optional integer count, 0..65535: selected machines for firmware, catalog machines for a mod-base; absent means unknown |
| `crc32` | CRC-32 of `os.ldr`, 8 lowercase hex digits (checked before boot) |
| `sha256`, `needs_os` | 64 lowercase hex digits: the `os.ldr` SHA-256; the one this package needs |
| `content` | `factory` for a complete set listed in `content.sha256`, `found` for the previous OS, `development` for a saved Open-XY development image, or `open-xy` for an imported Open-XY builder `.zip`. Open-XY content is listed in `files.sha256` |
| `generation`, `profile` | kit export and OS profile (`opxy-1.2.1`): `[a-z0-9][a-z0-9._-]*`, at most 31 bytes |
| `machine` | `synth`, `drum`, `sample`, `effect`, `player` or `extension` |
| `source`, `licence` | `<repository>@<commit>` (127 bytes) and licence (63 bytes) |
| `companions` | optional, `firmware`: the companion chips' firmware the release goes with, as `backplane 1.0.8, ble 1.0.2` (127 bytes); written when known, read by nothing yet: every reader keeps it as an unknown key |

| `type` | Required | Also allowed |
|---|---|---|
| none | nothing | the firmware keys |
| `firmware` | `name bytes crc32 sha256` | `version kind content source licence profile machines`, `generation` + `needs_os` (together: an assembled mod set) |
| `mod-base` | `profile generation needs_os` | `name version source licence machines` |
| `mod` | `name machine generation` | `version profile source licence` |

Any other known key for a type is refused. Dependencies are exact matches, checked
on the device: a base or an assembled set runs only on the entry whose `sha256` is
its `needs_os`; a mod's `generation` (and `profile`, if given) equals its base's; an
assembled set's `generation`, `needs_os` and `profile` equal its base's. Host twin:
`clients/python/src/xy_forever/package_records.py` (`parse`, `document`). `uv run xyf-host
library-add` builds an entry from an `os.ldr` and sends it.

## `files.sha256`

What a multi-file package owns, in `shasum -a 256` format: one line per file,
`<64 lowercase hex><space><space or *><path>` and LF (the last line too). Paths are
relative to the package folder, at most 160 bytes of printable ASCII without `\`
or `:`; no empty, `.` or `..` name, no name ending in `.` or space; never the list
itself or a name containing `bootloader`. Lines are sorted by path, bytewise
(`LC_ALL=C sort`), so a duplicate is always the line before: the device streams the
list with one line of memory, at most 4096 entries. Host: `package_store.list_text`.

`content.sha256` (a firmware entry's content set) is the same form, with paths relative to
`/yaffs2/content/`. `uv run xyf-package content-manifest CONTENT --out DIR` writes it from an
official package's `firmware/blackfin/content/` with `content.sizes` (host only, `<bytes>  <path>`)
and `firmware.version`; `content-compare A B` (lists or folders) exits 0 when identical.

## Recognising a dropped file or folder (`manifest.hpp` recogniser)

Files, by their first 268 bytes and size, never by extension:

| Kind | Rule |
|---|---|
| official `.tfw` | `babecafe` + `beefcafe` at 0x40 (or a bare `beefcafe`), `TESG` at +0x84 of the crypto header, format words 1, 1 |
| LDR image | first block: XOR of its 16 bytes 0, byte 3 `0xad`, flags `0x5004`, count 0, length word = size - 16 (custom firmware or an XY Forever stage 1: not told apart) |
| stage 2 | `XYS2`, at least 96 bytes (`xyf_stage2` checks the rest) |

Stage 2 (`target/boot/stage2.hpp` ABI 3): `stage2/main.xys2` is read by B's USB service at the first HELLO of a boot (never on a plain boot), checked (header,
CRC, SHA-256, window `0x8ab90000..0x8ac00000`, `min_stage1` <= the stage-1 release, `MAJOR << 16 | MINOR << 8 | PATCH`: 0.1.0 is
`0x100`, above every earlier build number) and copied to its load address; stage 2 makes no stock call and
reaches stage 1 only through the append-only services table. Any failure leaves stage 1 as before (STATUS `usb_service.stage2` says why). Built by `xyf_build.py
--xyf-product` as `main.xys2` beside `candidate.ldr`.
| ZIP | `PK\3\4` or `PK\5\6`: an open-xy builder ZIP, imported by the host only |

Folder recognition uses the selected metadata and package files. Native package
JSON must declare the XY Forever schema. Its `type` identifies firmware, a mod
base or a mod. Firmware needs `os.ldr`, and `generation` identifies an assembled
mod set. A folder with `os.ldr` and no metadata is still a firmware entry.
Recognition as a vendor content pack requires checking its vendor metadata.
`content.sha256` and `firmware.version` (a content set) come
together or not at all. Refused always: a name that is not one safe name (1-127
printable ASCII bytes, no `/`, `\` or `:`, not ending in `.` or space), any name
containing `bootloader` (case ignored), the companion images `*.cyacd` and
`ble.bin`, and `type=companion`. Anything else is unknown and refused.

## Firmware inbox

Copy a kind-1 [firmware archive](../hardware/tfw.md) to `inbox/`, whole or as the tools do, in
parts ([`tfw.plan`](../protocol/cmd-library.md)). The catalog reads the version at offset 8. A
pending entry is selectable.
IDs: `opxy-121`; with a multi-digit part or build, `opxy-1-1-33-1`. Inbox filenames follow the pack rules (63 bytes).
16 can wait besides 24 packs. The library holds 16.

The tools then import it at once ([`menu.converge`](../protocol/cmd-boot.md) mode 4). A boot
imports every pending one. The import compares the version
with the inner header, checks the ZIP directory and the OS loader layout, and unpacks the OS and
each content file it does not hold: CRC-32, then read back by SHA-256. No signature check.
Bootloader and companion images are ignored.

A held file is a sealed blob (mode 0444, right size) that a content list names and whose SHA-256
and CRC-32 `official_marks.hpp` pairs, else whose bytes have that CRC. 1.2.1's are hashed too.

STOP or a power cut leaves the upload for retry, which skips the blobs it holds. The upload goes once the folder is published or
an existing OS and content list match; importing an installed firmware again restores
lost or bad blobs, live too (`tfw.plan` mode 2).

A failed import does not stop the plan: the log names the file and status, and the OP-XY starts. An archive that
cannot import (damaged, or unlike the installed entry) becomes `inbox/NAME.tfw.failed`, over an older one, so no
later start checks it again. After a space or storage failure the upload stays queued for the next start. The
selected startup's failure stops the plan with its message and keeps its upload, unless it is installed already.
STOP and a lost link also stop.
