"""The XY Forever menu's log (#356; target/records/menu_log.hpp): what the menu showed and did, kept on the OP-XY in PATH
(the last 16 KiB of lines, `b<boot> <seconds>.<ms> <text>`, written at the start, at quiet moments and before a boot into a firmware) and in
RAM for the running boot (diag.menu_log, protocol 1.34). `xyf-host menu-log` and `xyf logs` read it."""

import time

from xy_forever import usb_proto as P

PATH = '/yaffs2/xy-forever/log/menu.txt'
FOLLOW_S = 1.0  # how often --follow asks


def answers(dev):
    """Whether the device's HELLO lists diag.menu_log."""
    info = dev.hello_info
    return info is not None and not info.pre_v1 and info.answers(P.ids.MENU_LOG)


def live(dev, start=0):
    """This boot's lines from offset start: (status, next offset, durable offset, [line with its `b<boot> `]). A gap
    (older lines dropped from RAM) is one '...' line."""
    lines, at_start, durable = [], None, 0
    while True:
        code, boot, at, end, durable, text = dev.menu_log(start)
        if code:
            return code, start, durable, lines
        if at_start is None and at > start:
            lines.append('... (%d bytes of this boot dropped from RAM)' % (at - start))
        at_start = at
        tag = 'b%d ' % boot if boot else 'b? '
        whole = text[: text.rfind('\n') + 1]  # a line split across replies comes whole next time
        lines += [tag + line for line in whole.splitlines()]
        start = at + len(whole)
        if not whole or start >= end:
            return 0, start, durable, lines


def follow(dev, out=print, seconds=None):
    """Prints this boot's lines, then new ones as they come (seconds: for that long; None: until Ctrl-C)."""
    start, stop = 0, None if seconds is None else time.monotonic() + seconds
    while True:
        code, start, _, lines = live(dev, start)
        for line in lines:
            out(line)
        if code:
            out('diag.menu_log: %s' % P.status_name(code))
            return code
        if stop is not None and time.monotonic() >= stop:
            return 0
        time.sleep(FOLLOW_S)
