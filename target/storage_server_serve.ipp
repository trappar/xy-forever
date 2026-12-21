// Part of storage_server.cpp, included there at this point (file scope, after serve()): not compiled alone.
#include "xyf_clock.hpp"
namespace {
#include "storage_server_a_stage.ipp"
// The serve hook: A's own queries first, then serve().
void serve_hook(void* context, U32 request, Stock121PeerSession& session) {
    if (stage_query(request, session)) return;
#if defined(XYF_CONTENT_SWITCH)
    if (managed_link_query(context, request, session)) return;
    // While B writes create's file (#195) it still reads its source: reads and seeks pass, as anything else waits.
    const bool source =
        managed_writing() && ((word(request) == file_engine::read_class && byte(request + 5) == 0x2au) ||
                              (word(request) == partition_class && byte(request + 5) == 0x2cu));
    if (managed_blob_active() && !source && (word(request) != partition_class || byte(request + 5) != 9) &&
        !peer_services::boot_request(word(request), byte(request + 5), word(request + 8), word(request + 0x18))) {
        storage_busy_reply(request, session);
        return;
    }
#endif
    serve(context, request, session);
}
}
#if defined(XYF_MTP) || defined(XYF_USB_FILE_WRITE)
namespace xy_forever { namespace storage_server {
uint32_t engine_identity() {
    uint32_t bits = 0;
    for (U32 i = 0; i != xyf::mtp_spans::count; ++i) {
        const uint32_t* s = xyf::mtp_spans::table[i];
        if (crc(s[0], s[1]) != s[2]) bits |= 1u << (i & 31u);
    }
    return bits;
}
volatile U32 spans_matched __attribute__((section(".data"))) = 0;
uint64_t spans_matched_at __attribute__((section(".data"))) = 0;
bool spans_match() {
    const uint64_t now = xyf::clock::cycles();
    if (spans_matched && now - spans_matched_at < uint64_t(spans_recheck_ms) * 400000u) return true;   // 400 MHz
    spans_matched = engine_identity() == 0 ? 1u : 0u;
    spans_matched_at = now;
    return spans_matched != 0;
}
}}
#endif
