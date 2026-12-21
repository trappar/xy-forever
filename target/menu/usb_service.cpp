#include "platform/clock.hpp"
#include "platform/hw.hpp"
#include "platform/smmr.hpp"
#if defined(XYF_SIM)
#include <stdlib.h>                     // getenv: the simulator's official content digests (#183)
#endif
#include "records/state_write.hpp"
#include "content/workspace.hpp"
#include "ui/usb_pulse.hpp"
#include "menu/usb_service.hpp"
#if defined(XYF_SIM_HELLO_TEXT)         // a simulator variant's own hello text (a pre-v1 device: xy_forever/sim.py)
#undef XYF_USBP_HELLO_TEXT
#define XYF_USBP_HELLO_TEXT XYF_SIM_HELLO_TEXT
#endif
#include "spans/usb_spans.hpp"
#include "boot/file_boot.hpp"
#include "ui/key_ui.hpp"
#include "boot/boot.hpp"
#include "ui/menu.hpp"                     // xyf::menu::storage_ready (the start sweep, #3)
#include "platform/crc32.hpp"
#include "spans/span_check.hpp"
#include "ui/knob_input.hpp"      // the knob reader's counters (diag.status block KNB1)
#include "usb/mtp_session.hpp"          // the MTP session (product build and simulator)
#if defined(XYF_MTP_USB)
#include "usb/mtp_usb.hpp"              // the composite MTP USB driver (product build and xyf-mtp-usb)
#include "spans/mtp_usb_spans.hpp"
#include "spans/mtp_spans.hpp"
#include "usb/mtp_usb_gate.hpp"         // which check refuses a probe start, and why
#endif
#include "usb/unlisted_op.hpp"          // what 0x61 and 0x62 answer to a request none of their ops takes
// XY Forever USB service (see usb_service.hpp). Stock addresses: the
// authenticated 1.2.1 bootloader, mapped offline (docs/hardware/usb.md, Boot partition and USB).
namespace xy_forever { namespace usb_service {
#if defined(__bfin__) || defined(XYF_SIM)
// Initialized data, not BSS: the cold link has no zero-initialization.
Result result XYF_DATA = {magic};
#endif

uint32_t identity() { return xyf::spans::mismatch(xyf::usb_spans::table); }

bool has_descriptor(const uint8_t* data, uint32_t size) {
    for (uint32_t i = 0; i + 8 <= size; i += 4)
        if (xyf::usbp::get32(data + i) == descriptor_magic && xyf::usbp::get32(data + i + 4) == 1) return true;
    return false;
}

bool accept_image(bool uninstall, bool descriptor, uint32_t size, const uint8_t* sha256) {
    if (!uninstall) return descriptor;
    if (size != stock_os_bytes || !sha256) return false;
    uint32_t d = 0;
    for (uint32_t i = 0; i != 32; ++i) d |= uint32_t(sha256[i] ^ stock_os_sha256[i]);
    return !d;
}

bool header_matches(const uint8_t* sector, uint32_t size, uint32_t crc) {
    return xyf::usbp::get32(sector) >= 2 && xyf::usbp::get32(sector + 4) == size &&
           xyf::usbp::get32(sector + 8) == crc && sector[12] != 0 && sector[13] <= 1;
}

uint32_t writer_sectors(const char* line) {
    static const char key[] = "write sectors: ";
    for (; line && *line; ++line) {
        uint32_t k = 0;
        while (key[k] && line[k] == key[k]) ++k;
        if (key[k]) continue;
        const char* p = line + k;
        if (*p < '0' || *p > '9') return 0;
        while (*p >= '0' && *p <= '9') ++p;
        if (*p++ != '-' || *p < '0' || *p > '9') return 0;
        uint32_t last = 0;
        for (; *p >= '0' && *p <= '9' && last < 0x10000000u; ++p) last = last * 10 + uint32_t(*p - '0');
        return last;
    }
    return 0;
}
}}

#if defined(__bfin__) || defined(XYF_SIM)
#include "link/menu_link.hpp"
#include "link/storage_server.hpp"
#include "link/file_client.hpp"
#include "../../native/hash.hpp"
#include "../../native/ldr.hpp"
#include "../../native/text.hpp"
#include "boot/cold_layout.hpp"
#include "platform/stack_mark.hpp"         // live stack high-water mark in STATUS
#include "records/store.hpp"
#include "boot/stage2.hpp"
#include "content/blob.hpp"
#include "content/blob_gc.hpp"
#include "records/save_log.hpp"           // #27: the save-time log
#include "records/menu_log.hpp"           // #356: the menu's log
#include "records/job_journal.hpp"
#include "content/content_job.hpp"
#include "content/official_content.hpp"   // #331: the official paths, op1_factory.json put back
#include "boot/converge.hpp"         // #197: its fingerprint (mark_store, the config job)
#include "boot/mods_io.hpp"           // #26: config.get, config.set
#include "records/settings.hpp"         // #21: settings.json (through the config job), the confirm gate
#include "content/sound_pack_archive.hpp"
#include "content/tfw_import_source.hpp"
#include "records/config.hpp"             // #290: the pack records' key=value lines
#include "content/pack_plan.hpp"          // #290: the boot plan's pack steps
#if defined(XYF_SIM)
#include <new>
#else
inline void* operator new(__SIZE_TYPE__, void* address) noexcept { return address; }
#endif
#include "link/a_install_stage.hpp"
#include "content/tfw_device_check.hpp"
#include "../../native/tfw_check.hpp"
extern "C" {
extern const xyf_core::Policy* volatile xy_forever_cold_policy;
}   // cold.cpp
namespace {
bool rehearsal_active();
#include "usb_service_transport.ipp"        // stock wrappers, transport, PUT state, install log, HELLO, STATUS
#include "usb_service_stage2.ipp"           // the stage 2 loader
#include "usb_service_identity.ipp"         // hello version= and image=, the menu's labels
#include "usb_service_menu_log.ipp"         // #356: the menu log's RAM and lines
#include "usb_service_files.ipp" // READ_FILE, SCREEN, PEEK, PUT, a prepared pick, LIBRARY_BOOT
#include "usb_service_file_write.ipp" // FILE_DELETE/RMDIR/MKDIR/RENAME/COPY/WRITE
#include "usb_service_stream.ipp" // FILE_WRITE_BEGIN/DATA/END (#4)
#include "usb_service_read_stream.ipp" // FILE_READ_STREAM
#include "usb_service_list.ipp" // FILE_LIST
#include "usb_service_storage_io.ipp"
#include "usb_service_job_slot.ipp" // the job slot every job shares
#include "usb_service_save_log.ipp" // the save-time log
#include "usb_service_content.ipp" // the content switch and config jobs
#include "usb_service_workspace.ipp" // #508: per-firmware workspace swapping
#include "usb_service_adopt.ipp" // #178: the stock entry's adoption
#include "usb_service_recovery.ipp" // durable content intent, menu/service startup only
#include "usb_service_mtp_session.ipp" // the MTP session (with XYF_SIM it leaves this namespace for one declaration)
#include "usb_service_pack_import.ipp"
#include "usb_service_pack_plan.ipp" // #290: the boot plan's pack steps
#include "usb_service_config.ipp" // CONFIG_GET, CONFIG_SET (#26)
}
namespace xy_forever { namespace usb_service { // the menu's hooks (usb_service.hpp)
#include "usb_service_mods_page.ipp" // the menu's hooks
#include "usb_service_settings.ipp" // settings.json, the Settings page's rows (#21)
}}
namespace {
void uninstall_status(uint8_t seq, U32 want);
bool uninstall_owned();
#include "usb_service_reports.ipp"
#include "usb_service_package_session.ipp"
#include "usb_service_job_status.ipp" // JOB_STATUS, JOB_CANCEL
#include "usb_service_settings_cmd.ipp" // SETTINGS_GET, SETTINGS_SET (#516)

#include "usb_service_a_stage.ipp" // #8: the RAM-only A admission rehearsal (lab build)
#include "usb_service_install.ipp" // TFW_CHECK, INSTALL
#include "usb_service_uninstall.ipp"
}

namespace xy_forever { namespace usb_service {
#include "usb_service_menu_log_io.ipp"      // #356: the menu log's file, diag.menu_log, its job lines
#include "usb_service_entry.ipp"            // the public entry points
#include "usb_service_composite.ipp"        // serial + MTP as one composite device
#include "usb_service_crash_trigger.ipp"    // diag.crash (test build xyf-crash-trigger only, #102)
#include "usb_service_trust.ipp"            // #65: Ask before USB control
#include "usb_service_home.ipp"             // the home loop
}}
namespace {
void pack_import_usb_turn() { xy_forever::usb_service::home_receive(); }
}
#endif
