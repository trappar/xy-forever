// Part of file_boot.cpp: the version just installed started without a restart (boot/hand_over.hpp), both processors' way to
// the commit. B's menu asks A to CHECK while nothing has stopped (xyf_boot::hand_over_ready), then ends; GO serves the
// image as BOOT serves an OS's.
namespace ho = xy_forever::hand_over;
// The new start: B opens the link first and A later, as at every power-on: A comes about 0.5 s after B there.
const U32 ho_b_wait_ms = 50, ho_a_wait_ms = 400;
// A restarts after B, whose bootloader waits for A's: this long after GO, refused or not.
const U32 ho_refused_ms = 1500, ho_late_ms = ho::go_ms + 500;
U32 a_checked XYF_DATA = 0, a_checked_crc XYF_DATA = 0; // the image CHECK left in the staging: its bytes, 0 none
volatile U32 a_going XYF_DATA = 0, a_went XYF_DATA = 0; // A took GO, and when: from here the commit, or a restart
bool a_late() { return a_going && now() - a_went >= ho_late_ms; } // B has given up
void ho_wait(U32 ms) {
    const U32 t = now();
    while (now() - t < ms) {}
}

bool a_hand_item(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted, U32 item,
                 U32& bytes, U32& crc) {
#if defined(XYF_HAND_OVER_FAULTS)
    if (item >= ho::item_fault && item < ho::item_fault + ho::faults)
        return ho::record().fault = item - ho::item_fault, true;
#endif
    if (item != ho::item_check && item != ho::item_go) return false;
    session.set_rpc(false);
    const U32 t = now();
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
    a_went = now();
    bytes = a_checked;
    crc = a_checked_crc;
    if (ho::fault(ho::f_a_silent)) { // as a_hand_end, for a link that died here
        ho_wait(ho_late_ms);
        usb_menu::reset_self();
    }
    if (!bytes || ho::fault(ho::f_a_refuses) ||
        session.freeze_image(XYF_PTR(const Byte*, staging), bytes, crc) != SessionResult::ok)
        session.refuse();
    session.touch(now());
    return true;
}
// A's session is over. Committed after GO: the hand-over. Else, if it went, a restart. So too after a hand-over to which
// B never came: A takes the commit before B has the answer, and the bootloader of a B that missed it waits for A's.
void a_hand_end(bool committed) {
    if (committed && a_going) return ho::decide();
    if (!a_going && !(ho::arrived() && !result.link_ms)) return;
    const U32 after = result.declined ? ho_refused_ms : ho_late_ms;
    while (a_going && now() - a_went < after) {}
    usb_menu::reset_self();
}

// B, the menu ended for it, both checked. True: both committed. Everything that can fail is done before B releases.
bool b_hand_over(Stock121PeerSession& session) {
    usb_menu::menu_release(); // as before an OS start
    usb_menu::hand_over_marker(); // either way the next start is the menu's
    SessionResult status = SessionResult::unavailable;
    Byte* const image = XYF_PTR(Byte*, staging);
    if (b_send(session, ho::item_go, ho::go_ms) &&
        session.transfer(image, staging_bytes, false) == SessionResult::waiting) {
        const U32 start = now();
        status = SessionResult::waiting;
        while ((running(status) || status == SessionResult::admit_image) && now() - start < ho::go_ms) {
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
    usb_menu::hand_over_restart(); // returns only when the link could not be shown closed: the fault screen
    return false;
}
