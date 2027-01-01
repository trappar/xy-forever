# Native JSON record schemas

The native adapters (`native/json.hpp`, `clients/python/src/xy_forever/native_json.py`,
`clients/ts/src/native-json.ts`) define these independently versioned schemas.
Every package, configuration and [device record](device-records.md) is JSON;
no older text format is read.

Every native record has a string `schema` and integer `schema_version` (currently
1). The package's `version` remains display/equality metadata; it is unrelated to
the schema version. An unsupported schema or schema version refuses the record.
Stock content packs can also have a `manifest.json`: their metadata is a different
schema and is never interpreted as a native package just because of its filename.

## Package (`manifest.json`)

Identity: `"schema":"xy-forever.package","schema_version":1`.

The [package fields and dependencies](../packages.md) retain their semantic limits.
`type` is required in JSON. Names, versions, hashes, path tokens and source/licence
metadata remain strings. `bytes` and `machines` are integers. The extras of the
`mod-base` and `mod` types are typed as follows:

| JSON type | Fields |
|---|---|
| unsigned 32-bit integer | `module_base`, `module_bytes`, `stock_bytes`, `edits`, `objects`, `extensions`, `code`, `data`, `state`, `runtime_code`, `runtime_data`, `runtime_state`, `catalog_engine_at`, `catalog_fx_at`, `catalog_seq_at`, `stock_records`, `reserved_bytes`, `heap_fill_base`, `heap_fill_bytes`, `expanded_module_base`, `order`, `link`, `presets` |
| unsigned integer or `null` | `engine`, `effect`, `player`, `page` (as text: `-`) |
| array of strings | `services`, `features`, `claims`, `accessors` (as text: `a,b`; `[]` is `-`) |
| pair of unsigned integers or `null` | `catalog_number` (as text: `start,end` or `-`) |
| number | `cpu_peak_percent` (display metadata) |

Other extras remain bounded strings. Address fields are JSON integers; read as text
(`package_fields`), they are hex because existing linker/patch readers use hex.
Native semantic readers still own type-specific required fields, dependency and
integrity checks.

## Configuration (`config.json`)

Identity: `"schema":"xy-forever.config","schema_version":1`.

`desired` is an object with `base`, the library entry the next boot starts (empty when none is chosen: the startup was deleted without a replacement, or setup found no OS).

Content packs, both optional: `desired.packs` is an array of the pack
names turned on, one choice for every base (a pack folder, or an inbox
`.tfw` not imported yet: its import replaces the name by the folder), and
`desired.deleted` an array of names marked for deletion (hidden; the next boot
deletes them and clears the marks): packs, and library entry ids marked on the Firmware page (any firmware, including OP-XY 1.2.1).
With a replacement selected, the previous default is deleted after the switch. No firmware is
deleted unless one that stays has an intact image (its `manifest.json`'s CRC-32). Names are package folder names without `/`.
`desired.off` (optional) names the packs in `content/dlc` without our records (put there
some other way) that were turned off: the next boot takes each over before turning it off, then drops the list.

Open-XY's mods to switch or delete, optional: `desired.mod_switches`, an array of strings of at most 127 bytes that join with
commas to `+halo,-dust,!50badcafetide` (on, off, delete; at most 2047 bytes). After `!`: a digit, the sum of 4 (on once it is
kept), 1 (on in `settings.json` when it was marked) and 2 (it could not be deleted: the next boot tries again), then 8 hex
digits that say which file was marked: the CRC-32 of its inode, its size and its first 4 KiB. The next boot of a firmware that loads mods makes them in Open-XY's
`settings.json`, deletes the files and drops them; for any other they stay. The host readers ignore the field. It doesn't count towards the
field budget.

config.get and config.set carry the pack lists as `packs=a,b`, `deleted=a,b` and `off=a,b` lines. An object
of base id to names (an older form) is ignored: nothing saved, the packs stay as they are.
The next boot from the menu plans the pack steps from them (`target/content/pack_plan.hpp`).

## Bounds and parser

The pinned MIT tiny-json revision is
`025cdde5f2574290d8b2a8524bc257db2829bb7c`; provenance and the minimal
freestanding include adjustment are in `third_party/tiny-json/README.md`.
Its caller-owned property pool and mutable input copy require no heap allocation
or recursion. The raw source bytes remain intact for integrity checks and journal
source identity. There is no extra strict JSON syntax validator.

| Bound | Limit |
|---|---|
| serialized document | 8448 bytes; `config.json` 38,912 |
| properties (root/containers/values included) | 128; `config.json` 640 |
| package payload fields | 32 (schema identity excluded) |
| object children / array items | 34 / 96 (the pack lists: as many as the properties allow) |
| container nesting | 4 (root counts as the first) |
| field name / text value | 31 / 127 printable ASCII bytes |
| package / configuration fields, each a `name=value` line | 4096 / 2048 bytes (the pack lists not counted) |
| configuration identifier | 31 bytes, or `ext-` plus up to 32 bytes for a selected extension |

The 8448-byte input bound allows JSON escaping overhead within the fields' budget:
4096 bytes of fields with quoted values become 8202 JSON bytes. Field-specific capacities and type/range checks still apply.
All duplicate object keys are refused, including unknown keys. Scalar numbers
used by native operations must be unsigned integers through `2^32-1`; booleans
and numeric strings are not integers. These fields use unsigned decimal integer
representations: no minus sign, fraction or exponent. Browser checks retain that
representation before JavaScript can round a fractional number into an integer.

Native text fields retain printable ASCII. Writers emit ASCII directly and escape
quotation marks/backslashes. Unicode escapes (`\uXXXX`) are explicitly refused:
the pinned parser would replace them with `?`. A literal backslash followed by
`u`, encoded as `\\u`, remains intact. Decoded control characters and non-ASCII
text are refused. Shared fixtures live in `tests/native-json.json`.

On the Blackfin, the caller-owned workspace is 11,012 bytes: 8,452 bytes for the
input/NUL/alignment and 2,560 bytes for 128 properties (`static_assert` in `native/json.hpp`).

Live caller ownership: [native readers](readers.md).

## Host package record selection

Python `package_records` and TypeScript `package-records` read `manifest.json` only. A malformed
record, wrong schema or unsupported schema version refuses. Records are read straight into their
fields, as the firmware reads them.

Strict package admission requires the manifest's original bytes to be covered by `files.sha256`.
Hash checks use the original document, before reading its fields. Package archives
retain their exact bytes, including metadata; index fetch does not normalize them. Shared host
integration cases are in `tests/package-records.json`; adapter cases shared with C++ remain in
`tests/native-json.json`. Stock content-pack readers keep their own schema and text/size rules; the
native adapter is used only in native package contexts.

Device records (settings, state slots, journal, content state and the rest):
[device records](device-records.md).
