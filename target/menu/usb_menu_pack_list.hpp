// The USB service's pack_list unit (usb_menu_pack_list.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_PACK_LIST_HPP
#define XYF_USB_MENU_PACK_LIST_HPP
#include "menu/usb_menu_internal.hpp"
#include "../../native/shared_const.hpp"
#include "menu/usb_menu_transport.hpp"
namespace xy_forever { namespace usb_menu {
struct ContentRow {
    char name[32];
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
    char folder[xpk::name_bytes], name[32];
};
static const U32 inbox_slots = xpk::max_packs, inbox_text_bytes = 0xc000;
// The page's tables, a row per pack, past the module's room (boot/cold_layout.hpp XYF_PACKS_BEGIN). Not cleared at start.
struct PackTables {
    ContentRow rows[2][xpk::max_packs]; // by the scan's index, for ContentPage::lists' two scans
    xpk::Cost costs[xpk::max_packs];
    const char* folders[xpk::max_packs]; // the rows' folders, by the scan's index (xpk::duplicates)
    const char* by_pack[xpk::max_packs]; // and their names (the changes list's)
    bool gone[xpk::max_packs];           // marked for deletion
    bool changes[xpk::max_packs];        // the next boot changes it (the changes list's row)
    uint16_t same[xpk::max_packs];       // the pack a .tfw is a copy of, or the scan's count (xpk::duplicates)
    // the menu's row i: the scan's pack shown[i] (no duplicate)
    uint16_t shown[xmenu::max_packs];
    const char* names[xmenu::max_packs];
    uint8_t flags[xmenu::max_packs];
    uint32_t kib[xmenu::max_packs]; // the rows' sizes (0: not known yet)
    InboxFact facts[inbox_slots];
    bool kept[inbox_slots]; // inbox_store: the fact is a listed .tfw's
    xpk::Index index;
};
static_assert(xmenu::max_packs == xpk::max_packs, "the menu lists every pack a scan holds");
static_assert(sizeof(PackTables) <= XYF_PACKS_END - XYF_PACKS_BEGIN, "the sound packs' tables fit");
static inline PackTables& tables() { return *XYF_PTR(PackTables*, XYF_PACKS_BEGIN); }
struct ContentPage {
    xpk::Actual* lists; // JobSlot::pack_lists, attached on the first content_step
    U32 front;
    const xpk::Pack* follow; // a new reading came: the selected pack in the last one (content_rows, the same pass)
    char disk[40], refusal[56];
    U32 free_kib, short_kib, peek_row, peek_ms, busy_passes, peek_file, kept, kept_next, drops;
    U32 edition, cleanup; // the saved lists' (mods_io packs_edition) and cleanup_due as the rows were made
    U32 rows_ms;          // when they were made
    bool rows_due;        // what the rows show changed
    bool facts_due;       // facts read since: shown all at once (facts_wait)
    bool scanned, free_known, peeking, failed, stale;
    uint8_t tries; // readings of the packs that failed in a row (scan_tries: that is the answer)
    uint8_t inbox;      // inbox-packs.json: 0 not read yet, 1 read (kept), 2 a fact to write, 3 its write runs
    uint8_t waiting;    // A's answer awaited (content_window): 1 its write window opened, 2 a removal
    U32 dropping;       // the removal's row
    uint8_t peek_key[8], peek_keyed;
    U32 inbox_job;
};
extern ContentPage content;
XYF_SHARED_CONST const char* pack_not_saved = "Can't save the pack change.";
__attribute__((always_inline)) inline xpk::Actual& shown_packs() { return content.lists[content.front]; }
__attribute__((always_inline)) inline ContentRow* shown_rows() { return tables().rows[content.front]; }
// the page's own change left out on A (waiting): serial file requests answer busy (storage_held), MTP's wait
// (mtp_prepare), as for a job: another request would wait for its answer, up to its bound.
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
