#ifndef XYF_MTP_USB_SPANS_HPP
#define XYF_MTP_USB_SPANS_HPP
// Stock 1.2.1 code the MTP USB driver (target/usb/mtp_usb*) reaches beyond
// mtp_spans.hpp: the TX start 88a0c0b0, reached through submit IN 88a08f24, and the controller's endpoint setup
// 88a0c12e, reached through the configuration event 88a094fa after a resume. Kept out
// of mtp_spans.hpp, which storage_server.cpp CRC-checks at run time on A. The builder checks it against the
// authenticated bootloader; B checks it at run time before the driver registers (usb_menu_composite.cpp, XYF_MTP_USB).
#include "spans/span.hpp"
namespace xyf { namespace mtp_usb_spans {
XYF_SHARED_CONST spans::Span table[] = {
    {0x88a0c0b0u, 0x80u, 0xcd2ec45bu},   // TX start; device CRC matched the 1.2.1 image
    {0x88a0c130u, 0x2a8u, 0x9f5ca8edu},  // endpoint setup 88a0c12e, from where the span above ends, to 88a0c3d8
};
XYF_SHARED_CONST uint32_t count = sizeof(table) / sizeof(table[0]);
}}
#endif
