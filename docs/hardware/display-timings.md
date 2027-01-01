# Display timings

Part of [the display](display.md). See [frame log and paces](../operating/paces.md) for the measurement tools.

On one OP-XY the panel signalled about every 17.24 ms. The frame log counts sends. Still portions of an
animation and successive frames with identical shades need no transfer. At the menu, two loops of "almost there"
took 8.4 s and sent 398 frames. With and without that animation, staging 4 MiB over USB took 0.611 and 0.621 s,
and reading the stock OS took 0.232 and 0.233 s (medians of three). These differences are within the variation
between runs. The transfer rate limit still applied.

## Earlier measurements before panel timing

Measured on the OP-XY (medians; an 8 MiB pack, files of 4 and 16 MiB under "almost there"), against nothing moving:

| Work | With the limit | At full pace without it |
|---|---|---|
| the import step of a pack | +0.2 %, 24 pictures a second | +1.0 %, 56 a second |
| a file to the OP-XY, serial / MTP | -0.2 % / -0.2 % speed, 17 a second | -3.1 % / -3.0 %, 41 a second |
| a file from it, serial / MTP | +0.5 % / -0.2 % | -0.9 % / -2.9 % |

"almost there" over a whole first setup: 33 to 48 pictures a second by step, a look at most every 25 ms. With the limit it had 5 to
28, with gaps up to 0.7 s. The setup took 95, 99 and 103 s, not 94 (twice).

A picture of dots takes 0.2 to 0.4 ms to draw and flush, a whole screen up to 6 ms. With nothing else running, in
pictures a second: the heartbeat, "no sound packs" and PLAY held in the tutorial 60, the screen saver about 53, "no firmware" 47, "almost there" 43,
"no mods" 40, the USB question 23 (none while nothing in them changes). Not measured: "checking storage" during a full
scan.

A single answer from A sometimes takes 0.7 to 1 s, or eight in a row 70 ms each, with moving and still screens alike (3 of
60 files each): compare medians.
