#ifndef XYF_FIRMWARE_INBOX_HPP
#define XYF_FIRMWARE_INBOX_HPP
#include <stdint.h>
// A catalog preview is not admission. Only the import may publish the OS or its content.
namespace xyf { namespace firmware_inbox {
struct Preview {
    char id[32], version[32];
    uint32_t fields[4];
};
bool archive_name(const char* name);
bool preview(const uint8_t* h, uint32_t size, Preview& p);
}}
#endif
