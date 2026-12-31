# Hardware and stock-code facts: stored files

Part of [Hardware and stock-code facts](../HARDWARE.md).

`/yaffs2/xy-forever/blobs/` holds every stored file, thousands with many sound packs. yaffs keeps a folder as a list and
looks a name up by walking it.

## A row of stats

yaffs finds a name by walking its folder's list: 2.3 ms a stat with 2,700 blobs. From the
eighth stat of a blob in a row, A answers from its own table of the folder's objects (`target/link/blob_table.hpp`: the
16-bit name sum yaffs keeps, then the full name and the stat record by the stock functions `88a0145e` and `889fa848`).
A name the table does not find goes to yaffs. A mount, an unmount and every request that can change a name drop it.

## Loading them before the first new one

A mount from the checkpoint loads no file's header; the first use of each reads it from the
card. A new name in a folder is first looked for among every name there, so the first new blob after a start waited for
all of them: about 1 s with 2,650. The idle menu asks for them before (`file_engine::load_blobs`, an access of `blobs/`
with its own argument word): A reads the ones not loaded for 3 ms a request (`88a00f26`, as the search does), going on
along the folder's list where it was. Most are hard links, the file itself kept under a pack's name: a stat would load
that one, not the link. `blobs_turn` asks once a pass while no key, request, job or transfer runs, and stops for
this start at the first answer that none are left. It only reads.

Measured on the OP-XY, the import step of a pack of three files, the first import after a start, two runs each or more:

| Stored files | Without | Idle for 4 s first | At once |
|---|---|---|---|
| 2,650 | 2.6-2.7 s | 1.7 s | 1.9 s |
| 5,300 | 3.6 s | 1.8-1.9 s | 2.9-3.0 s |

With nothing else going on, the reading is over 3 s after the start with 2,650 files, 6 s with 5,300.
