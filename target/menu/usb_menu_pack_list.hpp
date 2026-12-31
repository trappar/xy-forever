// The USB service's pack_list unit (usb_menu_pack_list.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_PACK_LIST_HPP
#define XYF_USB_MENU_PACK_LIST_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace xy_forever { namespace usb_menu {
struct ContentRow {
    char name[32], version[12], author[24];
    char folder[xpk::name_bytes]; // a .tfw's pack folder, once read ("" not known)
    U32 bytes, file; // unpacked size (its record's bytes=, or the .tfw's members), the .tfw's own size; 0 unknown
    uint8_t read;  // its facts: 0 not read yet, 1 read, 2 cannot be read
    uint8_t keyed; // a .tfw's identity: 0 not read yet, 1 read (key), 2 none (no content pack header)
    uint8_t key[8]; // the first 8 bytes of the ciphertext SHA-256 its header declares (xpk::tfw_identity)
};
// a .tfw's facts as its peek read them (bytes 0: it cannot be read), by its identity and size. inbox-packs.json
// (docs/storage/native-json/device-records.md) keeps them for the .tfw files in the inbox.
struct InboxFact {
    uint8_t key[8];
    U32 file, bytes;
    char folder[xpk::name_bytes], name[32], version[12], author[24];
};
static const U32 inbox_slots = 8, inbox_text_bytes = 2304, inbox_pool = 6 + 9 * inbox_slots;
struct ContentPage {
    xpk::Actual* lists; // JobSlot::pack_lists, attached on the first content_step
    U32 front;
    ContentRow rows[xpk::max_packs];
    const char* folders[xpk::max_packs]; // rows[i].folder by the scan's index (xpk::duplicate)
    bool gone[xpk::max_packs];           // marked for deletion, by the scan's index (content_rows)
    const xpk::Pack* follow; // a new reading came: the selected pack in the last one (content_rows, the same pass)
    U32 shown[xmenu::max_packs]; // the menu's row i: actual.packs[shown[i]] (no duplicate)
    const char* names[xmenu::max_packs];
    uint8_t flags[xmenu::max_packs];
    uint32_t kib[xmenu::max_packs]; // the rows' sizes (0: not known yet)
    char disk[40], refusal[56];
    const char* by_pack[xpk::max_packs]; // rows[i].name by the scan's index (the changes list's names)
    U32 free_kib, short_kib, peek_row, peek_ms, busy_passes, peek_file, kept, kept_next, drops;
    bool scanned, free_known, peeking, failed, stale;
    uint8_t tries; // readings of the packs that failed in a row (scan_tries: that is the answer)
    uint8_t inbox;      // inbox-packs.json: 0 not read yet, 1 read (kept), 2 a fact to write, 3 its write runs
    uint8_t waiting;    // A's answer awaited (content_window): 1 its write window opened, 2 a removal
    U32 dropping;       // the removal's row
    uint8_t peek_key[8], peek_keyed;
    U32 inbox_job;
    InboxFact kept_facts[inbox_slots];
};
extern ContentPage content;
static const char pack_not_saved[] = "Can't save the pack change.";
__attribute__((always_inline)) inline xpk::Actual& shown_packs() { return content.lists[content.front]; }
// the page's own change left out on A (waiting): serial file requests answer busy (storage_held), MTP's wait
// (mtp_prepare), as for a job: A may answer it later than another request's claim waits for the slot.
__attribute__((always_inline)) inline bool content_holds() { return content.waiting != 0; }
bool content_scan(xmenu::State& s);
void content_read_pack(U32 i);
U32 inbox_load();
bool inbox_name(const char* tfw, char* out, U32 room);
U32 inbox_store();
bool content_read_tfw(U32 i);
void content_peeked();
bool content_rows(xmenu::State& s);
void short_text(U32 short_kib);
}}
#endif
