// Ask before USB control. With the setting on (hello confirm=1), the first command but hello of a connection
// makes the OP-XY ask "Allow this computer to control your OP-XY?", with no time limit. While it asks every command
// but hello answers `waiting` and nothing is done: the call layer sends it again every RETRY_MS (no limit but the
// caller's signal) and tells Client.onAsk listeners (true, then false once the call moves on). After Don't allow
// every command answers `declined` until the cable is unplugged or the device restarts: an XyfError, not allowed.
// Until the device has read its settings (a slow storage start or a repair) every command but hello answers
// `not_ready`, with no question: sent again every RETRY_MS of device time, with no listener told.

/** What an app shows while the device asks. */
export const ASK_TEXT = 'Allow on your OP-XY';
/** The `declined` error's text. */
export const NOT_ALLOWED_TEXT =
  "not allowed: Don't allow was chosen on the OP-XY; unplug the USB cable and plug it in again to be asked again";
export const RETRY_MS = 500;
/** No whole version is on the OP-XY's flash: as it says it (`install_again`, `uninstall_again`). */
export const INSTALL_AGAIN_TEXT = 'Install failed: do not turn off, install again.';
export const UNINSTALL_AGAIN_TEXT = 'Uninstall failed: do not turn off, uninstall again.';
/** USB mode MTP (hello serial=off): every command but hello answers `serial_off`; apps show this. */
export const SERIAL_OFF_TEXT =
  'Serial is off on your OP-XY: its USB mode is MTP. On the OP-XY, set Settings → USB → USB mode to MTP + serial.';
/** hello trust=: the question on this connection. */
export type Trust = 'none' | 'asking' | 'allowed' | 'refused';
