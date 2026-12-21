# Operating the device: device lease

Part of [Operating the device](../OPERATING.md).

XY Forever's host tools take an OS lock on the OP-XY for each command (`clients/python/src/xy_forever/device_lock.py`), across
worktrees, the automated Chrome test included. A lease holds it for a whole session, including the gaps between
install, probes and MTP commands. Run a foreground script under the lease from the checkout. The script has no
interactive input. Follow [device safety](../SAFETY.md).

```sh
uv run -m xyf_dev.device_session --name readback --timeout 120 -- \
  sh -ec 'xyf-host --timeout 5 status; xyf-host --timeout 5 space'
```

- A busy device names the holder, PID and start time. `--wait SECONDS` bounds the wait to take a lease
  (default: fail immediately). Standalone host tools still take the same OS lock for their command.
- `--timeout SECONDS` bounds the whole session (default: 900). Size it for the longest expected run,
  including any install and read-back. Expiry ends the commands and returns 124. Exiting or losing the
  lease holder releases the lease and ends its command group. Within the lease, the host tools
  still serialize access so only one physical command runs at a time.
- Device passes inside a lease leave keepalive to the session owner. To poll at the end of a lease,
  run `sh scripts/device/keepalive.sh STATEDIR` as its final foreground command. Use the stop file to end the
  loop. For keepalive after a lease ends, start it separately. Standalone passes hand off automatically.
- Every device command (`uv run xyf menu`, `xyf-host`, `python -m xy_forever.xyf ...`) runs inside the script, in
  the foreground or under `timeout`. A command started after the lease ended, or from another terminal or
  detached session (`setsid`), gets "no live device lease": it is not in the lease. Never leave the OP-XY on
  the stock OS between leases (`xyf menu` is the way back).
- Manual tools (an MTP client) take no lock. The simulator takes no lock.
