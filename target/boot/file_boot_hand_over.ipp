// Part of file_boot.cpp: the version just installed started without a restart (boot/hand_over.hpp), both processors' way to
// the commit. B's menu asks A to CHECK while nothing has stopped (xyf_boot::hand_over_ready), then ends; GO serves the
// image as BOOT serves an OS's.
namespace ho = xy_forever::hand_over;
// Both load the same image together. Give B a head start opening the link (as at power-on), allowing for
// the skew at release and entry. A's delay holds up both the handshake on B and the mount on A.
const U32 ho_b_wait_ms = 50, ho_a_wait_ms = ho_b_wait_ms + 100;
// No commit after GO: both restart, at times counted from GO alone, as the link may be gone: A first, B 100 ms later, as at
// every restart. B's bootloader starts A's, and only an A that has just reset takes it: 0.15 s worked, with 1.4 s (2026-11-14)
// and with B first (2027-01-01) B waited in its bootloader until a power cycle. B gives up at go_ms. The clock is the
// core's cycle counter: no timer, interrupt or USB.
const U32 ho_a_resets_ms = ho::go_ms + 500, ho_b_resets_ms = ho_a_resets_ms + 100;
U32 a_checked XYF_DATA = 0, a_checked_crc XYF_DATA = 0; // the image CHECK left in the staging: its bytes, 0 none
volatile U32 a_going XYF_DATA = 0, a_went XYF_DATA = 0; // A took GO, and when: from here the commit, or a restart
U32 b_unsure XYF_DATA = 0; // B cannot know whether A restarts: the screen asks for a power cycle
bool a_late() { return a_going && now() - a_went >= ho_a_resets_ms; } // B has given up
void ho_wait(U32 ms) {
    const U32 t = now();
    while (now() - t < ms) {}
}
void ho_reset_at(U32 went, U32 ms) {
    while (now() - went < ms) {}
    usb_menu::reset_self();
}

bool a_hand_item(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted, U32 item,
                 U32& bytes, U32& crc) {
#if defined(XYF_HAND_OVER_FAULTS)
    if (item >= ho::item_fault && item < ho::item_fault + ho::faults)
        return ho::record().fault = item - ho::item_fault, true;
#endif
    if (item != ho::item_check && item != ho::item_go) return false;
    const U32 t = now();
    session.set_rpc(false);
    while (session.blob_pending() && now() - t < 2000u) session.poll(now());
    if (item == ho::item_check) {
        a_checked = 0;
        a_unmount(storage, mounted);
        uint32_t size = 0, sum = 0;
        U32 reason = storage.safe_to_handoff() && result.storage_end == U32(cold_storage::Result::ok) &&
                             !ho::fault(ho::f_a_unmount) ?
                         ho::load_next(XYF_PTR(Byte*, staging), size, sum) :
                         U32(ho::r_unmount);
        if (!reason) {
            a_checked = size;
            a_checked_crc = sum;
        }
        xyf_boot::CheckStatus& s = *XYF_PTR(xyf_boot::CheckStatus*, xyf_boot::status_buffer);
        for (U32 i = 0; i != sizeof(s); ++i) reinterpret_cast<volatile Byte*>(&s)[i] = 0;
        s.magic = xyf_boot::check_magic;
        s.reason = reason;
        session.freeze_blob(XYF_PTR(const Byte*, xyf_boot::status_buffer), sizeof(s));
        session.touch(now());
        return true;
    }
    a_going = 1;
    a_went = t;
    bytes = a_checked;
    crc = a_checked_crc;
    if (ho::fault(ho::f_a_silent)) ho_reset_at(a_went, ho_a_resets_ms); // as a_hand_end, for a link that died here
    if (!bytes || ho::fault(ho::f_a_refuses) ||
        session.freeze_image(XYF_PTR(const Byte*, staging), bytes, crc) != SessionResult::ok)
        session.refuse();
    session.touch(now());
    return true;
}
// A's session is over. Committed after GO: the hand-over. Else, if it went, the restart.
void a_hand_end(bool committed) {
    if (!a_going) return;
    if (committed) return ho::decide();
    ho_reset_at(a_went, ho_a_resets_ms);
}

// B, the menu ended for it, both checked. True: both committed. Everything that can fail is done before B releases.
bool b_hand_over(Stock121PeerSession& session) {
    usb_menu::menu_release(); // as before an OS start
    usb_menu::hand_over_marker(); // either way the next start is the menu's
    SessionResult status = SessionResult::unavailable;
    Byte* const image = XYF_PTR(Byte*, staging);
    const bool gone = b_send(session, ho::item_go, ho::go_ms);
    const U32 went = now(); // A's moment too: its answer came
    if (gone && session.transfer(image, staging_bytes, false) == SessionResult::waiting) {
        status = SessionResult::waiting;
        while ((running(status) || status == SessionResult::admit_image) && now() - went < ho::go_ms) {
            if (status == SessionResult::admit_image) {
                const U32 bytes = session.image_size();
                if (ho::fault(ho::f_b_image)) image[bytes / 2] ^= 1;
                if (!ho::own_image(image, bytes) || !ho::place(image, bytes, session.received_crc()) ||
                    session.admit() != SessionResult::ok)
                    break;
            }
            status = session.poll(now());
        }
    }
    if (status != SessionResult::ready) session.end();
    if (session.committed()) {
        ho::decide();
        return true;
    }
    ho::refuse(ho::r_link);
    // A restarts only if it took GO and not the release: else a restart of B alone would stand in its bootloader.
    const bool released = result.diagnostic.last_operation == 7 && !session.declined();
    if (gone && !released && usb_menu::hand_over_closed()) ho_reset_at(went, ho_b_resets_ms);
    b_unsure = 1;
    return false;
}
