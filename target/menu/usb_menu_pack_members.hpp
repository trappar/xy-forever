// The USB service's pack_members unit (usb_menu_pack_members.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_PACK_MEMBERS_HPP
#define XYF_USB_MENU_PACK_MEMBERS_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_job_slot.hpp"
namespace usb_service {
bool pack_path_before(const char* a, const char* b);
// A record's list written at out: n files, order's sorted bytewise by path_of(file) (a Shell sort), each line its
// SHA-256 as put_hex(out, file) writes it, two spaces and its path. Its bytes.
template<class PathOf, class PutHex>
static U32 pack_list_text(uint16_t* order, U32 n, uint8_t* out, PathOf path_of, PutHex put_hex) {
    for (U32 gap = n >> 1; gap; gap >>= 1)
        for (U32 i = gap; i < n; ++i) {
            const uint16_t file = order[i];
            const char* const path = path_of(file);
            U32 at = i;
            for (; at >= gap && pack_path_before(path, path_of(order[at - gap])); at -= gap)
                order[at] = order[at - gap];
            order[at] = file;
        }
    U32 used = 0;
    for (U32 i = 0; i != n; ++i) {
        put_hex(out + used, order[i]);
        used += 64;
        out[used++] = ' ';
        out[used++] = ' ';
        for (const char* p = path_of(order[i]); *p; ++p) out[used++] = uint8_t(*p);
        out[used++] = '\n';
    }
    return used;
}
U32 pack_records_write(const char* folder, const uint8_t* list, U32 list_bytes, const uint8_t* sha, const char* source,
                       U32 bytes, U32 files);
U32 pack_records_publish(ContentIo& io, const char* from, const char* id, const char* stale);
U32 pack_import_count();
void pack_import_pump();
void tfw_plan(uint8_t seq, const uint8_t* payload, U32 length);
U32 pack_import_toggle(const char* name, bool enable);
}
#endif
