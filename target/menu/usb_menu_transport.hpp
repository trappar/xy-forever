// The USB service's transport unit (usb_menu_transport.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_TRANSPORT_HPP
#define XYF_USB_MENU_TRANSPORT_HPP
#include "menu/usb_menu_internal.hpp"
#include "platform/packet_engine.hpp"
namespace usb_service {
extern volatile U32 start_ms;
U32 now();
// Stock entries (all inside usb_spans.hpp or the peer/server spans).
static inline void usb_start() { stock<0x88a35044u, void>(0x400u); }
// smxUSBD, CDC "Serial" only
static inline void usb_stop() { stock<0x88a34fecu, void>(1u); }
#if defined(XYF_MTP_USB)
extern volatile U32 composite_on;
#endif
U32 cdc_available();
U32 cdc_read(uint8_t* out, U32 n);
// hello pipe=: how many file.read_stream / file.write_data requests a tool may keep in flight, and with more
// than one their pieces take max_data bytes. Our composite's serial queues 8 KiB of requests (its OUT urbs held while
// the ring is full) and sends each reply as one IN urb; the stock serial fallback has a 2 KiB receive ring and 512-byte
// writes (a 4 KiB request overflowed it; a 4 KiB reply hung B on it): one at a time, 1 KiB pieces.
// The simulator's TCP endpoint is the composite's, unless XYF_SIM_STOCK_SERIAL is set (the fallback's limits).
static inline U32 pipe_depth() {
#if defined(XYF_SIM)
    return getenv("XYF_SIM_STOCK_SERIAL") ? 1u : U32(P::max_pipe);
#elif defined(XYF_MTP_USB)
    return composite_on ? U32(P::max_pipe) : 1u;
#else
    return 1u;
#endif
}
U32 stream_piece();
// the stock bootloader's USB-serial transport (L1 11a03b6e) leaves its
// receive callback 11a03e04 registered at [0x880734c0]; the CDC receive
// completion (88a130f2) calls it for every packet and it drains the ring into
// the stock transport buffer, so cdc_read never saw a byte. 88a12c7c is the
// stock setter (a single store); cleared while serving, restored afterwards.
static inline U32 cdc_callback() { return word(0x880734c0u); }
static inline void set_cdc_callback(U32 callback) { stock<0x88a12c7cu, void>(0u, callback); }
static inline U32 boot_capacity() { return stock<0x889f65f0u, U32>(); }
// generic op 5 -> a's 88a086c0
static inline U32 write_boot(const uint8_t* data, U32 size) {
    const xyf::packet_engine::Hold hold;
    return stock<0x88a06a7eu, U32>(data, size, 0u);
}
static inline U32 select_partition(U32 p) { return stock<0x889f683cu, U32>(p); }
// 0 = selected (88a08710 result)
static inline U32 read_sector0(U32 sector, uint8_t* out) { return stock<0x889f6a6au, U32>(sector, out); }
// 0 = ok
static inline U32 read_sectors(U32 sector, uint8_t* out, U32 count) {
    return stock<0x889f6abeu, U32>(sector, out, count);
}
uint8_t* const rx = XYF_PTR(uint8_t*, rx_frame);
uint8_t* const files = XYF_PTR(uint8_t*, file_buffer);
uint8_t* const staged = XYF_PTR(uint8_t*, image);
extern P::Parser parser;
extern volatile U32 rx_quiet_from;
extern volatile U32 put_expected;
extern volatile U32 put_ms; // now() at the last stage.begin or stage.data
extern uint8_t put_sha[32];
// SHA-256s under way, in JobSlot: a stream's write, a file's hash, the boot image's, the staged file's. reset() first.
xyf_core::hash::Sha256& hashing(U32 which);
static inline xyf_core::hash::Sha256& put_hash() { return hashing(3); }
extern volatile U32 put_running_crc;
extern volatile uint32_t mounted;
extern volatile U32 read_enabled;
extern volatile U32 held;
extern volatile U32 dry_run;
extern volatile U32 carried_flags;
// hold for the dry-run marker
static inline U32 flags() { return held ? marker_held : 0; }
bool b_link_closed(bool wait);
void marker_write(U32 reason, U32 crashes);
void marker_clear();
static inline void tick() { menu_link::tick(); }
extern volatile U32 log_open;
extern volatile U32 progress_total;
extern volatile U32 host_installs;
extern volatile U32 install_moves;
void install_progress(U32 phase, U32 done, U32 total);
// The uninstall's own write of the boot partition (usb_menu_uninstall.cpp; nothing in any other): the sectors written,
// or (back) read back. Its screen moves on here, for no pass of the menu runs until it ends.
void uninstall_writes(U32 sectors, bool back);
void hook_logs();
void unhook_logs();
void beacon(U32 step, U32 value);
bool send(uint8_t type, uint8_t seq, const uint8_t* payload, U32 length);
bool send_after(uint8_t type, uint8_t seq, const uint8_t* head, U32 first, const uint8_t* rest, U32 count);
bool status_only(uint8_t type, uint8_t seq, U32 status);
U32 stage2_hello(uint8_t* p, U32 n, U32 room);
void hello(uint8_t seq);
extern volatile U32 stack_paint_begin;
void status(uint8_t seq);
bool a_serving();
enum ImageState : U32 { image_none, image_hashing, image_known, image_unknown };
extern char image_text[16];
void image_step();
static constexpr U32 length(const char* s) { return *s ? 1 + length(s + 1) : 0; }
}
#endif
