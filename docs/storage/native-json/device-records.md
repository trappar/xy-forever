# Device records

Every record XY Forever keeps on the OP-XY is a JSON document with the
`schema` / `schema_version` identity and the [bounds](schemas.md#bounds-and-parser) of the
other native records. The firmware writes them with `xyf_core::json::Writer` (`native/json.hpp`):
compact, the identity first, one LF at the end. The host and browser helpers that read or write
them are `clients/python/src/xy_forever/native_json.py` (`record`, `parse`, `state_slot`, `content_state`) and
`clients/ts/src/native-json.ts` (`nativeRecord`, `parseRecord`, `contentStateHead`).

A record that does not parse, names another schema or a newer `schema_version` is treated as the table says.

| File (`/yaffs2/xy-forever/`) | Schema | Fields | Not readable |
|---|---|---|---|
| `settings.json` | `xy-forever.settings` | `confirm` (bool), `power_on` (`play`/`always`), `usb` (`mtp_serial`/`mtp_only`/`serial`), `saver` (`1`/`2`/`5`/`10`/`off`), `workspaces` (bool, default `true`) | the defaults; a newer version is never rewritten |
| `state-a.json`, `state-b.json` | `xy-forever.state` | `default`, `once`, `stage2`, `stage2_previous` (absent when empty), `stage2_tries`, `seq` (integers), then `crc32` | that slot is ignored |
| `job.json` | `xy-forever.job` | `target`, `previous`, `default` and `undo` (bools), `target_info`, `target_list`, `previous_info`, `previous_list` (64 hex) | refused, kept on disk ([jobs](../jobs.md)) |
| `content-state.json` | `xy-forever.content-state` | `state` (`official`/`installed`/`switching`/`removed`), `entry` or `target`, `files` | switching: needs repair |
| `converged.json` | `xy-forever.converged` | `inputs` (64 hex), `default`; or `plan`: `running`/`failed`/`once` | no match: converge |
| `onboarding.json` | `xy-forever.onboarding` | `state`: `running`/`done` | not running |
| `found.json` | `xy-forever.found` | `differs` (boolean) | nothing shown |
| `inbox-packs.json` | `xy-forever.inbox-packs` | `packs`: one object per `.tfw` in `inbox/`: `id` (the first 16 hex of the ciphertext SHA-256 its header declares), `size` (the `.tfw`'s bytes), `folder`, `name`, `version`, `author` (its manifest's), `bytes` (unpacked; 0: it cannot be read) | none kept: each `.tfw` is read again |
| `pack-records/<id>/xyf-pack.json` | `xy-forever.pack` | `sha256` (64 hex), `source` (the `.tfw`; none for a pack taken over), `runs_on`: `official`, `bytes` (integer), `files` (integer) | the pack is not usable |
| `workspace-state.json` | `xy-forever.workspace-state` | `state` (`active`/`parking`/`restoring`), `entry` (active) or `from` and `to` (parking/restoring) | adopted in place; a newer version is never rewritten |

## Exact layouts

Some records are read by their bytes, not only by their fields, so their layout is the format.
`converged.json` and `onboarding.json` are compared byte for byte with what the firmware would write
(`target/boot/converge.hpp`): only XY Forever writes them.

**State slots.** `crc32` is the last field: 8 lowercase hex digits, the CRC-32 of every byte before
`,"crc32":"`. Cold boot cannot rename, so writes alternate between the two slots and read back;
the valid slot with the higher `seq` wins ([state files](../state.md#state-slots)).

**Content state.** The head is the first line and ends with `"files":[`; then one file per line,
`["<path>"]` or `["<path>","<sha256>"]`, a comma after every line but the last; then `]}`:

```
{"schema":"xy-forever.content-state","schema_version":1,"state":"installed","entry":"open-xy-007","files":[
["display/fm2op.svg","<64 hex>"],
["presets/fm2op/a.json","<64 hex>"]
]}
```

A's library scan reads the head line alone; B streams the file list line by line. A cut record has
no valid head and reads as switching.

## Replacement

Every record but the state slots, `job.json` and `workspace-state.json` is written to `tmp/put-<size>-<tag>` (the
content switch's are read back), then renamed over the old file in one request (`target/records/replace.hpp`; A checks the size first). A power cut leaves the old file or the new one:

- The rename (`88a01afa`) first writes the upload's object header with its new name, folder and the old file's id as
  the one it replaces (`+0x1f8`), garbage collection held (`+0xd80`). Before that header is stored the old file is
  untouched; a scan that finds it (`88a05306`, `88a00be6`) drops the old file, whatever its own headers say.
- Then the old file's own removal, then a header without the id. The upload was closed, so stored, before all of it.
- A header is one 4 KiB write: the name, folder and id are in its first sector, the tag that makes it count in its
  last, zero until written. The first change of a window drops the checkpoint, so the next mount does scan.
- The old file must have no other name: its hard links go with it when the cut falls before its own removal. No
  record has one; a blob with wrong bytes is unlinked first (`managed_asset.hpp`).

0.5.0 moved the old record to `<name>.json.old` first, so a reader still takes `<name>.json`, else `<name>.json.old`.

`job.json` and `workspace-state.json`: `<name>.json.part` is written,
the current file moves to `<name>.json.old`, the part is renamed in, the old file is removed. A cut
leaves the old record or the new one.
