// The USB service's adopt_content unit (usb_menu_adopt_content.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_ADOPT_CONTENT_HPP
#define XYF_USB_MENU_ADOPT_CONTENT_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_adopt.hpp"
namespace usb_service {
void adopt_scan(AdoptSlot& a, const uint8_t* p, U32 n);
bool sorted_insert(ContentSetWork& w, U32* refs, U32& count, U32 cap, U32 at);
bool content_path(char* out, const char* rel);
void content_list_page(AdoptSlot& a, ContentSetWork& w);
bool content_ask(AdoptSlot& a);
bool content_line(char* text, U32& n, const char* prefix, const char* rel, const uint8_t* d);
bool record_put(ContentSetWork& w, const char* s);
// Output a.sub's bytes (CsOutput).
struct CsOut {
    const uint8_t* data;
    U32 n;
};
CsOut cs_out(const AdoptSlot& a);
void cs_place(AdoptSlot& a, xyf::content::Use& use);
void cs_next(AdoptSlot& a);
bool cs_digest(const CsOut& o, xyf_core::hash::Digest& d);
bool adopt_window(AdoptSlot& a);
bool kept_path(AdoptSlot& a, bool copy);
U32 adopt_read(AdoptSlot& a, U32 error);
extern U32 upgrade_stock;
void adopt_next(AdoptSlot& a, bool differs);
void adopt_image_in(AdoptSlot& a, bool previous);
void adopt_pump();
void adopt_view(JobView& v);
void adopt_status(uint8_t seq, U32 want);
}
#endif
