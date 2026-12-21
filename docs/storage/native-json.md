# Native JSON records

The independently versioned native package/configuration formats and their
bounded adapters live in `native/json.hpp`, `clients/python/src/xy_forever/native_json.py` and
`clients/ts/src/native-json.ts`.

- [Schemas, parser bounds and host selection](native-json/schemas.md)
- [Device records: settings, state slots, journal, content state and the rest](native-json/device-records.md)
- [Native readers, ownership and integrated resource measurements](native-json/readers.md)

Every file XY Forever reads or writes on the OP-XY is JSON. There is no older key=value format to
read and nothing is migrated; stock and teenage engineering files keep their own formats.
