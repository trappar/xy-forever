# The stock OS's log (OS 1.2.1)

Addresses are in the stock OS 1.2.1 image (`os.ldr`), not the bootloader. Evidence: #350.

- **Logger:** `8c042efc(level, source file, line, format, ...)` formats `module[line]: text` (the file's base
  name, at most 249 bytes) and hands it to up to 4 sinks (table at L2 `0x080024e8`; `8c042c54` adds one,
  `8c042c14` removes one). A line is kept when its level is at most the threshold `0x8400040c`, 3 in the image
  (`8c042ca8` sets it; levels 0..4). Open-XY's USB host `Services::log` calls the same logger at level 3.
- **The file:** on by default (flag byte `0x8400f0f0` is 1 in the image). Each OS start, once storage mounts,
  opens `/yaffs2/logs/log_YYYY-MM-DD_HH.MM.SS_N.txt` (`8c0ce68c`): the clock when it opens, and N the first free
  number for that second (0..99). Lines collect in a 64 KiB ring in L2 (`0x08024cf8`, indices from
  `0x08034cf8`); a deferred job writes them to the file (`8c0ce7c8`), and a file past 512 KiB is closed and a new
  one opened. The other processor's lines reach the file over the internal link.
- **A restart:** the OS's reboot message (te-serial type 3, payload `[5]`, `xyf menu`) logs
  `got request to reboot...` (`8c0cd6a0`); the restart path `8c0ba118` closes the file (`[close log file]`)
  before the reset. A crash or a power cut loses the lines not yet written.
- **Old files:** the OS deletes old logs when it opens a new one (`8c0ce408`); how many it keeps is unmeasured
  (21 seen on one device).
- **Other sinks** (message type `0xb0` turns them on or off, sets the threshold): queues over the internal link and
  a 24 KiB text ring at `0x84efc530`. Off by default.
- **From the host:** `xyf logs` copies the files and prints the newest one's tail (`xy_forever/xyf.py`).
