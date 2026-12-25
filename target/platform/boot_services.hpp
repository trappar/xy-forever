#ifndef XYF_BOOT_SERVICES_HPP
#define XYF_BOOT_SERVICES_HPP
#include <stdint.h>

// Small services shared by the cold code: the loader-owned path rules.
namespace xy_forever { namespace services {
typedef uint8_t Byte;
typedef uint32_t U32;
enum class Error {
    ok,
    unavailable,
    path,
    open,
    seek,
    size,
    range,
    read,
    close,
    directory,
    capacity,
    duplicate,
    display,
    selection
};
enum class Phase { unknown, live_bootloader, cold_after_teardown, running_os };
static const U32 path_capacity = 240;

// Only files below the loader-owned NAND directory are accepted. This does not
// create, update, mount, unmount, rename or remove anything.
bool loader_path(const char* path);
// A's read-only direct opens: loader_path, or exactly /yaffs2/content/op1_factory.json (the power-on check
// compares the OS's catalog with the default's own) or /yaffs2/open-xy/core.xymod (checked before an Open-XY
// that needs it starts).
bool read_path(const char* path);
}}
#endif
