// The status-only build. No ordinary menu, USB, RPC or storage executor during the exchange.
// The first command asks A to wait. The second is sent only by a new physical confirmation.
namespace es = xyf::emmc_status;
constexpr U32 status_wait = 0x17, status_go = 0xb8, ask_magic = 0x314b5341, reply_magic = 0x31524d45;
struct StatusReply {
    U32 magic;
    es::Report report;
};
static_assert(sizeof(StatusReply) == 28, "CMD13 response");
U32 status_screen XYF_DATA = 0; // B: 1 lost, 2 cancelled, 3 result

bool status_mode() {
#if defined(XYF_SIM)
    return xyf_sim::emmc_status_mode();
#else
    return true;
#endif
}
bool a_status_ready(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool mounted) {
    return mounted && a_attempts == 1 && !a_repair && !result.menu.scan_error && !result.storage.handles &&
           !result.storage.denied_writes && !ho::arrived() && !session.blob_pending() && storage_server::emmc_idle() &&
           storage.direct_ready();
}
bool a_status_send(Stock121PeerSession& session) {
    session.touch(now());
    if (session.freeze_blob(XYF_PTR(const Byte*, xyf_boot::status_buffer), sizeof(StatusReply)) != SessionResult::ok)
        return false;
    const U32 start = now();
    while (session.blob_pending() && now() - start < xyf_boot::blob_ms && running(session.poll(now()))) {}
    a_answer_out(session);
    return !session.blob_pending();
}
__attribute__((noinline)) void a_status_once(Stock121PeerSession& session,
                                             cold_storage::Stock121ReadOnlySession& storage, bool mounted) {
    auto& out = *XYF_PTR(StatusReply*, xyf_boot::status_buffer);
    for (U32 i = 0; i != sizeof(out); ++i) reinterpret_cast<volatile Byte*>(&out)[i] = 0;
    const bool ready = a_status_ready(session, storage, mounted);
    out.magic = ready ? ask_magic : reply_magic;
    if (!ready) out.report.flags = es::unsafe;
    if (!a_status_send(session) || !ready) return;
    // B sends ordinary link keepalives during the question. A's ten-second idle timeout still applies.
    constexpr U32 decision_ms = 130000;
    const U32 start = now();
    while (now() - start < decision_ms && running(session.poll(now()))) {
        if (session.commands_seen() == 1) continue;
        if (session.commands_seen() != 2 || session.last_command() != peer_services::command_value(status_go, 2) ||
            session.blobs() != 1 || now() - start >= decision_ms)
            return;
        out.magic = reply_magic;
        out.report = es::query(a_status_ready(session, storage, mounted));
        // Uncertain on every outcome. Only the already-open peer link is used again.
        a_status_send(session);
        return;
    }
}

const StatusReply* b_status_receive(Stock121PeerSession& session, U32 item) {
    auto* const data = XYF_PTR(Byte*, xyf_boot::b_status_buffer);
    *XYF_PTR(volatile U32*, xyf_boot::b_status_buffer) = 0;
    if (b_lost || !b_send(session, item) ||
        session.transfer(data, xyf_boot::b_status_capacity, true) != SessionResult::waiting)
        return nullptr;
    const U32 start = now();
    while (!session.blob_done() && now() - start < xyf_boot::blob_ms && b_step(session)) {}
    if (b_lost || !session.blob_done() || session.image_size() != sizeof(StatusReply)) return nullptr;
    return XYF_PTR(const StatusReply*, xyf_boot::b_status_buffer);
}
__attribute__((noinline)) void b_status_once(Stock121PeerSession& session) {
    status_screen = 1;
    const auto* ready = b_status_receive(session, status_wait);
    if (!ready) return;
    if (ready->magic == reply_magic && ready->report.flags == es::unsafe) {
        status_screen = 3;
        return;
    }
    if (ready->magic != ask_magic || ready->report.flags) return;
    // Keepalives use their own tag and must not renumber the two status commands.
    const U32 first = b_sequence;
    b_last_send = now();
    b_session = &session;
    const bool yes = key_ui::emmc_confirm();
    b_session = nullptr;
    b_sequence = first;
    if (b_lost) return;
    if (!yes) {
        status_screen = 2;
        return;
    }
    const auto* reply = b_status_receive(session, status_go);
    if (reply && reply->magic == reply_magic) status_screen = 3;
}
