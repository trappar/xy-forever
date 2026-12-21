# Native package readers

Part of [native JSON records](../native-json.md). Schemas and bounds:
[schema reference](schemas.md).

The native library reads `manifest.json` only. A missing or invalid record makes
the entry unavailable, including as the default; scanning writes nothing.
Open/read/close errors leave the record unavailable. Content switches refuse
invalid metadata before any content write.

The manifest never enters the content file list. Strict host admission still checks every file.

The internal A-to-B catalog is XYC2 (same record sizes), with flag 16 for invalid
native metadata and a menu detail `invalid manifest.json`; unknown catalog versions refuse. Package-session
and USB protocol versions do not change.

## Caller ownership and measurements

`target/records/package_record` extracts typed fields directly through the strict
manifest reader's shared semantic assignment and final validation. It validates
all JSON payload fields, including ignored extras, before assigning semantics;
the 4096-byte internal-view bound still applies without rendering that view.
Reports accept every supported package type. Library, content and journal source
readers require firmware metadata, even when another package's folder also contains `os.ldr`.

The package workspace is 11,468 bytes on Blackfin, 4096 below the earlier text
adapter. The cold scan needs 19,919 bytes including raw input/alignment, within
its existing 40,960-byte scratch reservation. The journal source owns 20,596
bytes in the content slot and hashes the exact selected metadata/list before
semantic extraction. The content job borrows its own unused list region during
metadata reading. Package reports use 22,820 bytes of their existing 64 KiB slot. The
content slot occupies 26,944 aligned bytes; the content job remains 4916 bytes.
No caller borrows MTP/GC storage or allocates a JSON workspace on a stack.

Authenticated Blackfin frame measurements: direct extraction 32 bytes, JSON
schema parsing 28 and the pinned parser 20. Their deepest nested frame sum is
80 bytes, before the cold scan's unchanged 312-byte frame and outer callers.
The strict text-view manifest parser's frame is 152 bytes; native JSON no longer
calls it. Journal/content caller frames remain 132/260 bytes, the outer boot
caller 452 and the home pump 284. These are compiler frame sums, not an observed
peak stack watermark.

All five modes build and verify offline. Compared with the preceding product
tree (`4643d7a`), the Blackfin module sizes are as follows.

| Mode | Before | With native records |
| --- | ---: | ---: |
| product | 339,108 | 359,388 |
| MTP USB | 339,780 | 360,060 |
| crash trigger | 339,460 | 359,740 |
| stage2 | 45,568 | 50,216 |
| stage2 menu | 45,900 | 50,548 |

The two offline Stage 2 modes fit their 56 KiB code windows and keep their
16 KiB stacks.

The configuration reader and encoder use the menu's configuration scratch. No JSON
workspace lives on the stack. The menu holds the prepared record through the content switch, growing its
I/O state from 2876 to 9300 bytes. The configuration job retains up to 8448 bytes
in its own region and uses the existing transaction. The encoder checks the
serialized record against the reader's 2048-byte view limit before publication.

The configuration frames measured by the Blackfin compiler are 32 bytes for
the record read (previously 24), 152 for source lookup, 84 for the JSON view
and 124 for encoding, before the parser and writer calls. The page-save step
remains 332 bytes. The convergence step drops from 888 to 652 bytes. These
are per-function frames.
