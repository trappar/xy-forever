# XY Forever architecture: the link between the processors

Part of [XY Forever architecture](../ARCHITECTURE.md).

## The link between the processors (stock SPI request protocol, reopened at cold time)

1. **Handshake** (proven). B sends stock request 1 (reply `0xfedebeda`),
   request 10 (reply `0xedcba987`), then release 7.
2. **Held link** (proven). B sends op-10 keepalives every 250 ms; A treats any new request
   header in its RX buffer (`0x11b000c0`) as activity (idle window 3 s; 10 s for the product). Product
   sessions have no cap (`peer_services::no_cap`): the cold millisecond clock (`target/platform/clock.hpp`) is
   wrap-safe, so the menu and USB stay up indefinitely. Use that clock for every timeout. Op-10 replies are computed by the stock ISR, so A → B
   data always uses the image-transfer layer.
3. **Commands** (`'CM' << 16 | item << 8 | seq`). Two transports:
   - **Requests** (boot session; proven). B sends the value as
     argument 0 of a stock op 0x18 request (`Stock121PeerSession::ask`). The stock
     ISR only queues such a request, so it waits until A's loop takes it. A answers
     `~value` itself and acts on the command before it polls again. B may therefore
     send a command while A is busy (mounting, reading an image): it is answered
     late, never lost. B waits up to 15 s (`xyf_boot::command_ms`).
   - **Op-10 arguments** (keepalives; proven). A only
     samples the header buffer, so a command is lost if another header follows
     before A polls again. That is safe only while A's loop is polling. Use queued requests for commands that must reach A while it is busy.
4. **Image transfer** (proven). A freezes an admitted image (or a small blob) and serves it through stock
   partition/sector ops 0x18/0x11/0x12; B receives and verifies it. Product boot transfers carry no
   SHA-256 (by product decision): the image is identified by size and CRC-32 (`manifest.json`), and each copy
   is CRC-checked once: A's file read at CHECK, B's received bytes as they arrive, each boot copy
   at hand-off. Any failure means no boot (menu, or the halt screen).
5. **Storage server** (proven). A runs B's file requests with the stock
   executors through one file engine (`target/link/file_engine.cpp`):
   every request passes `decide_request` and its path policy `decide_engine`, which B also applies
   before it sends. B's timed client (`target/link/file_client.cpp`) uses the stock builders on
   the session's one slot, never the stock RPC; every wait bounded (5 s, 45 s for a change: then `link`; a request that finds an earlier one still out waits for that one's bound first;
   still out after 60 s: link lost, B stays at the menu: item 6). A request left past its bound is closed
   with op 9 before the next change, and only after A answered a fresh command item as XY Forever
   (`enter_writes`, `mtp_prepare`): A's bootloader after a lone restart never gets that op 9.
   Changes share one read-write window: A opens it on the first change; B closes it (op 9)
   8 s after its last write and before install, set default, CONTINUE, REBOOT; A after 10 s idle, before
   other command items, when B is gone; A then rescans, B fetches the catalog. Refused: removing or
   renaming away `/yaffs2` or `/yaffs2/bootloader.dev` (also via links; but for the uninstall's `remove_marker`), anything outside `/yaffs2`, bad
   paths, the raw boot-partition layer (install mode only), all while a boot partition may be selected.
6. **Lone restarts**: a restart of one processor becomes a restart of
   both, in the stock order (A's bootloader serves B's boot). A never answers B's stock bootloader: its
   link open (op 10 `0x12345678`) after B's first command, or a boot request (select, sector read) with
   nothing frozen outside install mode, is held unanswered; A closes storage, restarts, and its bootloader
   answers the held request. A B silent past A's idle window only ends A's session (write window closed, no
   restart). B never resets itself on a lost link (menu, USB, `link`). There is no watchdog guard: neither
   processor restarts by a timer of its own; keepalives are plain op-10 commands.

Every stock request must be released, including after ranged reads. Submit a second request only
after the first request and its data body have both completed; they are not one atomic exchange.
