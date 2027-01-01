// The USB service's content unit (usb_menu_content.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_CONTENT_HPP
#define XYF_USB_MENU_CONTENT_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
namespace usb_service {
extern xj::Record recovery_record;
extern volatile U32 recovery_offer;
void recovery_turn();
enum ContentStage : U32 {
    cs_switch = 0,
    cs_closing,
    cs_ended,
    cs_opening,
    cs_prepare,
    cs_validate,
    cs_cleanup,
    cs_clean_close
};
extern const char window_folder[];
// Only a confirmed uninstall can prepare these copies. Index and size refer to the
// pinned stock list. The two content jobs share this table until the restore ends.
struct StockCopies {
    U32 sizes[xo::path_count], bytes, count; // zero size: not staged; count: one past the last staged index
    bool enabled;
    void reset() {
        enabled = false;
        count = bytes = 0;
        for (U32& size : sizes) size = 0;
    }
    void name(char* path, U32 index) const { file_engine::upload_name(path, sizes[index], 0x12100000u + index); }
    // A failed job discards only its own names. After a cut the upload sweep takes them.
    bool discard(ContentIo& io) {
        while (count) {
            const U32 index = --count;
            if (!sizes[index]) continue;
            char path[file_engine::upload_bytes];
            name(path, index);
            if (io.unlink(path) < 0) break;
            bytes -= sizes[index];
            sizes[index] = 0;
            return true;
        }
        return false;
    }
};
struct ContentSlot {
    StockCopies copies;
    xc::Job job;
    ContentIo io;
    U32 id, started_ms, ended_ms, longest_ms, stage, menu, said_ms, said_phase, line_seq;
    U32 write_default; // 0 for the save sequence's switch
    U32 once; // no default either, and the journal ends at success (a boot once, the switch back to the default)
    char line[96], progress[24];
    xj::Record intent;
    xj::Source source;
    xj::File intent_file;
    bool verify_stock, restore_stock;
    bool bad_blob;    // verify_stock: this file's blob is there with wrong bytes, or cannot be read
    bool unreadable;  // verify_stock: this file is there, but a source of it could not be read
    bool check_space; // after verify_stock found a complete set: has a restore of it room (restore_short)?
    U32 prepared, prepare_step, replay, cleaning;
};
const U32 content_slot_bytes = (sizeof(ContentSlot) + 63u) & ~63u;
static inline ContentSlot& cslot() { return *XYF_PTR(ContentSlot*, XYF_JOB_REGION_BEGIN + job_slot_bytes); }
extern volatile U32 content_line_shown;
U32 content_phase(const ContentSlot& c);
void content_text(ContentSlot& c, const char* a, const char* b = "", const char* d = "");
const char* entry_label(char* out, U32 bytes, const char* id, const char* fallback);
void content_pump();
U32 restore_begin();
extern U32 restore_short; // the bytes a complete restore lacked at its last space check
// What usb_menu_look.ipp found by names and sizes. unsure: the files' sizes don't add up. linked: a folder is a link.
struct StockLook {
    bool os, content, unsure, linked;
};
extern StockLook stock_look;
bool look_begin();
U32 look_step(); // xc::x_more, x_done or x_failed
void look_stop();
U32 content_begin(const char* id, bool menu, bool write_default);
void config_status(uint8_t seq, U32 want);
void content_status(uint8_t seq, U32 want);
struct ConfigSlot {
    ContentIo io;
    xyf::records::Replace put;
    U32 id, step, length, error, code, started_ms, ended_ms, hash, cleaning;
    const uint8_t* bytes; // text, or the caller's own
    const char* path; // config.json's, or another record's (settings.json, ...)
    char text[0xc000]; // the longest: config.json and inbox-packs.json, with every pack
};
static_assert(sizeof(ConfigSlot) <= 0x10000u, "below the save log's text");
// In the content switch's work region (one job at a time; the switch has ended when this starts).
static inline ConfigSlot& gslot() {
    return *XYF_PTR(ConfigSlot*, XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes);
}
enum ConfigStep : U32 { cg_replace = 0, cg_closing, cg_cleanup, cg_clean_close, cg_ended };
U32 config_begin(const char* text, U32 length, const char* id, const char* path = xg::path);
// A record too long for the slot: its bytes stay the caller's, unchanged until the job has ended.
U32 config_begin_large(const uint8_t* bytes, U32 length, const char* path);
void config_pump();
bool content_pending(const char* id);
}
#endif
