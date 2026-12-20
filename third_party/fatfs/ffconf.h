/* XY Forever's FatFs configuration (third_party/fatfs/README.md), for native/fat_volume.cpp: one volume
 * (the stock OS's /fat32 on the eMMC user area, native/fat_region.hpp), long names in UTF-8, code page 437,
 * no format (f_mkfs only in the host tests' build, XYF_FAT_MKFS), no clock (a fixed date), no threads.
 * XYF_FAT_READ_ONLY compiles every writing function out. Upstream's ffconf.h (R0.16) documents each option. */
#define FFCONF_DEF 80386

#if defined(XYF_FAT_READ_ONLY)
#define FF_FS_READONLY 1
#else
#define FF_FS_READONLY 0
#endif
#define FF_FS_MINIMIZE 0
#define FF_USE_FIND 0
#if defined(XYF_FAT_MKFS)
#define FF_USE_MKFS 1
#else
#define FF_USE_MKFS 0
#endif
#define FF_USE_FASTSEEK 0
#define FF_USE_EXPAND 0
#define FF_USE_CHMOD 0
#define FF_USE_LABEL 0
#define FF_USE_FORWARD 0
#define FF_USE_STRFUNC 0
#define FF_PRINT_LLI 0
#define FF_PRINT_FLOAT 0
#define FF_STRF_ENCODE 0

#define FF_CODE_PAGE 437
#define FF_USE_LFN 1
#define FF_MAX_LFN 255
#define FF_LFN_UNICODE 2
#define FF_LFN_BUF 255
#define FF_SFN_BUF 12
#define FF_FS_RPATH 0
#define FF_PATH_DEPTH 10

#define FF_VOLUMES 1
#define FF_STR_VOLUME_ID 0
#define FF_VOLUME_STRS "RAM", "NAND", "CF", "SD", "SD2", "USB", "USB2", "USB3"
#define FF_MULTI_PARTITION 0
#define FF_MIN_SS 512
#define FF_MAX_SS 512
#define FF_LBA64 0
#define FF_MIN_GPT 0x10000000
#define FF_USE_TRIM 0

#define FF_FS_TINY 1
#define FF_FS_EXFAT 0
#define FF_FS_NORTC 1
#define FF_NORTC_MON 1
#define FF_NORTC_MDAY 1
#define FF_NORTC_YEAR 2026
#define FF_FS_CRTIME 0
#define FF_FS_NOFSINFO 0
#if defined(XYF_FAT_READ_ONLY)
#define FF_FS_LOCK 0
#else
#define FF_FS_LOCK 8
#endif
#define FF_FS_REENTRANT 0
#define FF_FS_TIMEOUT 1000
