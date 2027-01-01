# XY Forever architecture: simulator

Part of [XY Forever architecture](../ARCHITECTURE.md).

## Simulator (offline)

The device's own C++ on the Mac, speaking the protocol on 127.0.0.1 (raw byte stream, no
framing of its own). Code reaches the device only after it passes here.

- **Hosted** (`target/` compiled as it is, with `XYF_SIM`; the list: `xyf_dev/sim_sources.py`). Hardware goes
  through `target/platform/hw.hpp`, one Blackfin and one simulator side: `XYF_PTR`/`XYF_ADDR` (a device address and a
  pointer: emulated memory), `XYF_FN` (stock calls: `host/sim/stock.cpp`), the asm (cycle counter, cache, stack pointer),
  `XYF_DATA`. A hosted source's device part is `#if defined(__bfin__) || defined(XYF_SIM)`:
  `usb_menu`, `usb_proto`, `storage_server`, `menu_link`, `file_boot` (both roles), `peer_services` (incl.
  `poll`), `cold_storage`, `retained_lookup`, `cold_heap`, the library/catalog/state modules, `native/` ldr, hash,
  peer_boot. Each processor is a process; the stock 1.2.1 image (private) is in its memory, so every
  identity CRC checks real bytes; SDRAM survives a processor reset.
- **Stood in for** (`host/sim/`): the stock calls (USB CDC = the TCP port, open only while USB is on, so a restart
  drops the client and the port comes back; the SPI link = a ring in shared memory per processor (by way of the board while a link fault is set), A's stock ISR answers generic ops and
  queues class requests in the pool slot; the stock request builders B's client uses; A's executors; yaffs = a
  host folder with read-only/read-write mounts and media gates; the boot partition = a file, two slots, header
  last, the other erased even on verify failure; model encryption below), the retained cold state, `cold.cpp` (its policy is extracted; an OS
  start stops both processes: `os`; no image: `halted`) and `key_ui.cpp`'s hardware (`host/sim/key_ui.cpp`: the key
  poll takes the PSoC frames and keys control queues, a frame logs what it shows, each pass ends in B's pause; SCREEN
  shows a test pattern). B's keys and menu loop are key_ui's own (`key_ui_keys.ipp`, `key_ui_where.ipp`,
  `key_ui_menu.ipp`, hosted; `XYF_SIM_LOG` adds their log lines). The log names each screen key_ui draws
  ("frame: progress at N ms", by `screen.hpp`), where it presents.
- **Device time** (`host/sim/clock.cpp`, every run: tests, `uv run -m xyf_dev.sim`, the web app, `conformance.py
  --sim`): a clock only the simulator moves, never host time. The last processor to be idle (or the board) steps it (1 ms after activity, doubling
  up to 10 ms, 100 ms with B at rest, never past a known event: a reset delay, a delayed link message, a fault's delay, a held key's
  repeat) only while both processors are idle (no link message in flight, each main thread in a wait or polling the clock with nothing
  done) and something is due: an `advance`, a board event, B waiting on device time away from its menu loop's
  pause (a delay, a time-out) or on A for a host request it passed on, or work since the last step (with B at rest: only while B owes a whole host request its
  answer, never one cut short or damaged, or for 1 s past the last power-on, USB data or control command, so a device that polls on its own comes
  to rest). Otherwise it stands still and every process blocks with no CPU: an idle device's own timers
  (keepalives, a deferred save, an idle window's close, a frame's idle reset) wait for an `advance`, which is how
  a host's pause reaches the device (host tools pause with `transport.sim_pause`, tests with `Simulator.advance`,
  `until`, `settle`: until nothing is done). A link message and a busy processor's clock reads add their
  own time, so no device time-out depends on host load (host/sim/clock.cpp has the rule). `uv run -m xyf_dev.sim`
  (`mise run sim`, a web page's `?sim=PORT`, a script) passes the binary `--idle-wall`: where the clock would stand
  still it follows the wall instead, so a person sees the device's own timers fire (a deferred save is written). Tests
  never run that way: their launcher passes `--idle-still`, and device time moves only by `advance`, `until`, `settle`.
- **Resets** (`host/sim/boot.cpp`): a stock reset always lands in the bootloader stand-in (no WDOG0 model). B's probes A
  first: on only if A reset at most 150 ms before B (`boot_a_window_ms`) or with it, else B waits until a power cycle
  (`b_waits_a`), as seen on the OP-XY ([restart order](../hardware/stock-contracts.md)).
- **Pictures:** with `XYF_SIM_PICTURES=FILE` every menu page that is presented is drawn by the OP-XY's own code and added
  to FILE when it differs from the last one (`key_ui.cpp` `keep_picture`; `tests/test_sim_start_pictures.py`).
- **Not hosted:** the other screens' drawing and the stock key link, os.ldr itself, CDC ring and USB timing, NAND timing, real encryption,
  stage 2; yaffs is a (case-insensitive) host folder.
- **Run:** `mise run sim` (`uv run -m xyf_dev.sim`; `SESSIONS/simulator/` in the private folder: seeded `yaffs2/`, `bootpart.bin`,
  the stock image; `uv sync` builds it; `--port`, `--control`, `--plain`, `--version V`, `--ask`), then `uv run xyf-host --sim 127.0.0.1:7341,7342` (endpoint, control port; or `XYF_SIM`),
  `scripts/device/device_pass.py` / `scripts/device/conformance.py --sim …` (evidence removed when nothing failed, unless `--keep`).
- **Ports:** never a picked number in tests (`--port 0`): the launcher binds the control port to port 0 and hands
  it over; B binds its endpoint to port 0 when USB first comes on and keeps that port (status `port`; its "USB on:
  listening on" line). B listens only while USB is on.
- **Control** (its own port, `--control` or the held one; one line, JSON reply): power, cuts, faults, device time, keys, status:
  [simulator control](simulator-control.md).

## Stock boot writer model

`host/sim/stock_boot.ipp` models `88a06a7e` and the role-dispatched wrappers: A accesses local media;
B waits on synchronous RPC. The writer returns size on success, 0 on mismatch/invalid input;
an initial select failure returns its raw error. Subsequent storage errors retry without a bound.
Writes precede verification; sector 0 commits last. Failed body verification skips that commit but
still erases the old partition (stock `88a06f9a` → `88a070be`). The stock mismatch flag resets each
sector (`88a06f22`), so an earlier mismatch can be lost, including for aligned-size extra sectors.
B's unchanged installer independently checks the header and every staged byte, then restores partition 0.
It takes the writer's raw error after a failed first select for what it is: nothing written.

`host/sim/boot_crypto.hpp` encrypts every padded sector in place as the writer does: its even 32-bit words are one
AES-256-CBC stream over the whole image, with the simulated OTP's key (selectors 3 and 4) and a made-up IV; without a key the image stays plain, as on the device. Boot fetch
decrypts it. `set boot_fault` encrypts with a wrong key (1), flips a byte afterwards (2) and more (`host/sim/runtime.hpp`). Not modelled: the packet
engine, callback execution, media timing, hardware write atomicity. No private keys are used.
Tests: `tests/native/sim_stock_writer_test.cpp` (both roles, retries, verification failures and cuts),
`test_sim_stock_writer` (B installer; its fault cases: the C++ test).

