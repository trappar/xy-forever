"""Tests never open a real OP-XY (docs/operating/checks.md).

With XYF_NO_DEVICE set, every opener of a real device raises DeviceRefused before it looks for one: the serial
port (xyf_host.find_port's port list, transport.SerialPort) and USB (mtp_read.open_op_xy, scripts/device/usb_alive.py).
The simulator (TCP) and pseudo-terminals stay open.
tests/conftest.py and scripts/dev/check.py set it, so every test and every script a test runs as a subprocess inherits
it. Nothing else turns it on, so a user's own process, pytest included, may open a real OP-XY. Once switched on, a
process keeps it whatever its environment later says: a test cannot turn it off, and fakes the opener instead.
"""

import os
import re

ENV = 'XYF_NO_DEVICE'
PTY = re.compile(r'/dev/(ttys|pts/)\d')  # a pseudo-terminal (macOS, Linux): a test's fake tty, never a device
_switched = False  # switch_on() ran in this process


class DeviceRefused(BaseException):
    """Not an Exception: no `except Exception` on the way (a retry, a skip, a failed step) can hide it."""


def on():
    """True in a test run."""
    return _switched or bool(os.environ.get(ENV))


def switch_on():
    """The guard for this process and every process it starts."""
    global _switched
    _switched = True
    os.environ[ENV] = '1'


def refuse(what):
    """DeviceRefused naming what a test tried to open, when the guard is on."""
    if on():
        raise DeviceRefused('tests may not open a real device: %s' % what)


def refuse_tty(path):
    """refuse() for a tty path that is not a pseudo-terminal."""
    if not PTY.match(path):
        refuse(path)
