# Native package readers

Part of [native JSON records](../native-json.md). Schemas and bounds:
[schema reference](schemas.md).

The native library reads `manifest.json` only. A missing or invalid record makes
the entry unavailable, including as the default; scanning writes nothing.
Open/read/close errors leave the record unavailable. Content switches refuse
invalid metadata before any content write.

The manifest never enters the content file list. Strict host admission still checks every file.

The internal A-to-B catalog is XYC3 (116-byte records), with each `os.ldr`'s size from the manifest's `bytes` (KiB,
16 bits; 0: not known, no `os.ldr`, or 64 MiB and more: the Firmware page shows none) and flag 16 for invalid
native metadata and a menu detail `invalid manifest.json`; unknown catalog versions refuse. Package-session
and USB protocol versions do not change.

## Caller ownership

`target/records/package_record` reads the parsed JSON straight into the strict manifest reader's fields, through
its shared semantic assignment and final validation. It validates every JSON payload field, ignored extras
included, before assigning any, and keeps the 4096-byte field budget. Reports accept every supported package type.
Library, content and journal source readers require firmware metadata, even when another package's folder also
contains `os.ldr`.

Each caller owns its workspace in an existing region: the cold scan its scratch reservation, the journal source
and the content job the content slot (the job borrows its own unused list region while reading metadata), package
reports their report slot. The journal source hashes the exact selected metadata and list before reading fields.

`config.json` is read by `json::config_read` (`native/json.hpp`) in the menu's configuration scratch: the base and
the pack lists come straight from the parsed record. The menu holds the prepared record through the content
switch; the configuration job keeps up to 8448 bytes in its own region and uses the existing transaction. The
encoder reads the serialized record back with the same reader before publishing it.

No caller borrows MTP/GC storage or puts a JSON workspace on a stack. Sizes are measured by the build
(`static_assert` on the workspaces; `tests/test_native_json.py` bounds the JSON reader's frames), not recorded here.
