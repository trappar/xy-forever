# Native JSON record schemas

The native adapters (`native/json.hpp`, `xy_forever/native_json.py`,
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
metadata remain strings. `bytes` and `machines` are integers. Mod package extras
from [mod packages](../mods.md) are typed as follows:

| JSON type | Fields |
|---|---|
| unsigned 32-bit integer | `module_base`, `module_bytes`, `stock_bytes`, `edits`, `objects`, `extensions`, `code`, `data`, `state`, `runtime_code`, `runtime_data`, `runtime_state`, `catalog_engine_at`, `catalog_fx_at`, `catalog_seq_at`, `stock_records`, `reserved_bytes`, `heap_fill_base`, `heap_fill_bytes`, `expanded_module_base`, `order`, `link`, `presets` |
| unsigned integer or `null` | `engine`, `effect`, `player`, `page` (the text view's `-`) |
| array of strings | `services`, `features`, `claims`, `accessors` (the text view's `-`: `[]`) |
| pair of unsigned integers or `null` | `catalog_number` (the text view's `start,end` or `-`) |
| number | `cpu_peak_percent` (display metadata) |

Other extras remain bounded strings. Address fields are JSON integers; the
internal text view renders addresses as hex because existing linker/patch readers
use hex. No internal view is saved as a second competing record. Native semantic
readers still own type-specific required fields, dependency and integrity checks.

## Configuration (`config.json`)

Identity: `"schema":"xy-forever.config","schema_version":1`.

`desired` is an object with `base`, `profile`, `generation`, `memory`
(`standard`/`expanded`), boolean `unverified`, optional boolean `safe` (default
`false`), and a `mods` array of package folder names (including `ext-` for
extensions). The list has no duplicates. Readers and format conversion retain
missing names. An explicit Save records the selection shown in the menu and
drops missing names.

Content packs (#290), both optional: `desired.packs` is an array of the pack
names turned on, one choice for every base (#413; a pack folder, or an inbox
`.tfw` not imported yet: its import replaces the name by the folder), and
`desired.deleted` an array of names marked for deletion (hidden; the next boot
deletes them and clears the marks): packs, and library entry ids marked on the Firmware page (a firmware
XY Forever added; never OP-XY 1.2.1, the default, or the firmware that runs or boots next). Names are package folder names without `/`;
no duplicates. `desired.off` (#424, optional) names the packs in `content/dlc` without our records (put there
some other way) that were turned off: the next boot takes each over before turning it off, then drops the list.
The text view has them as `packs=a,b`, `deleted=a,b` and `off=a,b`. An object
of base id to names (before #413) is ignored: nothing saved, the packs stay as they are.
The next boot from the menu plans the pack steps from them (`target/xyf_pack_plan.hpp`).

`built` is `null` before the first build, or an object with `base`, `generation`,
unsigned integer `set` (the existing order-independent CRC sum), integer `count`,
`memory`, `slot` (`mods-a`/`mods-b`), and `sha256` (the built firmware stamp).
This records generated build bookkeeping separately from the desired selection.
The existing build-reuse rule remains base/generation/set/count/memory plus a
matching slot stamp; JSON does not change that rule.

## Bounds and parser

The pinned MIT tiny-json revision is
`025cdde5f2574290d8b2a8524bc257db2829bb7c`; provenance and the minimal
freestanding include adjustment are in `third_party/tiny-json/README.md`.
Its caller-owned property pool and mutable input copy require no heap allocation
or recursion. The raw source bytes remain intact for integrity checks and journal
source identity. There is no extra strict JSON syntax validator.

| Bound | Limit |
|---|---|
| serialized document | 8448 bytes |
| properties (root/containers/values included) | 128 |
| package payload fields | 32 (schema identity excluded) |
| object children / array items | 34 / 96 |
| container nesting | 4 (root counts as the first) |
| field name / text value | 31 / 127 printable ASCII bytes |
| internal package / configuration view | 4096 / 2048 bytes |
| configuration identifier | 31 bytes, or `ext-` plus up to 32 bytes for a selected extension |

The 8448-byte input bound allows JSON escaping overhead while preserving the
text view's semantic capacities: a 4096-byte text fixture with quoted values becomes
8202 JSON bytes. Field-specific capacities and type/range checks still apply.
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
input/NUL/alignment and 2,560 bytes for 128 properties. This does not include the
caller's internal text output or surrounding job workspace. Stack and linked
firmware growth must also be measured when the adapters enter live readers.

Live caller ownership and integrated resource measurements: [native readers](readers.md).

## Host package record selection

Python `package_records` and TypeScript `package-records` read `manifest.json` only. A malformed
record, wrong schema or unsupported schema version refuses. Native JSON always passes through its
bounded schema adapter.

Strict package admission requires the manifest's original bytes to be covered by `files.sha256`.
Hash checks use the original document, before creating any internal text view. Package archives
retain their exact bytes, including metadata; index fetch does not normalize them. Shared host
integration cases are in `tests/package-records.json`; adapter cases shared with C++ remain in
`tests/native-json.json`. Stock content-pack readers keep their own schema and text/size rules; the
native adapter is used only in native package contexts.

Device records (settings, state slots, journal, content state and the rest):
[device records](device-records.md).
