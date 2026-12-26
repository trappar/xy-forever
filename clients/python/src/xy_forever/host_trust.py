"""Ask before USB control, for host tools (xyf_host.py Device.call): while the device asks "Allow this computer to
control your OP-XY?" every request but hello answers `waiting`; the host says so once and sends it again every
RETRY_S, with no time limit (the device has none), unless XYF_ASK_LIMIT_S is set (xyf_dev/sim.py Simulator.start
sets 30 for the tests): then a TimeoutError after that long. After Don't allow every request answers `declined`:
NotAllowed. With USB mode MTP, hello says serial=off (said once per hello) and every other request answers
`serial_off`: SerialOff. Until the device has read its settings (a slow storage start or a repair) every request
but hello answers `not_ready`: sent again the same way, said once (STARTING), under the same limit. After an install or
uninstall that left no whole version, what would restart the OP-XY answers `install_again` or `uninstall_again`:
DoNotTurnOff."""

import os
import sys
import time

from xy_forever import usb_proto_ids as ids

ASK = 'Allow on your OP-XY: it asks "Allow this computer to control your OP-XY?" (m4 allows)'
NOT_ALLOWED = (
    "not allowed: Don't allow was chosen on the OP-XY; unplug the USB cable and plug it in again to be asked again"
)
# ASCII (a Windows console's code page): the menu's labels, with > for the TS client's arrows
SERIAL_OFF = (
    'Serial is off on your OP-XY: its USB mode is MTP. On the OP-XY, set Settings > USB > USB mode to MTP + serial.'
)
STARTING = 'Waiting for the OP-XY to finish starting: it reads its settings first'
# no whole version is on the flash: as the OP-XY says it
AGAIN = {
    ids.S_INSTALL_AGAIN: 'Install failed: do not turn off, install again.',
    ids.S_UNINSTALL_AGAIN: 'Uninstall failed: do not turn off, uninstall again.',
}
RETRY_S = 0.5


class NotAllowed(Exception):
    """The device refuses this computer (status declined) until the cable is unplugged or it restarts."""

    status = ids.S_DECLINED


class SerialOff(NotAllowed):
    """USB mode MTP: serial is off until USB mode changes on the device (status serial_off)."""

    status = ids.S_SERIAL_OFF


class DoNotTurnOff(NotAllowed):
    """An install or uninstall failed with the version before gone: no restart until one checks."""

    def __init__(self, status):
        super().__init__(AGAIN[status])
        self.status = status


def say_ask(text=ASK):
    sys.stderr.write(text + '\n')
    sys.stderr.flush()


def call(once, kind, on_ask=say_ask, sleep=time.sleep):
    """once() -> (status, body), sent again while the device asks or is not ready; on_ask(ASK or STARTING) once per
    call (None: silent)."""
    asked, limit = 0, float(os.environ.get('XYF_ASK_LIMIT_S') or 0)
    deadline = time.monotonic() + limit
    while True:
        code, body = once()
        if code == ids.S_DECLINED and kind != ids.HELLO:
            raise NotAllowed(NOT_ALLOWED)
        if code == ids.S_SERIAL_OFF and kind != ids.HELLO:
            raise SerialOff(SERIAL_OFF)
        if code in AGAIN:
            raise DoNotTurnOff(code)
        if kind == ids.HELLO and code == ids.S_OK and b';serial=off' in body and on_ask:
            on_ask(SERIAL_OFF)
        if code not in (ids.S_WAITING, ids.S_NOT_READY) or kind == ids.HELLO:
            return code, body
        if limit and time.monotonic() > deadline:
            raise TimeoutError(
                'the device still answers %s after %g s (XYF_ASK_LIMIT_S)' % (ids.STATUS_NAMES[code], limit)
            )
        if asked != code and on_ask:
            on_ask(ASK if code == ids.S_WAITING else STARTING)
        asked = code
        sleep(RETRY_S)
