// The USB service's adopt_step unit (usb_menu_adopt_step.cpp): what the other units use of it, and what its steps
// share with the content set's (usb_menu_adopt_set_step.cpp).
#ifndef XYF_USB_MENU_ADOPT_STEP_HPP
#define XYF_USB_MENU_ADOPT_STEP_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_adopt.hpp"
namespace usb_service {
// One step of the adoption (#178): a.step's, at most one file request.
void adopt_step(AdoptSlot& a);
// What the job adopts (a.copy, a.from), as its steps test it.
struct AdoptKind {
    bool previous, upgrade, check, other, from_upgrade;
};
static inline AdoptKind adopt_kind(const AdoptSlot& a) {
    AdoptKind k;
    k.previous = a.copy == usb_menu::adopt_previous;
    k.upgrade = a.copy == usb_menu::adopt_upgrade;
    k.check = a.copy == usb_menu::adopt_check;
    k.other = k.check && a.from >= xa::check_previous;
    k.from_upgrade = k.previous && a.from == xa::previous_upgrade; // #417: upgrade/'s, as the previous OS
    return k;
}
// A file request's reply: true when the link was lost (the request's failure kept, the job failed).
static inline bool link_lost(AdoptSlot& a, const file_client::Reply& r) {
    if (!r.outcome) return false;
    a.io.fail(r);
    adopt_fail(a, xc::e_link, P::s_link);
    return true;
}
// Whether path is there, into there; false when the link was lost (the job failed).
static inline bool stat_there(AdoptSlot& a, const char* path, U32& there) {
    uint8_t record[file_client::record_bytes];
    const file_client::Reply r = file_client::stat(path, record);
    if (link_lost(a, r)) return false;
    there = r.value != 0;
    return true;
}
// The input (a.in) or output (a.out) closed: io.close's result.
static inline int close_in(AdoptSlot& a) {
    const int fd = a.in;
    a.in = -1;
    return a.io.close(fd);
}
static inline int close_out(AdoptSlot& a) {
    const int fd = a.out;
    a.out = -1;
    return a.io.close(fd);
}
}
#endif
