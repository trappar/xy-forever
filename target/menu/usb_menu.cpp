#include "platform/hw.hpp"
#include "menu/usb_menu.hpp"
#include "spans/usb_spans.hpp"
#include "spans/span_check.hpp"
#include "boot/hand_over.hpp"
// XY Forever USB service (see usb_menu.hpp). Stock addresses: the
// authenticated 1.2.1 bootloader, mapped offline (docs/hardware/usb.md, Boot partition and USB).
namespace xy_forever { namespace usb_menu {
#if defined(__bfin__) || defined(XYF_SIM)
// Initialized data, not BSS: the cold link has no zero-initialization.
Result result XYF_BOOT_ZERO = {};
XYF_BOOT_HEAD(result, magic, 0);
#endif

uint32_t identity() { // (after a hand-over USB has run since the restart)
    return hand_over::arrived() ? hand_over::identity() : xyf::spans::mismatch(xyf::usb_spans::table);
}

bool has_descriptor(const uint8_t* data, uint32_t size) {
    for (uint32_t i = 0; i + 8 <= size; i += 4)
        if (xyf::usbp::get32(data + i) == descriptor_magic && xyf::usbp::get32(data + i + 4) == 1) return true;
    return false;
}

bool accept_image(bool uninstall, bool descriptor, uint32_t size, const uint8_t* sha256) {
    if (!uninstall) return descriptor;
    if (size != stock_os_bytes || !sha256) return false;
    uint32_t d = 0;
    for (uint32_t i = 0; i != 32; ++i) d |= uint32_t(sha256[i] ^ stock_os_sha256[i]);
    return !d;
}

bool header_matches(const uint8_t* sector, uint32_t size, uint32_t crc) {
    return xyf::usbp::get32(sector) == 3 && xyf::usbp::get32(sector + 4) == size &&
           xyf::usbp::get32(sector + 8) == crc && sector[12] != 0 && sector[13] <= 1;
}

// Past the text in the line; null when it is not there.
static const char* past(const char* line, const char* text) {
    for (; line && *line; ++line) {
        uint32_t k = 0;
        while (text[k] && line[k] == text[k]) ++k;
        if (!text[k]) return line + k;
    }
    return nullptr;
}

bool writer_commits(const char* line) { return past(line, "finally, write sector 0"); }
bool writer_reads_back(const char* line) { return past(line, "verify firmware"); }
bool writer_mismatch(const char* line) { return past(line, "verify failed at "); }

uint32_t writer_sectors(const char* line) {
    const char* p = past(line, "write sectors: ");
    if (!p || *p < '0' || *p > '9') return 0;
    while (*p >= '0' && *p <= '9') ++p;
    if (*p++ != '-' || *p < '0' || *p > '9') return 0;
    uint32_t last = 0;
    for (; *p >= '0' && *p <= '9' && last < 0x10000000u; ++p) last = last * 10 + uint32_t(*p - '0');
    return last;
}
}}
