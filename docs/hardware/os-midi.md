# The stock OS over USB MIDI

Part of [Hardware and stock-code facts](../HARDWARE.md). Addresses are in the stock 1.2.1 OS image. The host
commands live in Open-XY's tooling (`sdk.py device synth`, `sdk.py device note`), not in `xyf` (#346).

## Two SysEx framings

Both arrive on the OS's USB MIDI port (`F0 00 20 76 21 ...`); byte 5 picks the framing.

- **`0x40`, TE commands:** parsed at `8c046ba0` and dispatched at `8d57aa2c` (commands 1..5, table
  `0x84075f9c`), inside the SysEx receive path. `xyf menu` sends command 1 (the greet: it answers
  with the device's identity in about 0.45 s), then, once answered, command 3 `[5]` (the reboot; a reboot sent
  before that answer was lost) ([stock contracts](stock-contracts.md)). Command 4 `[2]` injects a fixed key sequence (SHIFT+USB, then
  TRACK2); never sent.
- **`0x66`, te-serial (Ferret's framing):** unpacked (`8c046650`) into a byte ring (`8d575496`). A frame is
  `[route, seq, type, len, payload, CRC-8]`, COBS-encoded, `00`-terminated, 7-bit packed. Route `0x21`
  reaches `CommandHandlerMidi::Update` (`8d5774b8`), run from the main loop (`8c0babcc`). Replies come back
  on route `0x12`.

## te-serial types (route `0x21`)

`Update` switches on `type - 0xba` (table `0x84070cec`); other types go to `8d5aeb58`.

| Type | Name (log string) | Payload | Handler |
|---|---|---|---|
| `0xba` | SET_PATCH | `[track, name...]`, path `content/presets/` + name | `8d4df490`; not sent |
| `0xbb` | (key) | `[key, 0]` press, `[key, nonzero]` release | queued for the UI (`8c0b6334`) without the wake (`8c0b630c`) other inputs send |
| `0xbc` | (knob) | `[knob 0..3, signed delta]` | `8c0b64a0`, no wake; not sent |
| `0xbe` | SET_SYNTH_ENGINE | `[track index 0..7, engine]`, neither checked | `8d4df688`, then falls through into `0xbb` with the same bytes |
| `0xbf` | SET_FX_ENGINE | `[0 or 1, fx_types index]`, length 2 | `8d4e208c` (FX tracks `0xe`/`0xf`); not sent |
| `0xc2` | LOAD_PROJECT | name under `content/projects/` | not sent |
| `5` | (ping) | none | reply type 6 `[0x40]` |

Key ids are the stock key enum (table at `0x840acae0`: 26 `KF3`, 51 `KPlay`...). Engine numbers come from the
start-up registrations (`8d5067d4`): sampler 2, drum 3, drumline 4, organ 6, epiano 7, prism 18, hardsync 19,
dissolve 20, axis 22, midi 29, multisampler 30, wavetable 31, simple 32. The engine's name is read as
`0x80394fc + 0x30 * engine + 0x10` with no bound, so only registered numbers are safe. Because of the
fall-through, `0xbe` also queues a release of key = track index.

## Checked on the device (2026-12-04, stock 1.2.1)

- Plain MIDI note on/off, channel 1, plays track 1 (recorded from the OP-XY's USB audio input).
- Ping `5` answers type 6 `[0x40]`. A reply can wait until the next incoming message.
- `0xbe [0, 6|19|32]` changes track 1's sound to three distinct, repeatable timbres (organ, hardsync,
  simple), each within 1.5 s when every message had a new sequence number, and kept across a reboot (the OS
  saved the project). With one sequence number reused for every message, changes landed late or not at all,
  and one change with new numbers (organ, after hardsync) did not land: not understood yet.
- Track 1's arpeggiator was on, so a note-on played a pattern; the timbre checks compare spectra, not onsets.
- `0xbb [26, 0]`, `[26, 1]` (`KF3` press, release) made no sound, as the missing wake predicts.
- An engine number outside the table (109, a malformed frame) did not freeze the OS.
