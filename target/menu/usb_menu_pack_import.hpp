// The USB service's pack_import unit (usb_menu_pack_import.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_PACK_IMPORT_HPP
#define XYF_USB_MENU_PACK_IMPORT_HPP
#include "menu/usb_menu_internal.hpp"
#include "../../native/shared_const.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_entry.hpp"
namespace usb_service {
XYF_SHARED_CONST char kept_packs[] = "/yaffs2/xy-forever/packs";
XYF_SHARED_CONST char live_packs[] = "/yaffs2/content/dlc";
XYF_SHARED_CONST char inbox_packs[] = "/yaffs2/xy-forever/inbox";
enum PackPhase : U32 { pack_idle, pack_opening, pack_staging, pack_done, pack_failed };
enum ImportStep {
    ps_admit,
    ps_window,
    ps_extract,
    ps_blob_begin,
    ps_blobs,
    ps_record,
    ps_publish,
    ps_cleanup,
    ps_close,
    ps_list, // a peek's directory, in slices
    ps_plan  // tfw.plan
};
enum PackBlobStep { pb_try, pb_stage, pb_clear, pb_replace, pb_publish, pb_open, pb_read, pb_link };
extern volatile U32 pack_import_phase;
extern U32 pack_import_done;
extern U32 pack_import_total;
extern U32 pack_import_error;
extern U32 pack_import_members;
// where a failed import stopped, for the menu log's line. site: the step << 8 | the call (pack_site),
// plus pack_source_close / pack_link_lost / pack_cleanup; detail: the member << 16 | A's errno or 0x8000 | an outcome.
enum PackSite : U32 {
    site_open = 1,
    site_extract = 2,
    site_flush = 3,
    site_close = 4,
    pack_source_close = 0x10000,
    pack_link_lost = 0x20000,
    pack_cleanup = 0x40000
};
U32 pack_fail(U32 site, U32 detail, U32 code);
void pack_import_usb_turn();
bool pack_import_checkpoint(void*);
struct PackImportJob {
    tf::Source source;
    xyf::firmware_inbox::Preview firmware{};
#if defined(XYF_SIM) || defined(XYF_BLE_REHEARSAL)
    U32 ble_index = ~0u;
    bool trial_duplicate() const {
#if defined(XYF_SIM)
        if (!xyf_sim::ble_rehearsal()) return false;
#endif
        return installed && (xt::same(firmware.id, "opxy-125") || xt::same(firmware.id, "opxy-126"));
    }
#endif
    U32 os_index = 0, buffered = 0;
    bool stock = false, repair = false; // verified 1.2.1 image; keep the existing library entry intact
    bool replace = false;               // that entry is damaged or changed: the import takes its place
    xyf::blob::Copy edit; // an owner's changed factory file, kept before that
    uint8_t os_hash[64];
    xyf_core::Work work;
    ContentIo io;
    sp::Layout layout;
    sp::ManifestBuffer manifest;
    zip::Archive archive;
    zip::Listing listing; // a peek's (ps_list), and its admission so far
    sp::Admission admission;
    zip::Reader plain;   // the source's decrypted reader, which archive.reader times (pack_import_read)
    zip::InflateWorkspace inflate;
    zip::Entry entries[4096];
    bool held[4096]; // a firmware's members already in the blob store (firmware_held)
    uint16_t name_keys[4096]; // a value of each member's name, set by firmware_held for its search
    Tree tree;
    ImportStep step;
    U32 member, last_usb, put_bytes, refs, verified_bytes;   // put_bytes: the piece left out, 0 none
    // One more piece can wait in the ZIP window while A finishes the preceding write or read.
    U32 listed = 0; // the archive's files a content list named so far (firmware_match)
    U32 zip_at = 0; // the ZIP's first byte in the whole package, kept past the source's close (firmware_relink)
    const uint8_t* queued = nullptr;
    U32 queued_bytes = 0;
    bool write_failed = false;
    PackBlobStep blob_step;
    bool writing, published, cleared;   // writing: the member's sealed file open on A (create); published: it is the
                                        // blob; cleared: its link's scratch name removed
    pack_hash::Sha256 hash;
    char partial[file_engine::max_path];
    uint8_t references[4096][64];
    uint16_t ref_members[4096], ref_order[4096];
    uint8_t ref_text[4096 * (xyf::manifest::list_line + 1)];
    bool cancelled, created, recorded;   // created: the staging folder; recorded: the records' scratch folder
    bool peek;                           // the admission only (pack_peek_start): its facts, nothing written
    bool hashed = false;                 // a plan for an installed firmware: its stored files are read and hashed
    bool plan = false;                   // tfw.plan's: the ranges of a staged package this OP-XY needs; a peek too
    bool installed; // the admission found the pack's folder (content/dlc, or packs/: s_state)
    // pause: a cancel keeps what is done (the boot plan's STOP); resumed: the staging folder was there (members
    // may be on disk past the progress record; the blob phase checks members until the first one not linked yet)
    bool pause, resumed;
    U32 batch_from, batch_bytes, seq; // the progress record: the members since the last one, its next number
    U32 unpacked = 0, whole = 0; // a sound pack's work (extract_share): its files' unpacked so far, all of it
    int fd;
    char staging[file_engine::max_path], target[file_engine::max_path], records[file_engine::max_path];
    char progress[2][file_engine::max_path];
    char source_name[file_client::max_name + 1]; // the .tfw's name in the inbox (the record's source=)
    uint8_t pending[file_client::piece_max];
    PackImportJob()
        : work(this, pack_import_checkpoint), io{0}, step(ps_admit), member(0), last_usb(0), put_bytes(0), refs(0),
          verified_bytes(0), blob_step(pb_try), writing(false), published(false), cleared(false), partial{},
          cancelled(false), created(false), recorded(false), peek(false), installed(false), pause(false),
          resumed(false), batch_from(0), batch_bytes(0), seq(0), fd(-1) {}
};
// What a file adds to the progress bar, by the time it takes on the OP-XY (2026-12-31; a unit is about 0.7 ms):
// unpacking it 6 ms and 0.7 ms a KiB, making it a stored file 3 to 9 ms, whatever its size.
inline U32 extract_share(const zip::Entry& file) { return 8u + (file.size >> 10); }
const U32 store_share = 6;
constexpr U32 pack_import_work = XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes + 0x20000u;
static inline PackImportJob& import_job() { return *XYF_PTR(PackImportJob*, pack_import_work); }
constexpr U32 firmware_buffer_at = (pack_import_work + sizeof(PackImportJob) + 63u) & ~63u;
constexpr U32 firmware_buffer_bytes = job_work_end - mods_metadata_bytes - firmware_buffer_at;
static_assert(firmware_buffer_bytes >= 3u << 20, "room for the OS");
static inline uint8_t* firmware_buffer() { return XYF_PTR(uint8_t*, firmware_buffer_at); }
U32 firmware_admit(PackImportJob& j);
U32 firmware_window(PackImportJob& j);
U32 firmware_held(PackImportJob& j);
bool pack_import_busy();
U32 pack_import_free();
void pack_import_begun();
U32 pack_import_status(zip::Status status);
U32 firmware_set_aside(const char* name);
bool pack_import_name(const char* name);
int pack_kind(ContentIo& io, const char* parent, const char* wanted);
// a .tfw's facts for the Sound packs page, read by the import's admission alone (pack_peek_start: the header, the
// encrypted name, the ZIP directory at the tail, which CBC lets decrypt on its own, and the manifest member): its
// pack's name (its manifest.json), its folder (the pack's identity), its unpacked size (the
// members'), the status it ended with. A peek is the Sound packs page's own reading: never shown as an import.
struct PackPeek {
    char tfw[file_client::max_name + 1];
    char name[32], folder[xyf::packs::name_bytes];
    U32 bytes, status, done;
};
extern PackPeek pack_peek;
void pack_peek_take(PackImportJob& j);
U32 pack_import_start(const char* name, bool peek = false, const char* firmware_id = nullptr);
bool pack_import_close(PackImportJob& j);
void pack_import_end(PackImportJob& j, U32 code);
XYF_ADMIT_LOOP U32 pack_import_list(PackImportJob& j, bool& listed);
U32 pack_import_admit(PackImportJob& j);
const U32 progress_bytes = 8u << 20, progress_members = 256;
U32 pack_progress_write(PackImportJob& j);
U32 pack_progress_remove(PackImportJob& j);
U32 pack_import_window(PackImportJob& j);
bool pack_import_sink(void* context, const uint8_t* data, U32 count);
}
#endif
