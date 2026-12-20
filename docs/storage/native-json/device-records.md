# Device records

Every record XY Forever keeps on the OP-XY is a JSON document with the
`schema` / `schema_version` identity and the [bounds](schemas.md#bounds-and-parser) of the
other native records. The firmware writes them with `xyf_core::json::Writer` (`native/json.hpp`):
compact, the identity first, one LF at the end. The host and browser helpers that read or write
them are `xy_forever/native_json.py` (`record`, `parse`, `state_slot`, `content_state`) and
`clients/ts/src/native-json.ts` (`nativeRecord`, `parseRecord`, `contentStateHead`).

There is no older format to read. A record that does not parse, names another schema or a
newer `schema_version` is treated as the table says; nothing is migrated.

| File (`/yaffs2/xy-forever/`) | Schema | Fields | Not readable |
|---|---|---|---|
| `settings.json` | `xy-forever.settings` | `confirm` (bool), `power_on` (`play`/`always`), `usb` (`mtp_serial`/`mtp_only`/`serial`), `saver` (`1`/`2`/`5`/`10`/`off`), `workspaces` (bool, default `true`, #508) | the defaults; a newer version is never rewritten |
| `state-a.json`, `state-b.json` | `xy-forever.state` | `default`, `once`, `stage2`, `stage2_previous` (absent when empty), `stage2_tries`, `seq` (integers), then `crc32` | that slot is ignored |
| `job.json` | `xy-forever.job` | `target`, `previous`, `default` and `undo` (bools), `target_info`, `target_list`, `previous_info`, `previous_list` (64 hex) | refused, kept on disk ([jobs](../jobs.md)) |
| `content-state.json` | `xy-forever.content-state` | `state` (`official`/`installed`/`switching`), `entry` or `target`, `files` | switching: needs repair |
| `converged.json` | `xy-forever.converged` | `inputs` (64 hex), `default`, optional `mods`: `off`; or `plan`: `running`/`failed`/`once` | no match: converge |
| `applied.json` | `xy-forever.config` | the [configuration](schemas.md#configuration-configjson) as the last plan applied it, `desired.packs` left out | as absent |
| `onboarding.json` | `xy-forever.onboarding` | `state`: `running`/`done` | not running |
| `found.json` | `xy-forever.found` | `differs` (boolean) | nothing shown |
| `mods/<generation>/store.json` | `xy-forever.store` | optional `development`: `true` | an older layout |
| `inbox-packs.json` | `xy-forever.inbox-packs` | `packs`: one object per `.tfw` in `inbox/`: `id` (the first 16 hex of the ciphertext SHA-256 its header declares), `size` (the `.tfw`'s bytes), `folder`, `name`, `version`, `author` (its manifest's), `bytes` (unpacked; 0: it cannot be read) | none kept: each `.tfw` is read again |
| `pack-records/<id>/xyf-pack.json` | `xy-forever.pack` | `sha256` (64 hex), `source` (the `.tfw`; none for a pack taken over, #424), `runs_on`: `official`, `bytes` (integer), `files` (integer, #418) | the pack is not usable |
| `workspace-state.json` | `xy-forever.workspace-state` | `state` (`active`/`parking`/`restoring`), `entry` (active) or `from` and `to` (parking/restoring) | adopted in place; a newer version is never rewritten |

## Exact layouts

Some records are read by their bytes, not only by their fields, so their layout is the format.
`converged.json` and `onboarding.json` are compared byte for byte with what the firmware would write
(`target/xyf_converge.hpp`): only XY Forever writes them.

**State slots.** `crc32` is the last field: 8 lowercase hex digits, the CRC-32 of every byte before
`,"crc32":"`. Cold boot cannot rename, so writes alternate between the two slots and read back;
the valid slot with the higher `seq` wins ([state files](../state.md#state-slots)).

**Content state.** The head is the first line and ends with `"files":[`; then one file per line,
`["<path>"]` or `["<path>","<sha256>"]`, a comma after every line but the last; then `]}`:

```
{"schema":"xy-forever.content-state","schema_version":1,"state":"installed","entry":"mods-a","files":[
["display/fm2op.svg","<64 hex>"],
["presets/fm2op/a.json","<64 hex>"]
]}
```

A's library scan reads the head line alone; B streams the file list line by line. A cut record has
no valid head and reads as switching.

## Replacement

Every record but the state slots is replaced as `config.json` is: `<name>.json.part` is written,
the current file moves to `<name>.json.old`, the part is renamed in, the old file is removed. A cut
leaves the old record or the new one; a reader takes `<name>.json`, else `<name>.json.old`.
