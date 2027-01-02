# FatFs R0.16

ChaN's FatFs, the FAT file system behind `/fat32` on A (`native/fat_volume.cpp`, docs/hardware/fat32.md).

- Source: https://elm-chan.org/fsw/ff/arc/ff16.zip (SHA-256 99f7dc1f7e095356e4a9e3dbe29959090d8b948afe2bbc5441e52fdf4b85449e)
- Licence: FatFs's own one-clause BSD-style licence (`LICENSE.txt`, from the archive).
- `ffconf.h` is ours (the configuration; `XYF_FAT_MKFS`).
- `ff.c`: `<string.h>` only off the device (`XYF_FATFS_FREESTANDING`); the static arrays and `Fsid` have explicit
  initializers (the device link has no BSS), and `Files`/`LfnBuf` carry `XYF_BOOT_ZERO`.
- `ffunicode.c`: cut to code page 437 and `ff_wtoupper` (the parts this configuration uses).
- `ff.h`, `diskio.h`, `LICENSE.txt`: as in the archive. Every file is stored with LF line ends (the archive has CRLF).
