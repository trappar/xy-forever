# Automatic restart into the XY Forever menu

On macOS and Windows, `xyf menu` and `xyf dev` can ask the running OP-XY OS to restart using USB MIDI.
The menu recognises OP-XY 1.2.1 and Open-XY builds based on it. A different OS, such as 1.2.5, may
simply restart. Save your work before running either command.

macOS uses CoreMIDI. On Windows, the `xy-forever` package installs `python-rtmidi` on x64 CPython 3.11 and 3.12.
For other Windows versions of Python, install `python-rtmidi` in the same environment as `xyf` or use Python 3.12.
Close other apps using the OP-XY MIDI ports.

Run `xyf menu --verbose` to see what happened. Windows requires exactly one matching MIDI input and output.
Before sending a restart request, it waits up to three seconds for the running OS to identify itself.
If the ports are busy, missing or ambiguous, or the OS does not answer, `xyf` keeps looking until the menu
opens or the command times out. Once the restart request goes through, `xyf` waits for the menu's own USB
connection to confirm that it opened.

If the menu never opens, or on Linux, power off and then on holding PLAY. Release PLAY at the logo.
Return to [the development workflow](../MODS-DEV.md).
