#ifndef XYF_STOCK_RECOVERY_HPP
#define XYF_STOCK_RECOVERY_HPP
#include "../../native/shared_const.hpp"

namespace xyf { namespace stock_recovery {
XYF_SHARED_CONST const char* directory = "/yaffs2/xy-forever/recovery";
XYF_SHARED_CONST const char* os = "/yaffs2/xy-forever/recovery/os.ldr";
XYF_SHARED_CONST const char* backup = "/yaffs2/xy-forever/recovery/backup.ldr";
XYF_SHARED_CONST const char* list = "/yaffs2/xy-forever/recovery/content.sha256";
// The inbox name of the .tfw a computer adds to supply missing originals. It never changes an installed entry or the startup choice.
XYF_SHARED_CONST const char* upload = "recovery-121.tfw";
// Edited factory files a replaced opxy-121 listed, when they were not live (or are the catalog).
XYF_SHARED_CONST const char* edited = "/yaffs2/xy-forever/edited-121";
// A folder left by a check that ended without the complete list: the menu then never repeats it by itself.
XYF_SHARED_CONST const char* checked = "/yaffs2/xy-forever/recovery/checked";
// A folder left by a check that a read or write error ended: the next start tries once more, then leaves `checked`.
XYF_SHARED_CONST const char* retry = "/yaffs2/xy-forever/recovery/retry";
// A list without a pack manifest. Firmware versions that predate boot.recovery still trace
// every pack-records/*/xyf-pack-v1.sha256 and so retain the exact same sealed blobs.
XYF_SHARED_CONST const char* pin_dir = "/yaffs2/xy-forever/pack-records/.stock-recovery";
XYF_SHARED_CONST const char* pin = "/yaffs2/xy-forever/pack-records/.stock-recovery/xyf-pack-v1.sha256";
}}
#endif
