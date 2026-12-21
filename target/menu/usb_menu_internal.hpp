// What every unit of the USB service (usb_menu.hpp; usb_menu_*.cpp) shares: the headers it uses, the
// namespace usb_service its own functions and data live in (each unit's usb_menu_*.hpp declares what the others
// use), its short names and the stock call wrapper. Only the device build and the simulator compile the units.
#ifndef XYF_USB_MENU_INTERNAL_HPP
#define XYF_USB_MENU_INTERNAL_HPP
#include "platform/clock.hpp"
#include "platform/hw.hpp"
#include "platform/smmr.hpp"
#if defined(XYF_SIM)
#include <stdlib.h>                     // getenv: the simulator's official content digests (#183)
#endif
#include "records/state_write.hpp"
#include "content/workspace.hpp"
#include "ui/usb_pulse.hpp"
#include "menu/usb_menu.hpp"
#if defined(XYF_SIM_HELLO_TEXT)         // a simulator variant's own hello text (a pre-v1 device: xyf_dev/sim.py)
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
#if defined(XYF_SIM)
namespace xyf_sim {
void log(const char* format, ...); // the session screen in the log (sim/runtime.hpp)
uint32_t usb_bus_resets();         // #65: control "unplug", --ask (sim/stock.cpp)
uint32_t ask();
}
#endif
namespace usb_service {
using namespace xy_forever;
using namespace xy_forever::usb_menu;
namespace P = xyf::usbp;
namespace xt = xyf_core::text;
typedef unsigned int U32;
static inline volatile U32& word(U32 address) { return *XYF_PTR(volatile U32*, address); }
static inline volatile uint8_t& byte(U32 address) { return *XYF_PTR(volatile uint8_t*, address); }
static inline U32 half(U32 address) { return *XYF_PTR(volatile uint16_t*, address); }
using xyf::clock::cycles_div1024;
}
namespace usb_service {
using xyf::hw::cache_lines;
namespace xl = xyf::save_log;
namespace xc = xyf::content;
namespace xj = xyf::journal;
namespace xg = xyf::config;
namespace xw = xyf::workspace;
namespace xo = xyf::official;
namespace ms = xy_forever::mtp_session;
namespace sp = xy_forever::sound_pack_archive;
namespace tf = xy_forever::tfw_import;
namespace zip = xyf_core::zip;
namespace ml = xy_forever::managed_blob_link;
namespace pack_hash = xyf_core::hash;
namespace xpk = xyf::packs;
}
namespace xy_forever { namespace usb_menu {
namespace xs = xyf::settings;
namespace xmenu = xyf::menu;
#if defined(XYF_MTP_USB)
namespace mu = xyf::mtp_usb;
namespace gate = xyf::mtp_usb_gate;
#endif
}}
using namespace usb_service;
namespace {
// The stock call wrapper (hw.hpp), each unit's own: a direct call to an internal function.
XYF_STOCK_WRAPPER
}
#endif
