# Hardware and stock-code facts: battery, USB-C power, side LED

Part of [Hardware and stock-code facts](../HARDWARE.md).

The PSoC runs the charger, the fuel gauge and the USB-C port by itself, in the stock bootloader's menu as in the OS: the
OP-XY charges there too. B talks to it over the PSoC link (`0x88a522cc`, keys and knobs:
[devices](devices.md#keys-b-through-the-psoc)). XY Forever sets no charger register, current or limit, and has
the port's roles agreed anew only by `0x96` ([SAFETY](../SAFETY.md)). The menu's side: `target/ui/battery.hpp`.

## Messages

Numbers are big-endian. Stock's send, `11a070c0(link, type, payload, length, flag, 0xff, 0xff)`, copies the payload and
returns without waiting; answers come into the receive queue the knob reader walks.

| Type | Direction | Payload |
|---|---|---|
| `0x36` | to the PSoC | none: asks for the battery |
| `0x37` | answer | battery present, percent, temperature in °C, current in mA (int16, into the battery), voltage in mV |
| `0x33` | to the PSoC | none: asks for the USB-C power |
| `0x35` | answer | 0: the OP-XY takes power, or has no cable; 1: it supplies the computer. Then its input limit in 10 mA |
| `0x4d` | from the PSoC | the USB port's status changed |
| `0x96` | to the PSoC | none: drops the USB-C port and agrees the roles anew, trying to take power first |
| `0x40` | to the PSoC | the side LED: 3, red, green, blue |

The menu asks for both at its start, once a minute, and when USB changes (a `0x4d` or a bus reset): at once, and again
3 s later, when the port has agreed its role. A reading older than 3 minutes counts as none.

## Which way the power goes

The OP-XY and a computer can each supply the other over USB-C. The two agree who does when the cable goes in, and keep
to it until it comes out. When it falls to the OP-XY, it empties its battery into the computer while plugged in.
`battery::set_supplies` is the one place the menu learns the direction, and the warning waits for a reading made once the
port has agreed its role; `battery::correct` then sends `0x96`, stock's own message for it, and reads again 3 s after the
last USB change:

- At most 3 times for one connection, then the warning stays: a device that can only take power (a phone) refuses each
  time. A USB change within 10 s of a `0x96` is its own; a later one is a new connection, with 3 tries again.
- USB is gone for 1.1 to 1.3 s, so it waits until nothing uses USB (`usb_menu::usb_quiet`): no transfer, install, job,
  boot, open write window or question on screen, and 10 s without an MTP command or a serial request. `battery.get`,
  `menu.tutorial`, `config.get` and `settings.get` do not count: the website repeats them for as long as its page is open.

On an OP-XY `0x96` ended with it taking power 20 of 20 times, each from the right direction (2026-12-24); from the wrong
one it is untested.

## Bluetooth update power

The rehearsal and simulated update require two settled readings under ten seconds old.
Above 50% battery the unit can run on battery alone, including while discharging.
At or below 50%, require positive current into the battery, a nonzero input limit
and no export. A limit alone cannot distinguish receiving power from an unplugged unit.
The Bluetooth page refreshes its readings every five seconds while ready and on each
hold. A USB change cancels a hold. Check again after reading the file and before
simulated erase. A future physical implementation must also process queued power events
before sending anything destructive.

For the rehearsal, reject malformed replies: presence other than 1 or 2, a gauge above 100, no voltage,
a direction other than 0 or 1, or a wrong length. Backplane 1.0.7 and 1.0.8 answer with seven bytes
(`2dd2`) and presence 0 (`6374`) or 1 (`63ce–63d0`), whether charging or not, and with two bytes of
power. Stock's bootloader (`88a1ca86`) takes 0 as no battery and 2 as charging, so 2 is accepted as well.
No raw reply of an OP-XY has been recorded; its readings through `battery.get` fit.

## Side LED

The OS shows orange while charging below 90%, red below 15%, else green. The stock bootloader's own code (`88a25700`, its
last colour at `0x8807d7c8`) has only green and red, so the menu sends the OS's colour with the same message while the
power state (`0x88a1cdb4`) is `0x10`, on. In any other state the LED is stock's.
"Charging" is a current into the battery while the OP-XY does not supply.

## The menu's battery mark

Home and every page show it at the top right, in six steps (the nearest sixth, one at least), with the bolt while it is
"charging" and in red where the LED is red. Without a reading it is not drawn. `xyf-host` and the website show the percent.
