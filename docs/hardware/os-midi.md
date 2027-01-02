# The stock OS over USB MIDI

Part of [Hardware and stock-code facts](../HARDWARE.md). Addresses are in the stock 1.2.1 OS image. The host
commands live in Open-XY's tooling (`sdk.py device synth`, `sdk.py device note`), not in `xyf`.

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
- **`0x70`..`0x72`, MIDI remote and patches:** dispatched on byte 5 in the SysEx receive path (`8d576e1e`), only
  while the developer flag `B[0x8400e940]` is set (`8d576ee6`). The GUI's start-up sets it only when the file
  `/yaffs2/op1.dev` exists (`8c0b8634`, `8c0b99d4`). `0x70 [0|1]` clears or sets bit 3 of the port's flags (remote
  mode, below), then runs `0x71` with the same byte. `0x71 [slot 0..7]` queues a "get patch" action (`8d4df5f4`)
  whose answer, `F0 00 20 76 21 72` + the patch's JSON 7-bit packed in ≤512-byte parts (`8d5766c0`), goes only to
  ports with flag bit 5 (`8d5764a4`, mask `0x20` from `8d4de502`), the USB port among them. `0x72` sets a patch
  (`8d4df400`); not sent.

## Delivery

- The te-serial decoder (`11a012e8`) and router (`11a01218`) never compare sequence numbers: no dedup, no
  ack. Frames queue for `Update` in arrival order (1024 entries, `11a01160`; dropped and logged only when
  full). A reply carries the OS's own per-destination counter (`11a00cbc`), not the request's number.
- So a ping after a command proves the command reached `Update`. `0xbe` itself only queues an action
  (`8d4df688`) for the action worker (`8d4dd308`), which applies it later. A queued run of actions of one
  kind collapses to the last one (any track for `0xbe`), and a new engine change sets the abort flag
  (`B[0x8039ed8]`, `8d4dd94c`) of a running one. Nothing reports completion on USB.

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

Key ids are the stock key enum (names at `0x840acac8`): 0 `KHelp`, 1 `KTempo`, 2 `KSynth`, 3 `KDrum`, 4 `KTape`,
5 `KMixer`, 6..9 `KTrack1..4`, 10..13 `KEncClick1..4`, 14..21 `KSound1..8`, 22 `KSeq`, 23 `KMic`, 24 `KUsb`,
25 `KBar`, 26..49 the keyboard `KF3`..`KE5` (33 `KC4`), 50 `KRec`, 51 `KPlay`, 52 `KStop`, 53 `KLeft`, 54 `KRight`,
55 `KShift`, 56..71 `KStep1..16`; 72 is `KeyCount`.

Engine numbers come from the start-up registrations (`8d5067d4`): sampler 2, drum 3, drumline 4, organ 6, epiano 7,
prism 18, hardsync 19, dissolve 20, axis 22, midi 29, multisampler 30, wavetable 31, simple 32. The engine's name is
read as `0x80394fc + 0x30 * engine + 0x10` with no bound, so only registered numbers are safe. Because of the
fall-through, `0xbe` also queues a release of key = track index.

## Remote mode: keys and knobs from plain MIDI

With bit 3 set (`0x70 [1]`, which needs `/yaffs2/op1.dev`, above), the port's MIDI goes to `8d58e34a` instead of the
synth (`8d58ec3c`), and each event is queued for the UI with the wake: CC 1..4 turn encoders 1..4 (value 127: −2,
else +2), CC n ≥ 5 is key n−5 (`8d58e3c0`; value 127 press, 0 release; only keys below 72 are sent: stock doesn't
check), notes map to keys via `8d5b89fc`. This is the stock path for key presses; te-serial `0xbb` lacks the wake.
`0x70 [0]` ends it.

## Checked on the device (2026-12-04, stock 1.2.1)

Sound recorded from the OP-XY's USB audio input; track 1's arpeggiator was on, so checks compare spectra.

- Plain MIDI note on/off, channel 1, plays track 1. Ping `5` answers type 6 `[0x40]`: the first after the host
  opens its port in 0.19..0.45 s, then in 2..4 ms.
- `0xbe [0, 6|19|32]` gives three distinct timbres (organ, hardsync, simple), kept across a reboot (the OS
  saved the project). Ten changes in a row, each followed by a ping on one open connection: 10/10 heard,
  pinged in 2..4 ms, the new sound within 2.3 s (once within 4.7 s).
- Lost changes came from the host: a sender that closed its port 0.2 s after sending, or (macOS) a command
  sent first on a port opened right after another process closed its own. Pinging before and after each
  command fixed both: Open-XY's `sdk.py device synth`, one process per change, 10/10 heard (8 at the first
  listen, 2.8 s after its answer; hardsync after simple twice only by 5.7 s). Once python-rtmidi aborted
  creating its CoreMIDI client (-304) before sending anything.
- `0x71 [0]`: no answer, as the developer flag was not set.
- `0xbb [26, 0]`, `[26, 1]` (`KF3` press, release) made no sound, as the missing wake predicts.
- An engine number outside the table (109, a malformed frame) did not freeze the OS.

Remote mode, on an Open-XY build (2026-12-11):

- **With `/yaffs2/op1.dev`:** `KSynth` and `KDrum` switch between the instrument and auxiliary tracks, `KSound2` and
  `KSound7` select tracks, CC 1 turns encoder 1, `KEncClick1` confirms a list and `KC4` plays a note.
- **Without it:** no key or encoder did anything, and a plain note sent in "remote mode" still played on the synth.
